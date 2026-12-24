//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#pragma once

#include <cstdint>

#include "MidiMessage.h"

enum class MidiSysExKind : uint8_t {
    Drop,
    GmReset,  // GM System On
    XgReset,  // XG System On
    GsReset,  // GS Reset
    Vendor,   // 本機独自の拡張 (F0 7D 46 4D <cmd> ... F7)
};

namespace MidiSysEx {

/** @brief ベンダー拡張 SysEx のヘッダ (F0 7D 46 4D) の長さ。直後に cmd が続く */
constexpr uint16_t kVendorHeaderLength = 4;

MidiSysExKind Classify(const uint8_t* raw, uint16_t len);

/** @brief リセットの種別が宣言する規格を返す。リセットでなければ None */
MidiProfile ProfileOf(MidiSysExKind kind);

}  // namespace MidiSysEx
