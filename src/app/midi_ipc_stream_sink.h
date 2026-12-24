//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#pragma once

#include <cstdint>

#include "pico/time.h"

#include "MidiStreamAssembler.h"
#include "config.h"
#include "midi_ipc.h"

#if BUILD_I2C_DISPLAY
#include "info_screen_task.h"
#endif

/**
 * @brief MidiStreamAssembler が確定したイベントを MIDI IPC キューへ送る sink
 * @details USB MIDI 受信と SMF 再生で共通。ベンダー拡張 SysEx は既定では無視する。
 */
class MidiIpcStreamSink : public IMidiStreamSink {
public:
    void OnMidiEvent(const MidiEvent& event) override {
        MidiEvent evt = event;
        evt.timestamp_us = static_cast<uint32_t>(time_us_64());
        (void)MidiIpcSendMidiEvent(evt);
#if BUILD_I2C_DISPLAY
        InfoScreen::NotifyPlay();
#endif
    }

    void OnProfileReset(MidiProfile profile) override {
        MidiControlEvent ctl{};
        ctl.type = MidiControlType::Reset;
        ctl.profile = static_cast<uint8_t>(profile);
        (void)MidiIpcSendMidiControl(ctl);
    }

    void OnVendorSysEx(uint8_t /*cmd*/, const uint8_t* /*payload*/, uint16_t /*len*/) override {}
};
