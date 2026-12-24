//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#include "MidiStreamAssembler.h"

#include "MidiController.h"
#include "MidiParser.h"
#include "MidiSysEx.h"

void MidiStreamAssembler::ResetSysEx() {
    inSysEx_ = false;
    sysExOverflow_ = false;
    sysExLength_ = 0;
}

void MidiStreamAssembler::HandleCompleteSysEx() {
    if (sysExLength_ == 0 || sysExOverflow_) {
        return;
    }

    const MidiSysExKind kind = MidiSysEx::Classify(sysEx_, sysExLength_);
    switch (kind) {
    case MidiSysExKind::GmReset:
    case MidiSysExKind::XgReset:
    case MidiSysExKind::GsReset:
        sink_.OnProfileReset(MidiSysEx::ProfileOf(kind));
        break;
    case MidiSysExKind::Vendor: {
        // Classify() がヘッダ・cmd・終端 F7 の存在を確認済み
        constexpr uint16_t kPayloadOffset = MidiSysEx::kVendorHeaderLength + 1;
        sink_.OnVendorSysEx(sysEx_[MidiSysEx::kVendorHeaderLength], &sysEx_[kPayloadOffset],
                            static_cast<uint16_t>(sysExLength_ - kPayloadOffset - 1));
        break;
    }
    case MidiSysExKind::Drop:
        break;
    }
}

void MidiStreamAssembler::EnqueueEventIfNeeded(const uint8_t* raw, uint8_t len) {
    MidiEvent evt{};
    if (!MidiParser::TryParseEvent(raw, len, evt)) {
        return;
    }
    if (!IsSupportedMidiEvent(evt)) {
        return;
    }
    sink_.OnMidiEvent(evt);
}

void MidiStreamAssembler::HandleDataByte(uint8_t value) {
    if (runningStatus_ == 0 || expectedLength_ < 2) {
        return;
    }

    msg_[msgLength_++] = value;
    if (msgLength_ < expectedLength_) {
        return;
    }

    EnqueueEventIfNeeded(msg_, expectedLength_);

    // Keep running status for the next data bytes.
    msg_[0] = runningStatus_;
    msgLength_ = 1;
}

void MidiStreamAssembler::HandleStatusByte(uint8_t status) {
    if (MidiParser::IsRealtimeStatus(status)) {
        return;
    }

    if (status == 0xf0) {
        inSysEx_ = true;
        sysExOverflow_ = false;
        sysExLength_ = 0;
        sysEx_[sysExLength_++] = status;
        runningStatus_ = 0;
        msgLength_ = 0;
        expectedLength_ = 0;
        return;
    }

    if (status >= 0xf0) {
        runningStatus_ = 0;
        msgLength_ = 0;
        expectedLength_ = 0;
        return;
    }

    runningStatus_ = status;
    expectedLength_ = MidiParser::MessageSizeForStatus(status);
    msg_[0] = status;
    msgLength_ = 1;
}

void MidiStreamAssembler::PushByte(uint8_t value) {
    // System Reset (0xFF) はGM/XG/GSリセットSysExと同じくシンセ全体をリセットする。
    // 受信側も電源投入直後の状態に戻すため、Running StatusとSysEx受信状態を破棄する。
    if (value == 0xff) {
        ResetSysEx();
        runningStatus_ = 0;
        msgLength_ = 0;
        expectedLength_ = 0;
        sink_.OnProfileReset(MidiProfile::None);
        return;
    }

    // Realtime messageはSysEx中でも独立に挿入され得るため、
    // SysExバッファには積まずここで破棄する。
    if ((value & 0x80) && MidiParser::IsRealtimeStatus(value)) {
        return;
    }

    if (inSysEx_) {
        // MIDI 1.0 仕様: SysEx 受信中に非リアルタイムステータス (0x80–0xF6) が来た場合、
        // SysEx を暗黙終了させ、受信バイトを新規メッセージの先頭として処理する。
        if ((value & 0x80) && value != 0xf7) {
            ResetSysEx();
            HandleStatusByte(value);
            return;
        }
        if (sysExLength_ < kMaxSysExLength) {
            sysEx_[sysExLength_++] = value;
        } else {
            sysExOverflow_ = true;
        }

        if (value == 0xf7) {
            HandleCompleteSysEx();
            ResetSysEx();
        }
        return;
    }

    if (value & 0x80) {
        HandleStatusByte(value);
    } else {
        HandleDataByte(value);
    }
}
