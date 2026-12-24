//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#include "csm_bank_service.h"

#include "FreeRTOS.h"
#include "semphr.h"
#include "task.h"

namespace {

// 消去したフレーズの回収を待つ上限。補間の 1 段（最長約 74ms）で発音が止まる
constexpr TickType_t kEraseWaitTicks = pdMS_TO_TICKS(100);

SemaphoreHandle_t gCsmBankMutex = nullptr;

CsmSysExReceiver& Receiver() {
    static CsmSysExReceiver receiver(CsmUserBank::GetInstance());
    return receiver;
}

uint32_t NowMs() {
    return static_cast<uint32_t>(xTaskGetTickCount()) * portTICK_PERIOD_MS;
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
    const auto action =
        receiver.Handle(static_cast<uint8_t>(source), cmd, payload, len, NowMs(), status);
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
    xSemaphoreGive(gCsmBankMutex);
    return action != CsmSysExReceiver::Action::None;
}
