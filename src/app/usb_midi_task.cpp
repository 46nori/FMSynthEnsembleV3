//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#include "usb_midi_task.h"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include "FreeRTOS.h"
#include "task.h"
#include "midi_ipc_stream_sink.h"
#include "tusb.h"
#include "config.h"
#include "debugger.h"
#include "MidiStreamAssembler.h"
#include "tone_bank_service.h"

#if ENABLE_CSM
#include "csm_bank_service.h"
#endif

namespace {

#if ENABLE_CSM
constexpr size_t kMaxStatusLength = std::max<size_t>(kCsmStatusMessageLength, kToneStatusMessageLength);
#else
constexpr size_t kMaxStatusLength = kToneStatusMessageLength;
#endif

/**
 * @brief CSM_STATUS と TONE_STATUS を USB MIDI でホストへ送る
 * @details 送信バッファに入りきらなかった残りは Pump() で続きを送る。
 *          送り終わる前に次の結果が来たら、新しいほうを捨てる（受信処理を待たせない）。
 */
class StatusSender {
public:
    template <size_t N>
    void Send(const std::array<uint8_t, N>& message) {
        static_assert(N <= kMaxStatusLength);
        Pump();
        if (pos_ < length_) {
            return;
        }
        std::copy(message.begin(), message.end(), message_.begin());
        length_ = N;
        pos_    = 0;
        Pump();
    }

    void Pump() {
        if (pos_ >= length_) {
            return;
        }
        if (!tud_mounted()) {
            pos_ = length_;  // 切断で途中までの送信が失われるので、続きは送らない
            return;
        }
        pos_ += tud_midi_n_stream_write(0, 0, &message_[pos_], length_ - pos_);
    }

private:
    std::array<uint8_t, kMaxStatusLength> message_{};
    size_t                                length_ = 0;
    size_t                                pos_    = 0;
};

/** @brief USB MIDI 用の sink。独自拡張 SysEx で CSM ユーザーバンクと音色セットを操作する */
class UsbMidiStreamSink : public MidiIpcStreamSink {
public:
    void OnVendorSysEx(uint8_t cmd, const uint8_t* payload, uint16_t len) override {
        ToneSysExStatus tone_status{};
        if (ToneBankHandleSysEx(cmd, payload, len, tone_status)) {
            sender_.Send(EncodeToneStatus(tone_status));
        }
#if ENABLE_CSM
        CsmSysExStatus csm_status{};
        if (CsmBankHandleSysEx(CsmBankSource::UsbMidi, cmd, payload, len, csm_status)) {
            sender_.Send(EncodeCsmStatus(csm_status));
        }
#endif
    }

    void Pump() { sender_.Pump(); }

private:
    StatusSender sender_;
};

}  // namespace

void UsbMidiTask(void* /*param*/) {
    static UsbMidiStreamSink sink;
    static MidiStreamAssembler assembler(sink);
    Debugger::gMidiMode = true;         // MIDI処理を有効化

    for (;;) {
#if USB_MIDI_IRQ_DRIVEN
        // FreeRTOS OSAL時はUSBイベントを最大1ms待機してから処理へ進む。
        // OPT_OS_PICO時の従来動作は下の tud_task() 側で維持する。
        tud_task_ext(1, false);
#else
        tud_task();
#endif
        sink.Pump();
        if (!Debugger::gMidiMode) {
            // 受信を止めている間のデータは捨てる。溜めておくと、戻したときに古い演奏が鳴る
            uint8_t discarded[32];
            while (tud_midi_n_stream_read(0, 0, discarded, sizeof(discarded)) > 0) {
            }
            vTaskDelay(pdMS_TO_TICKS(1));
            continue;
        }

        if (tud_midi_n_available(0, 0)) {
            uint8_t buffer[32] = {0};
            const int len = tud_midi_n_stream_read(0, 0, buffer, sizeof(buffer));
            if (len > 0) {
                for (int i = 0; i < len; ++i) {
                    assembler.PushByte(buffer[i]);
                }
            }
            // データが残っていれば次のループで即処理
        } else {
#if USB_MIDI_IRQ_DRIVEN
            // IRQ駆動モードでは tud_task_ext() が待機済みなので追加の譲渡は不要
#else
            // RXFIFOが空なので BLOCKED 状態に入り、低優先度タスクが CPU を得られるようにする。
            // taskYIELD() は同優先度以上にしか譲渡しないため MidiPanelTask がタスクスタベーションする。
            vTaskDelay(pdMS_TO_TICKS(1));
#endif
        }
    }
}
