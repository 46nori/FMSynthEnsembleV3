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
#include "tone/ToneBank.h"

#if BUILD_I2C_DISPLAY
#include "info_screen_task.h"
#endif

namespace {

// MidiEngineTask の応答を待つ上限
constexpr int kUnloadTimeoutMs = 1000;

SemaphoreHandle_t     gMutex       = nullptr;
bool                  gFileLoading = false;  // gMutex を持って読み書きする
uint32_t              gUnloadRequests = 0;   // 送った ToneBankUnload の数。gMutex を持って読み書きする
std::atomic<uint16_t> gCurrentSet{0};

// 読み込んだ音色を捨てる。表を読む MidiEngineTask 自身に捨てさせ、完了を待つ。gMutex を持って呼ぶ
bool UnloadToneBank() {
    if (!ToneBank::GetInstance().Loaded()) {
        return true;
    }
    MidiControlEvent event{};
    event.type = MidiControlType::ToneBankUnload;
    event.timestamp_us = static_cast<uint32_t>(time_us_64());
    if (!MidiIpcSendMidiControl(event)) {
        return false;
    }
    // 送った数と処理した数を比べる。前の要求がタイムアウトしたあとで遅れて処理されても、
    // この要求の完了と取り違えない
    ++gUnloadRequests;
    for (int i = 0; i < kUnloadTimeoutMs; ++i) {
        if (gToneBankUnloadSeq.load(std::memory_order_acquire) == gUnloadRequests) {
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
    char erased[24];
    switch (status.result) {
    case ToneSysExResult::Accepted:
        if (status.command == kToneCmdBegin) {
            message = "Loading tones...";
        } else if (status.command == kToneCmdErase) {
            // 読み込んだ音色セットを捨てると、選んでいる ROM の音色セットに戻る
            const char* rom = ToneBank::RomSetName(ToneBank::GetInstance().rom_set());
            std::printf("tone: using %s tones\n", rom);
            std::snprintf(erased, sizeof(erased), "Tone: %s", rom);
            message = erased;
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
    if (message != nullptr) {
        ToneBankNotify(message);
    }
}

}  // namespace

void ToneBankNotify(const char* message) {
#if BUILD_I2C_DISPLAY
    InfoScreen::NotifyMessage(message);
#else
    (void)message;
#endif
}

bool ToneBankServiceInitialize() {
    (void)Receiver();  // 複数のタスクから同時に生成しないように、ここで生成しておく
    gMutex = xSemaphoreCreateMutex();
    return gMutex != nullptr;
}

uint16_t ToneBankCurrentSet() {
    const uint16_t loaded = gCurrentSet.load(std::memory_order_relaxed);  // 0: 読み込んだ音色セットなし
    if (loaded != 0) {
        return loaded;
    }
    const ToneBank& bank = ToneBank::GetInstance();
    return bank.rom_held() ? static_cast<uint16_t>(kToneSetFirstRom + static_cast<uint16_t>(bank.rom_set()))
                           : kToneSetAuto;
}

namespace {

// ROM の音色セットの選択を MidiEngineTask に頼む。選択を変えるのは、Reset と同じ MidiEngineTask だけにする
bool RequestRomSelect(uint8_t value) {
    MidiControlEvent event{};
    event.type = MidiControlType::ToneRomSelect;
    event.value = value;
    event.timestamp_us = static_cast<uint32_t>(time_us_64());
    return MidiIpcSendMidiControl(event);
}

// 音色セットを読み込んだら、ROM の固定も外す。メニューで選んでいるのは読み込んだ音色セットだけで、
// 裏に固定が残っていると、捨てたときに前の ROM の選択が戻ってしまう
void ReleaseRomSetForLoadedSet() {
    if (!RequestRomSelect(0)) {
        std::printf("tone: failed to release the ROM set (busy)\n");
    }
}

// 読み込んだ音色セットを捨て、ROM の音色セットの選択を MidiEngineTask に頼む。value は ToneRomSelect の値。
// on_switch は、切り替えると決まった後に呼ぶ
bool SwitchRomSet(uint8_t value, void (*on_switch)(void*), void* context) {
    if (!ToneBankBeginFileLoad()) {
        std::printf("tone: engine is busy\n");
        ToneBankNotify("Tone: busy");
        return false;
    }
    if (on_switch != nullptr) {
        on_switch(context);
    }
    const bool requested = RequestRomSelect(value);
    ToneBankEndFileLoad(0);
    if (!requested) {
        std::printf("tone: engine is busy\n");
        ToneBankNotify("Tone: busy");
    }
    return requested;
}

}  // namespace

bool ToneBankSelectRomSet(uint8_t id, void (*on_switch)(void*), void* context) {
    const auto rom = static_cast<ToneBank::RomSetId>(id);
    if (id >= kToneSetRomCount || !ToneBank::RomSetAvailable(rom)) {
        std::printf("tone: %s is not available\n", id < kToneSetRomCount ? ToneBank::RomSetName(rom) : "?");
        ToneBankNotify("Tone: not available");
        return false;
    }
    if (!SwitchRomSet(static_cast<uint8_t>(id + 1), on_switch, context)) {
        return false;
    }
    std::printf("tone: using %s tones\n", ToneBank::RomSetName(rom));
    char message[24];
    std::snprintf(message, sizeof(message), "Tone: %s", ToneBank::RomSetName(rom));
    ToneBankNotify(message);
    return true;
}

bool ToneBankSelectAuto(void (*on_switch)(void*), void* context) {
    if (!SwitchRomSet(0, on_switch, context)) {
        return false;
    }
    std::printf("tone: auto (follows GM/XG/GS reset)\n");
    ToneBankNotify("Tone: Auto");
    return true;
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
    if (set != 0) {
        ReleaseRomSetForLoadedSet();
    }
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
    if (reply && status.result == ToneSysExResult::Loaded) {
        ReleaseRomSetForLoadedSet();
    }
    if (reply) {
        Report(status);
    }
    return reply;
}
