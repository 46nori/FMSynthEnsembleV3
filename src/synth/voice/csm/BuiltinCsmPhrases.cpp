//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#include "BuiltinCsmPhrases.h"

#include "config.h"

// 音声データ
#include "VOICE.dat"

namespace {

static_assert(CSM_N >= 1 && CSM_N <= CSM_N_MAX, "CSM_N must be in range 1..CSM_N_MAX.");
static_assert(INTERPOLATE >= 1 && INTERPOLATE <= 255, "INTERPOLATE in VOICE.dat must be in range 1..255");

constexpr uint32_t kTimerBCount =
    CsmTimerBCount(static_cast<uint32_t>(FRAME_PERIOD * 1000.f + 0.5f), INTERPOLATE);
static_assert(kTimerBCount >= 1 && kTimerBCount <= kCsmTimerBCountMax,
              "FRAME_PERIOD / INTERPOLATE exceeds the Timer B range");

/** @brief frame_data[] の first から last まで（両端を含む）を再生する音素片 */
class BuiltinCsmPhrase final : public CsmPhrase {
public:
    constexpr BuiltinCsmPhrase(int first, int last)
        : first_(first),
          last_(last),
          params_{CSM_N, INTERPOLATE, kTimerBCount, static_cast<uint16_t>(last - first + 1),
                  /*stop_on_note_off=*/false} {}

    const CsmPhraseParams& GetParams() const override { return params_; }

    void ReadFrame(int index, CsmFrame& frame) const override {
        const frame_format& src = frame_data[first_ + index];
        frame.timer_a = src.Pitch & 0x7fff;  // 最上位ビットは frame_data[] の終端の印
        for (int i = 0; i < CSM_N; ++i) {
            frame.tl[i]   = src.TL[i];
            frame.freq[i] = src.Freq[i];
        }
    }

    constexpr int first() const { return first_; }
    constexpr int last() const { return last_; }

private:
    int             first_;
    int             last_;
    CsmPhraseParams params_;
};

constexpr BuiltinCsmPhrase kBuiltinPhrases[] = {
    {  6,  60}, // T
    { 54, 108}, // E
    {100, 154}, // C
    {156, 210}, // H
    {190, 244}, // N
    {260, 314}, // O
    {316, 366}, // P
    {364, 418}, // O
    {420, 468}, // L
    {458, 512}, // I
    {512, 566}, // S
    {680, 776}, // TOKIO
};
constexpr int kBuiltinPhraseCount = static_cast<int>(sizeof(kBuiltinPhrases) / sizeof(kBuiltinPhrases[0]));

constexpr int kFrameDataCount = static_cast<int>(sizeof(frame_data) / sizeof(frame_data[0]));

/** @brief kBuiltinPhrases の全区間が frame_data[] の範囲に収まっているか
 *  @details VOICE.dat 再生成時に区間がはみ出すと配列外の読み出しになるため、ビルド時に検出する。
 */
constexpr bool AllPhrasesInRange() {
    for (const auto& p : kBuiltinPhrases) {
        if (p.first() < 0 || p.last() < p.first() || p.last() >= kFrameDataCount) {
            return false;
        }
    }
    return true;
}
static_assert(AllPhrasesInRange(), "kBuiltinPhrases must fit within frame_data[]");

}  // namespace

const CsmPhrase& GetBuiltinCsmPhrase(int note) {
    return kBuiltinPhrases[note % kBuiltinPhraseCount];
}
