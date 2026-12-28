//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#include "CsmUserBank.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstring>

namespace {

constexpr uint16_t kNoBlock = 0xffff;

/** @brief 7bit ずつ、上位・下位の順に並べた 14bit の値を読む */
uint16_t ReadU14(const uint8_t* p) {
    return static_cast<uint16_t>((p[0] << 7) | p[1]);
}

/** ピッチ周期 (1024 - Timer A) の上限。Timer A の設定値 0 は無声フレームを表すので使わない */
constexpr int kPeriodMax = 1023;

constexpr uint32_t kRatioOne = 1u << 16;

uint32_t ToRatio(float ratio) {
    return static_cast<uint32_t>(ratio * kRatioOne + 0.5f);
}

/** @brief ピッチ周期を ratio 倍し、Timer A で表せる範囲に収める */
uint16_t ScalePeriod(int period, uint32_t ratio_q16) {
    const uint64_t count = (static_cast<uint64_t>(period) * ratio_q16 + 0x8000) >> 16;
    return static_cast<uint16_t>(std::clamp<uint64_t>(count, 1, kPeriodMax));
}

/** @brief Note 番号の高さにあたるピッチ周期（Timer A のカウント数。1 カウントは 18us） */
float NotePeriod(int note) {
    constexpr float kA4Period = 1000000.f / 18 / 440;
    return kA4Period * std::exp2f((69 - note) / 12.f);
}

}  // namespace

// ----------------------------------------------------------------------------
// Phrase
// ----------------------------------------------------------------------------

bool CsmUserBank::Phrase::Matches(int32_t bk_program, int note) const {
    if (state.load() != State::Active) {
        return false;
    }
    const CsmPhraseAddress a = UnpackAddress(address.load());
    return a.bank == ((bk_program >> 16) & 0x7f) && a.program == (bk_program & 0x7f) &&
           a.key_lo <= note && note <= a.key_hi;
}

void CsmUserBank::Phrase::BeginUse(int note, const CsmPitchAdjust& pitch) const {
    bank->playing_.store(this);

    Playback& pb    = bank->playback_;
    pb.block        = first_block;
    pb.block_frame  = 0;
    pb.period_ratio = kRatioOne;
    pb.flat_period  = 0;
    if (relative_pitch) {
        pb.period_ratio = ToRatio(std::exp2f((base_key - note) / 12.f));
    } else if (median_period > 0) {
        const float target = pitch.align_note != 0 ? NotePeriod(pitch.align_note) : median_period;
        if (pitch.flatten) {
            pb.flat_period = static_cast<uint16_t>(std::clamp(static_cast<int>(target + 0.5f), 1, kPeriodMax));
        } else {
            pb.period_ratio = ToRatio(target / median_period);
        }
    }
}

void CsmUserBank::Phrase::EndUse() const {
    bank->playing_.store(nullptr);
}

void CsmUserBank::Phrase::ReadFrame(int index, CsmFrame& frame) const {
    Playback& pb               = bank->playback_;
    const int frames_per_block = FramesPerBlock(params.csm_n);
    while (index >= pb.block_frame + frames_per_block) {
        pb.block = bank->next_block_[pb.block];
        pb.block_frame += frames_per_block;
    }

    const int      n = params.csm_n;
    const uint8_t* p = &bank->blocks_[pb.block][(index - pb.block_frame) * FrameSize(n)];
    frame.timer_a    = ReadU14(p);
    if (frame.timer_a != 0) {
        const uint16_t period =
            pb.flat_period != 0 ? pb.flat_period : ScalePeriod(1024 - frame.timer_a, pb.period_ratio);
        frame.timer_a = static_cast<uint16_t>(1024 - period);
    }
    p += 2;
    for (int i = 0; i < n; ++i) {
        frame.tl[i]   = p[i];
        frame.freq[i] = ReadU14(&p[n + 2 * i]);
    }
}

// ----------------------------------------------------------------------------
// CsmUserBank
// ----------------------------------------------------------------------------

CsmUserBank& CsmUserBank::GetInstance() {
    static CsmUserBank instance;
    return instance;
}

CsmUserBank::CsmUserBank() {
    for (auto& phrase : phrases_) {
        phrase.bank = this;
    }
    for (int i = 0; i < CSM_USER_BLOCK_COUNT; ++i) {
        next_block_[i] = static_cast<uint16_t>(i + 1 < CSM_USER_BLOCK_COUNT ? i + 1 : kNoBlock);
    }
}

uint32_t CsmUserBank::PackAddress(const CsmPhraseAddress& a) {
    return (static_cast<uint32_t>(a.bank) << 24) | (static_cast<uint32_t>(a.program) << 16) |
           (static_cast<uint32_t>(a.key_lo) << 8) | a.key_hi;
}

CsmPhraseAddress CsmUserBank::UnpackAddress(uint32_t v) {
    return {static_cast<uint8_t>(v >> 24), static_cast<uint8_t>(v >> 16), static_cast<uint8_t>(v >> 8),
            static_cast<uint8_t>(v)};
}

CsmUserBank::BeginResult CsmUserBank::BeginLoad(const CsmUserPhraseInfo& info) {
    assert(loading_ == nullptr);

    const uint32_t address = PackAddress(info.address);
    Phrase*        slot    = nullptr;
    for (auto& phrase : phrases_) {
        const State state = phrase.state.load();
        if (state == State::Free) {
            if (slot == nullptr) {
                slot = &phrase;
            }
            continue;
        }
        if (state != State::Active || phrase.address.load() == address) {
            continue;  // 完全に一致するものは CommitLoad() で置き換える
        }
        const CsmPhraseAddress a = UnpackAddress(phrase.address.load());
        if (a.bank == info.address.bank && a.program == info.address.program &&
            a.key_lo <= info.address.key_hi && info.address.key_lo <= a.key_hi) {
            return BeginResult::KeyOverlap;
        }
    }
    if (slot == nullptr) {
        return BeginResult::TableFull;
    }

    const int frames_per_block = FramesPerBlock(info.params.csm_n);
    const int block_count      = (info.params.frame_count + frames_per_block - 1) / frames_per_block;
    if (block_count > free_blocks_) {
        return BeginResult::NoBlock;
    }

    // 空きリストの先頭から block_count 個を切り離す
    uint16_t tail = free_head_;
    for (int i = 1; i < block_count; ++i) {
        tail = next_block_[tail];
    }
    slot->first_block = free_head_;
    free_head_        = next_block_[tail];
    next_block_[tail] = kNoBlock;
    free_blocks_ -= block_count;

    slot->params         = info.params;
    slot->relative_pitch = info.relative_pitch;
    slot->base_key       = info.base_key;
    slot->address.store(address);
    slot->state.store(State::Loading);

    loading_       = slot;
    loading_block_ = slot->first_block;
    return BeginResult::Ok;
}

void CsmUserBank::WriteNextBlock(const uint8_t* frames, int size) {
    assert(loading_ != nullptr && loading_block_ != kNoBlock && size <= kBlockSize);
    std::memcpy(blocks_[loading_block_], frames, size);
    loading_block_ = next_block_[loading_block_];
}

void CsmUserBank::CommitLoad() {
    assert(loading_ != nullptr && loading_block_ == kNoBlock);
    loading_->median_period = loading_->relative_pitch ? 0 : medianPeriod(*loading_);
    // 新しいフレーズを先に有効にして、どちらも見つからない瞬間を作らない
    loading_->state.store(State::Active);
    for (auto& phrase : phrases_) {
        if (&phrase != loading_ && phrase.state.load() == State::Active &&
            phrase.address.load() == loading_->address.load()) {
            phrase.state.store(State::Superseded);
        }
    }
    loading_ = nullptr;
}

void CsmUserBank::AbortLoad() {
    if (loading_ != nullptr) {
        freePhrase(*loading_);
        loading_ = nullptr;
    }
}

void CsmUserBank::Erase(CsmEraseScope scope, const CsmPhraseAddress& target) {
    for (auto& phrase : phrases_) {
        const State state = phrase.state.load();
        if (state != State::Active && state != State::Superseded) {
            continue;
        }
        const CsmPhraseAddress a = UnpackAddress(phrase.address.load());
        if (scope >= CsmEraseScope::Bank && a.bank != target.bank) {
            continue;
        }
        if (scope >= CsmEraseScope::Program && a.program != target.program) {
            continue;
        }
        if (scope >= CsmEraseScope::Key && (target.key_lo < a.key_lo || a.key_hi < target.key_lo)) {
            continue;
        }
        phrase.state.store(State::Erased);
    }
}

bool CsmUserBank::Reclaim() {
    bool all_erased_reclaimed = true;
    for (auto& phrase : phrases_) {
        const State state = phrase.state.load();
        if (state != State::Superseded && state != State::Erased) {
            continue;
        }
        // selected_ から playing_ へ移る途中を見落とさないように、この順で読む
        const bool selected = (selected_.load() == &phrase);
        const bool playing  = (playing_.load() == &phrase);
        if (!selected && !playing) {
            freePhrase(phrase);
        } else if (state == State::Erased) {
            all_erased_reclaimed = false;
        }
    }
    return all_erased_reclaimed;
}

void CsmUserBank::freePhrase(Phrase& phrase) {
    int      count = 1;
    uint16_t tail  = phrase.first_block;
    while (next_block_[tail] != kNoBlock) {
        tail = next_block_[tail];
        ++count;
    }
    next_block_[tail] = free_head_;
    free_head_        = phrase.first_block;
    free_blocks_ += count;
    phrase.state.store(State::Free);
}

float CsmUserBank::medianPeriod(const Phrase& phrase) const {
    // limit 以下の周期の数を返し、limit を超える最小の周期を next に入れる
    const auto scan = [&](int limit, int& next) {
        const int size             = FrameSize(phrase.params.csm_n);
        const int frames_per_block = FramesPerBlock(phrase.params.csm_n);
        int       count            = 0;
        int       remaining        = phrase.params.frame_count;
        next                       = kPeriodMax + 1;
        for (uint16_t block = phrase.first_block; block != kNoBlock; block = next_block_[block]) {
            const uint8_t* p = blocks_[block];
            for (int i = std::min(remaining, frames_per_block); i > 0; --i, p += size) {
                const uint16_t timer_a = ReadU14(p);
                if (timer_a == 0) {
                    continue;
                }
                const int period = 1024 - timer_a;
                if (period <= limit) {
                    ++count;
                } else if (period < next) {
                    next = period;
                }
            }
            remaining -= frames_per_block;
        }
        return count;
    };

    int       next   = 0;
    const int voiced = scan(kPeriodMax, next);
    if (voiced == 0) {
        return 0;
    }
    // 並べ替えの作業領域を持たずに、中央（偶数個なら前側）の値を二分探索で求める
    const int rank = (voiced + 1) / 2;
    int       lo   = 1;
    int       hi   = kPeriodMax;
    while (lo < hi) {
        const int mid = (lo + hi) / 2;
        if (scan(mid, next) >= rank) {
            hi = mid;
        } else {
            lo = mid + 1;
        }
    }
    if (voiced % 2 != 0 || scan(lo, next) > rank) {
        return static_cast<float>(lo);
    }
    return (lo + next) / 2.f;  // 偶数個なら、中央の 2 つの平均
}

int CsmUserBank::PhraseCount() const {
    int count = 0;
    for (const auto& phrase : phrases_) {
        if (phrase.state.load() == State::Active) {
            ++count;
        }
    }
    return count;
}

const CsmUserBank::Phrase* CsmUserBank::find(int32_t bk_program, int note) const {
    for (const auto& phrase : phrases_) {
        if (phrase.Matches(bk_program, note)) {
            return &phrase;
        }
    }
    return nullptr;
}

bool CsmUserBank::Contains(int32_t bk_program, int note) const {
    return find(bk_program, note) != nullptr;
}

const CsmPhrase* CsmUserBank::Select(int32_t bk_program, int note) {
    while (const Phrase* phrase = find(bk_program, note)) {
        selected_.store(phrase);
        // selected_ を書く前に、置き換えや消去で別の内容になっていないか確かめる
        if (phrase->Matches(bk_program, note)) {
            return phrase;
        }
    }
    selected_.store(nullptr);
    return nullptr;
}

void CsmUserBank::ClearSelection() {
    selected_.store(nullptr);
}
