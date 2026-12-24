//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#pragma once

#include <cstdint>

/**
 * @brief 音色セットを切り替える
 * @param position 0 は内蔵の音色。1 以上は tone フォルダの .wopn を名前順に数えた位置
 * @param current  今の音色セットの位置。切り替えた後の位置に書き換える。読み込みに失敗したら 0（内蔵の音色）
 * @return 指定の音色セットに切り替えたら true
 * @details FatFs を使うので SmfPlayerTask から呼ぶ。発音中の音は止まる。
 *          位置のファイルがない場合は、何も変えずに false を返す
 */
bool SelectToneSet(uint16_t position, uint16_t& current);

/** @brief 音色セットの一覧を標準出力に表示する。SmfPlayerTask から呼ぶ */
void PrintToneSets(uint16_t current);
