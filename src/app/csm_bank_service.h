//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#pragma once

#include <cstdint>

#include "csm/CsmSysExReceiver.h"

/** @brief CSM の SysEx の送り元 */
enum class CsmBankSource : uint8_t {
    UsbMidi,
};

/**
 * @brief CSM ユーザーバンクを初期化する
 * @details スケジューラの開始前に 1 回呼ぶ
 */
bool CsmBankInitialize();

/**
 * @brief CSM の SysEx を 1 つ処理する
 * @param source  送り元
 * @param cmd     コマンド番号
 * @param payload cmd の次のバイトから sum まで
 * @param len     payload のバイト数
 * @param status  [out] 戻り値が true のときの結果
 * @return true:送り元へ結果を返す
 * @details Core0 のタスクから呼ぶ。消去では、発音中のフレーズを止めて回収するまで待つ
 */
bool CsmBankHandleSysEx(CsmBankSource source, uint8_t cmd, const uint8_t* payload, uint16_t len,
                        CsmSysExStatus& status);
