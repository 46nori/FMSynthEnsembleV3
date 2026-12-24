//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#include "FmTone.h"

#include <array>
#include <cmath>
#include <cstddef>

namespace {

// tone_set_gm.inc の 1 音色分
struct FmToneSource {
    int8_t  note_offset;  // 発音する音程をずらす量（半音）
    uint8_t regs[FM_TONE_REG_BYTES];
};

#include "tone_set_gm.inc"
#include "fm_tl_trim.inc"

static_assert(sizeof(fm_tone_table) / sizeof(fm_tone_table[0]) == FM_BUILTIN_TONE_COUNT);

constexpr std::array<FmTone, FM_BUILTIN_TONE_COUNT> MakeBuiltinTones() {
    std::array<FmTone, FM_BUILTIN_TONE_COUNT> tones{};
    for (int i = 0; i < FM_BUILTIN_TONE_COUNT; ++i) {
        for (int j = 0; j < FM_TONE_REG_BYTES; ++j) {
            tones[i].regs[j] = fm_tone_table[i].regs[j];
        }
        tones[i].tl_trim     = fm_tl_trim[i];
        tones[i].note_offset = fm_tone_table[i].note_offset;
    }
    return tones;
}

// std::array の非 const な operator[] が constexpr になるのは C++17 から
constexpr auto kBuiltinTones = MakeBuiltinTones();

}  // namespace

float FmToneAttenuation(const FmTone& tone) {
    // アルゴリズムごとのキャリア。ビット n が regs[4 + n] の TL に対応する
    static constexpr uint8_t kCarriers[8] = {0x8, 0x8, 0x8, 0x8, 0xc, 0xe, 0xe, 0xf};
    constexpr float kDbPerStep = 0.75f;

    const uint8_t carriers = kCarriers[tone.regs[FM_TONE_REG_BYTES - 1] & 0x07];
    float power = 0.0f;
    for (int i = 0; i < 4; ++i) {
        if (carriers & (1u << i)) {
            int tl = (tone.regs[4 + i] & 0x7f) + tone.tl_trim;
            tl = tl < 0 ? 0 : (tl > 0x7f ? 0x7f : tl);
            power += std::pow(10.0f, -kDbPerStep * static_cast<float>(tl) / 10.0f);
        }
    }
    return -10.0f * std::log10(power) / kDbPerStep;
}

const FmTone& FmBuiltinTone(int index) {
    if (index < 0 || index >= FM_BUILTIN_TONE_COUNT) {
        index = 0;
    }
    return kBuiltinTones[static_cast<size_t>(index)];
}
