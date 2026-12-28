//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#pragma once

#include <cstdint>
#include <vector>
#include "MidiChannel.h"
#include "IVoiceReclaimable.h"
#include "VoiceAllocator.h"

/** @brief チャンネル単位のソフトウェア LFO 位相。レート・深さ・位相は MIDI チャンネル共通 */
struct ChannelLfoState {
    uint32_t phase;      // 上位 8 bit が sin LUT インデックス
    uint32_t phase_inc;  // VIBRATO_PERIOD_MS あたりの位相増分
};

/**
 * @brief NoteChannel class
 */
class NoteChannel : public MidiChannel, public IVoiceReclaimable {
private:
    VoiceAllocator& allocator;
    using VoiceQueue = std::vector<Voice*>;

    VoiceQueue activeQueue;  // NoteON状態のVoiceキュー
    VoiceQueue holdQueue;    // NoteOFF待ち状態のVoiceキュー
    VoiceQueue freeQueue;    // 離鍵済みのVoiceキュー（余韻が残っていることがある）
    bool bCsmVoiceMode;      // true:CsmVoice, false:NoteType

    ChannelLfoState lfo_{};

    /** @brief ビブラート遅延（NRPN 1:10）の残り tick 数。0 なら遅延なし。ChannelLfoState とは独立に持つ */
    uint32_t vib_delay_ticks_ = 0;

    /** @brief effect.vbrate から lfo_.phase_inc を再計算する */
    void updateLfoPhaseInc();

    /**
     * @brief freeQueueから未使用のVoiceを取得する
     * @param mid       最近使ったmodule id
     * @param type      true:CsmVoice, false:NoteVoice
     * @param fromFirst true:先頭から検索する / false:末尾から検索する
     * @details 最近使ったmoduleに属するVoiceを優先的に探す。
     */
    Voice* getFreeVoice(int mid, bool type, bool fromFirst);

    /**
     * @brief freeQueue を指定方向にスキャンし、type 一致の Voice を取り出す
     * @param start_index 走査開始インデックス
     * @param step        +1:前方向, -1:後方向
     * @param mid         優先するmodule id（-1なら不問）
     * @param type        探すVoice種別
     * @details type 一致かつ mid 一致の Voice があれば優先して取り出す。
     *          mid 不一致でも type 一致する最初の候補があれば、mid 一致が
     *          見つからなかった場合のフォールバックとして取り出す。
     *          getFreeVoice() の前方向/後方向スキャンの共通実装。
     */
    Voice* scanFreeVoice(int start_index, int step, int mid, bool type);

    /**
     * @brief Voiceをキュー間で移動する
     * @param src 移動元キュー
     * @param it  移動元キューのイテレータ
     * @param dst 移動先キュー
     * @details srcキューのitが指し示すVoice 1つ分を、dstキューに移動する
     */
    void moveVoice(VoiceQueue& src, VoiceQueue::iterator it, VoiceQueue& dst);

    /** @brief holdQueue の Voice を KeyOff して freeQueue へ移す */
    void releaseHoldQueue();

    /** @brief queue の Voice をすべて強制停止して freeQueue へ移す */
    void forceOffQueue(VoiceQueue& queue);

    /** @brief Voice を KeyOff して freeQueue へ移す */
    void finishNoteOff(VoiceQueue& queue, VoiceQueue::iterator it);

    /**
     * @brief キュー先頭（最古）から type 一致の Voice を奪い KeyOff して返す（調停用）
     * @details module_id は考慮せず、常にキュー先頭（最古）の Voice を奪取する。
     * @return 奪取した Voice。該当なしなら nullptr
     */
    Voice* stealVoiceFromQueue(VoiceQueue& queue, bool type);

public:
    /**
     * @brief コンストラクタ
     * @param no        MIDI Channel No.
     * @param allocator Voice割り当てに使用するVoiceAllocator
     */
    NoteChannel(int no, VoiceAllocator& allocator);
    NoteChannel() = delete;

    virtual ~NoteChannel();

    /**
     * @brief このチャンネルが発音中かどうかを返す
     * @return true:発音中, false:無音
     */
    bool IsActive() override {
        return !activeQueue.empty() || !holdQueue.empty();
    }

    /**
     * @brief MIDIチャンネルのリセット
     */
    void Reset() override;

    /**
     * @brief 発音をすべて止め、Hold1を解除する
     */
    void AllNoteOff() override;

    /**
     * @brief CC#120 All Sound Off
     * @details 離鍵後の余韻も含めて消音する。Hold1の状態は変えない
     */
    void AllSoundOff() override;

    /**
     * @brief CC#123 All Notes Off
     * @details Hold1がONの間は、離鍵と同じく保持に回す。CsmVoiceは必ず止める
     */
    void ReleaseAllNotes() override;

    /**
     * @brief 当該チャンネルに割り当てられたVoiceのうち、指定した状態のものを1つ手放す
     * @return 手放したVoiceへのポインタ。該当するVoiceがなければnullptr
     */
    Voice* Reclaim(VoiceReclaimStage stage, int mid, bool type) override;

    /**
     * @brief 当該チャンネルに割り当てられたVoiceをすべて解放する
     */
    void ReclaimAll() override;

    /**
     * @brief CC#0 Bank select MSB
     * @details `bk_rx_msb` に記録し `bk_stg_msb` を更新。`bk_program` は CC#32 まで変わらない。
     */
    void BankSelect_MSB(uint8_t val) override;

    /**
     * @brief CC#32 Bank select LSB
     * @details 受信したバンクをそのまま保持する。定義のないバンクの代わりは ToneBank が決める。
     *          MSB=`CSM_BANK_MSB`（`ENABLE_CSM` 時）は CSM Voice モードへ切替。
     *          program 部は維持。発音への反映は次回 Note On から。
     */
    void BankSelect_LSB(uint8_t val) override;

    /**
     * @brief MIDI Program No.をセット
     * @param no MIDI Program No.
     * @details program 部だけを更新する。バンク部は変えない。
     *          Bank MSB bit 31-24, Bank LSB bit 23-16, Program bit 15-0
     */
    void SetProgram(uint8_t no) override;

    /**
     * @brief MIDI Volumeをセット
     * @param vol MIDI Volume
     * @details 現在発音中のVoiceのVolumeをリアルタイムに変更する
     */
    void SetVolume(int vol) override;

    /**
     * @brief MIDI Expressionをセット
     * @param val MIDI Expression
     * @details 現在発音中のVoiceのVolumeをリアルタイムに変更する
     */
    void SetExpression(int val) override;

    /**
     * @brief CC#121 Reset All Controller
     * @details 戻した値を発音中の Voice へ反映する。保持中の Voice は離鍵する
     */
    void ResetAllController() override;

    /**
     * @brief Note On
     * @param key MIDI Note No.
     * @param velocity MIDI Velocity
     * @return -1:Fail, 0:NoteOff, 1:NoteOn
     */
    int NoteOn(int key, int velocity) override;

    /**
     * @brief Note Off
     * @param key MIDI Note No.
     * @return -1:Fail, 0:NoteOff, 1:Keep NoteOn（Hold1でNoteOffを保留した場合）
     */
    int NoteOff(int key) override;

    /**
     * @brief Hold1 (damper pedal)
     * @param val ダンパー値
     */
    virtual void Hold1(int val) override;

    /**
     * @brief CC#6 Data entry MSB
     * @param   val Data Entry MSB
     */
    virtual void DataEntry_MSB(uint8_t val) override;

    /**
     * @brief PitchBend
     * @param val PitchBend value (-8192 - 8191)
     * @details pbv/pbs に応じたピッチを active・hold の全 Voice に即座に適用する
     */
    virtual void PitchBend(int16_t val) override;

    /**
     * @brief CC#1 Modulation（ビブラート深さ vbdepth）
     * @param val Modulation depth (0-127)
     * @details vbdepth を更新し、active・hold の全 Voice にピッチを即座に再適用する
     */
    virtual void SetModulation(uint8_t val) override;

    /**
     * @brief CC#10 Pan
     * @param val Pan value
     * @details ハード的な制約で連続表現できないため、センター 64 対称 (W=21) で分割する。
     *    0 - 42 : L
     *   43 - 85 : LR
     *   86 -127 : R
     * 発音中・保持中の Voice には反映しない（次回 Note On から適用）。
     * サステイン中に音像が切り替わる不自然さを避けるため。
     */
    virtual void SetPan(uint8_t val) override;

    /**
     * @brief CC#92 Tremolo Depth（trdepth）
     * @param val Tremolo depth (0-127)
     * @details trdepth を更新し、active・hold の全 Voice に音量を即座に再適用する
     */
    virtual void SetTremolo(uint8_t val) override;

    /**
     * @brief CC#16 CSM の声の高さ
     * @param val 0: データのまま、1-127: その Note 番号の高さにそろえる
     * @details 発音中の Voice には反映しない（次回 Note On から適用）。CSM モード以外でも値を保持する
     */
    virtual void SetCsmAlignNote(uint8_t val) override;

    /**
     * @brief CC#17 CSM の抑揚
     * @param val 0-63: 残す、64-127: 平らにする
     * @details 反映の時点と保持は SetCsmAlignNote() と同じ
     */
    virtual void SetCsmFlatten(uint8_t val) override;

    /**
     * @brief 現在の LFO 位相からビブラート偏差（セント）を算出する
     * @return 符号付きセント。vbdepth==0 のとき 0
     */
    int16_t ComputeVibCents() const;

    /**
     * @brief 現在の LFO 位相からトレモロ減衰（TL ステップ）を算出する
     * @return 符号付き TL ステップ（0.75dB/step）。trdepth==0 のとき 0
     * @details ビブラートと同じ共有 LFO 位相を使う（design_lfo.md）。ビブラート遅延には従わない
     */
    int16_t ComputeTremAtten() const;

    /**
     * @brief active・hold の全 Voice に ApplyPitch を呼ぶ
     * @param vib_cents チャンネル LFO からのビブラート偏差（セント）
     * @param allow_vib_dedup true のとき、直前と同じ vib_cents なら Voice 側で FM 書き込みを省略する（TickVibrato 用）
     */
    void ApplyPitchToVoices(int16_t vib_cents, bool allow_vib_dedup = false);

    /** @brief active・hold の全 Voice に現在の実効音量（EffectiveVolume）とトレモロ減衰を再適用する */
    void ApplyVolumeToVoices();

    /** @brief MidiEngineTask から呼ぶ（phase_ticks 周期分の LFO 位相を進める） */
    void TickVibrato(uint32_t phase_ticks) override;

    /** @brief 現在のLFO位相からビブラート偏差を再計算し、active/hold の全 Voice に適用する */
    void RefreshPitch() override;

    /** @brief active・hold の全 Voice へ現在の音量設定を再適用する（FM TL Trim 切替用） */
    void RefreshActiveFmVolume() override;

    // Debug
    void dump() override;
};

/**
 * @brief ビブラート強制切替モード（デバッガ `vib` コマンド）
 * @details 0=OFF, 1=ON, 2=AUTO（MIDI CC#1 / NRPN に従う）
 */
enum class VibOverride : uint8_t {
    Off  = 0,
    On   = 1,
    Auto = 2,
};

/** @brief ビブラート強制切替。MidiEngineTask が更新、NoteChannel が参照 */
extern volatile VibOverride g_vib_override;

/**
 * @brief g_vib_override を反映したビブラート深さを返す
 * @param channel_vbdepth チャンネルの vbdepth (0-127)
 * @return 適用後の深さ (0-127)。On かつ vbdepth=0 のとき 64
 */
inline uint8_t EffectiveVbdepth(uint8_t channel_vbdepth) {
    switch (g_vib_override) {
    case VibOverride::Off:
        return 0;
    case VibOverride::On:
        return channel_vbdepth != 0 ? channel_vbdepth : 64;
    default:
        return channel_vbdepth;
    }
}
