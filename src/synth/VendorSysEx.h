//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

/**
 * @brief 独自拡張 SysEx（F0 7D 46 4D <cmd> <payload...> <sum> F7）のうち、CSM と音色で共通の書式
 */
namespace VendorSysEx {

/** @brief 先頭の F0 とヘッダ（7D 46 4D）のバイト数。この次が cmd */
constexpr int kCommandPos = 4;

/** @brief cmd から sum までの合計の下位 7bit が 0 か。payload と len は sum を含む */
inline bool IsChecksumValid(uint8_t cmd, const uint8_t* payload, uint16_t len) {
    uint32_t sum = cmd;
    for (uint16_t i = 0; i < len; ++i) {
        sum += payload[i];
    }
    return len > 0 && (sum & 0x7f) == 0;
}

/**
 * @brief 送信するメッセージを、ヘッダ、cmd、payload、sum、F7 の順に組み立てる
 * @tparam N メッセージ全体のバイト数。書き込む数と一致させること
 */
template <size_t N>
class Writer {
public:
    explicit Writer(uint8_t cmd) : message_{0xf0, 0x7d, 0x46, 0x4d, cmd} {}

    void PutU7(uint8_t v) { message_[pos_++] = v & 0x7f; }
    void PutU14(uint16_t v) {
        PutU7(static_cast<uint8_t>(v >> 7));
        PutU7(static_cast<uint8_t>(v));
    }

    /** @brief sum と F7 を付けて返す */
    std::array<uint8_t, N> Finish() {
        uint32_t sum = 0;
        for (int i = kCommandPos; i < pos_; ++i) {
            sum += message_[i];
        }
        message_[pos_++] = (0x80 - (sum & 0x7f)) & 0x7f;
        message_[pos_]   = 0xf7;
        return message_;
    }

private:
    std::array<uint8_t, N> message_;
    int                    pos_ = kCommandPos + 1;
};

}  // namespace VendorSysEx
