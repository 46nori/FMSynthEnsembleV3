//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#pragma once

// アプリケーション（独自に設計した部分）のビルド時設定。どのレイヤから include してもよい。
//
// - ここに置くもの: 独自コンポーネントの有無、動作方針のフラグ、数値の上限・レンジ、
//   診断用の切り替え。値（#define / constexpr）だけを置き、他のプロジェクトヘッダに依存しない
// - ここに置かないもの: 外部ライブラリ・SDK の構成・特定ハードウェアに依存するコンポーネントの
//   有無。これはルート CMakeLists.txt の fmse_build_option() で宣言し、build_config.h に生成される
// - タスクの優先度・スタックは app/task_config.h、ピン割り当ては platform/ に置く

// 構造に関するオプション（BUILD_SD_CARD など。CMake が生成）
#include "build_config.h"

// ------------------------------
//  MIDI基本設定関連
// ------------------------------
// システムでサポートするMIDIチャンネル数(1-16)
constexpr int MIDI_CHANNELS = 16;

// ------------------------------
//  LCDメニュー関連
// ------------------------------
// Play SMF画面に並べるSMFファイルの最大数(1-255)
// SDカード上でこれを超えて見つかったファイルはメニューに出ない（シリアルデバッガの
// `play <番号>`からは再生できる）。
// 上限が255なのは、LcdMenuの項目位置(カーソル・表示位置)がuint8_tで、1画面の項目数が
// 最大256のため。256でも収まる計算だが、境界(uint8_tの折り返し)を実機で検証していない
// ので1件の余裕を残している。
// 1件あたり、約21バイトのRAM(ファイル名バッファ)、約12バイトのフラッシュ
// (再生コールバック表と再生関数)、メニュー項目のヒープ数十バイトを使う。
constexpr int MENU_MAX_SMF_FILES = 255;

// ------------------------------
// デバッグ関連
// ------------------------------
// デバッグモードの有効化
#define ENABLE_DEBUG_PRINT                     1

// MIDI キュー滞留・イベント実行時間の詳細計測 (1:有効, 0:無効)
// 診断ビルド用。有効にすると debugger の stats に滞留・実行時間・上位イベントが追加表示される
#define ENABLE_MIDI_TIMING_STATS               0

// FreeRTOS 基本動作確認用のサンプルタスク (1:有効, 0:無効)
// PortA/PortB音外れ診断（sample_task.cpp）を再現させる場合も1にする
#define ENABLE_FREERTOS_SAMPLE_TASK            0

// ------------------------------
//  CSM関連
// ------------------------------
// CSMボイスの有効化
#define ENABLE_CSM                             1

// CSM モードを選ぶ Bank Select MSB (1-127)
// GS のバリエーション (1-63)、XG (64, 126, 127)、GM2 (120, 121) と重ならない値にする
#define CSM_BANK_MSB                           125

// CSM_Nの最大値(1-16)
// (CSM_N_MAX-1) / 4 + 1個のモジュールのCH3を使用するので、その分NoteVoiceの最大数が減る
#define CSM_N_MAX                              12

// CSM NoteOn時に現在の発音と未処理FrameTickを捨てて、新しい発音を優先開始する
// 無効にすると、古い発音が残っている間は新しい発音を開始できなくなるため、通常は有効にする
#define ENABLE_CSM_START_PREEMPT               1

// CSM ユーザーバンクの容量
//   CSM_USER_PHRASE_MAX  : 登録できるフレーズ数 (1-256)。1 件につき約 28 バイトの RAM を使う
//   CSM_USER_BLOCK_COUNT : データ領域のブロック数 (1-16383)。1 ブロックにつき約 242 バイトの RAM を使う
// RP2040 は RAM が少ないので半分にする。PICO_RP2040 は pico-sdk をリンクするターゲットにだけ
// 定義されるので、この 2 つを midi/ と smf/ から参照しないこと
#if defined(PICO_RP2040) && PICO_RP2040
#define CSM_USER_PHRASE_MAX                    128
#define CSM_USER_BLOCK_COUNT                   256
#else
#define CSM_USER_PHRASE_MAX                    256
#define CSM_USER_BLOCK_COUNT                   512
#endif

// ------------------------------
//  FM 音色バンク関連
// ------------------------------
// SD カードの WOPN から読み込めるバンク数 (1-128)
// 1 バンクにつき約 260 バイトの RAM を使う。
#define TONE_BANK_MAX                          32

// 読み込める音色数（全バンクの合計）(1-65534)
// 1 音色につき 31 バイトの RAM を使う。
#define TONE_BANK_TONE_MAX                     512

// 読み込んだ音色の音量を内蔵の音色に合わせる (1:有効, 0:ファイルの値のまま)
// 0:0 バンクから求めた補正値を、読み込んだすべての音色に適用する
#define TONE_BANK_LEVEL_MATCH                  1

// ------------------------------
// エフェクト関連
// ------------------------------
// COARSE TUNEの有効化
#define ENABLE_COARSE_TUNE                     1

// ビブラート（ソフトウェア LFO）
#define VIBRATO_PERIOD_MS                      20
#define VIBRATO_DT_SEC                         (VIBRATO_PERIOD_MS / 1000.0f)
#define VIBRATO_RATE_MIN_HZ                    3.0f
#define VIBRATO_RATE_MAX_HZ                    12.0f
#define VIBRATO_DEPTH_MAX_CENTS                50
#define VIBRATO_DELAY_MAX_MS                   500

// トレモロ（ビブラートと同じソフトウェア LFO を共有）
#define TREMOLO_DEPTH_MAX_STEPS                8    // trdepth=127 のときの最大追加減衰（0.75dB/step、約6dB）

#define MIDI_EVENT_BATCH_MAX                   32

// ------------------------------
// ミックス関連
// ------------------------------
// リズム音源 (RhythmChannel) の RTL/IL 追加減衰 step (1 step = 0.75 dB)。
// FM (NoteVoice) に対してリズムが前に出る場合に増やす。実行時はデバッガ `rmix` / LCD の Settings > RhythmVol でも変更可。
#define RHYTHM_LEVEL_OFFSET                    0

// ------------------------------
// SSG パーカッション（design_ssg_percussion.md 参照）
// ------------------------------
// 1: MIDI ch 10 で、リズム音源で鳴らせない打楽器を SSG で鳴らす。0: パーカッションマップの SSG 無効時の値を使う
#define ENABLE_SSG_PERCUSSION                  1
// エンベロープを進める周期 (ms)。MidiEngineTask の待ちの最小単位が 1 ms なので 1 未満にはできない
#define SSG_PERCUSSION_TICK_MS                 1
// SSG のピークから引く段数 (1 step = 約 3 dB、0-15)。FM・リズム音源に対して SSG が前に出る場合に増やす
#define SSG_PERCUSSION_LEVEL_OFFSET            0
