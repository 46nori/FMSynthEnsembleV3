//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#include "csm_set_reader.h"

namespace {

const char* ErrorText(CsmSysExResult result) {
    switch (result) {
    case CsmSysExResult::BadVersion:
        return "unsupported format version";
    case CsmSysExResult::OutOfRange:
        return "value out of range";
    case CsmSysExResult::BadBlock:
        return "bad block";
    case CsmSysExResult::BadChecksum:
        return "bad checksum";
    default:
        return "rejected";
    }
}

}  // namespace

bool CsmSetReader::PushByte(uint8_t value) {
    // SysEx の途中でファイルが終わったことを、Finish() で検出するために覚えておく
    if (value >= 0x80 && value < 0xf8) {
        in_sysex_ = (value == 0xf0);
    }
    assembler_.PushByte(value);
    return error_ == nullptr;
}

const char* CsmSetReader::Finish() {
    if (error_ == nullptr) {
        if (in_sysex_ || state_ == State::Loading) {
            error_ = "truncated";
        } else if (registered_ == 0) {
            error_ = "no phrases registered";
        }
    }
    return error_;
}

void CsmSetReader::OnVendorSysEx(uint8_t cmd, const uint8_t* payload, uint16_t len) {
    if (error_ != nullptr || (cmd != kCsmCmdBegin && cmd != kCsmCmdData)) {
        return;
    }
    if (cmd == kCsmCmdBegin && state_ == State::Loading) {
        error_ = "incomplete phrase";
        return;
    }
    if (cmd == kCsmCmdData) {
        if (state_ == State::Skipping) {
            return;
        }
        if (state_ == State::Idle) {
            error_ = "data without a phrase header";
            return;
        }
    }

    CsmSysExStatus status{};
    if (!handler_(context_, cmd, payload, len, status)) {
        return;  // 続きの CSM_DATA を待つ
    }
    if (cmd == kCsmCmdBegin) {
        handleBegin(status);
    } else if (status.result == CsmSysExResult::Registered) {
        ++registered_;
        state_ = State::Idle;
    } else {
        error_ = ErrorText(status.result);
    }
}

void CsmSetReader::handleBegin(const CsmSysExStatus& status) {
    switch (status.result) {
    case CsmSysExResult::Accepted:
        state_ = State::Loading;
        break;
    case CsmSysExResult::KeyOverlap:
    case CsmSysExResult::NoBlock:
    case CsmSysExResult::TableFull:
        ++skipped_;
        state_ = State::Skipping;
        break;
    default:
        error_ = ErrorText(status.result);
        break;
    }
}
