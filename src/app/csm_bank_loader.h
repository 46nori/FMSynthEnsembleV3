//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#pragma once

#include <cstdint>

/**
 * @brief CSM データのセットを切り替える
 * @param position 0 は None（登録したフレーズをすべて消去する）。1 以上は csm フォルダの .syx を名前順に数えた位置
 * @param on_switch 登録済みのフレーズを消去した後、ファイルの内容を読む前に呼ぶ。不要なら nullptr
 * @param context  on_switch に渡す値
 * @return 指定のセットをすべて登録できたら true。飛ばしたフレーズがあれば false
 * @details FatFs を使うので SmfPlayerTask から呼ぶ。ファイルを開けなければ何も変えない。
 *          読み込みに失敗したら、登録は空になる。詳細は design_csm_user_bank.md 参照
 */
bool SelectCsmSet(uint16_t position, void (*on_switch)(void*), void* context);

/** @brief csm/default.syx があれば読み込む。起動時に SmfPlayerTask から 1 回呼ぶ */
void LoadDefaultCsmSet();

/** @brief CSM データのセットの一覧を標準出力に表示する。SmfPlayerTask から呼ぶ */
void PrintCsmSets();
