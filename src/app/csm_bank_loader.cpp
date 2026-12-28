//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#include "csm_bank_loader.h"

#include <strings.h>

#include <cstdio>
#include <cstring>

#include "pico/time.h"

#include "config.h"
#include "csm_bank_service.h"
#include "csm_set_reader.h"
#include "smf_directory.h"
#include "smf_sd_byte_source.h"

#if BUILD_I2C_DISPLAY
#include "info_screen_task.h"
#endif

namespace {

constexpr char kDefaultFileName[] = "default.syx";

void Notify(const char* message) {
#if BUILD_I2C_DISPLAY
    InfoScreen::NotifyMessage(message);
#else
    (void)message;
#endif
}

struct FindContext {
    uint16_t    target;  // 探す位置（1 から）。name で探すときは 0
    const char* name;    // 探すファイル名。target で探すときは nullptr
    uint16_t    index = 0;
    char        path[Platform::kPlaylistNameMax + 16] = {};
};

bool FindVisitor(void* context, const char* path) {
    auto* ctx = static_cast<FindContext*>(context);
    ++ctx->index;
    const bool found = ctx->name != nullptr ? strcasecmp(Platform::FileNameOf(path), ctx->name) == 0
                                            : ctx->index == ctx->target;
    if (!found) {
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
    std::printf("%c%u: %s\n", ctx->index == ctx->current ? '*' : ' ', ctx->index, Platform::FileNameOf(path));
    return true;
}

bool HandleMessage(void* /*context*/, uint8_t cmd, const uint8_t* payload, uint16_t len,
                   CsmSysExStatus& status) {
    return CsmBankHandleSysEx(CsmBankSource::SdCard, cmd, payload, len, status);
}

// ファイルを読み、登録済みのフレーズをその内容に入れ替える
bool LoadCsmSet(const char* path, uint16_t position, void (*on_switch)(void*), void* context) {
    static Platform::SmfSdByteSource source;  // FIL が大きいのでスタックに置かない

    Notify("Loading CSM...");
    if (!source.OpenAt(path, 0)) {
        std::printf("csm: cannot open %s\n", path);
        Notify("CSM: load failed");
        return false;
    }
    if (!CsmBankBeginFileLoad()) {
        source.Close();
        std::printf("csm: engine is busy\n");
        Notify("CSM: busy");
        return false;
    }
    if (on_switch != nullptr) {
        on_switch(context);
    }

    const uint64_t start_us = time_us_64();
    CsmSetReader   reader(HandleMessage, nullptr);
    uint8_t        byte = 0;
    bool           valid = true;
    while (valid && source.ReadByte(byte)) {
        valid = reader.PushByte(byte);
    }
    const bool read_error = source.LastStatus() == SmfByteSourceStatus::IoError;
    source.Close();

    const char* error = reader.Finish();
    if (read_error) {
        error = "read error";
    }
    if (error != nullptr) {
        CsmBankEndFileLoad(kCsmSetNone);
        std::printf("csm: %s: %s (registered: %d, skipped: %d)\n", path, error, reader.registered(),
                    reader.skipped());
        Notify("CSM: load failed");
        return false;
    }
    CsmBankEndFileLoad(position);
    std::printf("csm: %s: %d phrases (skipped: %d), %u ms\n", path, reader.registered(), reader.skipped(),
                static_cast<unsigned>((time_us_64() - start_us) / 1000));

    char message[32];
    if (reader.skipped() > 0) {
        std::snprintf(message, sizeof(message), "CSM: %d skipped", reader.skipped());
    } else {
        const char* name = Platform::FileNameOf(path);
        const char* dot  = std::strrchr(name, '.');
        std::snprintf(message, sizeof(message), "CSM: %.*s",
                      static_cast<int>(dot != nullptr ? dot - name : std::strlen(name)), name);
    }
    Notify(message);
    return reader.skipped() == 0;
}

}  // namespace

bool SelectCsmSet(uint16_t position, void (*on_switch)(void*), void* context) {
    if (position == kCsmSetNone) {
        if (!CsmBankBeginFileLoad()) {
            std::printf("csm: engine is busy\n");
            Notify("CSM: busy");
            return false;
        }
        CsmBankEndFileLoad(kCsmSetNone);
        std::printf("csm: all phrases erased\n");
        Notify("CSM: None");
        return true;
    }

    FindContext found{position, nullptr};
    Platform::ForEachCsmFile(FindVisitor, &found);
    if (found.path[0] == '\0') {
        std::printf("csm: set %u not found\n", position);
        Notify("CSM: not found");
        return false;
    }
    return LoadCsmSet(found.path, position, on_switch, context);
}

void LoadDefaultCsmSet() {
    FindContext found{0, kDefaultFileName};
    Platform::ForEachCsmFile(FindVisitor, &found);
    if (found.path[0] != '\0') {
        (void)LoadCsmSet(found.path, found.index, nullptr, nullptr);
    }
}

void PrintCsmSets() {
    const uint16_t current = CsmBankCurrentSet();
    if (current == kCsmSetSysEx) {
        std::printf("(using SysEx phrases)\n");
    }
    std::printf("%c%u: None\n", current == kCsmSetNone ? '*' : ' ', static_cast<unsigned>(kCsmSetNone));
    PrintContext ctx{current};
    Platform::ForEachCsmFile(PrintVisitor, &ctx);
}
