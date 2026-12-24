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
 * @param position 0 は Auto（リセットに従って ROM の音色セットが切り替わる）、1 が GM、2 が XG、3 が GS（固定する）。
 *                 4 以上は tone フォルダの .wopn を名前順に数えた位置（tone_bank_service.h 参照）
 * @param on_switch 切り替えると決まった後、読み込みの前に呼ぶ
 * @param context  on_switch に渡す値
 * @return 指定の音色セットに切り替えたら true
 * @details FatFs を使うので SmfPlayerTask から呼ぶ。読み込んだ音色がある場合、発音中の音は止まる。
 *          読み込みに失敗したら、選んでいる ROM の音色セットになる。
 *          位置のファイルがない場合と、ROM に登録がない音色セットは、何も変えずに false を返す
 */
bool SelectToneSet(uint16_t position, void (*on_switch)(void*), void* context);

/** @brief 音色セットの一覧を標準出力に表示する。SmfPlayerTask から呼ぶ */
void PrintToneSets();
