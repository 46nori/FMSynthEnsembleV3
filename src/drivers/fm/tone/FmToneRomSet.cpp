//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#include "FmToneRomSet.h"

#include <cstddef>

namespace {

// 生成したデータ。(msb, lsb, program) の昇順
#include "tone_set_xg.inc"

struct RomSet {
    const char*           name;
    const FmToneRomEntry* entries;  // GM と、データのない GS は nullptr
    int                   size;
};

// FmToneRomId の順
constexpr RomSet kSets[FM_TONE_ROM_SET_COUNT] = {
    {"GM", nullptr, FM_BUILTIN_TONE_COUNT},
    {"XG", fm_tone_set_xg, static_cast<int>(sizeof(fm_tone_set_xg) / sizeof(fm_tone_set_xg[0]))},
    {"GS", nullptr, 0},
};

const RomSet* Get(FmToneRomId id) {
    const auto index = static_cast<std::size_t>(id);
    return index < FM_TONE_ROM_SET_COUNT ? &kSets[index] : nullptr;
}

// (msb, lsb, program) を 24 ビットの数にして比べる
constexpr uint32_t Key(uint8_t msb, uint8_t lsb, uint8_t program) {
    return (static_cast<uint32_t>(msb) << 16) | (static_cast<uint32_t>(lsb) << 8) | program;
}

}  // namespace

bool FmToneRomSetAvailable(FmToneRomId id) {
    const RomSet* set = Get(id);
    return set != nullptr && set->size > 0;
}

const char* FmToneRomSetName(FmToneRomId id) {
    const RomSet* set = Get(id);
    return set != nullptr ? set->name : "";
}

int FmToneRomSetSize(FmToneRomId id) {
    const RomSet* set = Get(id);
    return set != nullptr ? set->size : 0;
}

const FmToneRomEntry* FmToneRomSetAt(FmToneRomId id, int index) {
    const RomSet* set = Get(id);
    if (set == nullptr || set->entries == nullptr || index < 0 || index >= set->size) {
        return nullptr;
    }
    return &set->entries[index];
}

const FmTone* FmToneRomSetFind(FmToneRomId id, uint8_t msb, uint8_t lsb, uint8_t program) {
    const RomSet* set = Get(id);
    if (set == nullptr) {
        return nullptr;
    }
    program &= 0x7f;
    if (id == FmToneRomId::Gm) {
        return (msb == 0 && lsb == 0) ? &FmBuiltinTone(program) : nullptr;
    }
    // 二分探索
    const uint32_t key = Key(msb, lsb, program);
    int low  = 0;
    int high = set->size - 1;
    while (low <= high) {
        const int mid = (low + high) / 2;
        const FmToneRomEntry& entry = set->entries[mid];
        const uint32_t entry_key    = Key(entry.msb, entry.lsb, entry.program);
        if (entry_key == key) {
            return &entry.tone;
        }
        if (entry_key < key) {
            low = mid + 1;
        } else {
            high = mid - 1;
        }
    }
    return nullptr;
}
