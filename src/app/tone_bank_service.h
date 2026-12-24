//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#pragma once

#include <cstdint>

#include "tone/ToneSysExReceiver.h"

/**
 * @brief 使用中の音色セットの管理と、ToneBank に書き込むタスクどうしの排他
 * @details 詳細は design_tone_bank.md 参照
 */

/** @brief 使用中の音色セットが SysEx で受け取ったものであることを表す位置 */
constexpr uint16_t kToneSetSysEx = 0xffff;

/** @brief スケジューラの開始前に 1 回呼ぶ */
bool ToneBankServiceInitialize();

/** @brief 使用中の音色セット。0 は内蔵、1 以上は tone フォルダ内の位置か kToneSetSysEx */
uint16_t ToneBankCurrentSet();

/**
 * @brief 音色セットの切り替えを始める
 * @details SysEx の転送を破棄し、読み込み済みの音色を捨てる。true を返したら、
 *          ToneBankEndFileLoad() を呼ぶまで SysEx は ToneBank に触れない
 * @return 音源エンジンが応答しなければ false
 */
bool ToneBankBeginFileLoad();

/** @brief 切り替えを終える。set は切り替えた後の位置で、内蔵か失敗は 0 */
void ToneBankEndFileLoad(uint16_t set);

/**
 * @brief 音色の SysEx を 1 つ処理する
 * @return true:送り元へ status を返す
 * @details Core0 のタスクから呼ぶ。読み込み済みの音色を捨てる場合は、完了するまで待つ
 */
bool ToneBankHandleSysEx(uint8_t cmd, const uint8_t* payload, uint16_t len, ToneSysExStatus& status);
