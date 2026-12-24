//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#include "SsgPercussion.h"

// S01-S16 の初期値。実機で調整する（design_ssg_percussion.md の「音色セット」と合わせる）。
// ノイズ周波数は 62.5 kHz / NP（NP 1-15）から選ぶ。1 MHz と 2 MHz のどちらの SSG クロックでも NP が整数になる。
//
// clang-format off
constexpr SsgPercTone ssg_perc_tones[SSG_PERC_TONE_COUNT] = {
    // S01 Hand Clap: 3 回の短い破裂のあとに尾を引く
    {"Hand Clap",      SsgMix::Noise,     1, {0, 0},       {0, 0},       0,  10417, 0,
     8, {{0, 15}, {7, 7}, {8, 15}, {15, 7}, {16, 15}, {23, 7}, {24, 14}, {140, 0}}, 0, 0},
    // S02 Cowbell: 540 Hz と 800 Hz の矩形波を重ねる
    {"Cowbell",        SsgMix::Tone,      2, {540, 800},   {540, 800},   0,  0,     0,
     3, {{0, 15}, {20, 11}, {220, 0}}, 0, 0},
    // S03 Hi Wood Block
    {"Hi Wood Block",  SsgMix::Tone,      1, {1200, 0},    {1100, 0},    10, 0,     0,
     2, {{0, 15}, {50, 0}}, 0, 0},
    // S04 Low Wood Block
    {"Low Wood Block", SsgMix::Tone,      1, {800, 0},     {740, 0},     10, 0,     0,
     2, {{0, 15}, {60, 0}}, 0, 0},
    // S05 Mute Hi Conga: 頭の 4 ms だけノイズを混ぜてアタックを出す
    {"Mute Hi Conga",  SsgMix::ToneNoise, 1, {360, 0},     {330, 0},     20, 31250, 4,
     2, {{0, 15}, {80, 0}}, 0, 0},
    // S06 Open Hi Conga
    {"Open Hi Conga",  SsgMix::Tone,      1, {350, 0},     {320, 0},     60, 0,     0,
     3, {{0, 15}, {30, 12}, {280, 0}}, 0, 0},
    // S07 Low Conga
    {"Low Conga",      SsgMix::Tone,      1, {250, 0},     {225, 0},     80, 0,     0,
     3, {{0, 15}, {30, 12}, {320, 0}}, 0, 0},
    // S08 Hi Bongo
    {"Hi Bongo",       SsgMix::Tone,      1, {500, 0},     {460, 0},     30, 0,     0,
     3, {{0, 15}, {20, 12}, {160, 0}}, 0, 0},
    // S09 Low Bongo
    {"Low Bongo",      SsgMix::Tone,      1, {370, 0},     {340, 0},     40, 0,     0,
     3, {{0, 15}, {20, 12}, {200, 0}}, 0, 0},
    // S10 Tambourine
    {"Tambourine",     SsgMix::Noise,     1, {0, 0},       {0, 0},       0,  62500, 0,
     3, {{0, 15}, {10, 12}, {220, 0}}, 0, 0},
    // S11 Maracas / Shaker
    {"Maracas",        SsgMix::Noise,     1, {0, 0},       {0, 0},       0,  62500, 0,
     3, {{0, 11}, {4, 15}, {45, 0}}, 0, 0},
    // S12 Claves
    {"Claves",         SsgMix::Tone,      1, {2500, 0},    {2500, 0},    0,  0,     0,
     2, {{0, 15}, {70, 0}}, 0, 0},
    // S13 High Agogo
    {"High Agogo",     SsgMix::Tone,      1, {950, 0},     {950, 0},     0,  0,     0,
     3, {{0, 15}, {15, 12}, {300, 0}}, 0, 0},
    // S14 Low Agogo
    {"Low Agogo",      SsgMix::Tone,      1, {650, 0},     {650, 0},     0,  0,     0,
     3, {{0, 15}, {15, 12}, {350, 0}}, 0, 0},
    // S15 Short Guiro: 周期的に振幅を落としてこすり音を出す
    {"Short Guiro",    SsgMix::Noise,     1, {0, 0},       {0, 0},       0,  15625, 0,
     4, {{0, 10}, {20, 15}, {90, 13}, {110, 0}}, 10, 8},
    // S16 Long Guiro
    {"Long Guiro",     SsgMix::Noise,     1, {0, 0},       {0, 0},       0,  15625, 0,
     4, {{0, 10}, {60, 15}, {330, 13}, {380, 0}}, 14, 8},
};
// clang-format on

namespace {

constexpr bool IsValidTone(const SsgPercTone& t) {
    if (t.partials < 1 || t.partials > SsgPercTone::kMaxPartials) {
        return false;
    }
    if (t.mix != SsgMix::Tone && t.partials != 1) {
        return false;  // ノイズはチップに 1 つなので、ノイズを使う音色は 1 ch
    }
    if (t.mix != SsgMix::Tone && t.noise_hz == 0) {
        return false;
    }
    if (t.mix != SsgMix::Noise) {
        for (int p = 0; p < t.partials; ++p) {
            if (t.freq_start_hz[p] == 0 || t.freq_end_hz[p] == 0) {
                return false;
            }
        }
    }
    if (t.env_count < 2 || t.env_count > SsgPercTone::kMaxEnvPoints) {
        return false;
    }
    if (t.env[0].ms != 0 || t.env[t.env_count - 1].level != 0) {
        return false;
    }
    for (int i = 0; i < t.env_count; ++i) {
        if (t.env[i].level > 15) {
            return false;
        }
        if (i > 0 && t.env[i].ms <= t.env[i - 1].ms) {
            return false;
        }
    }
    return true;
}

constexpr bool AllTonesValid() {
    for (const auto& t : ssg_perc_tones) {
        if (!IsValidTone(t)) {
            return false;
        }
    }
    return true;
}

static_assert(AllTonesValid(), "ssg_perc_tones: invalid tone definition");

}  // namespace
