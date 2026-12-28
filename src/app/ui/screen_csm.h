//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#pragma once

class MenuScreen;

/**
 * @brief CSM データのセットの選択（CSM Set 画面）
 * @details 切り替えは SmfPlayerTask が行う。BUILD_SD_CARD=ON かつ ENABLE_CSM が 1 のときだけ使う
 */
namespace AppUi {

/**
 * @brief CSM Set 画面を構築する
 * @details 先頭に None（登録したフレーズをすべて消去する）、続けて csm フォルダの .syx を
 *          名前順に並べる（LoadCsmFiles()）。1 度だけ呼ぶ
 */
MenuScreen* BuildCsmSetScreen();

/**
 * @brief csm フォルダの .syx を走査し、選択画面に並べる
 * @details 起動時に SD カードを読めなかった場合に、読めるようになってから呼び直す。
 *          すでに並べていれば何もしない
 */
void LoadCsmFiles();

/** @brief 使用中のセットに付ける印を更新する（SyncAfterInput() から毎周期呼ぶ） */
void SyncCsmSet();

}  // namespace AppUi
