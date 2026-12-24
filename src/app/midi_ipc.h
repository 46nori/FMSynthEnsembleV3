//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#pragma once

#include <atomic>
#include "config.h"
#if ENABLE_MIDI_TIMING_STATS
#include <cstddef>
#endif
#include <cstdint>
#include "FreeRTOS.h"
#include "queue.h"
#include "MidiMessage.h"

/** @brief Core1 で処理する MIDI イベント（到着順の単一 FIFO） */
extern QueueHandle_t gMidiQueue;
extern QueueHandle_t gMidiControlQueue;

extern volatile uint16_t gPanelChannelBitmap;   // パネルのチャンネルスイッチ状態 (bit=1: ON, 0: OFF)
extern volatile uint16_t gLastNoteOnBitmap;     // 各チャンネルの発音中ビットマップ (bit=1: 発音中)

// MidiEngineTask が MIDI Reset を実際に適用するたびに +1 する単調増加カウンタ。
// MidiPanelTask はこれの変化を検出して、パネル LED の Reset 通知点滅をトリガーする。
extern volatile uint32_t gResetPulseSeq;

// 直近の Reset の内容。表示に使う
struct ResetStatus {
    uint8_t profile;  // MidiProfile
    uint8_t tone;     // Reset の後に使う ROM の音色セット（ToneBank::RomSetId）か kResetToneLoaded
    bool    held;     // ROM の音色セットを固定していて、Reset が切り替えなかった
};
constexpr uint8_t kResetToneLoaded = 0xff;  // ResetStatus::tone: 読み込んだ音色セットを使っている

constexpr uint32_t PackResetStatus(const ResetStatus& status) {
    return static_cast<uint32_t>(status.profile) | (static_cast<uint32_t>(status.tone) << 8) |
           (static_cast<uint32_t>(status.held ? 1 : 0) << 16);
}
constexpr ResetStatus UnpackResetStatus(uint32_t packed) {
    return {static_cast<uint8_t>(packed), static_cast<uint8_t>(packed >> 8), ((packed >> 16) & 1) != 0};
}
// ResetStatus を 1 語にまとめたもの。別の Reset の内容と混ざらないように、1 回で読み書きする。
// MidiEngineTask が gResetPulseSeq を進める前に release で書き、InfoScreenTask は gResetPulseSeq の変化を見てから acquire で読む
extern std::atomic<uint32_t> gResetStatus;

// Reset がキュー満杯時に消失するのを防ぐフォールバックフラグ。
// Reset のキュー送信に失敗した場合のみ true にセットされ、
// MidiEngineTask が gMidiQueue をドレインした後に確認してクリアする。
extern std::atomic<bool> gPendingReset;
// gPendingReset が補う Reset に、規格を宣言するものが含まれていたか（MidiProfile。0 は宣言なし）。
// MidiEngineTask が取得とクリアを同時に行う
extern std::atomic<uint8_t> gPendingResetProfile;
// 最後に届いた、規格を宣言する Reset の規格（MidiProfile）。MidiIpcSendStreamReset() がキューへ入れる前に書く。
// MidiEngineTask は、届いた順に処理できない gPendingReset の分でこれを使い、最後に届いた規格を残す。
// ROM の音色セットの固定をやめるときにも使う
extern std::atomic<uint8_t> gLatestResetProfile;

// MidiEngineTask が ToneBankUnload を処理するたびに +1 する。要求側は送った数と比べて完了を知る
extern std::atomic<uint32_t> gToneBankUnloadSeq;

#if ENABLE_MIDI_TIMING_STATS
constexpr size_t kMidiTimingOutlierCount = 8;

struct MidiTimingSample {
    uint32_t      queue_delay_us;
    uint32_t      execution_us;
    uint16_t      queue_depth;
    MidiEventType type;
    uint8_t       channel;
    uint8_t       data1;
    uint8_t       data2;
};
#endif

struct MidiIpcStats {
    uint32_t midi_queue_drop_count;
    uint32_t midi_control_queue_drop_count;
    uint32_t midi_reset_queue_drop_count;
#if ENABLE_MIDI_TIMING_STATS
    uint16_t midi_queue_high_water_mark;
    uint32_t midi_note_queue_delay_max_us;
    uint32_t midi_note_off_queue_delay_max_us;
    uint32_t midi_effect_queue_delay_max_us;
    uint32_t midi_note_execution_max_us;
    uint32_t midi_effect_execution_max_us;
    uint32_t midi_vibrato_execution_max_us;
    MidiTimingSample delay_outliers[kMidiTimingOutlierCount];
    MidiTimingSample execution_outliers[kMidiTimingOutlierCount];
#endif
};

/**
 * @brief MIDI 用タスク間通信 (MIDIイベントキューとコントロールイベントキュー) の初期化
 * @return 初期化成功なら true、失敗なら false
 * @details MidiEngineTask と UsbMidiTask の起動前に呼び出しておくこと。
 *          失敗した場合はキューが nullptr のままになるので、以降のキュー使用はすべて失敗する。
 */
bool MidiIpcInitialize();

/**
 * @brief Core1 で処理する MIDI イベントを到着順の単一キューへ送信
 */
bool MidiIpcSendMidiEvent(const MidiEvent& event);

/**
 * @brief Core1 で処理する MIDI イベントを、空きができるまで待って送信
 * @details Stop/Pause時のAll Notes Offなど、破棄できないクリーンアップ専用。
 *          通常の演奏イベントにはMidiIpcSendMidiEvent()を使う。
 */
bool MidiIpcSendMidiEventGuaranteed(const MidiEvent& event);

/**
 * @brief MIDI の流れに含まれる Reset を、演奏イベントと同じ到着順で gMidiQueue へ送信
 * @param profile 規格を宣言する Reset の規格。System Reset は None
 * @return キューが満杯なら false。その Reset は gPendingReset が補うので失われない
 * @details 別のキューで送ると、直後に届いた Program Change などが先に実行され、Reset で消える
 */
bool MidiIpcSendStreamReset(MidiProfile profile, uint32_t timestamp_us);

#if ENABLE_MIDI_TIMING_STATS
/**
 * @brief Core1 でのキュー滞留時間とイベント実行時間を記録
 * @details MidiEngineTask の単一 Consumer からのみ呼び出す。
 */
void MidiIpcRecordMidiEventTiming(const MidiEvent& event, UBaseType_t queue_depth,
                                  uint32_t dequeue_us, uint32_t completed_us);

/**
 * @brief Core1 のビブラート1周期分の実行時間を記録
 * @details MidiEngineTask の単一 Consumer からのみ呼び出す。
 */
void MidiIpcRecordVibratoTiming(uint32_t execution_us);
#endif

/**
 * @brief MIDIコントロールイベントキューに MIDIコントロールイベントを送信する
 * @param event 送信する MIDIコントロールイベント
 * @return 送信成功なら true、キューが満杯などで送信できない場合は false
 * @details パネルとデバッガからの Reset は、他の制御イベントより先に処理されるようキューの先頭に入れる
 */
bool MidiIpcSendMidiControl(const MidiControlEvent& event);

/**
 * @brief MIDI IPC の統計情報を取得する
 * @return 統計情報を格納した MidiIpcStats 構造体
 */
MidiIpcStats MidiIpcGetStats();
