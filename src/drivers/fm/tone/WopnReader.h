//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#pragma once

#include <cstdint>

#include "FmTone.h"

/**
 * @brief WOPN version 2 のバンクファイルを 1 バイトずつ解釈する
 * @details メロディバンクの空でない音色を順に返す。打楽器バンクは読まない。
 *          バンク番号の 2 バイトは解釈せず、そのまま返す
 */
class WopnReader {
public:
    /** @brief アドレスを覚えておくメロディバンク数。超えたバンクは読み飛ばす */
    static constexpr int kMaxBanks = 128;

    struct Instrument {
        uint16_t bank_index;  // ファイル内のメロディバンクの順番
        uint8_t  msb;
        uint8_t  lsb;
        uint8_t  number;      // バンク内の音色番号 0-127
        FmTone   tone;
    };

    enum class Result : uint8_t {
        Continue,    // 続きが必要（読み終えた後は何もしない）
        Instrument,  // instrument() が有効
        Error,       // 対応していない形式
    };

    void Reset();
    Result Push(uint8_t byte);

    /** @brief Push() が Instrument を返した直後の音色 */
    const Instrument& instrument() const { return instrument_; }

    /** @brief メロディの音色をすべて読み終えたか */
    bool Done() const { return state_ == State::Done; }

    /** @brief kMaxBanks を超えて読み飛ばすメロディバンク数 */
    int SkippedBanks() const { return mel_banks_ > kMaxBanks ? mel_banks_ - kMaxBanks : 0; }

private:
    enum class State : uint8_t { Header, BankMeta, Instruments, Done, Error };

    static constexpr int kHeaderSize = 18;
    static constexpr int kMetaSize   = 34;
    static constexpr int kRecordSize = 69;

    Result ParseHeader();
    Result ParseRecord();

    State    state_ = State::Header;
    uint8_t  buffer_[kRecordSize] = {0};
    int      filled_ = 0;
    uint32_t index_ = 0;       // 読んでいるバンク定義または音色の番号
    int      mel_banks_ = 0;
    int      perc_banks_ = 0;
    uint8_t  address_[kMaxBanks][2] = {{0}};  // msb, lsb
    Instrument instrument_{};
};

/**
 * @brief WOPN の音色 1 件のうち、位置 32-64 の 33 バイトを FmTone にする
 * @details tl_trim は 0 にする
 */
FmTone DecodeWopnTone(const uint8_t* data);
