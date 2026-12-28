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

// CSM の SysEx のコマンド番号
constexpr uint8_t kCsmCmdBegin  = 0x10;
constexpr uint8_t kCsmCmdData   = 0x11;
constexpr uint8_t kCsmCmdErase  = 0x12;
constexpr uint8_t kCsmCmdQuery  = 0x13;
constexpr uint8_t kCsmCmdStatus = 0x14;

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
     * @param status  [out] 戻り値が Reply のときの結果
     */
    Action Handle(uint8_t source, uint8_t cmd, const uint8_t* payload, uint16_t len,
                  CsmSysExStatus& status);

    /**
     * @brief 消去したフレーズの回収を試みる
     * @param timed_out true:これ以上待たない
     * @param status    [out] 戻り値が true のときの結果
     * @return true:消去の処理を終えた
     */
    bool FinishErase(bool timed_out, CsmSysExStatus& status);

    /**
     * @brief 登録と消去を 1 つの送り元に限り、登録済みのフレーズをすべて消去する
     * @details 受信中の転送は捨てる。EndExclusive() までの間、ほかの送り元の CSM_BEGIN と CSM_ERASE は
     *          Busy で拒否する。IsExclusiveReady() が true を返すまで待ってから登録する
     */
    void BeginExclusive(uint8_t source);

    /** @brief 消去したフレーズの回収を試みる。すべて回収し、ほかの送り元の消去も終わっていれば true */
    bool IsExclusiveReady();

    /** @brief 送り元の制限をやめる。受信中の転送は捨てる */
    void EndExclusive();

private:
    CsmSysExResult handleBegin(const uint8_t* payload, uint16_t len);
    Action         handleData(const uint8_t* payload, uint16_t len, CsmSysExResult& result);
    CsmSysExResult handleErase(const uint8_t* payload, uint16_t len);

    bool           isBusyFor(uint8_t source) const;
    void           abortTransfer();
    CsmSysExStatus makeStatus(CsmSysExResult result, uint8_t cmd) const;

    CsmUserBank& bank_;

    // 受信中の転送
    bool     receiving_   = false;
    uint8_t  source_      = 0;
    uint8_t  csm_n_       = 0;
    uint16_t next_block_  = 0;
    uint16_t frames_left_ = 0;

    bool erasing_ = false;  // FinishErase() を待っている

    bool    exclusive_        = false;
    uint8_t exclusive_source_ = 0;
};
