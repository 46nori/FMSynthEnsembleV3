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
#include "smf_directory.h"
#include "smf_sd_byte_source.h"
#include "tone/ToneBank.h"
#include "tone_bank_service.h"

namespace {

// ディレクトリを除いたファイル名
const char* BaseName(const char* path) {
    const char* slash = std::strrchr(path, '/');
    return (slash != nullptr) ? slash + 1 : path;
}

struct FindContext {
    uint16_t target;  // tone フォルダの中の順番（1 から）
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
    const unsigned position = kToneSetFirstFile + ctx->index - 1;
    std::printf("%c%u: %s\n", position == ctx->current ? '*' : ' ', position, BaseName(path));
    return true;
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

bool SelectToneSet(uint16_t position, void (*on_switch)(void*), void* context) {
    if (position == kToneSetAuto) {
        return ToneBankSelectAuto(on_switch, context);
    }
    if (position < kToneSetFirstFile) {
        return ToneBankSelectRomSet(static_cast<uint8_t>(position - kToneSetFirstRom), on_switch, context);
    }

    FindContext found{static_cast<uint16_t>(position - kToneSetFirstFile + 1)};
    Platform::ForEachToneFile(FindVisitor, &found);
    if (found.path[0] == '\0') {
        std::printf("tone: set %u not found\n", position);
        ToneBankNotify("Tone: not found");
        return false;
    }
    ToneBankNotify("Loading tones...");

    if (!ToneBankBeginFileLoad()) {
        std::printf("tone: engine is busy\n");
        ToneBankNotify("Tone: busy");
        return false;
    }
    if (on_switch != nullptr) {
        on_switch(context);
    }

    if (!LoadToneBank(found.path)) {
        ToneBankNotify("Tone: load failed");
        ToneBankEndFileLoad(0);
        return false;
    }
    char message[32];
    const char* name = BaseName(found.path);
    const char* dot = std::strrchr(name, '.');
    std::snprintf(message, sizeof(message), "Tone: %.*s",
                  static_cast<int>(dot != nullptr ? dot - name : std::strlen(name)), name);
    ToneBankNotify(message);
    ToneBankEndFileLoad(position);
    return true;
}

void PrintToneSets() {
    const uint16_t current = ToneBankCurrentSet();
    if (current == kToneSetSysEx) {
        std::printf("(using SysEx tones)\n");
    }
    std::printf("%c%u: Auto (%s)\n", current == kToneSetAuto ? '*' : ' ', static_cast<unsigned>(kToneSetAuto),
                ToneBank::RomSetName(ToneBank::GetInstance().rom_set()));
    for (uint16_t id = 0; id < kToneSetRomCount; ++id) {
        const auto rom = static_cast<ToneBank::RomSetId>(id);
        const uint16_t position = kToneSetFirstRom + id;
        std::printf("%c%u: %s%s\n", position == current ? '*' : ' ', static_cast<unsigned>(position),
                    ToneBank::RomSetName(rom), ToneBank::RomSetAvailable(rom) ? "" : " (not available)");
    }
    PrintContext ctx{current};
    Platform::ForEachToneFile(PrintVisitor, &ctx);
}
