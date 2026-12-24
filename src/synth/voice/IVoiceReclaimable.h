//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#pragma once

class Voice;

/**
 * @brief 回収する Voice の状態。VoiceAllocator は値の順に、全チャンネルを調べる
 */
enum class VoiceReclaimStage {
    Free,    // 未使用
    Hold,    // 離鍵済みで、Hold1 により保持中
    Active,  // 発音中
};

/**
 * @brief IVoiceReclaimable Interface
 * @details VoiceAllocatorからVoiceの回収を受け付けるインターフェース。
 *          voice/層に置くことで voice/ → channel/ の依存を排除する。
 */
class IVoiceReclaimable {
public:
    /**
     * @brief コンストラクタ
     */
    IVoiceReclaimable() = default;

    /**
     * @brief デストラクタ
     */
    virtual ~IVoiceReclaimable() = default;

    /**
     * @brief チャンネルに割り当てられたVoiceのうち、指定した状態のものを1つ手放す
     * @param stage 対象の状態。HoldとActiveでは最も古いVoiceの発音を止めて返す
     * @param mid   優先するmodule id（-1は指定なし）。Freeのときだけ使う
     * @param type  Voice Type true:CsmVoice, false:NoteVoice
     * @return 該当するVoiceがなければnullptr
     */
    virtual Voice* Reclaim(VoiceReclaimStage stage, int mid, bool type) = 0;

    /**
     * @brief 割り当てられたVoiceをすべて解放する
     */
    virtual void ReclaimAll() = 0;
};

struct IVoiceReclaimableInfo {
    int channel;
    IVoiceReclaimable* reclaim_target;
};
