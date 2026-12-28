//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#pragma once

#include <atomic>
#include <cstdint>

#include "CsmPhrase.h"
#include "config.h"

static_assert(CSM_USER_PHRASE_MAX >= 1 && CSM_USER_PHRASE_MAX <= 256,
              "CSM_USER_PHRASE_MAX must be in range 1..256.");
static_assert(CSM_USER_BLOCK_COUNT >= 1 && CSM_USER_BLOCK_COUNT <= 16383,
              "CSM_USER_BLOCK_COUNT must be in range 1..16383.");

/** @brief フレーズの割り当て先 */
struct CsmPhraseAddress {
    uint8_t bank;     // Bank LSB (0-127)
    uint8_t program;  // Program Change の値 (0-127)
    uint8_t key_lo;   // キー範囲の下限 (0-127)
    uint8_t key_hi;   // キー範囲の上限 (0-127)
};

/** @brief 登録するフレーズの内容（フレームを除く） */
struct CsmUserPhraseInfo {
    CsmPhraseAddress address;
    CsmPhraseParams  params;
    bool             relative_pitch;  // true:相対, false:固定
    uint8_t          base_key;        // 相対のときの基準キー (0-127)
};

/** @brief 消去の対象 */
enum class CsmEraseScope : uint8_t {
    All     = 0,
    Bank    = 1,
    Program = 2,
    Key     = 3,
};

/**
 * @brief 登録した CSM データを保持するユーザーバンク
 * @details 登録・消去は Core0、検索と再生は Core1 で動き、ロックを使わない。
 *          どの関数をどのタスクから呼ぶかは各グループのコメントに示す。
 *          状態の遷移と、使用中のデータを保護する手順は design_csm_user_bank.md 参照。
 */
class CsmUserBank {
public:
    /** 1 ブロックのバイト数 */
    static constexpr int kBlockSize = 240;

    enum class BeginResult : uint8_t {
        Ok,
        KeyOverlap,  // 登録済みのフレーズとキー範囲が一部重なる
        NoBlock,     // 空きブロックが足りない
        TableFull,   // 登録数の上限を超える
    };

    /** @details スケジューラを開始する前に 1 回呼んで生成しておく（複数のコアから同時に生成しない） */
    static CsmUserBank& GetInstance();

    CsmUserBank();
    CsmUserBank(const CsmUserBank&)            = delete;
    CsmUserBank& operator=(const CsmUserBank&) = delete;

    /** @brief 1 フレームのバイト数 */
    static constexpr int FrameSize(int csm_n) { return 2 + 3 * csm_n; }
    /** @brief 1 ブロックに入るフレーム数 */
    static constexpr int FramesPerBlock(int csm_n) { return kBlockSize / FrameSize(csm_n); }

    // ---- 登録・消去（Core0。呼び出し側で直列にする） ----

    /**
     * @brief 必要なブロックをすべて確保し、登録を始める
     * @details 登録中のフレーズは 1 本だけ。登録中に呼んではならない
     */
    BeginResult BeginLoad(const CsmUserPhraseInfo& info);

    /**
     * @brief 次のブロックにフレームを書く
     * @param frames フレームの並び（spec_csm_sysex.md の CSM_DATA の形式）
     * @param size   バイト数 (kBlockSize 以下)
     * @details 確保したブロックの数だけ呼ぶ
     */
    void WriteNextBlock(const uint8_t* frames, int size);

    /** @brief 登録中のフレーズを有効にする。同じ割り当て先の古いフレーズは置き換える */
    void CommitLoad();

    /** @brief 登録中のフレーズを捨てる。登録中でなければ何もしない */
    void AbortLoad();

    /**
     * @brief フレーズを消去する
     * @param target scope に応じて bank / program / key_lo を使う
     * @details 使用中のフレーズは発音を止めるように印を付ける。回収は Reclaim() で行う
     */
    void Erase(CsmEraseScope scope, const CsmPhraseAddress& target);

    /**
     * @brief 置き換えや消去で不要になり、使用も終わったフレーズを回収する
     * @return true:消去したフレーズをすべて回収した
     */
    bool Reclaim();

    int FreeBlockCount() const { return free_blocks_; }
    /** @brief 有効なフレーズの数 */
    int PhraseCount() const;

    // ---- 検索（MidiEngineTask） ----

    /** @brief 発音できるフレーズがあるか */
    bool Contains(int32_t bk_program, int note) const;

    /**
     * @brief フレーズを選び、ClearSelection() まで回収されないようにする
     * @return 該当するフレーズ。なければ nullptr（この場合 ClearSelection() は不要）
     */
    const CsmPhrase* Select(int32_t bk_program, int note);
    void ClearSelection();

private:
    enum class State : uint8_t {
        Free,
        Loading,
        Active,
        Superseded,  // 置き換えられた。発音中なら最後まで鳴らす
        Erased,      // 消去された。発音中なら止める
    };

    class Phrase final : public CsmPhrase {
    public:
        const CsmPhraseParams& GetParams() const override { return params; }
        void ReadFrame(int index, CsmFrame& frame) const override;
        void BeginUse(int note, const CsmPitchAdjust& pitch) const override;
        void EndUse() const override;
        bool IsRevoked() const override { return state.load() == State::Erased; }

        bool Matches(int32_t bk_program, int note) const;

        CsmUserBank*          bank = nullptr;
        std::atomic<State>    state{State::Free};
        std::atomic<uint32_t> address{0};  // PackAddress() の値

        // Loading の間に書き、Active にした後は変えない
        CsmPhraseParams params{};
        uint16_t        first_block    = 0;
        bool            relative_pitch = false;
        uint8_t         base_key       = 0;
        float           median_period  = 0;  // 固定のとき、有声フレームのピッチ周期の中央値。なければ 0
    };

    /** 再生位置。CsmFrameTask だけが読み書きする */
    struct Playback {
        uint32_t period_ratio;  // ピッチ周期に掛ける比率 (Q16)
        uint16_t flat_period;   // 0 以外なら、有声フレームのピッチ周期をこの値にする
        uint16_t block;         // 読み出し中のブロック
        int      block_frame;   // block の先頭のフレーム番号
    };

    static uint32_t         PackAddress(const CsmPhraseAddress& a);
    static CsmPhraseAddress UnpackAddress(uint32_t v);

    const Phrase* find(int32_t bk_program, int note) const;
    void          freePhrase(Phrase& phrase);
    float         medianPeriod(const Phrase& phrase) const;

    Phrase   phrases_[CSM_USER_PHRASE_MAX];
    uint8_t  blocks_[CSM_USER_BLOCK_COUNT][kBlockSize];
    uint16_t next_block_[CSM_USER_BLOCK_COUNT];  // フレーズと空きリストの、次のブロック番号
    uint16_t free_head_   = 0;
    int      free_blocks_ = CSM_USER_BLOCK_COUNT;

    Phrase*  loading_       = nullptr;
    uint16_t loading_block_ = 0;  // 次に書くブロック

    std::atomic<const Phrase*> selected_{nullptr};  // 検索で選んだフレーズ。MidiEngineTask が書く
    std::atomic<const Phrase*> playing_{nullptr};   // 発音中のフレーズ。CsmFrameTask が書く
    Playback                   playback_{};
};
