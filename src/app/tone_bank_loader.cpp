//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#include "tone_bank_loader.h"

#include <cstdio>
#include <cstring>

#include "FreeRTOS.h"
#include "task.h"
#include "pico/time.h"

#include "config.h"
#include "midi_ipc.h"
#include "smf_directory.h"
#include "smf_sd_byte_source.h"
#include "tone/ToneBank.h"

#if BUILD_I2C_DISPLAY
#include "info_screen_task.h"
#endif

namespace {

// MidiEngineTask の応答を待つ上限
constexpr int kUnloadTimeoutMs = 1000;

void Notify(const char* message) {
#if BUILD_I2C_DISPLAY
    InfoScreen::NotifyMessage(message);
#else
    (void)message;
#endif
}

// ディレクトリを除いたファイル名
const char* BaseName(const char* path) {
    const char* slash = std::strrchr(path, '/');
    return (slash != nullptr) ? slash + 1 : path;
}

struct FindContext {
    uint16_t target;
    uint16_t index = 0;
    char     path[Platform::kPlaylistNameMax + 16] = {};
};

bool FindVisitor(void* context, const char* path) {
    auto* ctx = static_cast<FindContext*>(context);
    if (++ctx->index != ctx->target) {
        return true;
    }
    std::snprintf(ctx->path, sizeof(ctx->path), "%s", path);
    return false;
}

struct PrintContext {
    uint16_t current;
    uint16_t index = 0;
};

bool PrintVisitor(void* context, const char* path) {
    auto* ctx = static_cast<PrintContext*>(context);
    ++ctx->index;
    std::printf("%c%u: %s\n", ctx->index == ctx->current ? '*' : ' ', ctx->index, BaseName(path));
    return true;
}

// 読み込んだ音色を捨てる。表を読む MidiEngineTask 自身に捨てさせ、完了を待つ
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

bool LoadToneBank(const char* path) {
    ToneBank& bank = ToneBank::GetInstance();
    static Platform::SmfSdByteSource source;  // FIL が大きいのでスタックに置かない

    if (!source.OpenAt(path, 0)) {
        std::printf("tone: cannot open %s\n", path);
        return false;
    }
    if (!bank.BeginLoad()) {
        source.Close();
        return false;
    }

    const uint64_t start_us = time_us_64();
    uint8_t byte = 0;
    bool    supported = true;
    while (supported && !bank.LoadComplete() && source.ReadByte(byte)) {
        supported = bank.Feed(byte);
    }
    const bool read_error = source.LastStatus() == SmfByteSourceStatus::IoError;
    source.Close();

    if (!bank.EndLoad()) {
        const char* reason = !supported ? "unsupported format" : (read_error ? "read error" : "truncated");
        std::printf("tone: %s: %s\n", path, reason);
        return false;
    }
    const ToneBank::LoadSummary& summary = bank.summary();
    std::printf("tone: %s: %d tones in %d banks (skipped: %d banks, %d tones), level trim %d, %u ms\n",
                path, summary.tones, summary.banks, summary.skipped_banks, summary.skipped_tones,
                summary.level_trim, static_cast<unsigned>((time_us_64() - start_us) / 1000));
    return true;
}

}  // namespace

bool SelectToneSet(uint16_t position, uint16_t& current) {
    FindContext found{position};
    if (position != 0) {
        Platform::ForEachToneFile(FindVisitor, &found);
        if (found.path[0] == '\0') {
            std::printf("tone: set %u not found\n", position);
            Notify("Tone: not found");
            return false;
        }
        Notify("Loading tones...");
    }

    if (!UnloadToneBank()) {
        std::printf("tone: engine is busy\n");
        Notify("Tone: busy");
        return false;
    }

    if (position == 0) {
        std::printf("tone: using built-in tones\n");
        Notify("Tone: Built-in");
        current = 0;
        return true;
    }
    if (!LoadToneBank(found.path)) {
        Notify("Tone: load failed");
        current = 0;
        return false;
    }
    char message[32];
    const char* name = BaseName(found.path);
    const char* dot = std::strrchr(name, '.');
    std::snprintf(message, sizeof(message), "Tone: %.*s",
                  static_cast<int>(dot != nullptr ? dot - name : std::strlen(name)), name);
    Notify(message);
    current = position;
    return true;
}

void PrintToneSets(uint16_t current) {
    std::printf("%c0: Built-in\n", current == 0 ? '*' : ' ');
    PrintContext ctx{current};
    Platform::ForEachToneFile(PrintVisitor, &ctx);
}
