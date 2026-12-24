//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#include "CsmSysExReceiver.h"

namespace {

constexpr uint8_t kCmdBegin  = 0x10;
constexpr uint8_t kCmdData   = 0x11;
constexpr uint8_t kCmdErase  = 0x12;
constexpr uint8_t kCmdQuery  = 0x13;
constexpr uint8_t kCmdStatus = 0x14;

constexpr uint8_t kFormatVersion = 1;

// payload の長さ（sum を含む）
constexpr uint16_t kBeginLength = 14;
constexpr uint16_t kEraseLength = 5;
constexpr uint16_t kQueryLength = 1;

constexpr uint16_t ReadU14(const uint8_t* p) {
    return static_cast<uint16_t>((p[0] << 7) | p[1]);
}

/** @brief cmd から sum までの合計の下位 7bit が 0 か */
bool IsChecksumValid(uint8_t cmd, const uint8_t* payload, uint16_t len) {
    uint32_t sum = cmd;
    for (uint16_t i = 0; i < len; ++i) {
        sum += payload[i];
    }
    return len > 0 && (sum & 0x7f) == 0;
}

}  // namespace

std::array<uint8_t, kCsmStatusMessageLength> EncodeCsmStatus(const CsmSysExStatus& status) {
    std::array<uint8_t, kCsmStatusMessageLength> m{0xf0, 0x7d, 0x46, 0x4d, kCmdStatus,
                                                   static_cast<uint8_t>(status.result), status.command};
    int        pos    = 7;
    const auto putU14 = [&](uint16_t v) {
        m[pos++] = (v >> 7) & 0x7f;
        m[pos++] = v & 0x7f;
    };
    putU14(status.next_block);
    putU14(status.free_blocks);
    putU14(status.total_blocks);
    putU14(status.phrases);
    putU14(status.max_phrases);

    uint32_t sum = 0;
    for (int i = 4; i < pos; ++i) {
        sum += m[i];
    }
    m[pos++] = (0x80 - (sum & 0x7f)) & 0x7f;
    m[pos]   = 0xf7;
    return m;
}

CsmSysExStatus CsmSysExReceiver::makeStatus(CsmSysExResult result, uint8_t cmd) const {
    return {result,
            cmd,
            receiving_ ? next_block_ : static_cast<uint16_t>(0),
            static_cast<uint16_t>(bank_.FreeBlockCount()),
            CSM_USER_BLOCK_COUNT,
            static_cast<uint16_t>(bank_.PhraseCount()),
            CSM_USER_PHRASE_MAX};
}

bool CsmSysExReceiver::isBusyFor(uint8_t source, uint32_t now_ms) const {
    if (erasing_) {
        return true;
    }
    return receiving_ && source != source_ && now_ms - last_ms_ < CSM_USER_TRANSFER_TIMEOUT_MS;
}

void CsmSysExReceiver::abortTransfer() {
    bank_.AbortLoad();
    receiving_ = false;
}

CsmSysExReceiver::Action CsmSysExReceiver::Handle(uint8_t source, uint8_t cmd, const uint8_t* payload,
                                                  uint16_t len, uint32_t now_ms, CsmSysExStatus& status) {
    if (cmd != kCmdBegin && cmd != kCmdData && cmd != kCmdErase && cmd != kCmdQuery) {
        return Action::None;
    }
    if (cmd == kCmdData && (!receiving_ || source != source_)) {
        return Action::None;  // 拒否か中断した転送の続き
    }

    const auto reply = [&](CsmSysExResult result) {
        status = makeStatus(result, cmd);
        return Action::Reply;
    };

    if (!IsChecksumValid(cmd, payload, len)) {
        if (cmd == kCmdData) {
            abortTransfer();
        }
        return reply(CsmSysExResult::BadChecksum);
    }

    if (cmd == kCmdData) {
        last_ms_ = now_ms;
        CsmSysExResult result{};
        const Action   action = handleData(payload, len, result);
        return action == Action::Reply ? reply(result) : action;
    }
    if (cmd == kCmdQuery) {
        if (len != kQueryLength) {
            return reply(CsmSysExResult::OutOfRange);
        }
        (void)bank_.Reclaim();
        return reply(CsmSysExResult::Accepted);
    }

    if (isBusyFor(source, now_ms)) {
        return reply(CsmSysExResult::Busy);
    }
    // 拒否する場合も捨てる。残すと、拒否した転送の CSM_DATA が途中の転送に混ざる
    abortTransfer();

    if (cmd == kCmdBegin) {
        const CsmSysExResult result = handleBegin(payload, len);
        if (result == CsmSysExResult::Accepted) {
            source_  = source;
            last_ms_ = now_ms;
        }
        return reply(result);
    }

    const CsmSysExResult result = handleErase(payload, len);
    if (result != CsmSysExResult::Accepted) {
        return reply(result);
    }
    erasing_ = true;
    return FinishErase(false, status) ? Action::Reply : Action::WaitErase;
}

CsmSysExResult CsmSysExReceiver::handleBegin(const uint8_t* payload, uint16_t len) {
    // 版が違うと長さも違う可能性があるので、先に版を調べる
    if (payload[0] != kFormatVersion) {
        return CsmSysExResult::BadVersion;
    }
    if (len != kBeginLength) {
        return CsmSysExResult::OutOfRange;
    }

    const CsmPhraseAddress address{payload[1], payload[2], payload[3], payload[4]};
    const uint8_t  pitch_mode  = payload[5];
    const uint8_t  base_key    = payload[6];
    const uint8_t  note_off    = payload[7];
    const uint8_t  csm_n       = payload[8];
    const uint8_t  interpolate = payload[9];
    const uint8_t  period_ms   = payload[10];
    const uint16_t frame_count = ReadU14(&payload[11]);

    if (address.bank == 0 || address.key_lo > address.key_hi || pitch_mode > 1 || note_off > 1 ||
        csm_n < 1 || csm_n > kCsmMaxOrder || interpolate == 0 || period_ms == 0 || frame_count == 0) {
        return CsmSysExResult::OutOfRange;
    }
    const uint32_t timer_b_count = CsmTimerBCount(period_ms * 1000u, interpolate);
    if (timer_b_count > kCsmTimerBCountMax) {
        return CsmSysExResult::OutOfRange;
    }

    const CsmUserPhraseInfo info{
        address,
        {csm_n, interpolate, static_cast<uint16_t>(timer_b_count), frame_count, note_off != 0},
        pitch_mode != 0,
        base_key,
    };
    (void)bank_.Reclaim();
    switch (bank_.BeginLoad(info)) {
    case CsmUserBank::BeginResult::KeyOverlap:
        return CsmSysExResult::KeyOverlap;
    case CsmUserBank::BeginResult::NoBlock:
        return CsmSysExResult::NoBlock;
    case CsmUserBank::BeginResult::TableFull:
        return CsmSysExResult::TableFull;
    case CsmUserBank::BeginResult::Ok:
        break;
    }

    receiving_   = true;
    csm_n_       = csm_n;
    next_block_  = 0;
    frames_left_ = frame_count;
    return CsmSysExResult::Accepted;
}

CsmSysExReceiver::Action CsmSysExReceiver::handleData(const uint8_t* payload, uint16_t len,
                                                      CsmSysExResult& result) {
    const int frame_size = CsmUserBank::FrameSize(csm_n_);
    int       frames     = CsmUserBank::FramesPerBlock(csm_n_);
    if (frames > frames_left_) {
        frames = frames_left_;
    }
    const int size = frames * frame_size;

    // block(2) + frames + sum(1)
    if (len != size + 3 || ReadU14(payload) != next_block_) {
        abortTransfer();
        result = CsmSysExResult::BadBlock;
        return Action::Reply;
    }
    const uint8_t* data = &payload[2];
    for (int i = 0; i < frames; ++i) {
        if (ReadU14(&data[i * frame_size]) > 1023) {  // timer_a
            abortTransfer();
            result = CsmSysExResult::OutOfRange;
            return Action::Reply;
        }
    }

    bank_.WriteNextBlock(data, size);
    ++next_block_;
    frames_left_ = static_cast<uint16_t>(frames_left_ - frames);
    if (frames_left_ > 0) {
        return Action::None;
    }

    bank_.CommitLoad();
    (void)bank_.Reclaim();
    receiving_ = false;
    result     = CsmSysExResult::Registered;
    return Action::Reply;
}

CsmSysExResult CsmSysExReceiver::handleErase(const uint8_t* payload, uint16_t len) {
    if (len != kEraseLength || payload[0] > static_cast<uint8_t>(CsmEraseScope::Key)) {
        return CsmSysExResult::OutOfRange;
    }
    const auto scope = static_cast<CsmEraseScope>(payload[0]);
    if (scope != CsmEraseScope::All && payload[1] == 0) {
        return CsmSysExResult::OutOfRange;
    }
    bank_.Erase(scope, {payload[1], payload[2], payload[3], payload[3]});
    return CsmSysExResult::Accepted;
}

bool CsmSysExReceiver::FinishErase(bool timed_out, CsmSysExStatus& status) {
    const bool done = bank_.Reclaim();
    if (!done && !timed_out) {
        return false;
    }
    erasing_ = false;
    status   = makeStatus(done ? CsmSysExResult::Accepted : CsmSysExResult::ReclaimTimeout, kCmdErase);
    return true;
}
