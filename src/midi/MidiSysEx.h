//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#pragma once

#include <cstdint>

enum class MidiSysExKind : uint8_t {
    Drop,
    ProfileReset,
    Vendor,  // 本機独自の拡張 (F0 7D 46 4D <cmd> ... F7)
};

namespace MidiSysEx {

/** @brief ベンダー拡張 SysEx のヘッダ (F0 7D 46 4D) の長さ。直後に cmd が続く */
constexpr uint16_t kVendorHeaderLength = 4;

MidiSysExKind Classify(const uint8_t* raw, uint16_t len);

}  // namespace MidiSysEx
