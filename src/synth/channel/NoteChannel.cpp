//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#include <cstdio>
#include "NoteChannel.h"
#include "tone/ToneBank.h"
#include "VoiceLimits.h"
#include "config.h"
#include "debugger.h"
#if ENABLE_CSM != 0
#include "csm/CsmUserBank.h"
#endif

namespace {

// sin(2π·i/256)·32767, Q15
static constexpr int16_t kSinLut[256] = {
         0,    804,   1608,   2410,   3212,   4011,   4808,   5602,
      6393,   7179,   7962,   8739,   9512,  10278,  11039,  11793,
     12539,  13279,  14010,  14732,  15446,  16151,  16846,  17530,
     18204,  18868,  19519,  20159,  20787,  21403,  22005,  22594,
     23170,  23731,  24279,  24811,  25329,  25832,  26319,  26790,
     27245,  27683,  28105,  28510,  28898,  29268,  29621,  29956,
     30273,  30571,  30852,  31113,  31356,  31580,  31785,  31971,
     32137,  32285,  32412,  32521,  32609,  32678,  32728,  32757,
     32767,  32757,  32728,  32678,  32609,  32521,  32412,  32285,
     32137,  31971,  31785,  31580,  31356,  31113,  30852,  30571,
     30273,  29956,  29621,  29268,  28898,  28510,  28105,  27683,
     27245,  26790,  26319,  25832,  25329,  24811,  24279,  23731,
     23170,  22594,  22005,  21403,  20787,  20159,  19519,  18868,
     18204,  17530,  16846,  16151,  15446,  14732,  14010,  13279,
     12539,  11793,  11039,  10278,   9512,   8739,   7962,   7179,
      6393,   5602,   4808,   4011,   3212,   2410,   1608,    804,
         0,   -804,  -1608,  -2410,  -3212,  -4011,  -4808,  -5602,
     -6393,  -7179,  -7962,  -8739,  -9512, -10278, -11039, -11793,
    -12539, -13279, -14010, -14732, -15446, -16151, -16846, -17530,
    -18204, -18868, -19519, -20159, -20787, -21403, -22005, -22594,
    -23170, -23731, -24279, -24811, -25329, -25832, -26319, -26790,
    -27245, -27683, -28105, -28510, -28898, -29268, -29621, -29956,
    -30273, -30571, -30852, -31113, -31356, -31580, -31785, -31971,
    -32137, -32285, -32412, -32521, -32609, -32678, -32728, -32757,
    -32767, -32757, -32728, -32678, -32609, -32521, -32412, -32285,
    -32137, -31971, -31785, -31580, -31356, -31113, -30852, -30571,
    -30273, -29956, -29621, -29268, -28898, -28510, -28105, -27683,
    -27245, -26790, -26319, -25832, -25329, -24811, -24279, -23731,
    -23170, -22594, -22005, -21403, -20787, -20159, -19519, -18868,
    -18204, -17530, -16846, -16151, -15446, -14732, -14010, -13279,
    -12539, -11793, -11039, -10278,  -9512,  -8739,  -7962,  -7179,
     -6393,  -5602,  -4808,  -4011,  -3212,  -2410,  -1608,   -804,
};

static uint32_t VibratoCalcPhaseInc(uint8_t vbrate) {
    const float rate_hz = VIBRATO_RATE_MIN_HZ
        + (VIBRATO_RATE_MAX_HZ - VIBRATO_RATE_MIN_HZ) * (vbrate / 127.0f);
    return static_cast<uint32_t>(static_cast<double>(rate_hz) * VIBRATO_DT_SEC * 4294967296.0);
}

static uint32_t VibratoCalcDelayTicks(uint8_t vbdelay) {
    const float delay_ms = vbdelay * VIBRATO_DELAY_MAX_MS / 127.0f;
    return static_cast<uint32_t>(delay_ms / VIBRATO_PERIOD_MS + 0.5f);
}

// GM bank (0:0) の判別
static bool IsGmBk(uint8_t msb, uint8_t lsb) {
    return msb == 0 && lsb == 0;
}

#if ENABLE_CSM != 0
static bool IsCsmBkMsb(uint8_t msb) {
    return msb == CSM_BANK_MSB;
}
#endif

// Non-GM bankの識別子（デバッグ表示用)
static const char* ClassifyBankLabel(uint8_t msb, uint8_t lsb, int midi_ch) {
#if ENABLE_CSM != 0
    if (IsCsmBkMsb(msb)) {
        return "CSM";
    }
#endif
    if (msb == 0x78 && lsb == 0) {
        return "GM2 Melody";
    }
    if (msb == 0x7f && lsb == 0) {
        return (midi_ch == 10) ? "GM2/GS/XG Rhythm" : "GM2/GS/XG Rhythm (melody ch)";
    }
    if (msb == 0x7f) {
        return "GS/XG Rhythm Var";
    }
    if (msb == 0 && lsb != 0) {
        return "XG Variation";
    }
    if ((msb == 0x40 || msb == 0x3f) && lsb == 0) {
        return "XG SFX";  // MSB 64:0 が一般的。63:0 も一部シーケンサで使用
    }
    if (msb >= 1 && msb <= 0x1f && lsb == 0) {
        return "GS Variation";
    }
    return "Unknown";
}

}  // namespace

volatile VibOverride g_vib_override = VibOverride::Auto;

NoteChannel::NoteChannel(int no, VoiceAllocator& allocator)
    : MidiChannel(no), allocator(allocator), bCsmVoiceMode(false) {
    activeQueue.reserve(VoiceLimits::kMaxVoices);
    holdQueue.reserve(VoiceLimits::kMaxVoices);
    freeQueue.reserve(VoiceLimits::kMaxVoices);
    lfo_.phase            = 0;
    lfo_.phase_inc        = VibratoCalcPhaseInc(effect.vbrate);
}

NoteChannel::~NoteChannel() {
}

void NoteChannel::updateLfoPhaseInc() {
    lfo_.phase_inc = VibratoCalcPhaseInc(effect.vbrate);
}

void NoteChannel::Reset() {
    MidiChannel::Reset();
    lfo_.phase       = 0;
    vib_delay_ticks_ = 0;
    updateLfoPhaseInc();
    bCsmVoiceMode = false;
}

void NoteChannel::moveVoice(VoiceQueue& src, VoiceQueue::iterator it, VoiceQueue& dst) {
    dst.push_back(*it);
    src.erase(it);
}

void NoteChannel::releaseHoldQueue() {
    while (!holdQueue.empty()) {
        auto it = holdQueue.begin();
        finishNoteOff(holdQueue, it);
    }
}

void NoteChannel::finishNoteOff(VoiceQueue& queue, VoiceQueue::iterator it) {
    (*it)->NoteOff();
    moveVoice(queue, it, freeQueue);
}

Voice* NoteChannel::stealVoiceFromQueue(VoiceQueue& queue, bool type) {
    for (auto it = queue.begin(); it != queue.end(); ++it) {
        if ((*it)->GetType() != type) {
            continue;
        }
        Voice* voice = *it;
        // 奪取時は通常 NoteOff ではなく ForceOff（派生 Voice の強制停止経路）
        voice->ForceOff();
        queue.erase(it);
        return voice;
    }
    return nullptr;
}

Voice* NoteChannel::scanFreeVoice(int start_index, int step, int mid, bool type) {
    int candidate_index = -1;
    const int n = static_cast<int>(freeQueue.size());
    for (int i = start_index; i >= 0 && i < n; i += step) {
        if (freeQueue[i]->GetType() != type) {
            continue;
        }
        if (candidate_index < 0) {
            candidate_index = i;  // 走査開始側に最も近いVoice候補（mid不一致時のフォールバック）
        }
        if (mid == -1 || freeQueue[i]->GetModuleId() == mid) {
            candidate_index = i;
            break;
        }
    }
    if (candidate_index < 0) {
        return nullptr;
    }
    Voice* voice = freeQueue[static_cast<size_t>(candidate_index)];
    freeQueue.erase(freeQueue.begin() + candidate_index);
    return voice;
}

Voice* NoteChannel::getFreeVoice(int mid, bool type, bool fromFirst) {
    // 最近使ったmoduleに属するVoiceを優先的に探す。
    // NoteVoiceをチャンネル内で再利用する場合は末尾から、解放する場合は先頭から探す。
    // CsmVoiceは頻度が少なく先頭に滞留する傾向がある前提で先頭から探す。

    if (freeQueue.empty()) {
        return nullptr;
    }

    if (type == true) {
        // CsmVoiceを先頭から探す（mid は考慮せず最初の一致を返す）
        return scanFreeVoice(0, 1, -1, type);
    }
    if (fromFirst) {
        // 最近使ったmoduleに属するNoteVoiceを先頭から探す
        return scanFreeVoice(0, 1, mid, type);
    }
    // 最近使ったmoduleに属するNoteVoiceを末尾から探す
    return scanFreeVoice(static_cast<int>(freeQueue.size()) - 1, -1, mid, type);
}

Voice* NoteChannel::Reclaim(VoiceReclaimStage stage, int mid, bool type) {
    Voice* voice = nullptr;
    switch (stage) {
    case VoiceReclaimStage::Free:
        voice = getFreeVoice(mid, type, true);
        break;
    case VoiceReclaimStage::Hold:
        voice = stealVoiceFromQueue(holdQueue, type);
        break;
    case VoiceReclaimStage::Active:
        voice = stealVoiceFromQueue(activeQueue, type);
        break;
    }
    if (voice) {
        ++rel_success_count;
    }
    return voice;
}

void NoteChannel::ReclaimAll() {
    activeQueue.clear();
    holdQueue.clear();
    freeQueue.clear();
}

void NoteChannel::BankSelect_MSB(uint8_t val) {
    bk_rx_msb  = val;
    bk_stg_msb = val;
}

void NoteChannel::BankSelect_LSB(uint8_t val) {
    bk_rx_lsb = val;
#if ENABLE_CSM != 0
    if (IsCsmBkMsb(bk_stg_msb)) {
        bCsmVoiceMode = true;
        bk_program    = (bk_program & 0xffff) | (static_cast<int32_t>(CSM_BANK_MSB) << 24) |
                     (static_cast<int32_t>(val & 0x7f) << 16);
        return;
    }
    bCsmVoiceMode = false;
#endif
    // 受信したバンクを保持する。定義のないバンクの扱いは ToneBank が決める
    bk_program = (bk_program & 0xffff) | (static_cast<int32_t>(bk_stg_msb & 0x7f) << 24) |
                 (static_cast<int32_t>(val & 0x7f) << 16);
}

void NoteChannel::SetProgram(uint8_t no) {
#if ENABLE_CSM != 0
    if (!IsGmBk(bk_rx_msb, bk_rx_lsb) && !IsCsmBkMsb(bk_rx_msb)) {
#else
    if (!IsGmBk(bk_rx_msb, bk_rx_lsb)) {
#endif
        DPRINTF(1, "Non-GM: MIDI ch=%2d bank=%3u:%3u program=%u [%s]\n", channel + 1,
                    static_cast<unsigned>(bk_rx_msb), static_cast<unsigned>(bk_rx_lsb),
                    static_cast<unsigned>(no), ClassifyBankLabel(bk_rx_msb, bk_rx_lsb, channel + 1));
    }
    bk_program = (bk_program & 0xffff0000) | no;
}

void NoteChannel::ApplyVolumeToVoices() {
    const int16_t trem_atten = ComputeTremAtten();
    for (auto& voice : activeQueue) {
        voice->SetVolume(EffectiveVolume(voice->GetVelocity()), trem_atten);
    }
    for (auto& voice : holdQueue) {
        voice->SetVolume(EffectiveVolume(voice->GetVelocity()), trem_atten);
    }
}

void NoteChannel::SetVolume(int vol) {
    volume = vol;
    ApplyVolumeToVoices();
}

void NoteChannel::SetExpression(int val) {
    expression = val;
    ApplyVolumeToVoices();
}

void NoteChannel::ResetAllController() {
    releaseHoldQueue();
    MidiChannel::ResetAllController();
    ApplyVolumeToVoices();
    RefreshPitch();
}

int16_t NoteChannel::ComputeVibCents() const {
    const uint8_t depth = EffectiveVbdepth(effect.vbdepth);
    if (depth == 0 || vib_delay_ticks_ > 0) {
        return 0;
    }
    const uint32_t index = (lfo_.phase >> 24) & 0xFFu;
    const int32_t peak_cents =
        (static_cast<int32_t>(depth) * VIBRATO_DEPTH_MAX_CENTS) / 127;
    return static_cast<int16_t>((peak_cents * kSinLut[index]) >> 15);
}

int16_t NoteChannel::ComputeTremAtten() const {
    if (effect.trdepth == 0) {
        return 0;
    }
    const uint32_t index = (lfo_.phase >> 24) & 0xFFu;
    const int32_t peak_steps =
        (static_cast<int32_t>(effect.trdepth) * TREMOLO_DEPTH_MAX_STEPS) / 127;
    return static_cast<int16_t>((peak_steps * kSinLut[index]) >> 15);
}

void NoteChannel::ApplyPitchToVoices(int16_t vib_cents, bool allow_vib_dedup) {
    for (auto& voice : activeQueue) {
        voice->ApplyPitch(effect, vib_cents, allow_vib_dedup);
    }
    for (auto& voice : holdQueue) {
        voice->ApplyPitch(effect, vib_cents, allow_vib_dedup);
    }
}

void NoteChannel::RefreshPitch() {
    ApplyPitchToVoices(ComputeVibCents());
}

void NoteChannel::RefreshActiveFmVolume() {
    for (auto& voice : activeQueue) {
        voice->RefreshVolume();
    }
    for (auto& voice : holdQueue) {
        voice->RefreshVolume();
    }
}

void NoteChannel::TickVibrato(uint32_t phase_ticks) {
    const bool vib_active  = EffectiveVbdepth(effect.vbdepth) != 0;
    const bool trem_active = effect.trdepth != 0;
    if ((!vib_active && !trem_active) || !IsActive()) {
        return;
    }
    if (vib_delay_ticks_ > 0) {
        --vib_delay_ticks_;
        return;
    }
    if (phase_ticks == 0) {
        phase_ticks = 1;
    }
    lfo_.phase += lfo_.phase_inc * phase_ticks;
    ApplyPitchToVoices(ComputeVibCents(), /*allow_vib_dedup=*/true);
    const int16_t trem_atten = ComputeTremAtten();
    for (auto& voice : activeQueue) {
        voice->SetVolume(EffectiveVolume(voice->GetVelocity()), trem_atten);
    }
    for (auto& voice : holdQueue) {
        voice->SetVolume(EffectiveVolume(voice->GetVelocity()), trem_atten);
    }
}

int NoteChannel::NoteOn(int key, int velocity) {
    // Velocity=0なのでNoteOff処理
    if (velocity == 0) {
        return NoteOff(key);
    }

#if ENABLE_CSM != 0
    if (bCsmVoiceMode) {
        // 鳴らすデータがなければ、ボイスを確保せず、発音中の CSM もそのままにする
        if (!CsmUserBank::GetInstance().Contains(bk_program, key)) {
            return -1;
        }

        // Hold で保留中の CsmVoice も再利用する（CSM の発音は 1 つだけで、新しく確保できない）
        for (VoiceQueue* queue : {&activeQueue, &holdQueue}) {
            for (auto it = queue->begin(); it != queue->end(); ++it) {
                Voice* voice = *it;
                if (voice->GetType() &&
                    voice->TryRetrigger(key, bk_program, EffectiveVolume(velocity), effect, outputLR,
                                        /*vib_cents=*/0, /*trem_atten=*/0)) {
                    voice->SetVelocity(velocity);
                    DPRINTF(3, " C%02d ", voice->id);
                    if (queue == &holdQueue) {
                        moveVoice(holdQueue, it, activeQueue);
                    }
                    return 1;
                }
            }
        }

        Voice* voice = getFreeVoice(-1, true, false);
        if (voice == nullptr) {
            voice = allocator.AllocateVoice(channel, -1, true);
            if (voice == nullptr) {
                ++rel_fail_count;
                DPRINTF(3, "!!!!!!!!!!");
                return -1;
            }
            DPRINTF(3, " N%02d ", voice->id);
        } else {
            DPRINTF(3, " F%02d ", voice->id);
        }

        voice->SetVelocity(velocity);
        voice->NoteOn(key, bk_program, EffectiveVolume(velocity), effect, outputLR,
                      /*vib_cents=*/0, /*trem_atten=*/0);
        activeQueue.push_back(voice);
        return 1;
    }
#endif

    // 無音にするバンクは、ボイスを確保せずに終える
    if (ToneBank::GetInstance().Resolve((bk_program >> 24) & 0x7f, (bk_program >> 16) & 0x7f,
                                        bk_program & 0x7f) == nullptr) {
        return -1;
    }

    // D1: チャンネル無音（active + hold が空）からの Note On のみ位相リセット。
    // 和音中の新音で裏旋律など既存 Voice のビブラート位相を乱さない。
    // ビブラート遅延（NRPN 1:10）のカウントダウンも同じトリガでのみ再セットする。
    if (activeQueue.empty() && holdQueue.empty()) {
        lfo_.phase = 0;
        vib_delay_ticks_ = VibratoCalcDelayTicks(effect.vbdelay);
    }

    const int16_t vib_cents  = ComputeVibCents();
    const int16_t trem_atten = ComputeTremAtten();
    int mid = -1;  // 最近使ったmoduleが不明

    // holdQueue内の同一keyのVoiceを探して再利用 (TryRetrigger)
    // 再利用は NoteVoice のみ (CsmVoice は対象外)
    for (auto it = holdQueue.begin(); it != holdQueue.end(); ++it) {
        if ((*it)->GetKey() == key && !(*it)->GetType()) {
            if (!(*it)->TryRetrigger(key, bk_program, EffectiveVolume(velocity), effect,
                                     outputLR, vib_cents, trem_atten)) {
                mid = (*it)->GetModuleId();
                continue;
            }
            // TryRetrigger成功時のみactiveQueueへ移動
            (*it)->SetVelocity(velocity);
            DPRINTF(3, " H%02d ", (*it)->id);
            moveVoice(holdQueue, it, activeQueue);  // activeQueueに移動
            return 1;
        }
        mid = (*it)->GetModuleId();  // 最近使ったmodule
    }
    // activeQueue内の同一keyのVoiceを探して再利用
    for (auto& voice : activeQueue) {
        if (voice->GetKey() == key && !voice->GetType()) {
            if (!voice->TryRetrigger(key, bk_program, EffectiveVolume(velocity), effect,
                                     outputLR, vib_cents, trem_atten)) {
                mid = voice->GetModuleId();
                continue;
            }
            // TryRetrigger成功時のみ再利用
            voice->SetVelocity(velocity);
            DPRINTF(3, " A%02d ", voice->id);
            return 1;
        }
        mid = voice->GetModuleId();  // 最近使ったmodule
    }

    // freeQueue内のVoiceを再利用
    //   なるべく最近使ったものから探す
    Voice* voice = getFreeVoice(mid, bCsmVoiceMode, false);
    if (voice == nullptr) {
        // 使用可能なVoiceがないので新規にAllocate
        voice = allocator.AllocateVoice(channel, mid, bCsmVoiceMode);
        if (voice == nullptr) {
            // AllocateできなかったのでNoteOn失敗
            ++rel_fail_count;
            DPRINTF(3, "!!!!!!!!!!");
            return -1;
        }
        // 新規にAllocateできた
        DPRINTF(3, " N%02d ", voice->id);
    } else {
        // 再利用
        DPRINTF(3, " F%02d ", voice->id);
    }
    // 新規にAllocateしたVoiceをActiveキューに追加
    voice->SetVelocity(velocity);
    voice->NoteOn(key, bk_program, EffectiveVolume(velocity), effect, outputLR, vib_cents, trem_atten);
    activeQueue.push_back(voice);

    return 1;
}

int NoteChannel::NoteOff(int key) {
    for (auto it = activeQueue.begin(); it != activeQueue.end();) {
        if ((*it)->GetKey() == key) {
            if (hold1 == false) {
                DPRINTF(3, " -%02d ", (*it)->id);
                finishNoteOff(activeQueue, it);
                return 0;
            }
            // Hold状態なのでNoteOffを保留する
            DPRINTF(3, " H%02d ", (*it)->id);
            moveVoice(activeQueue, it, holdQueue);
            return 1;
        }
        ++it;
    }

    if (!hold1) {
        for (auto it = holdQueue.begin(); it != holdQueue.end();) {
            if ((*it)->GetKey() == key) {
                DPRINTF(3, " -%02d ", (*it)->id);
                finishNoteOff(holdQueue, it);
                return 0;
            }
            ++it;
        }
    }

    DPRINTF(3, " -?? ");
    return -1;
}

void NoteChannel::forceOffQueue(VoiceQueue& queue) {
    while (!queue.empty()) {
        auto it = queue.begin();
        (*it)->ForceOff();
        moveVoice(queue, it, freeQueue);
    }
}

void NoteChannel::AllNoteOff() {
    // サスティン解放（releaseHoldQueue = NoteOff）は使わない。
    // NoteOff では止まらない CsmVoice もあるので、hold 上の Voice も含め ForceOff で止める。
    hold1 = false;
    forceOffQueue(holdQueue);
    forceOffQueue(activeQueue);
}

void NoteChannel::AllSoundOff() {
    forceOffQueue(holdQueue);
    forceOffQueue(activeQueue);
    // 前に離鍵した音の余韻も残っているので、このチャンネルの Voice をすべて消音する
    for (auto& voice : freeQueue) {
        voice->Mute();
    }
}

void NoteChannel::ReleaseAllNotes() {
    if (!hold1) {
        AllNoteOff();
        return;
    }
    while (!activeQueue.empty()) {
        auto it = activeQueue.begin();
        if ((*it)->GetType()) {
            (*it)->ForceOff();
            moveVoice(activeQueue, it, freeQueue);
        } else {
            moveVoice(activeQueue, it, holdQueue);
        }
    }
}

void NoteChannel::Hold1(int val) {
    if (val >= 64) {
        hold1 = true;
    } else {
        hold1 = false;
        releaseHoldQueue();
    }
}

void NoteChannel::DataEntry_MSB(uint8_t val) {
    bool pitch_changed = false;
    if (data_entry_addr_ == DataEntryAddr::Rpn && rpn_msb == 0) {
        if (rpn_lsb == 0) {
            // PitchBend Sensitivity (LSBは使用しない)
            effect.pbs = val;
            pitch_changed = true;
        } else if (rpn_lsb == 2) {
#if ENABLE_COARSE_TUNE == 1
            // Master Coarse Tuning (LSBは使用しない)
            effect.coarse_tune = static_cast<int>(val) - 64;
            pitch_changed = true;
#endif
        }
    } else if (data_entry_addr_ == DataEntryAddr::Nrpn && nrpn_msb == 1) {
        if (nrpn_lsb == 8) {
            // Vibrato rate (XG: 00H-40H-7FH = -64..0..+63 の相対値、64=変更なし)
            // 音色プリセットのレートを持たないため、64以下は初期値のレート（VIBRATO_RATE_MIN_HZ）、
            // 65以上は超過分(+1..+63)を 0..126 へスケールする（深さ・遅延と同じ変換）
            effect.vbrate = (val > 64) ? static_cast<uint8_t>((val - 64) * 2) : 0;
            updateLfoPhaseInc();
        } else if (nrpn_lsb == 9) {
            // Vibrato depth (XG: 00H-40H-7FH = -64..0..+63 の相対値、64=変更なし)
            // 音色プリセットのビブラートを持たない(深さ0相当)ため、
            // 64以下は深さ0、65以上は超過分(+1..+63)を 0..126 へスケールする
            effect.vbdepth = (val > 64) ? static_cast<uint8_t>((val - 64) * 2) : 0;
            if (EffectiveVbdepth(effect.vbdepth) == 0) {
                ApplyPitchToVoices(0);
            } else {
                ApplyPitchToVoices(ComputeVibCents());
            }
        } else if (nrpn_lsb == 10) {
            // Vibrato delay (XG: 00H-40H-7FH = -64..0..+63 の相対値、64=変更なし)
            // 深さ(1:9)と同じ理由（音色プリセットの遅延を持たない）で、
            // 64以下は遅延なし、65以上は超過分(+1..+63)を 0..126 へスケールする。
            // 次回の無音→Note On から新しい遅延量を適用する（進行中のカウントダウンは変更しない）。
            effect.vbdelay = (val > 64) ? static_cast<uint8_t>((val - 64) * 2) : 0;
        }
    }
    if (pitch_changed) {
        ApplyPitchToVoices(ComputeVibCents());
    }
}

void NoteChannel::PitchBend(int16_t val) {
    if (effect.pbv != val) {  // 変化があった時のみ適用
        effect.pbv = val;
        ApplyPitchToVoices(ComputeVibCents());
    }
}

void NoteChannel::SetModulation(uint8_t val) {
    if (effect.vbdepth != val) {  // 変化があった時のみ適用
        effect.vbdepth = val;
        if (EffectiveVbdepth(effect.vbdepth) == 0) {
            ApplyPitchToVoices(0);
        } else {
            ApplyPitchToVoices(ComputeVibCents());
        }
    }
}

void NoteChannel::SetTremolo(uint8_t val) {
    if (effect.trdepth != val) {  // 変化があった時のみ適用
        effect.trdepth = val;
        ApplyVolumeToVoices();
    }
}

void NoteChannel::SetCsmAlignNote(uint8_t val) {
    effect.csm_align_note = val;
}

void NoteChannel::SetCsmFlatten(uint8_t val) {
    effect.csm_flatten = val;
}

void NoteChannel::SetPan(uint8_t val) {
    if (pan != val) {
        if (val < 43) {
            outputLR = MidiChannel::Output::L;
        } else if (val > 85) {
            outputLR = MidiChannel::Output::R;
        } else {
            outputLR = MidiChannel::Output::LR;
        }
        // 発音中・保持中のVoiceには反映しない。次回Note Onから新しいoutputLRを使う
        pan = val;
    }
}

// Debug
void NoteChannel::dump() {
    MidiChannel::dump();
    std::printf("  TYPE=%s\n", bCsmVoiceMode ? "CSM" : "Note");
    std::printf("  activeQ=%2zu :", activeQueue.size());
    for (auto& voice : activeQueue) {
        std::printf(" %2d", voice->id);
    }
    std::printf("\n    holdQ=%2zu :", holdQueue.size());
    for (auto& voice : holdQueue) {
        std::printf(" %2d", voice->id);
    }
    std::printf("\n    freeQ=%2zu :", freeQueue.size());
    for (auto& voice : freeQueue) {
        std::printf(" %2d", voice->id);
    }
    std::printf("\n");
}


