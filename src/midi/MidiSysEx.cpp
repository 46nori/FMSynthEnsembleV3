//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#include "MidiSysEx.h"

#include <array>
#include <cstddef>

namespace {

template <std::size_t N>
bool equals_message(const uint8_t* raw, uint16_t len,
                    const std::array<uint8_t, N>& target) {
    if (raw == nullptr || len != target.size()) {
        return false;
    }
    for (std::size_t i = 0; i < target.size(); ++i) {
        if (raw[i] != target[i]) {
            return false;
        }
    }
    return true;
}

}  // namespace

MidiSysExKind MidiSysEx::Classify(const uint8_t* raw, uint16_t len) {
    static constexpr std::array<uint8_t, 6> kGMSystemOn = {
        0xf0, 0x7e, 0x7f, 0x09, 0x01, 0xf7,
    };
    static constexpr std::array<uint8_t, 9> kXGReset = {
        0xf0, 0x43, 0x10, 0x4c, 0x00, 0x00, 0x7e, 0x00, 0xf7,
    };
    static constexpr std::array<uint8_t, 11> kGSReset = {
        0xf0, 0x41, 0x10, 0x42, 0x12, 0x40, 0x00, 0x7f, 0x00, 0x41, 0xf7,
    };

    if (equals_message(raw, len, kGMSystemOn)) {
        return MidiSysExKind::GmReset;
    }
    if (equals_message(raw, len, kXGReset)) {
        return MidiSysExKind::XgReset;
    }
    if (equals_message(raw, len, kGSReset)) {
        return MidiSysExKind::GsReset;
    }

    // F0 7D 46 4D <cmd> ... F7
    if (raw != nullptr && len >= 6 &&
        raw[0] == 0xf0 && raw[1] == 0x7d && raw[2] == 0x46 &&
        raw[3] == 0x4d && raw[len - 1] == 0xf7) {
        return MidiSysExKind::Vendor;
    }

    return MidiSysExKind::Drop;
}

MidiProfile MidiSysEx::ProfileOf(MidiSysExKind kind) {
    switch (kind) {
    case MidiSysExKind::GmReset: return MidiProfile::Gm;
    case MidiSysExKind::XgReset: return MidiProfile::Xg;
    case MidiSysExKind::GsReset: return MidiProfile::Gs;
    default:                     return MidiProfile::None;
    }
}
