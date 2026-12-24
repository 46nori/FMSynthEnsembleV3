//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#include "screen_tone.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "ItemCommand.h"
#include "ItemLabel.h"
#include "MenuScreen.h"

#include "config.h"
#include "menu_context.h"
#include "tone_bank_service.h"

#if BUILD_SD_CARD
#include <array>
#include <utility>

#include "display.h"
#include "smf_directory.h"
#include "smf_player_task.h"
#endif

namespace AppUi {

#if BUILD_SD_CARD

namespace {

// 項目0はBuilt-in、項目1以降はtoneフォルダ内の位置
constexpr int kMaxItems = Platform::kToneFilesMax + 1;
constexpr int kLabelLen = Platform::kDisplayColumns;

char g_labels[kMaxItems][kLabelLen + 1];  // 1文字目は使用中の印
MenuItem* g_items[kMaxItems];
MenuScreen* g_screen = nullptr;
int g_count = 0;
int g_marked = 0;  // 印を付けている項目。SysEx の音色を使用中は -1

bool CollectToneFile(void* /*context*/, const char* path) {
    if (g_count >= kMaxItems) {
        return false;
    }
    const char* slash = std::strrchr(path, '/');
    const char* name = (slash != nullptr) ? slash + 1 : path;
    const char* dot = std::strrchr(name, '.');
    const int length = static_cast<int>(dot != nullptr ? dot - name : std::strlen(name));
    std::snprintf(g_labels[g_count], kLabelLen + 1, " %.*s", length, name);
    ++g_count;
    return true;
}

template <std::size_t Index>
void SelectToneSetAt() {
    SmfPlayer::RequestSelectToneSet(static_cast<uint16_t>(Index));
}

template <std::size_t... Is>
constexpr std::array<void (*)(), sizeof...(Is)> MakeSelectCallbacks(std::index_sequence<Is...>) {
    return {&SelectToneSetAt<Is>...};
}

constexpr auto kSelectCallbacks =
    MakeSelectCallbacks(std::make_index_sequence<static_cast<std::size_t>(kMaxItems)>{});

}  // namespace

MenuScreen* BuildToneSetScreen() {
    std::snprintf(g_labels[0], kLabelLen + 1, "*Built-in");
    g_count = 1;
    Platform::ForEachToneFile(&CollectToneFile, nullptr);

    std::vector<MenuItem*> items;
    items.reserve(g_count);
    for (int i = 0; i < g_count; ++i) {
        g_items[i] = ITEM_COMMAND(g_labels[i], kSelectCallbacks[i]);
        items.push_back(g_items[i]);
    }
    g_screen = new MenuScreen(items);
    return g_screen;
}

void SyncToneSet() {
    if (g_screen == nullptr) {
        return;
    }
    const uint16_t current = ToneBankCurrentSet();
    const int marked = current < g_count ? current : -1;
    if (marked == g_marked) {
        return;
    }
    if (g_marked >= 0) {
        g_labels[g_marked][0] = ' ';
    }
    if (marked >= 0) {
        g_labels[marked][0] = '*';
    }
    g_marked = marked;
    RefreshIfShowing(g_screen);
}

#else

namespace {

char g_builtinLabel[] = "*Built-in";  // SysEx の音色を使用中は印を外す
MenuScreen* g_screen = nullptr;

}  // namespace

MenuScreen* BuildToneSetScreen() {
    g_screen = new MenuScreen(std::vector<MenuItem*>{
        new ItemLabel(g_builtinLabel),
    });
    return g_screen;
}

void SyncToneSet() {
    const char mark = ToneBankCurrentSet() == 0 ? '*' : ' ';
    if (g_screen == nullptr || g_builtinLabel[0] == mark) {
        return;
    }
    g_builtinLabel[0] = mark;
    RefreshIfShowing(g_screen);
}

#endif

}  // namespace AppUi
