//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#pragma once

#include "FreeRTOS.h"
#include "task.h"

// ----------------------------------------------------------------------------
// Task priorities
//   configMAX_PRIORITIES = 32 (FreeRTOSConfig.h)
//   Higher number = higher priority
// ----------------------------------------------------------------------------
// CsmFrameTask は MidiEngineTask より高く（フレーム処理を MIDI に潰されない）
static constexpr UBaseType_t TASK_PRIORITY_CSM         = configMAX_PRIORITIES - 1; // 31 (Core1)
static constexpr UBaseType_t TASK_PRIORITY_MIDI_ENGINE = configMAX_PRIORITIES - 2; // 30 (Core1)
static constexpr UBaseType_t TASK_PRIORITY_USB         = configMAX_PRIORITIES - 3; // 29 (Core0)
// SmfPlayerTaskはUSBライブ入力の取りこぼしを防ぐためUSBより下、SDカードのブロッキング
// I/OがMidiPanelTaskの周期スキャンより優先されるようMidiPanelより上に置く。
static constexpr UBaseType_t TASK_PRIORITY_SMF_PLAYER  = configMAX_PRIORITIES - 4; // 28 (Core0)
static constexpr UBaseType_t TASK_PRIORITY_MIDI_PANEL  = configMAX_PRIORITIES - 5; // 27 (Core0)
static constexpr UBaseType_t TASK_PRIORITY_INFO_SCREEN = 2;                        //  2 (Core0)
static constexpr UBaseType_t TASK_PRIORITY_DEBUG       = 1;                        //  1 (Core0)

// ----------------------------------------------------------------------------
// Task stack sizes (in words; 1 word = 4 bytes on Cortex-M33)
// ----------------------------------------------------------------------------
static constexpr uint32_t TASK_STACK_CSM         = 512; // 2KB
static constexpr uint32_t TASK_STACK_MIDI_ENGINE = 640; // 2.5KB（MIDI + TickVibrato）
static constexpr uint32_t TASK_STACK_USB         = 768; // 3KB
// FatFsのパス操作（f_open、f_opendir、f_readdir、f_close）は、呼び出しごとにLFN 512バイトと
// exFAT 608バイトの作業バッファをスタックに置く。その上に、曲の開始処理の約1.5KBと、
// フォルダの走査の再帰（kMaxDirectoryDepth段）が重なる
static constexpr uint32_t TASK_STACK_SMF_PLAYER  = 1536; // 6KB
static constexpr uint32_t TASK_STACK_MIDI_PANEL  = 256; // 1KB
// LcdMenuのMenuScreen構築・CharacterDisplayRendererの文字列組み立てで使うスタックに
// 余裕を持たせた値。FatFsは呼ばない（SDカードの走査はSmfPlayerTaskに頼む）。
static constexpr uint32_t TASK_STACK_INFO_SCREEN = 768; // 3KB
static constexpr uint32_t TASK_STACK_DEBUG       = 384; // 1.5KB

// ----------------------------------------------------------------------------
// Core affinity masks (RP2350 dual-core SMP)
//
// After vTaskStartScheduler(): CsmFrameTask / MidiEngineTask are pinned to core 1
// and can drive the FM bus (PIO SM_WRITE). If the debugger halts only core 0 while
// core 1 still runs, /WR can continue — fix SMP halt (OpenOCD rp2350.cfg USE_CORE=SMP).
// Before the scheduler starts (e.g. SetupFmModules failure in main), those tasks do
// not exist; any /WR activity while halted there is not "MIDI in the background".
// CPU debug halt never freezes PIO; an SM only stops issuing strobes when stalled
// (e.g. SM_WRITE on pull block with an empty TX FIFO).
// ----------------------------------------------------------------------------
static constexpr UBaseType_t AFFINITY_CORE0 = (1u << 0);
static constexpr UBaseType_t AFFINITY_CORE1 = (1u << 1);

// ----------------------------------------------------------------------------
// MidiPanel fixed period
// ----------------------------------------------------------------------------
static constexpr uint32_t MIDI_PANEL_PERIOD_MS = 4;

// ----------------------------------------------------------------------------
// InfoScreen (LcdMenu) polling period
// ----------------------------------------------------------------------------
// ジョイスティックの応答性のため、演奏状態に関わらず常時この周期で起床する。
// OpnMidiPanelDriverのデバウンス確定周期(4列 x MIDI_PANEL_PERIOD_MS = 16ms)より
// 短いため、取りこぼしは無い。
static constexpr uint32_t INFO_SCREEN_POLL_PERIOD_MS = 20;

// System Info画面のVoice/CSM数の更新周期。表示内容が変わらなくても再描画のたびに
// I2Cで3行書き直すため、ジョイスティックのポーリング周期とは分けて緩くする。
static constexpr uint32_t INFO_SCREEN_SYSINFO_REFRESH_MS = 1000;
