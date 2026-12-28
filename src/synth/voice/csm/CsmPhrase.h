//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#pragma once

#include <cstdint>

/** 1 フレームが持てる正弦波（CSM 次数）の最大数 */
constexpr int kCsmMaxOrder = 16;

/** Timer B の最大カウント数 */
constexpr uint32_t kCsmTimerBCountMax = 256;

/**
 * @brief CSM の 1 フレーム分のパラメータ
 * @details tl / freq は先頭から CSM 次数の数だけ有効。周波数の低い順に並ぶ
 */
struct CsmFrame {
    uint16_t timer_a;             // Timer A の設定値。0 は無音フレーム（freq も使わない）
    uint8_t  tl[kCsmMaxOrder];    // Total Level
    uint16_t freq[kCsmMaxOrder];  // 周波数 (Hz)
};

/** @brief 再生データごとに決まる再生条件 */
struct CsmPhraseParams {
    uint8_t  csm_n;             // CSM 次数 (1-16)
    uint8_t  interpolate;       // 1 フレームを補間する分割数 (1 は補間なし)
    uint16_t timer_b_count;     // 補間 1 段あたりの Timer B のカウント数 (1-256)
    uint16_t frame_count;       // フレーム数 (1 以上)
    bool     stop_on_note_off;  // true:Note Off で止める, false:最後まで鳴らす
};

/** @brief 発音ごとに指定する声の高さの補正。固定ピッチのデータだけに効く */
struct CsmPitchAdjust {
    uint8_t align_note = 0;      // ピッチの中央値をそろえる Note No. (1-127)。0 は変えない
    bool    flatten    = false;  // true:抑揚をなくし、有声フレームを同じ高さにする
};

/**
 * @brief 補間 1 段あたりの Timer B のカウント数を求める（1 カウント 288us、端数は切り上げ）
 * @param period_us   フレーム周期 (us)
 * @param interpolate 補間の分割数
 * @return カウント数。kCsmTimerBCountMax を超える値は Timer B に設定できない
 */
constexpr uint32_t CsmTimerBCount(uint32_t period_us, uint32_t interpolate) {
    const uint32_t unit_us = 288 * interpolate;
    return (period_us + unit_us - 1) / unit_us;
}

/**
 * @brief CsmVoice が再生するデータのインターフェース
 * @details データの置き場所と形式の違いは実装側で吸収する
 */
class CsmPhrase {
public:
    /** @brief 再生条件を返す */
    virtual const CsmPhraseParams& GetParams() const = 0;

    /**
     * @brief フレームを読み出す
     * @param index フレーム番号 (0 から frame_count - 1)
     * @param frame [out] 先頭から csm_n 個の tl / freq と、timer_a を書く
     * @details CsmFrameTask が、BeginUse() の後にフレームごとに 1 回、番号順に呼ぶ
     */
    virtual void ReadFrame(int index, CsmFrame& frame) const = 0;

    /**
     * @brief 再生の開始を知らせる
     * @param note  MIDI Note No. (0-127)
     * @param pitch 声の高さの補正
     * @details EndUse() までの間、データを破棄してはならない。CsmFrameTask が呼ぶ
     */
    virtual void BeginUse(int /*note*/, const CsmPitchAdjust& /*pitch*/) const {}

    /** @brief 再生の終了を知らせる。CsmFrameTask が呼ぶ */
    virtual void EndUse() const {}

    /** @brief 再生中のデータが消去され、発音を止める必要があるか */
    virtual bool IsRevoked() const { return false; }

protected:
    ~CsmPhrase() = default;  // このインターフェース越しには破棄しない
};
