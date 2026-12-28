//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#pragma once

#include <cstdint>
#include "csm/CsmPhrase.h"

/**
 * @brief CSM Start/Stop イベントの送信先インターフェース
 * @details CsmVoice はこのインターフェース越しにのみ CsmFrameTask への
 *          Start/Stop 通知を行う。実体（csm_ipc 経由の実装）は app 層が持つ。
 *          FrameTick は FM /IRQ ISR からの低レイテンシ経路のため対象外
 *          （design_csm_frame.md、CsmVoice::IrqTickThunk 参照）。
 */
class ICsmEventSink {
public:
    virtual ~ICsmEventSink() = default;

    /**
     * @brief CSM再生開始をCsmFrameTaskへ依頼
     * @param phrase 再生データ。再生が終わるまで参照されるので、寿命は呼び出し側が保証する
     * @param pitch  声の高さの補正
     */
    virtual void SignalCsmStart(const CsmPhrase& phrase, int note, int32_t program, int volume,
                                uint8_t lr, const CsmPitchAdjust& pitch) = 0;

    /**
     * @brief CSM再生停止をCsmFrameTaskへ依頼
     */
    virtual void SignalCsmStop() = 0;
};
