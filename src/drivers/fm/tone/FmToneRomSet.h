//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#pragma once

#include <cstdint>

#include "FmTone.h"

/**
 * @brief ROM に持つ音色セットの種類
 * @details GM は内蔵の音色（FmBuiltinTone）。XG と GS は変換した WOPN のデータ。
 *          生成のしかたは tools/gen_tone_table を参照
 */
enum class FmToneRomId : uint8_t {
    Gm,
    Xg,
    Gs,
};

/** @brief FmToneRomId の数 */
constexpr int FM_TONE_ROM_SET_COUNT = 3;

/** @brief ROM の音色セットの 1 音色。生成した tone_set_<名前>.inc の要素 */
struct FmToneRomEntry {
    uint8_t msb;
    uint8_t lsb;
    uint8_t program;
    FmTone  tone;
};

/** @brief 音色セットが ROM に登録されているか。GM は常に登録されている */
bool FmToneRomSetAvailable(FmToneRomId id);

/** @brief 音色セットの名前（"GM"、"XG"、"GS"） */
const char* FmToneRomSetName(FmToneRomId id);

/**
 * @brief 音色セットから、指定のアドレスの音色を探す
 * @return 定義がなければ nullptr。GM は MSB・LSB が 0 のときだけ、内蔵の音色を返す
 */
const FmTone* FmToneRomSetFind(FmToneRomId id, uint8_t msb, uint8_t lsb, uint8_t program);

/** @brief 音色セットの音色数。GM は内蔵の音色数 */
int FmToneRomSetSize(FmToneRomId id);

/** @brief 音色セットの i 番目の音色（アドレス順）。範囲外は nullptr。GM は対象外 */
const FmToneRomEntry* FmToneRomSetAt(FmToneRomId id, int index);
