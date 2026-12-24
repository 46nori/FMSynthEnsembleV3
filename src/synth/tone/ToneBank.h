//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#pragma once

#include <atomic>
#include <cstdint>

#include "MidiMessage.h"
#include "config.h"
#include "tone/FmTone.h"
#include "tone/FmToneRomSet.h"
#include "tone/WopnReader.h"

/**
 * @brief Bank Select と Program から FM 音色を選ぶ
 * @details 読み込んだ WOPN の音色セットと、ROM の音色セット（GM、XG、GS）を持つ。
 *          読み込んだ音色セットがある間はそれを使い、ない間は選んでいる ROM の音色セットを使う。
 *          読み込みは 1 つのタスクから行い、Resolve() は別のコアから呼べる。
 *          読み込み直す前に、Resolve() を呼ぶ側で Unload() する。詳細は design_tone_bank.md 参照
 */
class ToneBank {
public:
    /** @brief ROM の音色セットの種類。app は drivers/fm の型を直接使わず、この名前で扱う */
    using RomSetId = FmToneRomId;

    /** @brief ROM の音色セットの数 */
    static constexpr int kRomSetCount = FM_TONE_ROM_SET_COUNT;

    struct LoadSummary {
        int banks         = 0;  // 登録したバンク数
        int tones         = 0;  // 登録した音色数
        int skipped_banks = 0;  // 上限超え、または CSM の MSB
        int skipped_tones = 0;  // 音色の領域が足りない
        int level_trim    = 0;  // 全音色に適用した TL 補正（負で音が大きくなる）
    };

    /** @brief 音量の補正値を求めるのに必要な、0:0 バンクの音色数 */
    static constexpr int kMinLevelSamples = 64;

    static ToneBank& GetInstance();

    /** @brief 読み込んだ音色が公開されているか */
    bool Loaded() const { return ready_.load(std::memory_order_acquire); }

    /**
     * @brief 読み込みを始める
     * @return 読み込み済みなら false
     */
    bool BeginLoad();

    /** @brief ファイルを 1 バイト渡す。対応していない形式なら false */
    bool Feed(uint8_t byte);

    /** @brief 必要なバイトをすべて受け取ったか */
    bool LoadComplete() const { return reader_.Done(); }

    /**
     * @brief 読み込みを終えて公開する
     * @return 読み切れていなければ、何も登録せず false
     */
    bool EndLoad();

    /** @brief 読み込みをやめ、登録を捨てる */
    void AbortLoad();

    /**
     * @brief 発音に使う音色を返す
     * @return 無音にする場合は nullptr
     */
    const FmTone* Resolve(uint8_t msb, uint8_t lsb, uint8_t program) const;

    /**
     * @brief 読み込んだ音色セットがない間に使う ROM の音色セットを選ぶ
     * @return 選んだら true。ROM に登録がなければ、何も変えずに false
     * @details Resolve() を呼ぶタスクから呼ぶ。HoldRomSet()、ReleaseRomSet()、SelectProfile() も同じ。
     *          固定の確認と選択を 1 つのタスクにまとめ、間に割り込まれないようにするため。読み込んだ音色セットは捨てない
     */
    bool SelectRomSet(FmToneRomId id);

    /**
     * @brief GM / XG / GS のリセットが宣言する規格の ROM の音色セットを選ぶ
     * @return 選んだ ROM の音色セット。登録がなければ GM。None と、HoldRomSet() で固定している間は、何も変えずに今の値を返す
     */
    FmToneRomId SelectProfile(MidiProfile profile);

    /**
     * @brief ROM の音色セットを選び、リセットで切り替わらないように固定する
     * @return 選んだら true。ROM に登録がなければ、何も変えずに false
     */
    bool HoldRomSet(FmToneRomId id);

    /**
     * @brief 固定をやめ、リセットに従って切り替わるようにする
     * @param last 最後に届いたリセットの規格。その規格の ROM の音色セットを選び直す。None（一度も届いていない）なら GM
     * @return 選んだ ROM の音色セット
     * @details 固定する前に何を選んでいたかで、結果が変わらないようにする
     */
    FmToneRomId ReleaseRomSet(MidiProfile last);

    /** @brief ROM の音色セットを固定しているか */
    bool rom_held() const { return rom_held_.load(std::memory_order_relaxed); }

    /** @brief ROM の音色セットの名前（"GM"、"XG"、"GS"） */
    static const char* RomSetName(FmToneRomId id) { return FmToneRomSetName(id); }

    /** @brief 規格に対応する ROM の音色セット。登録の有無は見ない。None は GM */
    static FmToneRomId RomSetOf(MidiProfile profile);

    /** @brief 規格の名前（"GM"、"XG"、"GS"）。None は nullptr */
    static const char* ProfileName(MidiProfile profile) {
        return profile == MidiProfile::None ? nullptr : RomSetName(RomSetOf(profile));
    }

    /** @brief ROM の音色セットが登録されているか。GM は常に登録されている */
    static bool RomSetAvailable(FmToneRomId id) { return FmToneRomSetAvailable(id); }

    /** @brief 選んでいる ROM の音色セット */
    FmToneRomId rom_set() const { return static_cast<FmToneRomId>(rom_set_.load(std::memory_order_relaxed)); }

    /** @brief 直近の読み込みの結果 */
    const LoadSummary& summary() const { return summary_; }

    /**
     * @brief 登録を消して未読み込みに戻す
     * @details Resolve() を呼ぶタスクから呼ぶ。呼ぶ前に、返した音色への参照をすべて手放すこと
     */
    void Unload();

private:
    static constexpr uint16_t kNone = 0xffff;

    struct Bank {
        uint16_t file_index;  // 同じアドレスのバンクは、ファイル内で先のものを使う
        uint8_t  msb;
        uint8_t  lsb;
        uint16_t index[128];
    };

    ToneBank() = default;

    void Add(const WopnReader::Instrument& instrument);
    void MatchLevel();
    int  FindBank(uint8_t msb, uint8_t lsb) const;
    const FmTone* Find(uint8_t msb, uint8_t lsb, uint8_t program) const;
    const FmTone* ResolveRom(FmToneRomId id, uint8_t msb, uint8_t lsb, uint8_t program) const;

    std::atomic<bool>    ready_{false};
    std::atomic<uint8_t> rom_set_{static_cast<uint8_t>(FmToneRomId::Gm)};
    std::atomic<bool>    rom_held_{false};
    WopnReader        reader_;
    LoadSummary       summary_;
    int               last_skipped_bank_ = -1;
    Bank              banks_[TONE_BANK_MAX];
    FmTone            tones_[TONE_BANK_TONE_MAX];
};
