//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#pragma once
#include <cstdint>

/**
 * @brief RPN/NRPN設定管理
 */
struct ChannelEffects {
    int16_t pbv;          // Pitch Bend (-8192-8191)
    uint8_t pbs;          // PB sensitivity (default 2)
    uint8_t vbrate;       // 0..127 → vibrato rate
    uint8_t vbdepth;      // 0..127 → vibrato depth
    uint8_t vbdelay;      // 0..126 → vibrato delay
    uint8_t trdepth;      // 0..127 → tremolo depth (CC#92)
    int8_t  coarse_tune;  // semitones offset (optional)
    uint8_t csm_align_note;  // 0: そのまま、1..127 → CSM の声の高さ (CC#16)
    uint8_t csm_flatten;     // 64..127 → CSM の抑揚をなくす (CC#17)

    void Init() {
        pbv            = 0;
        pbs            = 2;  // デフォルト +/-2半音
        vbrate         = 0;
        vbdepth        = 0;
        vbdelay        = 0;
        trdepth        = 0;
        coarse_tune    = 0;
        csm_align_note = 0;
        csm_flatten    = 0;
    }
};

/**
 * @brief Voice class
 */
class Voice {
private:
    const bool type;    // true:CsmVoice, false:NoteVoice
    int midi_ch;        // 属しているMIDI Channel No.

protected:
    int32_t bk_program;  // Bank/Program No.
                         //  Bank MSB: bit 31-24 (0-127)
                         //  Bank LSB: bit 23-16 (0-127)
                         //  Program : bit 15- 0 (0-127)
    int volume;          // MIDI Volume (0:min - 127:max)
    int velocity;        // MIDI Velocity (-1: unspecified, 0:min - 127:max)
    int key;             // Note No. (0-127)

public:
    const int id;  // デバッグ用

public:
    /**
     * @brief コンストラクタ
     * @param type   Voice種別 true:CsmVoice, false:NoteVoice
     * @param id     Voice ID (for debug)
     */
    Voice(bool type, int id);
    Voice() = delete;

    /**
     * @brief デストラクタ
     */
    virtual ~Voice();

    /**
     * @brief Voice内部状態をリセットする
     */
    virtual void Reset();

    /**
     * @brief Voice種別を返す
     * @return true:CsmVoice, false:NoteVoice
     */
    bool GetType();

    /**
     * @brief Voiceが未割り当てかどうかを返す
     * @return true:未割り当て, false:割り当て済み
     */
    bool IsFree();

    /**
     * @brief Voiceの割り当て先MIDIチャンネルを返す
     * @return MIDI Channel No.
     */
    int GetChannel();

    /**
     * @brief Voiceを指定したMIDIチャンネルに割り当てる
     * @param channel MIDI Channel No.
     */
    void SetChannel(int channel);

    /**
     * @brief 現在のNote番号を返す
     * @return MIDI Note No.
     */

    int GetKey() const;

    /**
     * @brief VoiceのVelocityをセットする
     * @param val MIDI Velocity
     */
    void SetVelocity(int val);

    /**
     * @brief VoiceのVelocityを返す
     * @return MIDI Velocity
     */
    int GetVelocity();

    /**
     * @brief Module IDを返す
     * @return Module ID
     */
    virtual int GetModuleId() = 0;

    /**
     * @brief MIDI Program(音色)のセット
     * @param no MIDI Program No. (0-127)
     * @details 現在のProgram値から更新された場合に限り、音色パラメータをセットする
     */
    virtual void SetProgram(int32_t no) = 0;

    /**
     * @brief MIDI Volumeのセット
     * @param vol         MIDI Volume (0-127)
     * @param trem_atten  トレモロ減衰（TL ステップ、符号付き。NoteChannel が算出。既定 0）
     * @details vol と trem_atten の組が現在の設定から変化した場合に限り、音量をセットする
     */
    virtual void SetVolume(int vol, int16_t trem_atten = 0) = 0;

    /**
     * @brief Note On
     * @param note       MIDI Note No.
     * @param bk_program MIDI Bank/Program No.
     * @param volume     MIDI Volume (0-127)
     * @param effect     Voice effect
     * @param lr         Output Both(0xc0), Left(0x80), Right(0x40)
     * @param vib_cents  ビブラート偏差（セント、符号付き。NoteChannel が算出）
     * @param trem_atten トレモロ減衰（TL ステップ、符号付き。NoteChannel が算出）
     * @details FM音源の発音を開始する。
     *          effect と vib_cents により、PitchBend・coarse tune・ビブラートを設定する
     */
    virtual void NoteOn(int note, int32_t bk_program, int volume, ChannelEffects& effect,
                        uint8_t lr, int16_t vib_cents, int16_t trem_atten) = 0;
    /**
     * @brief Note Off
     * @details Note FM音源の発音を停止する
     */
    virtual void NoteOff() = 0;

    /**
     * @brief All Sound Off / ボイス奪取など、発音を必ず止める経路
     * @details 既定は NoteOff() と同じ。派生クラスが NoteOff と挙動を分けてよい。
     */
    virtual void ForceOff();

    /**
     * @brief 離鍵後の余韻を消音する
     * @details ForceOff() などで止めた後に呼ぶ。次の Note On で音量は戻る。余韻を持たない Voice は何もしない
     */
    virtual void Mute() {}

    /**
     * @brief PB・coarse tune・ビブラートを合成してピッチを設定する
     * @param fx       チャンネルエフェクト（pbv/pbs/coarse_tune）
     * @param vib_cents  ビブラート偏差（セント、符号付き）
     * @param allow_vib_dedup true のとき、直前と同じ vib_cents なら FM 書き込みを省略する
     */
    virtual void ApplyPitch(const ChannelEffects& fx, int16_t vib_cents, bool allow_vib_dedup = false) = 0;

    /**
     * @brief パン（LR 出力）のみ設定する
     * @param lr  Output Both(0xc0), Left(0x80), Right(0x40)
     */
    virtual void SetPan(uint8_t lr) = 0;

    /**
     * @brief 発音中ノートの再トリガを試行する
     * @param note       MIDI Note No.
     * @param bk_program MIDI Bank/Program No.
     * @param volume     MIDI Volume (0-127)
     * @param effect     Voice effect
     * @param lr         Output Both(0xc0), Left(0x80), Right(0x40)
     * @param vib_cents  ビブラート偏差（セント、符号付き。NoteChannel が算出）
     * @param trem_atten トレモロ減衰（TL ステップ、符号付き。NoteChannel が算出）
     * @return true:再トリガ成功, false:非対応または失敗
     * @details デフォルト実装は非対応(false)を返す。再トリガ可能な派生クラスでoverrideする。
     */
    virtual bool TryRetrigger(int note, int32_t bk_program, int volume, ChannelEffects& effect,
                              uint8_t lr, int16_t vib_cents, int16_t trem_atten);

    /**
     * @brief 現在の音量設定を再適用する
     * @details TL TrimのON/OFF切替時などに使用する。既定は非対応。
     */
    virtual void RefreshVolume() {}

    /**
     * @brief 読み込んだ音色への参照を手放す
     * @details 音色バンクを捨てる前に呼ぶ。発音は止めておくこと。音色を持たない Voice は何もしない
     */
    virtual void DetachTone() {}

    virtual void dump();
};
