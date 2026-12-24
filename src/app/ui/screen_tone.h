//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#pragma once

class MenuScreen;

namespace AppUi {

/**
 * @brief 音色セットの選択画面を作る
 * @details 先頭はAuto（GM/XG/GSのリセットに従ってROMの音色セットが切り替わる）で、今のROMの音色セットを添える。
 *          続けてROMの音色セット（GM、XG、GS）を並べ、固定して使う。ROMに登録がないものは選べない項目にする。
 *          続けてtoneフォルダの.wopnを名前順に並べる（LoadToneFiles()）。
 *          SDカード非対応のビルドではAutoとROMの音色セットだけになる
 */
MenuScreen* BuildToneSetScreen();

/**
 * @brief toneフォルダの.wopnを走査し、選択画面に並べる
 * @details 画面の構築時と、SDカードを読み直したときに呼ぶ。すでに並べていれば何もしない。
 *          SDカード非対応のビルドでは何もしない
 */
void LoadToneFiles();

/** @brief 使用中の音色セットの印を、SmfPlayerTaskが持つ現在値に合わせる */
void SyncToneSet();

}  // namespace AppUi
