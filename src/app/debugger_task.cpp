//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#include "debugger_task.h"

#include <cstdint>
#include <cstdio>
#include <cstring>

#include "config.h"
#include "debugger.h"
#include "FreeRTOS.h"
#include "task.h"
#include "midi_ipc.h"
#include "RhythmChannel.h"
#include "NoteChannel.h"
#include "OpnBase.h"
#include "volume_controller.h"
#include "heap_info.h"

#if BUILD_SD_CARD
#include "smf_player_task.h"
#endif

/*********************************************************
 * Shared variables
 *********************************************************/
volatile uint8_t Debugger::gDEBUG_LEVEL  = 0;
volatile bool Debugger::gMidiMode        = true;
volatile bool Debugger::gMidiPanelMode   = true;

/*********************************************************
 * Debugger main loop and command handling
 *********************************************************/
namespace {

#define DLIMITER   " "
#define MAX_TOKENS 4
#define T_CMD      0
#define T_PARAM1   1
#define T_PARAM2   2
#define T_PARAM3   3
typedef struct token_list {
    int n;                    // number of tokens
    char* token[MAX_TOKENS];  // pointer to token
} token_list;

#define NO_ERROR       (0)
#define ERR_COMMAND    (-1)
#define ERR_PARAM_VAL  (-2)
#define ERR_PARAM_MISS (-3)

token_list* tokenizer(char* str, const char* delim, token_list* t);
int exec_command(token_list* t);
void debugger_main();

int c_help(token_list* t);
int c_debug_level(token_list* t);
int c_midi_mode(token_list* t);
int c_midi_panel_mode(token_list* t);
int c_midi_channel_status(token_list* t);
int c_midi_reset(token_list* t);
int c_midi_dump_channel(token_list* t);
int c_midi_dump_voice(token_list* t);
int c_midi_stats(token_list* t);
int c_volume_table(token_list* t);
int c_volume_raw(token_list* t);
int c_volume_zc(token_list* t);
int c_trim(token_list* t);
int c_rmix(token_list* t);
int c_vibrato(token_list* t);
int c_midi_program(token_list* t);
#if BUILD_SD_CARD
int c_smf_play(token_list* t);
int c_smf_stop(token_list* t);
int c_smf_pause(token_list* t);
int c_smf_resume(token_list* t);
int c_smf_playlist(token_list* t);
int c_smf_next(token_list* t);
int c_smf_prev(token_list* t);
int c_smf_repeat(token_list* t);
int c_smf_shuffle(token_list* t);
int c_smf_playmode(token_list* t);
int c_smf_ls(token_list* t);
int c_smf_mount(token_list* t);
int c_tone_list(token_list* t);
int c_tone_select(token_list* t);
#if ENABLE_CSM
int c_csm_list(token_list* t);
int c_csm_select(token_list* t);
#endif
#endif

const struct {
    const char* name;
    int (*func)(token_list*);
} cmd_table[] = {
    {    "dl",       c_debug_level},
    {    "mm",         c_midi_mode},
    {    "mp",   c_midi_panel_mode},
    {    "cs", c_midi_channel_status},
    {"mreset",        c_midi_reset},
    {    "dc", c_midi_dump_channel},
    {    "dv",   c_midi_dump_voice},
    { "stats",        c_midi_stats},
    {   "vol",      c_volume_table},
    {  "vraw",       c_volume_raw},
    { "volzc",        c_volume_zc},
    {  "trim",             c_trim},
    {  "rmix",             c_rmix},
    {   "vib",           c_vibrato},
    {    "pg",       c_midi_program},
#if BUILD_SD_CARD
    {  "play",         c_smf_play},
    {  "stop",         c_smf_stop},
    { "pause",        c_smf_pause},
    {"resume",       c_smf_resume},
    {    "pl",      c_smf_playlist},
    {  "next",           c_smf_next},
    {  "prev",           c_smf_prev},
    {"repeat",         c_smf_repeat},
    {"shuffle",       c_smf_shuffle},
    {"playmode",   c_smf_playmode},
    {    "ls",           c_smf_ls},
    { "mount",        c_smf_mount},
    { "tones",        c_tone_list},
    {  "tone",      c_tone_select},
#if ENABLE_CSM
    {  "csms",         c_csm_list},
    {   "csm",       c_csm_select},
#endif
#endif
    {     "h",              c_help},
    {      "",                NULL}
};

void debugger_main() {
    token_list tokens;
    char cmd_line[32];

    while (1) {
        putchar('>');
        while (Debugger::fgets(cmd_line, sizeof(cmd_line) - 1, stdin) == NULL);
        cmd_line[strcspn(cmd_line, "\r\n")] = '\0';
        tokenizer(cmd_line, DLIMITER, &tokens);
        switch (exec_command(&tokens)) {
        case NO_ERROR:
            break;
        case ERR_COMMAND:
            puts("not found.");
            break;
        case ERR_PARAM_VAL:
            puts("param error.");
            break;
        case ERR_PARAM_MISS:
            puts("missing param.");
            break;
        default:
            puts("error!");
            break;
        }
    }
}

// Tokenizer
token_list* tokenizer(char* str, const char* delim, token_list* t) {
    char* token;
    t->n  = 0;
    token = strtok(str, delim);
    while (token != NULL && t->n < MAX_TOKENS) {
        t->token[t->n++] = token;
        token            = strtok(NULL, delim);
    }
    return t;
}

// Get token value as an unsigned int
int get_uint(token_list* t, unsigned int idx, unsigned int* val) {
    if (idx >= t->n) {
        return ERR_PARAM_MISS;
    }

    unsigned int tmp;
    const char* str = t->token[idx];
    if (*str == '$') {
        // Hex
        if (sscanf(str + 1, "%x", &tmp) == 1) {
            *val = tmp;
            return NO_ERROR;
        }
    } else if (sscanf(str, "%u", &tmp) == 1) {
        // Decimal
        *val = tmp;
        return NO_ERROR;
    }
    return ERR_PARAM_VAL;
}

// Lookup command
int exec_command(token_list* t) {
    if (t->n == 0) {
        return NO_ERROR;  // do nothing
    }
    for (int i = 0; cmd_table[i].func != NULL; i++) {
        if (!strcmp(cmd_table[i].name, t->token[T_CMD])) {
            return cmd_table[i].func(t);
        }
    }
    return ERR_COMMAND;  // command not found
}

/*********************************************************
 * Help
 *********************************************************/
int c_help(token_list* t) {
    // Allocate literal in Flash ROM.
    static constexpr char help_str[] =
        "   <> : mandatory\n"
        "   [] : optional\n"
        "h         : Help\n"
        "dl [0-5]  : Set debug print level\n"
        "dc [0-15] : Dump MIDI Channel parameters\n"
        "dv        : Dump MIDI Voice parameters\n"
        "mm [0-1]  : MIDI Mode 0:Ignore MIDI, 1:Process MIDI\n"
        "mp [0-1]  : MIDI Panel 0:Disable scan/Tick, 1:Enable (for A/B comparison)\n"
        "cs [st]   : MIDI Channel ON/OFFStatus\n"
        "stats     : Statistics, task stacks and RTOS heap\n"
        "mreset    : MIDI Reset\n"
        "vol       : Dump volume table\n"
        "vraw <c> <ch> <val> : Set raw NJU72343 value (c=0/1, ch=0-7 A-H)\n"
        "volzc <0|1> : Zero Cross Detection OFF/ON (both chips)\n"
        "trim [0-1]: FM TL trim OFF/ON\n"
        "rmix [0-31]: Rhythm level offset step (0.75dB/step, lowers rhythm)\n"
        "vib [0-2] : Vibrato override 0=OFF 1=ON 2=AUTO(MIDI)\n"
        "pg        : Show MIDI Program (PG) per channel\n"
#if BUILD_SD_CARD
        "ls        : List SMF files on SD card (and builtin fixtures)\n"
        "play <n>  : Play SMF file/fixture by index shown by ls\n"
        "stop      : Stop SMF playback\n"
        "pause     : Pause SMF playback\n"
        "resume    : Resume SMF playback\n"
        "pl <n>    : Play playlist folder file by position (name order, 1-based)\n"
        "next      : Next track in the current playback order\n"
        "prev      : Previous track in the current playback order\n"
        "repeat <0-2> : Repeat 0=Off 1=One 2=Loop\n"
        "shuffle <0|1> : Shuffle OFF/ON\n"
        "playmode <0|1> : Playback Mode 0=Single 1=Continuous\n"
        "mount     : Remount SD card (after removing/reinserting)\n"
        "tones     : List tone sets (Auto, GM, XG, GS and tone/*.wopn)\n"
        "tone <n>  : Select tone set by number shown by tones (0=Auto, 1=GM, 2=XG, 3=GS)\n"
#if ENABLE_CSM
        "csms      : List CSM sets (None and csm/*.syx)\n"
        "csm <n>   : Select CSM set by number shown by csms (0=None)\n"
#endif
#endif
        "";

    puts(help_str);
    return NO_ERROR;
}

/*********************************************************
 * Debug print level
 *********************************************************/
int c_debug_level(token_list* t) {
    unsigned int level = 0;
    if (t->n > 1) {
        if (get_uint(t, T_PARAM1, &level) != NO_ERROR) {
            return ERR_PARAM_VAL;
        }
        Debugger::gDEBUG_LEVEL = (uint8_t)level;
    }
    std::printf("Debug Level: %d\n", Debugger::gDEBUG_LEVEL);
    return NO_ERROR;
}

/*********************************************************
 * MIDI mode (enable/disable MIDI processing)
 *********************************************************/
int c_midi_mode(token_list* t) {
    unsigned int mode = 0;
    if (t->n > 1) {
        if (get_uint(t, T_PARAM1, &mode) != NO_ERROR) {
            return ERR_PARAM_VAL;
        }
        Debugger::gMidiMode = (mode == 0) ? false : true;
    }
    std::printf("MIDI Mode: %s\n", Debugger::gMidiMode ? "ON" : "OFF");
    return NO_ERROR;
}

/*********************************************************
 * MIDI Panel mode (enable/disable panel scan/Tick for A/B comparison)
 *********************************************************/
int c_midi_panel_mode(token_list* t) {
    unsigned int mode = 0;
    if (t->n > 1) {
        if (get_uint(t, T_PARAM1, &mode) != NO_ERROR) {
            return ERR_PARAM_VAL;
        }
        Debugger::gMidiPanelMode = (mode == 0) ? false : true;
    }
    std::printf("MIDI Panel Mode: %s\n", Debugger::gMidiPanelMode ? "ON" : "OFF");
    return NO_ERROR;
}

/*********************************************************
 * MIDI channel status
 *********************************************************/
// デバッグ専用の Single Writer Rule 例外: gPanelChannelBitmap の書き手は本来
// MidiPanelTask のみ（design_concurrency.md の Single Writer Rule）。Panel 接続中はこのコマンドの
// 効果が次回スキャン（MIDI_PANEL_PERIOD_MS 周期）で上書きされる。
 int c_midi_channel_status(token_list* t) {
    unsigned int status = 0;
    if (t->n > 1) {
        if (get_uint(t, T_PARAM1, &status) != NO_ERROR) {
            return ERR_PARAM_VAL;
        }
        gPanelChannelBitmap = status & 0xffff;
    }
    std::printf("MIDI Channel ON/OFF Status: $%04x\n", gPanelChannelBitmap);
    std::printf("CH  ");
    for (int i = 1; i <= 16; i++) {
        std::printf("%2d  ", i);
    }
    std::printf("\n   ");
    for (int i = 0; i < 16; i++) {
            std::printf("%s ", (gPanelChannelBitmap & (1 << i)) ? " ON" : "OFF");
    }
    std::printf("\n");
    return NO_ERROR;
 }

/*********************************************************
 * MIDI Reset
 *********************************************************/
int c_midi_reset(token_list* t) {
    Debugger::SendCommand(Debugger::DebugCommandId::MidiReset, 0);
    return NO_ERROR;
}

/*********************************************************
 * Dump MIDI Channel parameters
 *********************************************************/
int c_midi_dump_channel(token_list* t) {
    if (t->n == 1) {
        // Dump all channels.
        Debugger::SendCommand(Debugger::DebugCommandId::DumpChannel, 0xff);
    } else if (t->n > 1) {
        // Dump specified channel.
        unsigned int ch = 0;
        get_uint(t, T_PARAM1, &ch);
        if (ch < MIDI_CHANNELS) {
            Debugger::SendCommand(Debugger::DebugCommandId::DumpChannel,
                                  static_cast<uint8_t>(ch));
        }
    }
    return NO_ERROR;
}

/*********************************************************
 * Dump MIDI Voice parameters
 *********************************************************/
int c_midi_dump_voice(token_list* t) {
    (void)t;
    Debugger::SendCommand(Debugger::DebugCommandId::DumpVoice, 0);
    return NO_ERROR;
}

/*********************************************************
 * Dump Volume Table
 *********************************************************/
int c_volume_table(token_list* t) {
    (void)t;

    const auto& table = Platform::VolumeController::GetInstance().GetVolumeTable();
    static constexpr const char* chip_names[] = {"CHIP_ADR0", "CHIP_ADR1"};
    static constexpr char channel_names[] = {'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H'};

    std::printf("\n=== NJU72343 Volume Table ===\n");
    std::printf("(shadow values: last values sent by VolumeController)\n");
    for (size_t chip = 0; chip < Platform::VolumeController::kChipCount; ++chip) {
        std::printf("%s:", chip_names[chip]);
        for (size_t ch = 0; ch < Platform::VolumeController::kChannelCount; ++ch) {
            const auto& value = table[chip][ch];
            std::printf(" %c=", channel_names[ch]);
            if (value.muted) {
                std::printf("Mute");
            } else {
                const int16_t abs_db_x2 = (value.db_x2 < 0) ? -value.db_x2 : value.db_x2;
                std::printf("%s%d.%d ",
                            (value.db_x2 < 0) ? "-" : "",
                            abs_db_x2 / 2,
                            (abs_db_x2 % 2) ? 5 : 0);
            }
        }
        std::printf(" (dB)\n");
    }
    return NO_ERROR;
}

namespace {

bool volume_chip_addr(unsigned int chip_idx, uint8_t* chip_addr) {
    if (chip_idx >= Platform::VolumeController::kChipCount) {
        return false;
    }
    *chip_addr = Platform::VolumeController::kChipAddr[chip_idx];
    return true;
}

}  // namespace

/*********************************************************
 * Set raw NJU72343 channel value
 *********************************************************/
int c_volume_raw(token_list* t) {
    if (t->n < 4) {
        return ERR_PARAM_MISS;
    }

    unsigned int chip_idx = 0;
    unsigned int channel  = 0;
    unsigned int value    = 0;
    if (get_uint(t, T_PARAM1, &chip_idx) != NO_ERROR ||
        get_uint(t, T_PARAM2, &channel) != NO_ERROR ||
        get_uint(t, T_PARAM3, &value) != NO_ERROR) {
        return ERR_PARAM_VAL;
    }
    if (channel > 7 || value > 255) {
        return ERR_PARAM_VAL;
    }

    uint8_t chip_addr = 0;
    if (!volume_chip_addr(chip_idx, &chip_addr)) {
        return ERR_PARAM_VAL;
    }

    Platform::VolumeController::GetInstance().SetVolumeRaw(
        chip_addr, static_cast<uint8_t>(channel), static_cast<uint8_t>(value));
    std::printf("vraw: chip=%u ch=%u val=0x%02x\n", chip_idx, channel, value);
    return NO_ERROR;
}

/*********************************************************
 * Zero Cross Detection control
 *********************************************************/
int c_volume_zc(token_list* t) {
    if (t->n < 2) {
        return ERR_PARAM_MISS;
    }

    unsigned int enabled = 0;
    if (get_uint(t, T_PARAM1, &enabled) != NO_ERROR || enabled > 1) {
        return ERR_PARAM_VAL;
    }

    Platform::VolumeController::GetInstance().SetZeroCrossDetection(enabled != 0);
    std::printf("volzc: Zero Cross Detection %s\n", enabled ? "ON" : "OFF");
    return NO_ERROR;
}

/*********************************************************
 * FM TL Trim
 *********************************************************/
int c_trim(token_list* t) {
#if ENABLE_FM_TL_TRIM
    if (t->n > 1) {
        unsigned int mode = 0;
        const int err = get_uint(t, T_PARAM1, &mode);
        if (err != NO_ERROR) {
            return err;
        }
        if (mode > 1) {
            return ERR_PARAM_VAL;
        }
        Debugger::SendCommand(Debugger::DebugCommandId::TlTrim,
                              static_cast<uint8_t>(mode));
        std::printf("FM TL Trim: %s\n", mode ? "ON" : "OFF");
    } else {
        std::printf("FM TL Trim: %s\n", OpnBase::IsTLTrimEnabled() ? "ON" : "OFF");
    }
#else
    if (t->n > 1) {
        return ERR_PARAM_VAL;
    }
    std::printf("FM TL Trim: unavailable (disabled at compile time)\n");
#endif
    return NO_ERROR;
}

/*********************************************************
 * Rhythm vs FM level balance
 *********************************************************/
int c_rmix(token_list* t) {
    if (t->n > 1) {
        unsigned int offset = 0;
        if (get_uint(t, T_PARAM1, &offset) != NO_ERROR ||
            offset > static_cast<unsigned int>(RHYTHM_LEVEL_OFFSET_MAX)) {
            return ERR_PARAM_VAL;
        }
        Debugger::SendCommand(Debugger::DebugCommandId::RhythmMix,
                              static_cast<uint8_t>(offset));
        std::printf("Rhythm Level Offset: %d step(s) (~%.1f dB)\n",
                    static_cast<int>(offset),
                    static_cast<double>(offset) * 0.75);
    } else {
        std::printf("Rhythm Level Offset: %d step(s) (~%.1f dB)\n",
                    static_cast<int>(g_rhythm_level_offset),
                    static_cast<double>(g_rhythm_level_offset) * 0.75);
    }
    return NO_ERROR;
}

/*********************************************************
 * MIDI Program (PG) per channel
 *********************************************************/
int c_midi_program(token_list* t) {
    (void)t;
    Debugger::SendCommand(Debugger::DebugCommandId::DumpProgram, 0);
    return NO_ERROR;
}

/*********************************************************
 * Vibrato override (A-B listening / comparison)
 *********************************************************/
static const char* VibOverrideLabel(VibOverride mode) {
    switch (mode) {
    case VibOverride::Off:
        return "OFF";
    case VibOverride::On:
        return "ON";
    case VibOverride::Auto:
        return "AUTO";
    }
    return "AUTO";
}

int c_vibrato(token_list* t) {
    if (t->n > 1) {
        unsigned int mode = 0;
        if (get_uint(t, T_PARAM1, &mode) != NO_ERROR || mode > 2) {
            return ERR_PARAM_VAL;
        }
        Debugger::SendCommand(Debugger::DebugCommandId::VibratoOverride,
                              static_cast<uint8_t>(mode));
        std::printf("Vibrato Override: %s\n",
                    VibOverrideLabel(static_cast<VibOverride>(mode)));
    } else {
        std::printf("Vibrato Override: %s\n", VibOverrideLabel(g_vib_override));
    }
    return NO_ERROR;
}

/*********************************************************
 * Statistics
 *********************************************************/
// 各タスクのスタックの最小残量と、FreeRTOSとC++のヒープの残量を表示する
void PrintTaskStats() {
    constexpr UBaseType_t kMaxTasks = 16;
    static TaskStatus_t tasks[kMaxTasks];
    const UBaseType_t count = uxTaskGetSystemState(tasks, kMaxTasks, nullptr);
    std::printf("Task        : Prio  Min free stack [bytes]\n");
    for (UBaseType_t i = 0; i < count; ++i) {
        std::printf("%-12s: %4u  %u\n", tasks[i].pcTaskName,
                    static_cast<unsigned>(tasks[i].uxCurrentPriority),
                    static_cast<unsigned>(tasks[i].usStackHighWaterMark * sizeof(StackType_t)));
    }
    std::printf("RTOS heap   : free %u, min free %u / %u\n",
                static_cast<unsigned>(xPortGetFreeHeapSize()),
                static_cast<unsigned>(xPortGetMinimumEverFreeHeapSize()),
                static_cast<unsigned>(configTOTAL_HEAP_SIZE));
    const Platform::CppHeapInfo heap = Platform::GetCppHeapInfo();
    std::printf("C++ heap    : min free %u / %u\n", static_cast<unsigned>(heap.unused),
                static_cast<unsigned>(heap.total));
}

int c_midi_stats(token_list* t) {
    (void)t;
    PrintTaskStats();
    Debugger::SendCommand(Debugger::DebugCommandId::Stats, 0);
    return NO_ERROR;
}

#if BUILD_SD_CARD
/*********************************************************
 * SMF Player（design_smf_player.md）
 * すべてfire-and-forget: SmfPlayerTaskへ通知するだけで、応答は待たない。
 * 実行結果はSmfPlayerTask自身が標準出力へ表示する。
 *********************************************************/
int c_smf_play(token_list* t) {
    unsigned int index = 0;
    if (get_uint(t, T_PARAM1, &index) != NO_ERROR) {
        return ERR_PARAM_MISS;
    }
    SmfPlayer::RequestPlay(static_cast<uint16_t>(index));
    return NO_ERROR;
}

int c_smf_stop(token_list* t) {
    (void)t;
    SmfPlayer::RequestStop();
    return NO_ERROR;
}

int c_smf_pause(token_list* t) {
    (void)t;
    SmfPlayer::RequestPause();
    return NO_ERROR;
}

int c_smf_resume(token_list* t) {
    (void)t;
    SmfPlayer::RequestResume();
    return NO_ERROR;
}

int c_smf_playlist(token_list* t) {
    unsigned int position = 0;
    if (get_uint(t, T_PARAM1, &position) != NO_ERROR) {
        return ERR_PARAM_MISS;
    }
    SmfPlayer::RequestPlayPlaylist(static_cast<uint16_t>(position));
    return NO_ERROR;
}

int c_smf_next(token_list* t) {
    (void)t;
    SmfPlayer::RequestNext();
    return NO_ERROR;
}

int c_smf_prev(token_list* t) {
    (void)t;
    SmfPlayer::RequestPrev();
    return NO_ERROR;
}

int c_smf_repeat(token_list* t) {
    unsigned int mode = 0;
    if (get_uint(t, T_PARAM1, &mode) != NO_ERROR) {
        return ERR_PARAM_MISS;
    }
    if (mode > static_cast<unsigned int>(RepeatMode::Loop)) {
        return ERR_PARAM_VAL;
    }
    SmfPlayer::RequestSetRepeat(static_cast<RepeatMode>(mode));
    return NO_ERROR;
}

int c_smf_shuffle(token_list* t) {
    unsigned int on = 0;
    if (get_uint(t, T_PARAM1, &on) != NO_ERROR) {
        return ERR_PARAM_MISS;
    }
    if (on > 1) {
        return ERR_PARAM_VAL;
    }
    SmfPlayer::RequestSetShuffle(on != 0);
    return NO_ERROR;
}

int c_smf_playmode(token_list* t) {
    unsigned int mode = 0;
    if (get_uint(t, T_PARAM1, &mode) != NO_ERROR) {
        return ERR_PARAM_MISS;
    }
    if (mode > static_cast<unsigned int>(PlaybackMode::Continuous)) {
        return ERR_PARAM_VAL;
    }
    SmfPlayer::RequestSetPlaybackMode(static_cast<PlaybackMode>(mode));
    return NO_ERROR;
}

int c_smf_ls(token_list* t) {
    (void)t;
    SmfPlayer::RequestLs();
    return NO_ERROR;
}

int c_smf_mount(token_list* t) {
    (void)t;
    SmfPlayer::RequestMount();
    return NO_ERROR;
}

int c_tone_list(token_list* t) {
    (void)t;
    SmfPlayer::RequestToneList();
    return NO_ERROR;
}

int c_tone_select(token_list* t) {
    unsigned int position = 0;
    if (get_uint(t, T_PARAM1, &position) != NO_ERROR) {
        return ERR_PARAM_MISS;
    }
    if (position > 0xffff) {
        return ERR_PARAM_VAL;
    }
    SmfPlayer::RequestSelectToneSet(static_cast<uint16_t>(position));
    return NO_ERROR;
}

#if ENABLE_CSM
int c_csm_list(token_list* t) {
    (void)t;
    SmfPlayer::RequestCsmList();
    return NO_ERROR;
}

int c_csm_select(token_list* t) {
    unsigned int position = 0;
    if (get_uint(t, T_PARAM1, &position) != NO_ERROR) {
        return ERR_PARAM_MISS;
    }
    if (position > 0xffff) {
        return ERR_PARAM_VAL;
    }
    SmfPlayer::RequestSelectCsmSet(static_cast<uint16_t>(position));
    return NO_ERROR;
}
#endif
#endif

}  // namespace

/*********************************************************
 * FreeRTOS Task Entry
 *********************************************************/
void DebuggerTask(void* param) {
    (void)param;
    debugger_main();    // never returns
    vTaskDelete(nullptr);
}
