//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#pragma once

#include <array>
#include <cstdint>

class OpnBase;

/** @brief SSG 音色の発音方式 */
enum class SsgMix : uint8_t {
    Tone,       ///< トーンだけ
    Noise,      ///< ノイズだけ
    ToneNoise,  ///< トーンとノイズ。ノイズは noise_ms まで
};

/** @brief 振幅エンベロープの折れ点 */
struct SsgEnvPoint {
    uint16_t ms;     ///< Note On からの時刻
    uint8_t  level;  ///< 0-15。15 が発音のピーク
};

/**
 * @brief SSG パーカッションの音色
 * @details 数値の意味は design_ssg_percussion.md 参照
 */
struct SsgPercTone {
    static constexpr int kMaxPartials  = 2;
    static constexpr int kMaxEnvPoints = 8;

    const char* name;
    SsgMix      mix;
    uint8_t     partials;                     ///< 使う ch の数（1 または 2）。ノイズを使う音色は 1
    uint16_t    freq_start_hz[kMaxPartials];  ///< パーシャルごとの開始周波数
    uint16_t    freq_end_hz[kMaxPartials];    ///< パーシャルごとの終了周波数。開始と同じなら固定
    uint16_t    sweep_ms;                     ///< 開始から終了まで周波数を動かす時間
    uint16_t    noise_hz;                     ///< ノイズ周波数（62.5 kHz / NP）
    uint16_t    noise_ms;                     ///< ToneNoise でノイズを鳴らす時間。0 なら最後まで
    uint8_t     env_count;                    ///< env の有効な点の数（2 以上）
    SsgEnvPoint env[kMaxEnvPoints];           ///< 最初の点は 0 ms、最後の点はレベル 0
    uint8_t     am_period_ms;                 ///< 振幅変調の周期。0 なら使わない
    uint8_t     am_depth;                     ///< 振幅変調で周期の終わりに下げる段数
};

/** @brief SSG 音色の ID（S01-S16） */
enum SsgPercId : int8_t {
    SSG_NONE = -1,
    S01_HAND_CLAP = 0,
    S02_COWBELL,
    S03_HI_WOOD_BLOCK,
    S04_LOW_WOOD_BLOCK,
    S05_MUTE_HI_CONGA,
    S06_OPEN_HI_CONGA,
    S07_LOW_CONGA,
    S08_HI_BONGO,
    S09_LOW_BONGO,
    S10_TAMBOURINE,
    S11_MARACAS,
    S12_CLAVES,
    S13_HIGH_AGOGO,
    S14_LOW_AGOGO,
    S15_SHORT_GUIRO,
    S16_LONG_GUIRO,
    SSG_PERC_TONE_COUNT,
};

/** @brief S01-S16 の音色（SsgPercussionTones.cpp） */
extern const SsgPercTone ssg_perc_tones[SSG_PERC_TONE_COUNT];

/**
 * @brief MIDI ch 10 の打楽器を、全モジュールの SSG で鳴らす
 * @details 減衰とピッチの変化はソフトウェアで作り、Tick() で進める。
 *          呼び出しは MidiEngineTask だけなので排他はしない。design_ssg_percussion.md 参照
 */
class SsgPercussion {
public:
    static constexpr int kMaxModules        = 4;
    static constexpr int kChannelsPerModule = 3;
    static constexpr int kMaxSlots          = kMaxModules * kChannelsPerModule;

    /** @param modules 接続されているモジュール（nullptr は未接続） */
    explicit SsgPercussion(const std::array<OpnBase*, 4>& modules);

    /** @brief 使える ch があるか */
    bool HasChannels() const { return slot_count_ > 0; }

    /**
     * @brief 発音する
     * @param key            MIDI ノート番号（同じノートの発音は止めてから鳴らす）
     * @param tone           SsgPercId（S01-S16）
     * @param velocity       1-127
     * @param channel_volume CC#7 × CC#11 の有効音量（0-127、-1 は未指定で 127 扱い）
     * @return 発音したら true
     * @details 発音の時刻は直前の Tick() の時刻。0 ms の値をその場で書く
     */
    bool NoteOn(int key, int tone, int velocity, int channel_volume);

    /** @brief ノート key の発音を止める */
    void StopNote(int key);

    /** @brief すべての発音を止める */
    void AllStop();

    /**
     * @brief CC#7 / CC#11 の変化を、鳴っている音のピークに反映する
     * @param channel_volume CC#7 × CC#11 の有効音量（0-127、-1 は未指定で 127 扱い）
     */
    void SetChannelVolume(int channel_volume);

    /**
     * @brief 時刻を進め、エンベロープ・周波数・ノイズを更新する
     * @param now_us 現在時刻（us、uint32 のラップを許す）。前回より前なら時刻は進めない
     * @return 発音中の音が残っていれば true
     */
    bool Tick(uint32_t now_us);

    /** @brief 発音中の音があるか */
    bool IsActive() const;

    // Debug
    void dump() const;

private:
    struct Slot {
        OpnBase* chip;
        uint8_t  module;     // modules_ の添字
        uint8_t  ch;         // SSG ch（0-2）
        int8_t   hit;        // 使っている発音（hits_ の添字）。-1 は空き
        uint16_t tp;         // 最後に書いた TP（0 は未書き込み）
        uint8_t  volume;     // 最後に書いた音量（0xff は未書き込み）
        int8_t   tone_on;    // 最後に書いたミキサ（-1 は未書き込み）
        int8_t   noise_on;
    };

    struct Hit {
        bool     active;
        int8_t   key;
        int8_t   tone;
        uint8_t  velocity;
        uint8_t  peak;        // エンベロープ 15 に当たる音量
        uint8_t  slot_count;
        uint8_t  slots[SsgPercTone::kMaxPartials];
        bool     noise_held;  // ノイズを使っている（ノイズを持つチップは slots[0] のチップ）
        uint32_t start_us;
        uint32_t seq;         // Note On の順
    };

    std::array<OpnBase*, kMaxModules> modules_{};
    int                               module_count_ = 0;
    std::array<Slot, kMaxSlots>       slots_{};
    int                               slot_count_ = 0;
    std::array<Hit, kMaxSlots>        hits_{};
    std::array<int8_t, kMaxModules>   noise_owner_{};  // チップごとにノイズを使っている発音。-1 は空き
    int                               channel_volume_ = -1;
    uint32_t                          now_us_         = 0;
    bool                              time_valid_     = false;
    uint32_t                          next_seq_       = 0;

    uint8_t PeakLevel(int velocity) const;
    int     FindFreeHit() const;
    int     FindFreeSlot(uint8_t module_mask) const;
    int     FindOldestHit(uint8_t module_mask, bool noise_only) const;
    uint8_t FreeNoiseModuleMask() const;
    void    StopHit(int hit_index);
    void    UpdateHit(int hit_index, bool force);
    void    WriteSlot(Slot& slot, uint16_t tp, uint8_t volume, bool tone_on, bool noise_on, bool force);
};
