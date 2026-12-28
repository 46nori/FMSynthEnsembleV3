//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#pragma once

#include <cstdint>
#include "Voice.h"

/**
 * @brief MidiChannel class
 */
class MidiChannel {
public:
    enum Output {
        L  = 0x80,  // Left
        R  = 0x40,  // Right
        LR = 0xc0,  // Left + Right
    };

protected:
    static constexpr int kDefaultVolume = 100;  // CC#7を受けていないときの音量（GMの既定値）

    // Channel parameters
    const int channel;   // MIDI Channel No.
    int32_t bk_program;  // Bank/Program No.
    int volume;          // Volume (-1: unspecified)
    int expression;      // Expression (-1: unspecified)
    int pan;             // Pan
    uint8_t outputLR;    // Output L/R
    ChannelEffects effect;

    // CC parameters
    bool hold1;  // CC#64 Hold1 (damper pedal)
    enum class DataEntryAddr : uint8_t {
        None = 0,
        Rpn  = 1,
        Nrpn = 2,
    };

    // RPN control
    uint8_t rpn_msb;  // CC#101 RPN MSB
    uint8_t rpn_lsb;  // CC#100 RPN LSB
    // NRPN control
    uint8_t nrpn_msb;  // CC#99 NRPN MSB
    uint8_t nrpn_lsb;  // CC#98 NRPN LSB
    DataEntryAddr data_entry_addr_;  // 最後にアドレスした RPN / NRPN
    // Bank select
    uint8_t bk_stg_msb;  // CC#0 staging MSB (until CC#32)
    uint8_t bk_rx_msb;   // CC#0/#32（unnormalized）
    uint8_t bk_rx_lsb;   // CC#0/#32（unnormalized）

    // Debug
    int rel_success_count;  // DEBUG
    int rel_fail_count;     // DEBUG

    int EffectiveVolume(int velocity = -1) const;

public:
    /**
     * @brief コンストラクタ
     * @param no MIDI Channel No.
     * @details 
     * bk_program: Voiceのデフォルト音色(0)に合わせる
     * volume    : 0にするとMIDI Volume設定されるまで音が出ない。
     * 　　　　　   -1にして未指定状態を表す。計算ではkDefaultVolumeとして扱う。
     * expression: -1にして未指定状態を表す。計算では127として扱う。
     * pbs       : デフォルトは2
     */
    MidiChannel(int no);
    MidiChannel() = delete;

    /**
     * @brief デストラクタ
     */
    virtual ~MidiChannel();

    /**
     * @brief MIDIチャンネルのリセット
     */
    virtual void Reset();

    /**
     * @brief Voiceの出力先(L/R/LR)をセット
     * @param lr Output の値
     */
    void SetOutputLR(uint8_t lr);

    /**
     * @brief CC#0 Bank select MSB
     */
    virtual void BankSelect_MSB(uint8_t val);

    /**
     * @brief CC#32 Bank select LSB
     */
    virtual void BankSelect_LSB(uint8_t val);

    /**
     * @brief MIDI Program No.をセット
     * @param no MIDI Program No. (0-127)
     * @details MIDI channelからbk_programに変換する
     * Bank MSB bit 31-24
     * Bank LSB bit 23-16
     * Program  bit 15- 0
     */
    virtual void SetProgram(uint8_t no);

    /**
     * @brief 選択中のBank/Program No.を返す
     * @return SetProgram()と同じ形式のbk_program
     */
    virtual uint32_t GetProgram();

    /**
     * @brief MIDI Volumeをセット
     * @param vol MIDI Volume
     */
    virtual void SetVolume(int vol);

    /**
     * @brief MIDI Expressionをセット
     * @param val MIDI Expression
     */
    virtual void SetExpression(int val);

    /**
     * @brief MIDI Note On
     * @param key MIDI Note No.
     * @param velocity MIDI Velocity
     * @return -1:Fail, 0:NoteOff, 1:NoteOn
     */
    virtual int NoteOn(int key, int velocity) = 0;

    /**
     * @brief MIDI Note Off
     * @param key MIDI Note No.
     * @return -1:Fail, 0:NoteOff, 1:Keep NoteOn
     */
    virtual int NoteOff(int key) = 0;

    /**
     * @brief 発音をすべて止める
     * @details チャンネルの無効化、リセット、音色バンクの差し替えで使う。Hold1で保持中の音も止め、Hold1を解除する
     */
    virtual void AllNoteOff() = 0;

    /**
     * @brief CC#120 All Sound Off
     * @details 余韻も含めて直ちに消音する。既定はAllNoteOff()と同じ
     */
    virtual void AllSoundOff() { AllNoteOff(); }

    /**
     * @brief CC#123 All Notes Off
     * @details 発音中の全ノートの離鍵として扱う。既定はAllNoteOff()と同じ
     */
    virtual void ReleaseAllNotes() { AllNoteOff(); }

    /**
     * @brief CC#64 Hold1 (damper pedal)処理を行う
     * @param val ダンパー値 ON(val>=64)/OFF(val<64)
     * @details ダンパーペダルのON/OFFを受け取り、チャンネル内の状態を更新する。
     */
    virtual void Hold1(int val);

    /**
     * @brief PitchBend
     * @param val -8192 to 8191
     */
    virtual void PitchBend(int16_t val);

    /**
     * @brief CC#99 NRPN MSB
     */
    virtual void NRPN_MSB(uint8_t val);

    /**
     * @brief CC#98 NRPN LSB
     */
    virtual void NRPN_LSB(uint8_t val);

    /**
     * @brief CC#101 RPN MSB
     */
    virtual void RPN_MSB(uint8_t val);

    /**
     * @brief CC#100 RPN LSB
     */
    virtual void RPN_LSB(uint8_t val);

    /**
     * @brief CC#6 Data entry MSB
     */
    virtual void DataEntry_MSB(uint8_t val);

    /**
     * @brief CC#38 Data entry LSB
     */
    virtual void DataEntry_LSB(uint8_t val);

    /**
     * @brief CC#1 Modulation
     */
    virtual void SetModulation(uint8_t val);

    /**
     * @brief CC#10 Pan
     */
    virtual void SetPan(uint8_t val);

    /**
     * @brief CC#92 Tremolo Depth（既定は no-op、NoteChannel のみ実装）
     */
    virtual void SetTremolo(uint8_t val);

    /**
     * @brief CC#16 CSM の声の高さ（既定は no-op、NoteChannel のみ実装）
     */
    virtual void SetCsmAlignNote(uint8_t val);

    /**
     * @brief CC#17 CSM の抑揚（既定は no-op、NoteChannel のみ実装）
     */
    virtual void SetCsmFlatten(uint8_t val);

    /** @brief ソフトウェア LFO ビブラート（NoteChannel のみ実装） */
    virtual void TickVibrato(uint32_t phase_ticks) {
        (void)phase_ticks;
    }

    /**
     * @brief ソフトウェアで作る打楽器のエンベロープを now_us まで進める（RhythmChannel のみ実装）
     * @return 発音が残っていれば true
     */
    virtual bool TickPercussion(uint32_t now_us) {
        (void)now_us;
        return false;
    }

    /**
     * @brief 現在のビブラート位相からピッチを再計算し、発音中・保持中の Voice に再適用する
     * @details 既定は非対応(no-op)。ピッチ制御を持つ派生（NoteChannel）でoverrideする。
     */
    virtual void RefreshPitch() {}

    /**
     * @brief 発音中・保持中の Voice へ現在の音量設定を再適用する
     * @details 既定は非対応(no-op)。Voice を持つ派生（NoteChannel）でoverrideする。
     *          FM TL Trim の実行時切替（デバッガ `trim` コマンド）用。
     */
    virtual void RefreshActiveFmVolume() {}

    /**
     * @brief CC#121 Reset All Controller
     * @details RP-015で戻すと定めた値（ピッチベンド、モジュレーション、エクスプレッション、Hold1、RPN/NRPNの選択）だけを戻す。
     *          音量、パン、音色、CC#16、CC#17、CC#92、RPN/NRPNで設定した値は変えない
     */
    virtual void ResetAllController();

    /**
     * @brief チャンネルに発音(または保持)中のVoiceが存在するか
     * @details 既定は false。必要な派生でオーバーライド。
     */
    virtual bool IsActive() { return false; }

    // Debug
    virtual void dump();
    virtual void stats();
};
