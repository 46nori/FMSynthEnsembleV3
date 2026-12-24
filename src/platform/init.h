//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#pragma once

#include <array>
#include <cstdint>
#include <memory>

#include "OpnBase.h"
#include "build_config.h"
#include "module_info.h"

/**
 * @brief RaspberryPi Pico/Pico2 プラットフォーム初期化
 * @details GPIO・FM LSI・USBデバイス・ストレージなどのプラットフォーム全体を初期化する
 */
namespace Platform {

enum class Error {
    None = 0,
    BusInitFailed,
    NoModuleFound,
};

/**
 * @brief FM システム全体を保持する構造体
 * @details fm_bus_t の寿命を保証するためヒープ確保し unique_ptr で返す。
 */
struct FmSystem {
    fm_bus_t bus;
    std::array<fm_device_t, 4> devices{};
    std::array<std::unique_ptr<OpnBase>, 4> module_ptr{};
    std::array<OpnBase*, 4> modules{};
    ModuleInfoTable module_info{};  ///< Dock ごとのモジュール情報（app からはこちらを参照する）
};

/**
 * @brief プラットフォーム全体の初期化
 * @details
 *   - stdio (UART + USB) の初期化
 *   - GPIO 初期化・FM LSI リセット
 *   - NJU72343 ボリュームコントローラ (PIO1) 初期化
 *   - SD カード (SPI0) 初期化・マウント（BUILD_SD_CARD 時）
 *   - ディスプレイ用 I2C バス (I2C0) 初期化（BUILD_I2C_DISPLAY 時）
 *   - TinyUSB MIDI デバイス初期化
 */
void Initialize();

/**
 * @brief FM 音源モジュールの検出・バス初期化・インスタンス生成を行う
 * @param out_error 失敗時のエラー種別を書き込む (nullptr可)
 * @return 初期化済みの FmSystem (unique_ptr)
 * @note 失敗時は nullptr を返す
 */
std::unique_ptr<FmSystem> SetupFmModules(Error* out_error = nullptr);

#if BUILD_SD_CARD
/**
 * @brief SDカードの再マウントを試みる（カード抜去後の復帰用）
 * @details 呼び出しはSmfPlayerTaskに一元化する（他タスクから直接呼ばない）。
 * @return 成功すればtrue
 */
bool RemountSdCard();

/**
 * @brief SDカードが応答するかを確かめ、応答しなければ再マウントする
 * @details マウント済みのルートを開くf_opendir()はカードを読まずに成功するので、抜去や
 *          挿し直しをその結果では検知できない。走査の前にこれを呼ぶ。
 *          SmfPlayerTaskだけが呼ぶ。
 * @return カードを使える状態ならtrue
 */
bool EnsureSdCardReady();
#endif

}  // namespace Platform
