//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#pragma once

#include <cstddef>

namespace Platform {

/** @brief C++ のヒープ（new / malloc）の使用状況 */
struct CppHeapInfo {
    size_t total;   ///< ヒープに使える領域のバイト数。静的な変数の後ろから、RAM の終わりまで
    size_t unused;  ///< そのうち、まだ一度も使っていないバイト数。解放された分は含まない
};

/**
 * @brief C++ のヒープの使用状況を調べる
 * @details FreeRTOS のヒープ（xPortGetFreeHeapSize()）とは別の領域である。
 *          Core0 のタスクから呼ぶ。Core1 が起動後に new / malloc を使わないことを前提にしている
 */
CppHeapInfo GetCppHeapInfo();

}  // namespace Platform
