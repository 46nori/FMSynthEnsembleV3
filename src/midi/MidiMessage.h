//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#pragma once

#include <cstdint>

enum class MidiEventType : uint8_t {
    NoteOff,
    NoteOn,
    PolyAftertouch,
    ControlChange,
    ProgramChange,
    ChannelAftertouch,
    PitchBend,
    ChannelMode,
    Reset,  // GM / XG / GS のリセット SysEx か System Reset。data1 は MidiProfile
};

struct MidiEvent {
    MidiEventType   type;
    uint8_t         channel;
    uint8_t         data1;
    uint8_t         data2;
    uint8_t         size;
    uint32_t        timestamp_us;
};

inline bool MidiEventIsNote(MidiEventType type) {
    return type == MidiEventType::NoteOn || type == MidiEventType::NoteOff;
}

inline bool MidiEventIsNote(const MidiEvent& evt) {
    return MidiEventIsNote(evt.type);
}

/** @brief NoteOff または NoteOn velocity=0 */
inline bool MidiEventIsNoteOff(const MidiEvent& evt) {
    return evt.type == MidiEventType::NoteOff
        || (evt.type == MidiEventType::NoteOn && evt.data2 == 0);
}

/** @brief 演奏データが宣言する音源の規格。リセットを伴う */
enum class MidiProfile : uint8_t {
    None,  // 規格の宣言を伴わないリセット（System Reset、パネル、デバッガ）
    Gm,
    Xg,
    Gs,
};

enum class MidiControlType : uint8_t {
    Reset,           // パネルとデバッガからのリセット。MIDI の流れに含まれるものは MidiEventType::Reset
    DebugDumpChannel,
    DebugDumpVoice,
    DebugDumpProgram,
    DebugStats,
    DebugVibratoOverride,
    DebugTlTrim,
    RhythmLevelOffset,
    ToneBankUnload,  // 発音を止めて、読み込んだ音色バンクを捨てる
    ToneRomSelect,   // ROM の音色セットを固定する、または固定をやめる（value）
};

struct MidiControlEvent {
    MidiControlType type;
    uint8_t         channel;
    uint8_t         value;    // ToneRomSelect: 0 は固定をやめる（Auto）、1 以上は固定する FmToneRomId + 1。それ以外は 0
    uint32_t        timestamp_us;
};
