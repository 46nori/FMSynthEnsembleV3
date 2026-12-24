//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#include "CsmUserBank.h"

#include <cassert>
#include <cmath>
#include <cstring>

namespace {

constexpr uint16_t kNoBlock = 0xffff;

/** @brief 7bit ずつ、上位・下位の順に並べた 14bit の値を読む */
uint16_t ReadU14(const uint8_t* p) {
    return static_cast<uint16_t>((p[0] << 7) | p[1]);
}

/** @brief 有声フレームのピッチ周期 (1024 - Timer A) を ratio 倍した Timer A の設定値を返す */
uint16_t ScalePeriod(uint16_t timer_a, uint32_t ratio_q16) {
    uint64_t count = (static_cast<uint64_t>(1024 - timer_a) * ratio_q16 + 0x8000) >> 16;
    if (count < 1) {
        count = 1;
    } else if (count > 1023) {
        count = 1023;  // Timer A の設定値 0 は無声フレームを表すので使わない
    }
    return static_cast<uint16_t>(1024 - count);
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

void CsmUserBank::Phrase::BeginUse(int note) const {
    bank->playing_.store(this);

    Playback& pb    = bank->playback_;
    pb.block        = first_block;
    pb.block_frame  = 0;
    pb.period_ratio = 1u << 16;
    if (relative_pitch) {
        pb.period_ratio = static_cast<uint32_t>(std::exp2f((base_key - note) / 12.f) * 65536.f + 0.5f);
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
    if (relative_pitch && frame.timer_a != 0) {
        frame.timer_a = ScalePeriod(frame.timer_a, pb.period_ratio);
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
