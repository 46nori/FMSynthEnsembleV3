//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#pragma once

#include <array>
#include <cstdint>

#include "CsmUserBank.h"

static_assert(CSM_USER_TRANSFER_TIMEOUT_MS >= 100, "CSM_USER_TRANSFER_TIMEOUT_MS must be 100 or more.");

/** @brief CSM_STATUS の result */
enum class CsmSysExResult : uint8_t {
    Accepted       = 0,
    Registered     = 1,
    BadVersion     = 2,
    OutOfRange     = 3,
    KeyOverlap     = 4,
    NoBlock        = 5,
    TableFull      = 6,
    BadBlock       = 7,
    BadChecksum    = 8,
    ReclaimTimeout = 9,
    Busy           = 10,
};

/** @brief CSM_STATUS の内容 */
struct CsmSysExStatus {
    CsmSysExResult result;
    uint8_t        command;
    uint16_t       next_block;
    uint16_t       free_blocks;
    uint16_t       total_blocks;
    uint16_t       phrases;
    uint16_t       max_phrases;
};

/** CSM_STATUS の全長（F0 から F7 まで） */
constexpr int kCsmStatusMessageLength = 19;

/** @brief CSM_STATUS のバイト列を作る */
std::array<uint8_t, kCsmStatusMessageLength> EncodeCsmStatus(const CsmSysExStatus& status);

/**
 * @brief CSM の SysEx を解釈し、ユーザーバンクへ登録・消去する
 * @details 送り元の種類と、結果の返し方には関わらない。メッセージの形式は spec_csm_sysex.md 参照。
 *          1 度に 1 つのタスクから呼ぶ。
 */
class CsmSysExReceiver {
public:
    enum class Action : uint8_t {
        None,       // 返す結果はない
        Reply,      // 結果を送り元へ返す
        WaitErase,  // FinishErase() が true を返すまで待つ
    };

    explicit CsmSysExReceiver(CsmUserBank& bank) : bank_(bank) {}

    /**
     * @brief SysEx を 1 つ処理する
     * @param source  送り元の識別子
     * @param cmd     コマンド番号
     * @param payload cmd の次のバイトから sum まで
     * @param len     payload のバイト数
     * @param now_ms  現在時刻 (ms)
     * @param status  [out] 戻り値が Reply のときの結果
     */
    Action Handle(uint8_t source, uint8_t cmd, const uint8_t* payload, uint16_t len, uint32_t now_ms,
                  CsmSysExStatus& status);

    /**
     * @brief 消去したフレーズの回収を試みる
     * @param timed_out true:これ以上待たない
     * @param status    [out] 戻り値が true のときの結果
     * @return true:消去の処理を終えた
     */
    bool FinishErase(bool timed_out, CsmSysExStatus& status);

private:
    CsmSysExResult handleBegin(const uint8_t* payload, uint16_t len);
    Action         handleData(const uint8_t* payload, uint16_t len, CsmSysExResult& result);
    CsmSysExResult handleErase(const uint8_t* payload, uint16_t len);

    bool           isBusyFor(uint8_t source, uint32_t now_ms) const;
    void           abortTransfer();
    CsmSysExStatus makeStatus(CsmSysExResult result, uint8_t cmd) const;

    CsmUserBank& bank_;

    // 受信中の転送
    bool     receiving_       = false;
    uint8_t  source_          = 0;
    uint32_t last_ms_         = 0;  // 最後に転送を受け取った時刻
    uint8_t  csm_n_           = 0;
    uint16_t next_block_      = 0;
    uint16_t frames_left_     = 0;

    bool erasing_ = false;  // FinishErase() を待っている
};
