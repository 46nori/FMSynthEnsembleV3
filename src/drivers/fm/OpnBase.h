//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#pragma once
#include <cstdint>
#include <memory>

#include "OpnFeatures.h"
#include "tone/FmTone.h"
#include "opn_piolib.h"

// Enable Total level equalization (TL Trim)
#define ENABLE_FM_TL_TRIM 1

/**
 * @brief OpnBase class
 */
class OpnBase {
private:
    uint8_t ch3_mode;        // ch3 mode bits of 0x27
    uint8_t timer_mode;      // lower 6bit of 0x27

protected:
    const fm_device_t *dev;

    // フィーチャ（オプション機能）: nullptr のチップにはその機能がない
    std::unique_ptr<IRhythm> rhythm_feature_;
    std::unique_ptr<IIoPort> io_feature_;
    std::unique_ptr<ILfo>    lfo_feature_;
    ChipKind kind_        = ChipKind::YM2203;
    bool     csm_capable_ = true;
    // Timer A の 1 カウントあたりの φM 数（FM プリスケーラ 1/6 時。Timer B はこの 16 倍）
    uint16_t timer_a_clocks_ = 72;
    // トーンが出る TP の最小値（YMF288 は TP 0-7 で直流になる）
    uint16_t ssg_min_tone_period_ = 1;

    // プリスケーラ書き込みは各具象クラスが init() で行う。

public:
    const int id;  // debug

    static constexpr uint8_t SSG_CHANNELS   = 3;   ///< SSG のトーン ch 数（ノイズは 1 つを共有）
    static constexpr uint8_t SSG_VOLUME_MAX = 15;  ///< ssg_set_volume のエンベロープなしの最大値（1 段約 3 dB）

    /**
     * @brief Constructor
     * @param [in] dev   :  Initialized FM device handle
     * @param [in] id    :  Module ID (arbitrary unique ID)
     */
    OpnBase(const fm_device_t *dev, int mid);
    OpnBase() = delete;

    virtual ~OpnBase() {}

    /**
     * @brief 共通初期化（SSG・全 FM チャンネルのミュート等）
     * @details FM チャンネル数は fm_get_channels() で自動解決する。
     *
     * ### override 規約
     * 具象クラスが init() を override する場合、必ず OpnBase::init() を呼ぶこと。
     * 呼び出し順序は以下の通り:
     *   1. チップ固有モード設定（プリスケーラ等）
     *   2. チップ固有リセット（LFO 状態等）
     *   3. OpnBase::init()  ← ここで FM/SSG 共通初期化
     *   4. チップ固有後処理（モード/IRQ レジスタ・リズムミュート等）
     */
    virtual void init();

    /**
     * @brief Get number of FM channels
     * @return Number of FM channels
     */
    virtual int fm_get_channels();

    // ---- フィーチャ照会 ----
    /** @brief リズム音源フィーチャ。nullptr = リズム非搭載 (YM2203 等) */
    IRhythm* rhythm()   const { return rhythm_feature_.get(); }
    /** @brief SSG I/O ポートフィーチャ。nullptr = I/O ポートなし (YMF288 等) */
    IIoPort* io_port()  const { return io_feature_.get(); }
    /** @brief CSM モード対応チップなら true */
    bool     has_csm() const { return csm_capable_; }
    /** @brief チップ種別 */
    ChipKind chip_kind() const { return kind_; }

    /////////////////////////////////////////////////////////
    // FM
    /////////////////////////////////////////////////////////
    /**
     * @brief Set Self-feedback nd algorithm
     * @param [in] ch  : Channel number (0- )
     * @param [in] fb  : Self-feedback
     * @param [in] alg : Connection algorithm
     */
    void fm_set_algorithm(uint8_t ch, uint8_t fb, uint8_t alg);

    /**
     * @brief Set FM tone
     * @param [in] ch   : Channel number (0- )
     * @param [in] tone : Tone
     */
    void fm_set_tone(uint8_t ch, const FmTone& tone);

    /**
     * @brief Set FM tone by register values
     * @param [in] ch   : Channel number (0- )
     * @param [in] regs : Register values (FM_TONE_REG_BYTES, write order)
     */
    void fm_set_tone(uint8_t ch, const uint8_t* regs);

    /**
     * @brief Set FM pitch
     * @param [in] ch  : Channel number (0- ) 
     * @param [in] p   : Pitch number (0-11)
     * @param [in] oct : Octave (0-7)
     */
    void fm_set_pitch(uint8_t ch, uint8_t p, uint8_t oct, int16_t diff = 0);

    /**
     * @brief Turn on FM key
     * @param [in] ch : Channel number (0- ) 
     * @param [in] op : Turn on operators
     *                :  bit 0 : OP1 (1 by default)
     *                :  bit 1 : OP2 (1 by default)
     *                :  bit 2 : OP3 (1 by default)
     *                :  bit 3 : OP4 (1 by default)
     */
    void fm_turnon_key(uint8_t ch, uint8_t op = 0x0f);

    /**
     * @brief Turn off FM key
     * @param [in] ch : Channel number (0- ) 
     */
    void fm_turnoff_key(uint8_t ch);

    /**
     * @brief Set Detune/Multiple
     * @param [in] ch : Channel number (0- )
     * @param [in] op : Operator (0-3)
     * @param [in] dt : Detune (0-7)
     * @param [in] ml : Multiple (0-15)
     */
    void fm_set_detune_multiple(uint8_t ch, uint8_t op, uint8_t dt, uint8_t ml);

    /**
     * @brief Set total level of Channel's Operator
     * @param [in] ch : Channel number (0- )
     * @param [in] op : Operator (0-3)
     * @param [in] tl : Total Level (0-127)
     */
    void fm_set_total_level(uint8_t ch, uint8_t op, uint8_t tl);

    /**
     * @brief Set channel volume
     * @param [in] ch   : Channel number (0- )
     * @param [in] tone : fm_set_tone() でセットした音色
     * @param [in] tl   : Additional TL attenuation steps (0-127)
     * @note ENABLE_FM_TL_TRIM が有効な場合、音色の TL 補正を適用する
     */
    void fm_set_volume(uint8_t ch, const FmTone& tone, uint8_t tl);

#if ENABLE_FM_TL_TRIM
    /**
     * @brief Program別TL補正(TL Trim)の実行時ON/OFF状態を返す
     */
    static bool IsTLTrimEnabled();

    /**
     * @brief Program別TL補正(TL Trim)の実行時ON/OFFを設定する
     */
    static void SetTLTrimEnabled(bool enabled);
#else
    static bool IsTLTrimEnabled() { return false; }
    static void SetTLTrimEnabled(bool enabled) { (void)enabled; }
#endif

    /**
     * @brief Set Envelope of Channel's Operator
     * @param [in] ch : Channel number (0- )
     * @param [in] op : Operator (0-3)
     * @param [in] ev : Envelope
     */
    typedef struct {
        uint8_t ks;  // Key Scale
        uint8_t ar;  // Attack Rate
        uint8_t dr;  // Decay Rate
        uint8_t sr;  // Sustain Rate
        uint8_t sl;  // Sustain Level
        uint8_t rr;  // Release Rate
    } fm_env;
    void fm_set_envelope(uint8_t ch, uint8_t op, const fm_env& ev);

    /**
     * @brief Set SSG Envelope of Channel's Operator
     * @param [in] ch   : Channel number (0- )
     * @param [in] op   : Operator (0-3)
     * @param [in] type : SSG type Envelope
     *                  :   bit3 enable / bit2-0 envelope type
     */
    void fm_set_ssg_envelope(uint8_t ch, uint8_t op, uint8_t type);

    /**
     * @brief Set BLOCK and F-NUMBER in Normal mode
     * @param [in] ch : Channel number (0- )
     * @param [in] fnum2 : Block/F-Number2
     * @param [in] fnum1 : F-Number1
     */
    void fm_set_fnumber(uint8_t ch, uint8_t fnum2, uint8_t fnum1);

    /**
     * @brief Set BLOCK and F-NUMBER of Channel-3 in CSM/Sound effect mode
     * @param [in] op    : Operator (0-3) 
     * @param [in] fnum2 : Block/F-Number2
     * @param [in] fnum1 : F-Number1
     */
    void fm_set_fnumber_ch3(uint8_t op, uint8_t fnum2, uint8_t fnum1);

    /////////////////////////////////////////////////////////
    // SSG
    /////////////////////////////////////////////////////////
    /**
     * @brief Set SSG pitch
     * @param [in] ch  : Channel number (0- ) 
     * @param [in] p   : Pitch number (0-11)
     * @param [in] oct : Octave (0-7)
     * @details TP はマスタークロックに合わせて換算する。TP が 12bit に収まらない音程
     *          （φM 8MHz の oct 0 の大半）は書き込まない
     */
    void ssg_set_pitch(uint8_t ch, uint8_t p, uint8_t oct = 3);

    /**
     * @brief SSG クロック（φM / 4）
     * @details トーン周波数 = SSG クロック / (16 × TP)、ノイズ周波数 = SSG クロック / (16 × NP)。
     *          YM2203 / YM2608 はプリスケーラ 1/6 時、YMF288 は固定でこの式になる
     */
    uint32_t ssg_clock_hz() const { return dev->master_clock_hz / 4u; }

    /**
     * @brief 周波数に最も近いトーンの TP
     * @param [in] hz : トーン周波数（> 0）
     * @return ssg_set_tone_period に渡す TP。チップで出せる範囲（12bit、YMF288 は 8 以上）に丸める
     */
    uint16_t ssg_tone_period(float hz) const;

    /**
     * @brief 周波数に最も近いノイズの NP
     * @param [in] hz : ノイズ周波数（> 0）
     * @return ssg_set_noise に渡す NP（1-31）
     */
    uint8_t ssg_noise_period(uint32_t hz) const;

    /**
     * @brief Set SSG tone period
     * @param [in] ch : Channel number (0- )
     * @param [in] tp : Tone period (12bit。上位は捨てる)
     */
    void ssg_set_tone_period(uint8_t ch, uint16_t tp);

    /**
     * @brief Set SSG mixer of a channel
     * @param [in] ch       : Channel number (0- )
     * @param [in] tone_on  : トーンを出す
     * @param [in] noise_on : ノイズを出す
     * @details 0x07 を読み、その ch のビットだけを 1 回の書き込みで変える。I/O ポートの方向（D6–D7）は保つ
     */
    void ssg_set_mixer(uint8_t ch, bool tone_on, bool noise_on);

    /**
     * @brief Set SSG volume
     * @param [in] ch  : Channel number (0- ) 
     * @param [in] vol : 0-15 w/o envelope, 16 w/ envelope
     */
    void ssg_set_volume(uint8_t ch, uint8_t vol);

    /**
     * @brief Set SSG noise
     */
    void ssg_set_noise(uint8_t noise);

    /**
     * @brief Turn on SSG key
     * @param [in] ch    : Channel number (0- ) 
     * @param [in] noise : Enable noise if true
     */
    void ssg_turnon_key(uint8_t ch, bool noise = false);

    /**
     * @brief Turn off SSG key
     * @param [in] ch    : Channel number (0- ) 
     * @param [in] noise : Disable noise if true
     */
    void ssg_turnoff_key(uint8_t ch, bool noise = false);

    /**
     * @brief Set SSG envelope
     * @param [in] period  : Envelope period
     * @param [in] pattern : Envelope pattern
     */
    void ssg_set_envelope(uint16_t period, uint8_t pattern);

    /////////////////////////////////////////////////////////
    // TIMER
    /////////////////////////////////////////////////////////
    /**
     * @brief Set Timer A by value
     * @param [in] value : 10bit
     */
    void set_timer_a(uint16_t value);

    /**
     * @brief Set Timer A by time(ms)
     * @param [in] time : milli seconds
     */
    void set_timer_a_ms(float time);

    /**
     * @brief Set Timer B by value
     * @param [in] value : 8bit
     */
    void set_timer_b(uint8_t value);

    /**
     * @brief Set Timer B by time(ms)
     * @param [in] time : milli seconds
     */
    void set_timer_b_ms(float time);

    /**
     * @brief Timer mode
     * @param [in] mode: 
     * @details
     *    bit 0: 1: Start Timer A
     *           0: Stop Timer A
     *    bit 1: 1: Start Timer B
     *           0: Stop Timer A
     *    bit 2: 1: Set Timer A flag and IRQ when overflow
     *           0: Don't care overflow
     *    bit 3: 1: Set Timer B flag and IRQ when overflow
     *           0: Don't care overflow
     *    bit 4: Reset Timer A flag if 1
     *    bit 5: Reset Timer B flag if 1
     *    bi6 6,7 : ignored
     */
    void set_timer_mode(uint8_t mode);

    /**
     * @brief Set FM CH3 mode
     * @param [in] mode : 0..3
     * @details
     *    0: Normal
     *    1: Sound effect
     *    2: CSM (Key on/off of CH3 is controlled by Timer A)
     *    Unchanged if mode > 2
     */
    void set_fmch3_mode(uint8_t mode);

    /////////////////////////////////////////////////////////
    // Status
    /////////////////////////////////////////////////////////
    /**
     * @brief Read Status
     * @param [in] st: 0 for Status 0, 1 for YM2608 Status 1
     * @return Status
     */
    uint8_t read_status(int a1 = 0);

    /////////////////////////////////////////////////////////
    // YM2608 / YMF288 (LFO/LR — YM2203 では lfo_feature_ が null のため no-op)
    /////////////////////////////////////////////////////////
    /** @brief LFO ON。lfo_feature_ が null のチップでは no-op */
    void fm_turnon_LFO(uint8_t freq);
    /** @brief LFO OFF。lfo_feature_ が null のチップでは no-op */
    void fm_turnoff_LFO();
    /** @brief チャンネルの Phase Modulation Sensitivity。lfo_feature_ が null のチップでは no-op */
    void fm_set_LFO_PMS(uint8_t ch, uint8_t pms, uint8_t lr = 0xc0);
    /** @brief チャンネルの Amplitude Modulation Sensitivity。lfo_feature_ が null のチップでは no-op */
    void fm_set_LFO_AMS(uint8_t ch, uint8_t op, uint8_t ams, uint8_t lr = 0xc0);
    /** @brief 出力 L/R 設定。lfo_feature_ が null のチップでは no-op */
    void fm_set_output_lr(uint8_t ch, uint8_t lr);

    /* FM pitch table */
    static constexpr uint16_t fm_pitch_table[] = {
        0x0269,  // C
        0x028e,  // C#
        0x02b4,  // D
        0x02de,  // D#
        0x0309,  // E
        0x0338,  // F
        0x0369,  // F#
        0x039c,  // G
        0x03d3,  // G#
        0x040e,  // A
        0x044b,  // A#
        0x048d,  // B
    };

    /* ssg_pitch_table を作ったときのマスタークロック（3.9936MHz）。トーン周波数 = φM / (64 × TP) */
    static constexpr uint32_t SSG_PITCH_TABLE_MASTER_CLOCK_HZ = 3993600u;

    /* SSG pitch table for octave 0 (φM = SSG_PITCH_TABLE_MASTER_CLOCK_HZ) */
    static constexpr uint16_t ssg_pitch_table[] = {
        0x0ee8,  // C
        0x0e12,  // C#
        0x0d48,  // D
        0x0c88,  // D#
        0x0bd4,  // E
        0x0b2a,  // F
        0x0a8a,  // F#
        0x09f2,  // G
        0x0964,  // G#
        0x08dc,  // A
        0x085e,  // A#
        0x07e6,  // B
    };
    static constexpr int MAXNUM_OCT       = 7;
    static constexpr int MAXNUM_FM_PITCH  = sizeof(fm_pitch_table) / sizeof(uint16_t) - 1;
    static constexpr int MAXNUM_SSG_PITCH = sizeof(ssg_pitch_table) / sizeof(uint16_t) - 1;
};
