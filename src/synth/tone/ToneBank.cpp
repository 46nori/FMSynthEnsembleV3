//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#include "ToneBank.h"

#include <algorithm>
#include <cmath>

namespace {
constexpr uint8_t kXgSfxMsb = 64;
}  // namespace

ToneBank& ToneBank::GetInstance() {
    static ToneBank instance;
    return instance;
}

bool ToneBank::BeginLoad() {
    if (ready_.load(std::memory_order_acquire)) {
        return false;
    }
    reader_.Reset();
    summary_           = LoadSummary{};
    last_skipped_bank_ = -1;
    return true;
}

bool ToneBank::Feed(uint8_t byte) {
    const WopnReader::Result result = reader_.Push(byte);
    if (result == WopnReader::Result::Instrument) {
        Add(reader_.instrument());
    }
    return result != WopnReader::Result::Error;
}

bool ToneBank::EndLoad() {
    if (!reader_.Done()) {
        AbortLoad();
        return false;
    }
    summary_.skipped_banks += reader_.SkippedBanks();
#if TONE_BANK_LEVEL_MATCH != 0
    MatchLevel();
#endif
    ready_.store(true, std::memory_order_release);
    return true;
}

void ToneBank::MatchLevel() {
    const int base = FindBank(0, 0);
    if (base < 0) {
        return;
    }
    // 同じ Program の内蔵の音色との差の中央値を打ち消す。無音の音色は数えない
    constexpr float kSilent = 127.0f;
    float diff[FM_BUILTIN_TONE_COUNT];
    int   count = 0;
    for (int program = 0; program < FM_BUILTIN_TONE_COUNT; ++program) {
        const uint16_t index = banks_[base].index[program];
        if (index == kNone) {
            continue;
        }
        const float loaded  = FmToneAttenuation(tones_[index]);
        const float builtin = FmToneAttenuation(FmBuiltinTone(program));
        if (loaded < kSilent && builtin < kSilent) {
            diff[count++] = loaded - builtin;
        }
    }
    // 一部の音色だけを差し替えたファイルは、意図した音量差を打ち消さないように補正しない
    if (count < kMinLevelSamples) {
        return;
    }
    std::sort(diff, diff + count);
    const float median = (diff[(count - 1) / 2] + diff[count / 2]) / 2.0f;
    const int trim = static_cast<int>(std::clamp(std::lround(-median), -127L, 127L));
    for (int i = 0; i < summary_.tones; ++i) {
        tones_[i].tl_trim = static_cast<int8_t>(trim);
    }
    summary_.level_trim = trim;
}

void ToneBank::AbortLoad() {
    summary_ = LoadSummary{};
}

void ToneBank::Unload() {
    ready_.store(false, std::memory_order_release);
    reader_.Reset();
    summary_           = LoadSummary{};
    last_skipped_bank_ = -1;
}

int ToneBank::FindBank(uint8_t msb, uint8_t lsb) const {
    for (int i = 0; i < summary_.banks; ++i) {
        if (banks_[i].msb == msb && banks_[i].lsb == lsb) {
            return i;
        }
    }
    return -1;
}

void ToneBank::Add(const WopnReader::Instrument& instrument) {
    const auto skip_bank = [this, &instrument]() {
        if (last_skipped_bank_ != instrument.bank_index) {
            last_skipped_bank_ = instrument.bank_index;
            ++summary_.skipped_banks;
        }
    };
#if ENABLE_CSM != 0
    if (instrument.msb == CSM_BANK_MSB) {
        skip_bank();
        return;
    }
#endif
    int bank = FindBank(instrument.msb, instrument.lsb);
    if (bank >= 0 && banks_[bank].file_index != instrument.bank_index) {
        return;
    }
    if (bank < 0 && summary_.banks >= TONE_BANK_MAX) {
        skip_bank();
        return;
    }
    if (summary_.tones >= TONE_BANK_TONE_MAX) {
        ++summary_.skipped_tones;
        return;
    }
    if (bank < 0) {
        bank = summary_.banks++;
        Bank& added      = banks_[bank];
        added.file_index = instrument.bank_index;
        added.msb        = instrument.msb;
        added.lsb        = instrument.lsb;
        for (uint16_t& index : added.index) {
            index = kNone;
        }
    }
    tones_[summary_.tones] = instrument.tone;
    banks_[bank].index[instrument.number & 0x7f] = static_cast<uint16_t>(summary_.tones++);
}

const FmTone* ToneBank::Find(uint8_t msb, uint8_t lsb, uint8_t program) const {
    const int bank = FindBank(msb, lsb);
    if (bank < 0) {
        return nullptr;
    }
    const uint16_t index = banks_[bank].index[program & 0x7f];
    return index == kNone ? nullptr : &tones_[index];
}

const FmTone* ToneBank::ResolveRom(FmToneRomId id, uint8_t msb, uint8_t lsb, uint8_t program) const {
    if (const FmTone* tone = FmToneRomSetFind(id, msb, lsb, program)) {
        return tone;
    }
    if (lsb != 0) {
        if (const FmTone* tone = FmToneRomSetFind(id, msb, 0, program)) {
            return tone;
        }
    }
    if (msb == kXgSfxMsb && id != FmToneRomId::Gm) {
        return nullptr;  // SFX は Program の意味が GM と異なる
    }
    if (const FmTone* tone = FmToneRomSetFind(id, 0, 0, program)) {
        return tone;
    }
    return &FmBuiltinTone(program);
}

bool ToneBank::SelectRomSet(FmToneRomId id) {
    if (!FmToneRomSetAvailable(id)) {
        return false;
    }
    rom_set_.store(static_cast<uint8_t>(id), std::memory_order_relaxed);
    return true;
}

bool ToneBank::HoldRomSet(FmToneRomId id) {
    if (!SelectRomSet(id)) {
        return false;
    }
    rom_held_.store(true, std::memory_order_relaxed);
    return true;
}

FmToneRomId ToneBank::ReleaseRomSet(MidiProfile last) {
    rom_held_.store(false, std::memory_order_relaxed);
    return SelectProfile(last == MidiProfile::None ? MidiProfile::Gm : last);
}

FmToneRomId ToneBank::RomSetOf(MidiProfile profile) {
    switch (profile) {
    case MidiProfile::Xg: return FmToneRomId::Xg;
    case MidiProfile::Gs: return FmToneRomId::Gs;
    case MidiProfile::Gm:
    case MidiProfile::None:
        break;
    }
    return FmToneRomId::Gm;
}

FmToneRomId ToneBank::SelectProfile(MidiProfile profile) {
    if (rom_held() || profile == MidiProfile::None) {
        return rom_set();
    }
    FmToneRomId id = RomSetOf(profile);
    if (!SelectRomSet(id)) {
        id = FmToneRomId::Gm;  // ROM に登録がなければ GM にする
        SelectRomSet(id);
    }
    return id;
}

const FmTone* ToneBank::Resolve(uint8_t msb, uint8_t lsb, uint8_t program) const {
    if (!ready_.load(std::memory_order_acquire) || summary_.tones == 0) {
        return ResolveRom(rom_set(), msb, lsb, program);
    }
    if (const FmTone* tone = Find(msb, lsb, program)) {
        return tone;
    }
    if (const FmTone* tone = Find(msb, 0, program)) {
        return tone;
    }
    if (msb == kXgSfxMsb) {
        return nullptr;  // SFX は Program の意味が GM と異なる
    }
    if (const FmTone* tone = Find(0, 0, program)) {
        return tone;
    }
    return &FmBuiltinTone(program);
}
