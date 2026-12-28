//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#include "csm_bank_service.h"

#include <atomic>

#include "FreeRTOS.h"
#include "semphr.h"
#include "task.h"

namespace {

// 消去したフレーズの回収を待つ上限。補間の 1 段（最長約 74ms）で発音が止まる
constexpr TickType_t kEraseWaitTicks = pdMS_TO_TICKS(100);

SemaphoreHandle_t gCsmBankMutex = nullptr;

std::atomic<uint16_t> gCurrentSet{kCsmSetNone};  // 書き込みは gCsmBankMutex を取って行う

CsmSysExReceiver& Receiver() {
    static CsmSysExReceiver receiver(CsmUserBank::GetInstance());
    return receiver;
}

// 登録か消去をしたら、読み込んだファイルの内容と一致しなくなる
bool HasChangedBank(const CsmSysExStatus& status) {
    return status.result == CsmSysExResult::Registered ||
           (status.command == kCsmCmdErase && (status.result == CsmSysExResult::Accepted ||
                                               status.result == CsmSysExResult::ReclaimTimeout));
}

}  // namespace

bool CsmBankInitialize() {
    (void)Receiver();  // 複数のタスクから同時に生成しないように、ここで生成しておく
    gCsmBankMutex = xSemaphoreCreateMutex();
    return gCsmBankMutex != nullptr;
}

bool CsmBankHandleSysEx(CsmBankSource source, uint8_t cmd, const uint8_t* payload, uint16_t len,
                        CsmSysExStatus& status) {
    if (gCsmBankMutex == nullptr) {
        return false;
    }
    CsmSysExReceiver& receiver = Receiver();

    xSemaphoreTake(gCsmBankMutex, portMAX_DELAY);
    const auto action = receiver.Handle(static_cast<uint8_t>(source), cmd, payload, len, status);
    if (action == CsmSysExReceiver::Action::WaitErase) {
        const TickType_t start = xTaskGetTickCount();
        bool             timed_out;
        do {
            xSemaphoreGive(gCsmBankMutex);
            vTaskDelay(1);
            xSemaphoreTake(gCsmBankMutex, portMAX_DELAY);
            timed_out = (xTaskGetTickCount() - start) >= kEraseWaitTicks;
        } while (!receiver.FinishErase(timed_out, status));
    }
    const bool has_status = action != CsmSysExReceiver::Action::None;
    if (has_status && source != CsmBankSource::SdCard && HasChangedBank(status)) {
        gCurrentSet.store(status.phrases == 0 ? kCsmSetNone : kCsmSetSysEx);
    }
    xSemaphoreGive(gCsmBankMutex);
    return has_status;
}

bool CsmBankBeginFileLoad() {
    CsmSysExReceiver& receiver = Receiver();

    xSemaphoreTake(gCsmBankMutex, portMAX_DELAY);
    receiver.BeginExclusive(static_cast<uint8_t>(CsmBankSource::SdCard));
    gCurrentSet.store(kCsmSetNone);

    const TickType_t start = xTaskGetTickCount();
    bool             ready = receiver.IsExclusiveReady();
    while (!ready && (xTaskGetTickCount() - start) < kEraseWaitTicks) {
        xSemaphoreGive(gCsmBankMutex);
        vTaskDelay(1);
        xSemaphoreTake(gCsmBankMutex, portMAX_DELAY);
        ready = receiver.IsExclusiveReady();
    }
    if (!ready) {
        receiver.EndExclusive();
    }
    xSemaphoreGive(gCsmBankMutex);
    return ready;
}

void CsmBankEndFileLoad(uint16_t set) {
    xSemaphoreTake(gCsmBankMutex, portMAX_DELAY);
    Receiver().EndExclusive();
    if (set == kCsmSetNone) {
        // 発音中のフレーズのブロックは、次に登録か照会をするときに回収する
        CsmUserBank::GetInstance().Erase(CsmEraseScope::All, {});
        (void)CsmUserBank::GetInstance().Reclaim();
    }
    gCurrentSet.store(set);
    xSemaphoreGive(gCsmBankMutex);
}

uint16_t CsmBankCurrentSet() {
    return gCurrentSet.load();
}
