//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#pragma once

#include <cstdint>

#include "tone/ToneBank.h"
#include "tone/ToneSysExReceiver.h"

/**
 * @brief 使用中の音色セットの管理と、ToneBank に書き込むタスクどうしの排他
 * @details 詳細は design_tone_bank.md 参照
 */

/**
 * @brief 音色セットの位置
 * @details 0 は Auto（GM / XG / GS のリセットに従って ROM の音色セットが切り替わる）。
 *          kToneSetFirstRom から kToneSetRomCount 個は、固定する ROM の音色セット（ToneBank::RomSetId + 1。1 が GM、2 が XG、3 が GS）。
 *          kToneSetFirstFile 以上は tone フォルダの .wopn を名前順に数えた位置
 */
constexpr uint16_t kToneSetAuto      = 0;
constexpr uint16_t kToneSetFirstRom  = 1;
constexpr uint16_t kToneSetRomCount  = ToneBank::kRomSetCount;
constexpr uint16_t kToneSetFirstFile = kToneSetFirstRom + kToneSetRomCount;

/** @brief 使用中の音色セットが SysEx で受け取ったものであることを表す位置 */
constexpr uint16_t kToneSetSysEx = 0xffff;

/** @brief 音色セットの切り替えの結果を LCD のステータス行に出す。ディスプレイのないビルドでは何もしない */
void ToneBankNotify(const char* message);

/** @brief スケジューラの開始前に 1 回呼ぶ */
bool ToneBankServiceInitialize();

/**
 * @brief 使用中の音色セットの位置
 * @details 読み込んだ音色セットがあれば、その位置か kToneSetSysEx。なければ、ROM の音色セットを固定していればその位置、
 *          固定していなければ kToneSetAuto
 */
uint16_t ToneBankCurrentSet();

/**
 * @brief ROM の音色セットに切り替え、リセットで切り替わらないように固定する
 * @param id ROM の音色セット（ToneBank::RomSetId の値）
 * @param on_switch 切り替えると決まった後に呼ぶ。不要なら nullptr
 * @param context   on_switch に渡す値
 * @return 切り替えたら true。ROM に登録がない、または音源エンジンが応答しなければ false
 * @details 読み込んだ音色セットがあれば捨て、SysEx の転送は破棄する。FatFs は使わないので、どのタスクからも呼べる
 */
bool ToneBankSelectRomSet(uint8_t id, void (*on_switch)(void*), void* context);

/**
 * @brief ROM の音色セットの固定をやめ、GM / XG / GS のリセットに従って切り替わるようにする
 * @details 読み込んだ音色セットがあれば捨てる。ROM の音色セットは、最後に届いた GM / XG / GS のリセットの規格に合わせ直す
 *          （まだ届いていなければ GM）。
 *          引数と制約は ToneBankSelectRomSet() と同じ
 */
bool ToneBankSelectAuto(void (*on_switch)(void*), void* context);

/**
 * @brief 音色セットの切り替えを始める
 * @details SysEx の転送を破棄し、読み込み済みの音色を捨てる。true を返したら、
 *          ToneBankEndFileLoad() を呼ぶまで SysEx は ToneBank に触れない
 * @return 音源エンジンが応答しなければ false
 */
bool ToneBankBeginFileLoad();

/** @brief 切り替えを終える。set は読み込んだファイルの位置で、読み込んだ音色セットがない（ROM に戻る）か失敗は 0 */
void ToneBankEndFileLoad(uint16_t set);

/**
 * @brief 音色の SysEx を 1 つ処理する
 * @return true:送り元へ status を返す
 * @details Core0 のタスクから呼ぶ。読み込み済みの音色を捨てる場合は、完了するまで待つ
 */
bool ToneBankHandleSysEx(uint8_t cmd, const uint8_t* payload, uint16_t len, ToneSysExStatus& status);
