//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#include "WopnReader.h"

#include <cstring>

namespace {
constexpr char kMagic[] = "WOPN2-B2NK";  // 終端の NUL を含めて 11 バイト
constexpr int  kToneDataOffset = 32;
}  // namespace

FmTone DecodeWopnTone(const uint8_t* data) {
    // 位置 32 からの並び: note offset(2, BE)、percussion key、FB/ALG、LFO 感度、オペレータ 7 バイト × 4
    FmTone tone{};
    int offset = static_cast<int16_t>((data[0] << 8) | data[1]);
    offset = offset < -128 ? -128 : (offset > 127 ? 127 : offset);
    tone.note_offset = static_cast<int8_t>(offset);
    const uint8_t* ops = data + 5;
    for (int param = 0; param < 7; ++param) {
        for (int op = 0; op < 4; ++op) {
            tone.regs[param * 4 + op] = ops[op * 7 + param];
        }
    }
    tone.regs[FM_TONE_REG_BYTES - 1] = data[3];
    return tone;
}

void WopnReader::Reset() {
    state_      = State::Header;
    filled_     = 0;
    index_      = 0;
    mel_banks_  = 0;
    perc_banks_ = 0;
}

WopnReader::Result WopnReader::Push(uint8_t byte) {
    if (state_ == State::Done) {
        return Result::Continue;
    }
    if (state_ == State::Error) {
        return Result::Error;
    }

    buffer_[filled_++] = byte;
    switch (state_) {
    case State::Header:
        return filled_ < kHeaderSize ? Result::Continue : ParseHeader();
    case State::BankMeta:
        if (filled_ < kMetaSize) {
            return Result::Continue;
        }
        filled_ = 0;
        if (index_ < kMaxBanks && static_cast<int>(index_) < mel_banks_) {
            address_[index_][0] = buffer_[33];
            address_[index_][1] = buffer_[32];
        }
        if (++index_ == static_cast<uint32_t>(mel_banks_ + perc_banks_)) {
            index_ = 0;
            state_ = State::Instruments;
        }
        return Result::Continue;
    default:
        return filled_ < kRecordSize ? Result::Continue : ParseRecord();
    }
}

WopnReader::Result WopnReader::ParseHeader() {
    filled_ = 0;
    const int version = buffer_[11] | (buffer_[12] << 8);
    mel_banks_  = (buffer_[13] << 8) | buffer_[14];
    perc_banks_ = (buffer_[15] << 8) | buffer_[16];
    if (std::memcmp(buffer_, kMagic, sizeof(kMagic)) != 0 || version != 2 || mel_banks_ == 0) {
        state_ = State::Error;
        return Result::Error;
    }
    state_ = State::BankMeta;
    return Result::Continue;
}

WopnReader::Result WopnReader::ParseRecord() {
    filled_ = 0;
    const uint32_t record = index_++;
    if (index_ == static_cast<uint32_t>(mel_banks_) * 128u) {
        state_ = State::Done;
    }

    const uint32_t bank = record / 128;
    // 発音時間（key on / key off）が両方 0 の音色は空
    const bool blank = (buffer_[65] | buffer_[66] | buffer_[67] | buffer_[68]) == 0;
    if (blank || bank >= kMaxBanks) {
        return Result::Continue;
    }
    instrument_.bank_index = static_cast<uint16_t>(bank);
    instrument_.msb        = address_[bank][0];
    instrument_.lsb        = address_[bank][1];
    instrument_.number     = static_cast<uint8_t>(record % 128);
    instrument_.tone       = DecodeWopnTone(buffer_ + kToneDataOffset);
    return Result::Instrument;
}
