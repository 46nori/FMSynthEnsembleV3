//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#pragma once

#include "ff.h"

namespace Platform {

/**
 * @brief SDカード抜去等でFatFsがハードウェアと通信できない状態を示すエラーか
 * @details hw_config.cにCard Detectピンの配線がなく能動検知ができないため、実際に
 *          I/Oが失敗した時点でこれを調べ、リアクティブに再マウントを試みる。
 */
inline bool IndicatesCardNotReady(FRESULT fr) {
    return fr == FR_DISK_ERR || fr == FR_NOT_READY;
}

}  // namespace Platform
