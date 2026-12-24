//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#include "screen_tone.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <utility>
#include <vector>

#include "ItemCommand.h"
#include "ItemLabel.h"
#include "MenuScreen.h"

#include "config.h"
#include "display.h"
#include "menu_context.h"
#include "tone/ToneBank.h"
#include "tone_bank_service.h"

#if BUILD_SD_CARD
#include "smf_directory.h"
#include "smf_player_task.h"
#endif

namespace AppUi {

namespace {

// 項目0はAuto、項目1-3はROMの音色セット（GM、XG、GS）。SDカード対応のビルドでは、項目4以降がtoneフォルダ内の位置。
// 項目の番号は音色セットの位置（tone_bank_service.h）と同じ
constexpr int kFixedItems = kToneSetFirstFile;
constexpr int kLabelLen = Platform::kDisplayColumns;

#if BUILD_SD_CARD
constexpr int kMaxItems = kToneSetFirstFile + Platform::kToneFilesMax;
#else
constexpr int kMaxItems = kFixedItems;
#endif

char g_labels[kMaxItems][kLabelLen + 1];  // 1文字目は使用中の印
MenuItem* g_items[kMaxItems];
MenuScreen* g_screen = nullptr;
int g_count = 0;
int g_marked = -1;  // 印を付けている項目。SysExの音色を使用中は-1
int g_autoRom = -1;  // Autoの項目に表示している、リセットで切り替わるROMの音色セット

template <std::size_t Index>
void SelectToneSetAt() {
#if BUILD_SD_CARD
    SmfPlayer::RequestSelectToneSet(static_cast<uint16_t>(Index));
#else
    // SDカードがないビルドにはSmfPlayerTaskがないので、ROMの音色セットをここで切り替える。
    // 位置とROMの音色セットの対応は、tone_bank_loader.cppのSelectToneSet()と同じ
    if constexpr (Index == kToneSetAuto) {
        (void)ToneBankSelectAuto(nullptr, nullptr);
    } else {
        (void)ToneBankSelectRomSet(static_cast<uint8_t>(Index - kToneSetFirstRom), nullptr, nullptr);
    }
#endif
}

template <std::size_t... Is>
constexpr std::array<void (*)(), sizeof...(Is)> MakeSelectCallbacks(std::index_sequence<Is...>) {
    return {&SelectToneSetAt<Is>...};
}

constexpr auto kSelectCallbacks =
    MakeSelectCallbacks(std::make_index_sequence<static_cast<std::size_t>(kMaxItems)>{});

// Autoの項目に、今のROMの音色セットを添える。Resetで切り替わるので、同期のたびに書き直す
void FormatAutoLabel(char mark) {
    const ToneBank::RomSetId rom = ToneBank::GetInstance().rom_set();
    std::snprintf(g_labels[kToneSetAuto], kLabelLen + 1, "%cAuto (%s)", mark, ToneBank::RomSetName(rom));
    g_autoRom = static_cast<int>(rom);
}

// 登録がないROMの音色セットは、選べない項目（ItemLabel）にする
void AddFixedItems(std::vector<MenuItem*>& items) {
    FormatAutoLabel(' ');
    g_items[kToneSetAuto] = ITEM_COMMAND(g_labels[kToneSetAuto], kSelectCallbacks[kToneSetAuto]);
    items.push_back(g_items[kToneSetAuto]);
    for (int id = 0; id < kToneSetRomCount; ++id) {
        const int position = kToneSetFirstRom + id;
        const auto rom = static_cast<ToneBank::RomSetId>(id);
        const bool available = ToneBank::RomSetAvailable(rom);
        std::snprintf(g_labels[position], kLabelLen + 1, available ? " %s" : " %s (n/a)", ToneBank::RomSetName(rom));
        g_items[position] = available ? ITEM_COMMAND(g_labels[position], kSelectCallbacks[position])
                                      : static_cast<MenuItem*>(new ItemLabel(g_labels[position]));
        items.push_back(g_items[position]);
    }
    g_count = kFixedItems;
}

#if BUILD_SD_CARD

bool CollectToneFile(void* /*context*/, const char* path) {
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

#endif

}  // namespace

MenuScreen* BuildToneSetScreen() {
    std::vector<MenuItem*> items;
    items.reserve(kFixedItems);
    AddFixedItems(items);
    g_screen = new MenuScreen(items);
    LoadToneFiles();
    return g_screen;
}

void LoadToneFiles() {
#if BUILD_SD_CARD
    if (g_count > kFixedItems) {
        return;
    }
    SmfPlayer::ListFiles(SmfPlayer::FileList::Tone, &CollectToneFile, nullptr);
    for (int i = kFixedItems; i < g_count; ++i) {
        g_items[i] = ITEM_COMMAND(g_labels[i], kSelectCallbacks[i]);
        g_screen->addItem(g_items[i]);
    }
#endif
}

void SyncToneSet() {
    if (g_screen == nullptr) {
        return;
    }
    const uint16_t current = ToneBankCurrentSet();
    const int marked = current < g_count ? current : -1;
    const int autoRom = static_cast<int>(ToneBank::GetInstance().rom_set());
    if (marked == g_marked && autoRom == g_autoRom) {
        return;
    }
    if (g_marked >= 0) {
        g_labels[g_marked][0] = ' ';
    }
    if (marked >= 0) {
        g_labels[marked][0] = '*';
    }
    g_marked = marked;
    FormatAutoLabel(marked == kToneSetAuto ? '*' : ' ');
    RefreshIfShowing(g_screen);
}

}  // namespace AppUi
