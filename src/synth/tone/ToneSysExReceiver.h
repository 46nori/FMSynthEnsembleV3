//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#pragma once

#include <array>
#include <cstdint>

#include "ToneBank.h"

/** @brief TONE_STATUS の result */
enum class ToneSysExResult : uint8_t {
    Accepted    = 0,
    Loaded      = 1,
    BadVersion  = 2,
    OutOfRange  = 3,
    BadBlock    = 7,
    BadChecksum = 8,
    Busy        = 10,
    BadFormat   = 11,
};

/** @brief TONE_STATUS の source（使用中の音色セット） */
enum class ToneSource : uint8_t {
    Builtin = 0,
    File    = 1,
    SysEx   = 2,
};

/** @brief TONE_STATUS の内容 */
struct ToneSysExStatus {
    ToneSysExResult result;
    uint8_t         command;
    uint16_t        next_block;
    ToneSource      source;  // 呼び出し側が入れる
    uint16_t        tones;
    uint16_t        max_tones;
    uint16_t        banks;
    uint16_t        max_banks;
    uint16_t        skipped_banks;
    uint16_t        skipped_tones;
};

/** TONE のコマンド番号 */
constexpr uint8_t kToneCmdBegin  = 0x20;
constexpr uint8_t kToneCmdData   = 0x21;
constexpr uint8_t kToneCmdErase  = 0x22;
constexpr uint8_t kToneCmdQuery  = 0x23;
constexpr uint8_t kToneCmdStatus = 0x24;

/** TONE_STATUS の全長（F0 から F7 まで） */
constexpr int kToneStatusMessageLength = 24;

/** @brief TONE_DATA の 1 ブロックが運ぶ WOPN のバイト数 */
constexpr int kToneBlockBytes = 210;

/** @brief TONE_STATUS のバイト列を作る */
std::array<uint8_t, kToneStatusMessageLength> EncodeToneStatus(const ToneSysExStatus& status);

/**
 * @brief 音色の SysEx を解釈し、受け取った WOPN を ToneBank に読み込む
 * @details 送り元と、結果の返し方には関わらない。メッセージの形式は spec_tone_sysex.md 参照。
 *          1 度に 1 つのタスクから呼ぶ。
 */
class ToneSysExReceiver {
public:
    /**
     * @brief 読み込み済みの音色を捨てる関数
     * @return 捨てられなければ false
     */
    using UnloadFn = bool (*)();

    ToneSysExReceiver(ToneBank& bank, UnloadFn unload) : bank_(bank), unload_(unload) {}

    /**
     * @brief SysEx を 1 つ処理する
     * @param cmd          コマンド番号
     * @param payload      cmd の次のバイトから sum まで
     * @param len          payload のバイト数
     * @param file_loading true:ファイルを読み込み中で、ToneBank に触れられない
     * @param status       [out] 戻り値が true のときの結果
     * @return true:送り元へ結果を返す
     */
    bool Handle(uint8_t cmd, const uint8_t* payload, uint16_t len, bool file_loading,
                ToneSysExStatus& status);

    /** @brief 受信中の転送を破棄する */
    void Abort();

private:
    ToneSysExResult handleBegin(const uint8_t* payload, uint16_t len);
    bool            handleData(const uint8_t* payload, uint16_t len, ToneSysExResult& result);
    ToneSysExStatus makeStatus(ToneSysExResult result, uint8_t cmd, bool file_loading) const;

    ToneBank& bank_;
    UnloadFn  unload_;

    bool     receiving_  = false;
    uint16_t next_block_ = 0;
    uint32_t bytes_left_ = 0;
};
