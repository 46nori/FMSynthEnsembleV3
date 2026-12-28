//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#include "heap_info.h"

#include <unistd.h>

#include <cstdint>

#include "hardware/sync.h"

// リンカスクリプトのシンボル。pico-sdk の _sbrk() が使う範囲と同じ
extern "C" char end;
extern "C" char __StackLimit;

namespace Platform {

CppHeapInfo GetCppHeapInfo() {
    // _sbrk(0) も内部の変数を書き戻すので、同じコアの malloc に割り込まれないようにする
    const uint32_t interrupts = save_and_disable_interrupts();
    const auto     used_end   = reinterpret_cast<uintptr_t>(sbrk(0));
    restore_interrupts(interrupts);

    const auto start = reinterpret_cast<uintptr_t>(&end);
    const auto limit = reinterpret_cast<uintptr_t>(&__StackLimit);
    return {limit - start, limit - used_end};
}

}  // namespace Platform
