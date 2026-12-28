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
    SdCard,
};

/**
 * @brief CSM データのセットの位置
 * @details 0 は None（フレーズの登録がない）。1 以上は csm フォルダの .syx を名前順に数えた位置
 */
constexpr uint16_t kCsmSetNone = 0;

/** @brief 登録済みのフレーズに、SysEx で登録か消去をした分があることを表す位置 */
constexpr uint16_t kCsmSetSysEx = 0xffff;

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

/**
 * @brief ファイルの読み込みを始める
 * @details USB からの転送を破棄し、登録済みのフレーズをすべて消去する。true を返したら、
 *          CsmBankEndFileLoad() を呼ぶまで USB からの登録と消去は拒否される
 * @return 発音中のフレーズを時間内に回収できなければ false。この場合も登録は空になる
 */
bool CsmBankBeginFileLoad();

/** @brief 読み込みを終える。set は読み込んだファイルの位置。kCsmSetNone なら、読み込んだ分をすべて消去する */
void CsmBankEndFileLoad(uint16_t set);

/** @brief 使用中のセットの位置。ファイルを読み込んだ後に SysEx で変えていれば kCsmSetSysEx */
uint16_t CsmBankCurrentSet();
