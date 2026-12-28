//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#include "screen_csm.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <utility>
#include <vector>

#include "ItemCommand.h"
#include "MenuScreen.h"

#include "csm_bank_service.h"
#include "display.h"
#include "menu_context.h"
#include "smf_directory.h"
#include "smf_player_task.h"

namespace AppUi {

namespace {

// 項目の番号はセットの位置（csm_bank_service.h）と同じ。0がNone、1以降がcsmフォルダ内の位置
constexpr int kFixedItems = 1;
constexpr int kMaxItems = kFixedItems + Platform::kCsmFilesMax;
constexpr int kLabelLen = Platform::kDisplayColumns;

char g_labels[kMaxItems][kLabelLen + 1];  // 1文字目は使用中の印
MenuScreen* g_screen = nullptr;
int g_count = 0;
int g_marked = -1;  // 印を付けている項目。SysExで登録か消去をした後は-1

template <std::size_t Index>
void SelectCsmSetAt() {
    SmfPlayer::RequestSelectCsmSet(static_cast<uint16_t>(Index));
}

template <std::size_t... Is>
constexpr std::array<void (*)(), sizeof...(Is)> MakeSelectCallbacks(std::index_sequence<Is...>) {
    return {&SelectCsmSetAt<Is>...};
}

constexpr auto kSelectCallbacks =
    MakeSelectCallbacks(std::make_index_sequence<static_cast<std::size_t>(kMaxItems)>{});

bool CollectCsmFile(void* /*context*/, const char* path) {
    if (g_count >= kMaxItems) {
        return false;
    }
    const char* name = Platform::FileNameOf(path);
    const char* dot = std::strrchr(name, '.');
    const int length = static_cast<int>(dot != nullptr ? dot - name : std::strlen(name));
    std::snprintf(g_labels[g_count], kLabelLen + 1, " %.*s", length, name);
    ++g_count;
    return true;
}

}  // namespace

MenuScreen* BuildCsmSetScreen() {
    std::snprintf(g_labels[kCsmSetNone], kLabelLen + 1, " None");
    g_screen = new MenuScreen(std::vector<MenuItem*>{
        ITEM_COMMAND(g_labels[kCsmSetNone], kSelectCallbacks[kCsmSetNone]),
    });
    g_count = kFixedItems;
    LoadCsmFiles();
    return g_screen;
}

void LoadCsmFiles() {
    if (g_count > kFixedItems) {
        return;
    }
    SmfPlayer::ListFiles(SmfPlayer::FileList::Csm, &CollectCsmFile, nullptr);
    for (int i = kFixedItems; i < g_count; ++i) {
        g_screen->addItem(ITEM_COMMAND(g_labels[i], kSelectCallbacks[i]));
    }
}

void SyncCsmSet() {
    if (g_screen == nullptr) {
        return;
    }
    const uint16_t current = CsmBankCurrentSet();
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

}  // namespace AppUi
