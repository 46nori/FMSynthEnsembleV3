//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#pragma once

#include <cstdint>

#include "MidiStreamAssembler.h"
#include "csm/CsmSysExReceiver.h"

/**
 * @brief .syx のバイト列から CSM_BEGIN と CSM_DATA を取り出して登録し、成否を判定する
 * @details ほかのメッセージは無視する。ファイルの読み方と排他には関わらない。
 *          ファイルの形式は spec_csm_sysex.md、エラーの扱いは design_csm_user_bank.md 参照
 */
class CsmSetReader : private IMidiStreamSink {
public:
    /**
     * @brief CSM の SysEx を 1 つ処理する関数
     * @return true:status に結果を入れた
     */
    using Handler = bool (*)(void* context, uint8_t cmd, const uint8_t* payload, uint16_t len,
                             CsmSysExStatus& status);

    CsmSetReader(Handler handler, void* context) : handler_(handler), context_(context) {}

    /** @brief 1 バイト渡す。false なら内容に誤りがあり、続きを読む必要はない */
    bool PushByte(uint8_t value);

    /**
     * @brief ファイルの終わりまで読んだ後（PushByte() が false を返した場合を含む）に 1 回呼ぶ
     * @return 失敗の理由。成功なら nullptr
     */
    const char* Finish();

    int registered() const { return registered_; }
    /** @brief 容量・登録数の不足か、キー範囲の重なりで飛ばしたフレーズの数 */
    int skipped() const { return skipped_; }

private:
    enum class State : uint8_t {
        Idle,      // フレーズの境目
        Loading,   // CSM_BEGIN を受け付け、CSM_DATA を待っている
        Skipping,  // 飛ばすフレーズの CSM_DATA を読み捨てている
    };

    void OnMidiEvent(const MidiEvent& /*event*/) override {}
    void OnProfileReset(MidiProfile /*profile*/) override {}
    void OnVendorSysEx(uint8_t cmd, const uint8_t* payload, uint16_t len) override;

    void handleBegin(const CsmSysExStatus& status);

    Handler             handler_;
    void*               context_;
    MidiStreamAssembler assembler_{*this};
    State               state_      = State::Idle;
    bool                in_sysex_   = false;
    const char*         error_      = nullptr;
    int                 registered_ = 0;
    int                 skipped_    = 0;
};
