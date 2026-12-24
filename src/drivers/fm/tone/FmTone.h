//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#pragma once

#include <cstdint>

/** @brief 1 音色のレジスタ値のバイト数。0x30-0x9C の 7 組 × 4 オペレータと 0xB0 */
constexpr int FM_TONE_REG_BYTES = 29;

/** @brief 内蔵の音色数 */
constexpr int FM_BUILTIN_TONE_COUNT = 128;

/**
 * @brief FM 音色
 * @details 利用側は中身を解釈せず、保持して OpnBase に渡す
 */
struct FmTone {
    uint8_t regs[FM_TONE_REG_BYTES];  // レジスタ書き込み順
    int8_t  tl_trim;                  // キャリアの TL に足す音量補正
    int8_t  note_offset;              // 発音する音程をずらす量（半音）
};

/** @brief 発音する音程をずらす量（半音）を返す */
inline int FmToneNoteOffset(const FmTone& tone) { return tone.note_offset; }

/**
 * @brief キャリアの TL と TL 補正から求めた実効の減衰量を返す
 * @return TL のステップ数（0.75dB/step）。大きいほど音が小さい。エンベロープは考慮しない
 */
float FmToneAttenuation(const FmTone& tone);

/** @brief 内蔵の音色を返す。範囲外の番号は 0 番を返す */
const FmTone& FmBuiltinTone(int index);
