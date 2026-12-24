//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#include "ToneSysExReceiver.h"

#include <algorithm>

namespace {

constexpr uint8_t kFormatVersion = 1;

// payload の長さ（sum を含む）
constexpr uint16_t kBeginLength = 5;
constexpr uint16_t kEraseLength = 1;
constexpr uint16_t kQueryLength = 1;
constexpr uint16_t kDataHeader  = 2;  // ブロック番号

/** @brief cmd から sum までの合計の下位 7bit が 0 か */
bool IsChecksumValid(uint8_t cmd, const uint8_t* payload, uint16_t len) {
    uint32_t sum = cmd;
    for (uint16_t i = 0; i < len; ++i) {
        sum += payload[i];
    }
    return len > 0 && (sum & 0x7f) == 0;
}

}  // namespace

std::array<uint8_t, kToneStatusMessageLength> EncodeToneStatus(const ToneSysExStatus& status) {
    std::array<uint8_t, kToneStatusMessageLength> m{
        0xf0, 0x7d, 0x46, 0x4d, kToneCmdStatus, static_cast<uint8_t>(status.result), status.command};
    int        pos    = 7;
    const auto putU14 = [&](uint16_t v) {
        m[pos++] = (v >> 7) & 0x7f;
        m[pos++] = v & 0x7f;
    };
    putU14(status.next_block);
    m[pos++] = static_cast<uint8_t>(status.source);
    putU14(status.tones);
    putU14(status.max_tones);
    putU14(status.banks);
    putU14(status.max_banks);
    putU14(status.skipped_banks);
    putU14(status.skipped_tones);

    uint32_t sum = 0;
    for (int i = 4; i < pos; ++i) {
        sum += m[i];
    }
    m[pos++] = (0x80 - (sum & 0x7f)) & 0x7f;
    m[pos]   = 0xf7;
    return m;
}

ToneSysExStatus ToneSysExReceiver::makeStatus(ToneSysExResult result, uint8_t cmd,
                                              bool file_loading) const {
    ToneSysExStatus status{};
    status.result     = result;
    status.command    = cmd;
    status.next_block = receiving_ ? next_block_ : 0;
    status.source     = ToneSource::Builtin;
    status.max_tones  = TONE_BANK_TONE_MAX;
    status.max_banks  = TONE_BANK_MAX;
    // 受信中の件数は途中経過なので返さない。ファイルの読み込み中は、別のタスクが書き換えている
    if (!file_loading && !receiving_) {
        const ToneBank::LoadSummary& summary = bank_.summary();
        status.tones         = static_cast<uint16_t>(summary.tones);
        status.banks         = static_cast<uint16_t>(summary.banks);
        status.skipped_banks = static_cast<uint16_t>(std::min(summary.skipped_banks, 0x3fff));
        status.skipped_tones = static_cast<uint16_t>(std::min(summary.skipped_tones, 0x3fff));
    }
    return status;
}

void ToneSysExReceiver::Abort() {
    if (receiving_) {
        bank_.AbortLoad();
        receiving_ = false;
    }
}

bool ToneSysExReceiver::Handle(uint8_t cmd, const uint8_t* payload, uint16_t len, bool file_loading,
                               ToneSysExStatus& status) {
    if (cmd != kToneCmdBegin && cmd != kToneCmdData && cmd != kToneCmdErase && cmd != kToneCmdQuery) {
        return false;
    }
    if (cmd == kToneCmdData && !receiving_) {
        return false;  // 拒否か中断した転送の続き
    }

    const auto reply = [&](ToneSysExResult result) {
        status = makeStatus(result, cmd, file_loading);
        return true;
    };

    if (!IsChecksumValid(cmd, payload, len)) {
        if (cmd == kToneCmdData) {
            Abort();
        }
        return reply(ToneSysExResult::BadChecksum);
    }

    if (cmd == kToneCmdData) {
        ToneSysExResult result{};
        return handleData(payload, len, result) && reply(result);
    }
    if (cmd == kToneCmdQuery) {
        return reply(len == kQueryLength ? ToneSysExResult::Accepted : ToneSysExResult::OutOfRange);
    }
    if (file_loading) {
        return reply(ToneSysExResult::Busy);
    }

    // 拒否する場合も捨てる。残すと、拒否した転送の TONE_DATA が途中の転送に混ざる
    Abort();
    if (cmd == kToneCmdBegin) {
        return reply(handleBegin(payload, len));
    }
    if (len != kEraseLength) {
        return reply(ToneSysExResult::OutOfRange);
    }
    if (bank_.Loaded() && !unload_()) {
        return reply(ToneSysExResult::Busy);
    }
    return reply(ToneSysExResult::Accepted);
}

ToneSysExResult ToneSysExReceiver::handleBegin(const uint8_t* payload, uint16_t len) {
    if (len != kBeginLength) {
        return ToneSysExResult::OutOfRange;
    }
    if (payload[0] != kFormatVersion) {
        return ToneSysExResult::BadVersion;
    }
    const uint32_t size = (static_cast<uint32_t>(payload[1]) << 14) |
                          (static_cast<uint32_t>(payload[2]) << 7) | payload[3];
    if (size == 0) {
        return ToneSysExResult::OutOfRange;
    }
    if ((bank_.Loaded() && !unload_()) || !bank_.BeginLoad()) {
        return ToneSysExResult::Busy;
    }
    receiving_  = true;
    next_block_ = 0;
    bytes_left_ = size;
    return ToneSysExResult::Accepted;
}

bool ToneSysExReceiver::handleData(const uint8_t* payload, uint16_t len, ToneSysExResult& result) {
    const uint32_t raw    = std::min<uint32_t>(bytes_left_, kToneBlockBytes);
    const uint32_t packed = raw + (raw + 6) / 7;
    if (len != kDataHeader + packed + 1 ||
        static_cast<uint16_t>((payload[0] << 7) | payload[1]) != next_block_) {
        Abort();
        result = ToneSysExResult::BadBlock;
        return true;
    }

    // 7 バイトごとに、最上位ビットを集めたバイトが先頭に付く
    const uint8_t* group = payload + kDataHeader;
    for (uint32_t done = 0; done < raw; done += 7, group += 8) {
        const uint32_t count = std::min<uint32_t>(raw - done, 7);
        for (uint32_t i = 0; i < count; ++i) {
            const uint8_t byte = static_cast<uint8_t>(group[1 + i] | (((group[0] >> i) & 1) << 7));
            if (!bank_.Feed(byte)) {
                Abort();
                result = ToneSysExResult::BadFormat;
                return true;
            }
        }
    }

    bytes_left_ -= raw;
    ++next_block_;
    if (bytes_left_ != 0) {
        return false;
    }
    receiving_ = false;
    result     = bank_.EndLoad() ? ToneSysExResult::Loaded : ToneSysExResult::BadFormat;
    return true;
}
