//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#include "tone_bank_service.h"

#include <atomic>
#include <cstdio>

#include "FreeRTOS.h"
#include "semphr.h"
#include "task.h"
#include "pico/time.h"

#include "config.h"
#include "midi_ipc.h"

#if BUILD_I2C_DISPLAY
#include "info_screen_task.h"
#endif

namespace {

// MidiEngineTask の応答を待つ上限
constexpr int kUnloadTimeoutMs = 1000;

SemaphoreHandle_t     gMutex       = nullptr;
bool                  gFileLoading = false;  // gMutex を持って読み書きする
std::atomic<uint16_t> gCurrentSet{0};

// 読み込んだ音色を捨てる。表を読む MidiEngineTask 自身に捨てさせ、完了を待つ。gMutex を持って呼ぶ
bool UnloadToneBank() {
    if (!ToneBank::GetInstance().Loaded()) {
        return true;
    }
    const uint32_t before = gToneBankUnloadSeq.load(std::memory_order_acquire);
    MidiControlEvent event{};
    event.type = MidiControlType::ToneBankUnload;
    event.timestamp_us = static_cast<uint32_t>(time_us_64());
    if (!MidiIpcSendMidiControl(event)) {
        return false;
    }
    for (int i = 0; i < kUnloadTimeoutMs; ++i) {
        if (gToneBankUnloadSeq.load(std::memory_order_acquire) != before) {
            return true;
        }
        vTaskDelay(pdMS_TO_TICKS(1));
    }
    return false;
}

ToneSysExReceiver& Receiver() {
    static ToneSysExReceiver receiver(ToneBank::GetInstance(), &UnloadToneBank);
    return receiver;
}

// 結果をシリアルと LCD のステータス行に出す
void Report(const ToneSysExStatus& status) {
    const char* message = nullptr;
    switch (status.result) {
    case ToneSysExResult::Accepted:
        if (status.command == kToneCmdBegin) {
            message = "Loading tones...";
        } else if (status.command == kToneCmdErase) {
            std::printf("tone: using built-in tones\n");
            message = "Tone: Built-in";
        }
        break;
    case ToneSysExResult::Loaded:
        std::printf("tone: SysEx: %u tones in %u banks (skipped: %u banks, %u tones)\n", status.tones,
                    status.banks, status.skipped_banks, status.skipped_tones);
        message = "Tone: SysEx";
        break;
    case ToneSysExResult::Busy:
        std::printf("tone: SysEx rejected (busy)\n");
        message = "Tone: busy";
        break;
    default:
        std::printf("tone: SysEx error %u\n", static_cast<unsigned>(status.result));
        // 読み込みに関わらないコマンドの誤りは、LCD に出さない
        if (status.command == kToneCmdBegin || status.command == kToneCmdData) {
            message = "Tone: load failed";
        }
        break;
    }
#if BUILD_I2C_DISPLAY
    if (message != nullptr) {
        InfoScreen::NotifyMessage(message);
    }
#else
    (void)message;
#endif
}

}  // namespace

bool ToneBankServiceInitialize() {
    (void)Receiver();  // 複数のタスクから同時に生成しないように、ここで生成しておく
    gMutex = xSemaphoreCreateMutex();
    return gMutex != nullptr;
}

uint16_t ToneBankCurrentSet() {
    return gCurrentSet.load(std::memory_order_relaxed);
}

bool ToneBankBeginFileLoad() {
    xSemaphoreTake(gMutex, portMAX_DELAY);
    Receiver().Abort();
    const bool unloaded = UnloadToneBank();
    if (unloaded) {
        gFileLoading = true;
        gCurrentSet.store(0, std::memory_order_relaxed);
    }
    xSemaphoreGive(gMutex);
    return unloaded;
}

void ToneBankEndFileLoad(uint16_t set) {
    xSemaphoreTake(gMutex, portMAX_DELAY);
    gFileLoading = false;
    gCurrentSet.store(set, std::memory_order_relaxed);
    xSemaphoreGive(gMutex);
}

bool ToneBankHandleSysEx(uint8_t cmd, const uint8_t* payload, uint16_t len, ToneSysExStatus& status) {
    if (gMutex == nullptr || cmd < kToneCmdBegin || cmd > kToneCmdQuery) {
        return false;
    }
    xSemaphoreTake(gMutex, portMAX_DELAY);
    const bool reply = Receiver().Handle(cmd, payload, len, gFileLoading, status);
    if (reply && status.result == ToneSysExResult::Loaded) {
        gCurrentSet.store(kToneSetSysEx, std::memory_order_relaxed);
    } else if (!gFileLoading && !ToneBank::GetInstance().Loaded()) {
        gCurrentSet.store(0, std::memory_order_relaxed);
    }
    if (reply) {
        const uint16_t set = gCurrentSet.load(std::memory_order_relaxed);
        status.source = set == 0 ? ToneSource::Builtin
                                 : (set == kToneSetSysEx ? ToneSource::SysEx : ToneSource::File);
    }
    xSemaphoreGive(gMutex);
    if (reply) {
        Report(status);
    }
    return reply;
}
