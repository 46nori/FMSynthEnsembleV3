//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#include "SsgPercussion.h"

#include <cmath>
#include <cstdio>

#include "OpnBase.h"
#include "config.h"

static_assert(SSG_PERCUSSION_LEVEL_OFFSET >= 0 && SSG_PERCUSSION_LEVEL_OFFSET <= 15,
              "SSG_PERCUSSION_LEVEL_OFFSET must be in range 0..15.");
static_assert(SSG_PERCUSSION_TICK_MS >= 1, "SSG_PERCUSSION_TICK_MS must be 1 or more.");
static_assert(SsgPercussion::kChannelsPerModule == OpnBase::SSG_CHANNELS,
              "kChannelsPerModule must match the SSG channels of a chip.");

namespace {

constexpr int kMaxLevel = OpnBase::SSG_VOLUME_MAX;

//  有効音量（x:0-127）を SSG の減衰段数（1 段 3 dB）に変換する。
//          y = round(20*log10(127/x)/3)、x=0 は 15。
constexpr uint8_t kSsgAttenuation[128] = {
    15, 14, 12, 11, 10, 9, 9, 8, 8, 8, 7, 7, 7, 7, 6, 6,
    6,  6,  6,  6,  5,  5, 5, 5, 5, 5, 5, 4, 4, 4, 4, 4,
    4,  4,  4,  4,  4,  4, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3,
    3,  3,  3,  3,  3,  3, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2,
    2,  2,  2,  2,  2,  2, 2, 2, 2, 2, 2, 2, 1, 1, 1, 1,
    1,  1,  1,  1,  1,  1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
    1,  1,  1,  1,  1,  1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0,
    0,  0,  0,  0,  0,  0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
};

/** @brief a が b より後か（uint32 のラップを考慮） */
bool TimeAfter(uint32_t a, uint32_t b) {
    return static_cast<int32_t>(a - b) > 0;
}

/** @brief num / den を四捨五入する（den > 0） */
int RoundDiv(int num, int den) {
    return (num >= 0) ? (num + den / 2) / den : -((-num + den / 2) / den);
}

/**
 * @brief 経過時間 ms でのエンベロープのレベル（0-15）
 * @param finished 最後の折れ点を過ぎたら true
 */
int EnvelopeLevel(const SsgPercTone& t, uint32_t ms, bool& finished) {
    const int last = t.env_count - 1;
    if (ms >= t.env[last].ms) {
        finished = true;
        return 0;
    }
    finished = false;
    for (int i = 0; i < last; ++i) {
        const SsgEnvPoint& a = t.env[i];
        const SsgEnvPoint& b = t.env[i + 1];
        if (ms < b.ms) {
            const int span  = b.ms - a.ms;
            const int delta = (static_cast<int>(b.level) - a.level) * static_cast<int>(ms - a.ms);
            return a.level + RoundDiv(delta, span);
        }
    }
    return 0;
}

/** @brief 経過時間 ms での振幅変調の減衰段数 */
int AmAttenuation(const SsgPercTone& t, uint32_t ms) {
    if (t.am_period_ms == 0 || t.am_depth == 0) {
        return 0;
    }
    const int phase = static_cast<int>(ms % t.am_period_ms);
    return RoundDiv(t.am_depth * phase, t.am_period_ms);
}

/** @brief 経過時間 ms でのパーシャル p の周波数（Hz） */
float PartialFrequency(const SsgPercTone& t, int p, uint32_t ms) {
    const float start = t.freq_start_hz[p];
    const float end   = t.freq_end_hz[p];
    if (t.sweep_ms == 0 || ms >= t.sweep_ms || t.freq_start_hz[p] == t.freq_end_hz[p]) {
        return (t.sweep_ms == 0 || ms >= t.sweep_ms) ? end : start;
    }
    // 周波数の対数で直線的に動かす
    const float ratio = static_cast<float>(ms) / static_cast<float>(t.sweep_ms);
    return start * std::pow(end / start, ratio);
}

}  // namespace

SsgPercussion::SsgPercussion(const std::array<OpnBase*, 4>& modules) {
    for (auto* m : modules) {
        if (m == nullptr) {
            continue;
        }
        const uint8_t index = static_cast<uint8_t>(module_count_);
        modules_[module_count_++] = m;
        for (uint8_t ch = 0; ch < kChannelsPerModule; ++ch) {
            slots_[slot_count_++] = Slot{m, index, ch, -1, 0, 0xff, -1, -1};
        }
    }
    for (auto& owner : noise_owner_) {
        owner = -1;
    }
    for (auto& hit : hits_) {
        hit = Hit{};
    }
}

uint8_t SsgPercussion::PeakLevel(int velocity) const {
    const int channel = channel_volume_ < 0 ? 127 : channel_volume_;
    if (channel <= 0 || velocity <= 0) {
        return 0;
    }
    const int effective = (channel * velocity + 63) / 127;
    const int peak      = kMaxLevel - kSsgAttenuation[effective] - SSG_PERCUSSION_LEVEL_OFFSET;
    // チャンネル音量と velocity が 0 でなければ無音にしない
    return static_cast<uint8_t>(peak < 1 ? 1 : peak);
}

int SsgPercussion::FindFreeHit() const {
    for (int i = 0; i < kMaxSlots; ++i) {
        if (!hits_[i].active) {
            return i;
        }
    }
    return -1;
}

int SsgPercussion::FindFreeSlot(uint8_t module_mask) const {
    for (int i = 0; i < slot_count_; ++i) {
        if (slots_[i].hit < 0 && (module_mask & (1u << slots_[i].module)) != 0) {
            return i;
        }
    }
    return -1;
}

int SsgPercussion::FindOldestHit(uint8_t module_mask, bool noise_only) const {
    int oldest = -1;
    for (int i = 0; i < kMaxSlots; ++i) {
        const Hit& hit = hits_[i];
        if (!hit.active || (noise_only && !hit.noise_held)) {
            continue;
        }
        bool on_mask = false;
        for (int p = 0; p < hit.slot_count; ++p) {
            if ((module_mask & (1u << slots_[hit.slots[p]].module)) != 0) {
                on_mask = true;
            }
        }
        if (!on_mask) {
            continue;
        }
        if (oldest < 0 || static_cast<int32_t>(hit.seq - hits_[oldest].seq) < 0) {
            oldest = i;
        }
    }
    return oldest;
}

uint8_t SsgPercussion::FreeNoiseModuleMask() const {
    uint8_t mask = 0;
    for (int m = 0; m < module_count_; ++m) {
        if (noise_owner_[m] < 0) {
            mask = static_cast<uint8_t>(mask | (1u << m));
        }
    }
    return mask;
}

bool SsgPercussion::NoteOn(int key, int tone, int velocity, int channel_volume) {
    if (tone < 0 || tone >= SSG_PERC_TONE_COUNT || velocity <= 0 || slot_count_ == 0) {
        return false;
    }
    channel_volume_ = channel_volume;
    StopNote(key);

    const SsgPercTone& t           = ssg_perc_tones[tone];
    const bool         needs_noise = (t.mix != SsgMix::Tone);
    uint8_t            mask        = static_cast<uint8_t>((1u << module_count_) - 1u);

    if (needs_noise) {
        mask = FreeNoiseModuleMask();
        if (mask == 0) {
            // ノイズはチップに 1 つ。空いていなければ、ノイズを使っている最も古い発音を止める
            StopHit(FindOldestHit(static_cast<uint8_t>((1u << module_count_) - 1u), true));
            mask = FreeNoiseModuleMask();
        }
    }

    // 候補のチップに必要な数の空き ch ができるまで、最も古い発音を止める
    for (;;) {
        int free_count = 0;
        for (int i = 0; i < slot_count_; ++i) {
            if (slots_[i].hit < 0 && (mask & (1u << slots_[i].module)) != 0) {
                ++free_count;
            }
        }
        if (free_count >= t.partials) {
            break;
        }
        const int oldest = FindOldestHit(mask, false);
        if (oldest < 0) {
            return false;  // 候補のチップの ch 数が足りない
        }
        StopHit(oldest);
    }

    const int index = FindFreeHit();
    if (index < 0) {
        return false;
    }
    Hit& hit       = hits_[index];
    hit            = Hit{};
    hit.active     = true;
    hit.key        = static_cast<int8_t>(key);
    hit.tone       = static_cast<int8_t>(tone);
    hit.velocity   = static_cast<uint8_t>(velocity > 127 ? 127 : velocity);
    hit.peak       = PeakLevel(hit.velocity);
    hit.start_us   = now_us_;
    hit.seq        = next_seq_++;
    hit.slot_count = t.partials;
    for (int p = 0; p < t.partials; ++p) {
        const int s   = FindFreeSlot(mask);
        hit.slots[p]  = static_cast<uint8_t>(s);
        Slot& slot    = slots_[s];
        slot.hit      = static_cast<int8_t>(index);
    }

    if (needs_noise) {
        Slot& slot                 = slots_[hit.slots[0]];
        hit.noise_held             = true;
        noise_owner_[slot.module]  = static_cast<int8_t>(index);
        slot.chip->ssg_set_noise(slot.chip->ssg_noise_period(t.noise_hz));
    }

    UpdateHit(index, true);
    return true;
}

void SsgPercussion::StopHit(int hit_index) {
    if (hit_index < 0 || hit_index >= kMaxSlots || !hits_[hit_index].active) {
        return;
    }
    Hit& hit = hits_[hit_index];
    for (int p = 0; p < hit.slot_count; ++p) {
        Slot& slot = slots_[hit.slots[p]];
        // 止める書き込みはキャッシュに関係なく必ず出す（失われると鳴り続けるため）
        WriteSlot(slot, 0, 0, false, false, true);
        slot.hit = -1;
    }
    if (hit.noise_held) {
        noise_owner_[slots_[hit.slots[0]].module] = -1;
    }
    hit = Hit{};
}

void SsgPercussion::StopNote(int key) {
    for (int i = 0; i < kMaxSlots; ++i) {
        if (hits_[i].active && hits_[i].key == key) {
            StopHit(i);
        }
    }
}

void SsgPercussion::AllStop() {
    for (int i = 0; i < kMaxSlots; ++i) {
        StopHit(i);
    }
}

void SsgPercussion::SetChannelVolume(int channel_volume) {
    channel_volume_ = channel_volume;
    for (auto& hit : hits_) {
        if (hit.active) {
            hit.peak = PeakLevel(hit.velocity);
        }
    }
}

bool SsgPercussion::Tick(uint32_t now_us) {
    if (!time_valid_) {
        // 最初の Tick より前に鳴らした音は、ここを発音の時刻にする
        for (auto& hit : hits_) {
            if (hit.active) {
                hit.start_us = now_us;
            }
        }
        now_us_     = now_us;
        time_valid_ = true;
    } else if (!IsActive() || TimeAfter(now_us, now_us_)) {
        // 発音中の音があるときだけ時刻を戻さない。音がない間は Tick が呼ばれないことがあり、
        // 2^31 us（約 35.8 分）を超えて空くと前回より前に見えるので、比べずに今の時刻を採る
        now_us_ = now_us;
    }
    for (int i = 0; i < kMaxSlots; ++i) {
        if (hits_[i].active) {
            UpdateHit(i, false);
        }
    }
    return IsActive();
}

bool SsgPercussion::IsActive() const {
    for (const auto& hit : hits_) {
        if (hit.active) {
            return true;
        }
    }
    return false;
}

void SsgPercussion::UpdateHit(int hit_index, bool force) {
    Hit&               hit = hits_[hit_index];
    const SsgPercTone& t   = ssg_perc_tones[hit.tone];
    const uint32_t     ms  = (now_us_ - hit.start_us) / 1000u;

    bool      finished = false;
    const int env      = EnvelopeLevel(t, ms, finished);
    if (finished) {
        StopHit(hit_index);
        return;
    }

    int level = static_cast<int>(hit.peak) - (kMaxLevel - env) - AmAttenuation(t, ms);
    if (level < 0) {
        level = 0;
    }

    bool noise_phase = false;
    if (t.mix == SsgMix::Noise) {
        noise_phase = true;
    } else if (t.mix == SsgMix::ToneNoise) {
        noise_phase = (t.noise_ms == 0 || ms < t.noise_ms);
    }
    if (hit.noise_held && !noise_phase) {
        // ノイズを鳴らし終えたら、そのチップのノイズを空ける
        noise_owner_[slots_[hit.slots[0]].module] = -1;
        hit.noise_held                           = false;
    }

    const bool tone_on = (t.mix != SsgMix::Noise);
    for (int p = 0; p < hit.slot_count; ++p) {
        Slot&    slot = slots_[hit.slots[p]];
        uint16_t tp   = 0;
        if (tone_on) {
            tp = slot.chip->ssg_tone_period(PartialFrequency(t, p, ms));
        }
        WriteSlot(slot, tp, static_cast<uint8_t>(level), tone_on, noise_phase && p == 0, force);
    }
}

void SsgPercussion::WriteSlot(Slot& slot, uint16_t tp, uint8_t volume, bool tone_on, bool noise_on,
                              bool force) {
    if (tp != 0 && (force || tp != slot.tp)) {
        slot.chip->ssg_set_tone_period(slot.ch, tp);
        slot.tp = tp;
    }
    if (force || volume != slot.volume) {
        slot.chip->ssg_set_volume(slot.ch, volume);
        slot.volume = volume;
    }
    const int8_t tone  = tone_on ? 1 : 0;
    const int8_t noise = noise_on ? 1 : 0;
    if (force || tone != slot.tone_on || noise != slot.noise_on) {
        slot.chip->ssg_set_mixer(slot.ch, tone_on, noise_on);
        slot.tone_on  = tone;
        slot.noise_on = noise;
    }
}

// Debug
void SsgPercussion::dump() const {
    std::printf("  SSG percussion: modules=%d slots=%d ch_vol=%d\n", module_count_, slot_count_,
                channel_volume_);
    for (int i = 0; i < slot_count_; ++i) {
        const Slot& slot = slots_[i];
        if (slot.hit < 0) {
            std::printf("    slot[%2d] mod[%u] ch%u: -\n", i, slot.module, slot.ch);
            continue;
        }
        const Hit& hit = hits_[slot.hit];
        std::printf("    slot[%2d] mod[%u] ch%u: key=%d %s peak=%u vol=%u tp=%u%s\n", i, slot.module,
                    slot.ch, hit.key, ssg_perc_tones[hit.tone].name, hit.peak, slot.volume, slot.tp,
                    hit.noise_held ? " noise" : "");
    }
}
