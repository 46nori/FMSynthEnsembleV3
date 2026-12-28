# MIDI パイプライン設計仕様

MIDI メッセージを受信してから Core1 の `MidiProcessor` に渡すまで（パース・ルーティング・Core 間転送）の設計を定義する。

キューとタスクの構成は [design_concurrency.md](design_concurrency.md) の「Core 間通信（IPC）」、レイヤ構成・依存ルールは [architecture.md](architecture.md) を参照。演奏イベントを到着順の単一 FIFO（`gMidiQueue`）で渡す理由は [ADR 0001](../ADR/0001-single-midi-event-fifo.md) に記録する。受信する CC の範囲は [midi_implementation_chart.md](../midi_implementation_chart.md)。

---

## 目次

1. [設計方針](#1-設計方針)
2. [メッセージ分類とルーティング](#2-メッセージ分類とルーティング)
3. [データ構造](#3-データ構造)
4. [Parser / Controller / SysEx / StreamAssembler API](#4-parser--controller--sysex--streamassembler-api)
5. [Core0 処理フロー](#5-core0-処理フロー)
6. [Core1 処理フロー](#6-core1-処理フロー)
7. [SysEx 対応方針](#7-sysex-対応方針)
8. [エラー処理と監視](#8-エラー処理と監視)
9. [動作保証](#9-動作保証)

---

## 1. 設計方針

### 1.1 Single Parse Rule

- MIDI バイト列の解釈は Core0 の `MidiParser` で **1 回のみ** 行う
- Core1 は構造化済みイベントのみを受け取り、バイト列を再解釈しない

### 1.2 Real-time Safe Path

- Core1 へ送るのは **固定長イベントのみ**
- SysEx のような可変長・高コスト処理は Core0 側に閉じる

### 1.3 Policy / Data 分離

- 対応 CC の番号と意味は `MidiController` に集約し、Core0 と Core1 で共有する
- SysEx の分類は `MidiSysEx::Classify()` に集約する
- Parse と Route を分離することで、ルーティング変更が Parser に影響しない

---

## 2. メッセージ分類とルーティング

| 種別 | 例 | Core0 処理 | Core1 転送 |
|---|---|---|---|
| Channel Voice（Note） | NoteOn/Off | パース → Forward | `gMidiQueue`（`timestamp_us` 付与） |
| Channel Voice（その他） | 対応 CC, PC, PitchBend | パース → Forward | `gMidiQueue`（`timestamp_us` 付与） |
| 未対応 Channel Voice | Aftertouch、CC#74 等 | Drop | なし |
| Channel Mode | CC#120, #121, #123 | パース → Forward | `gMidiQueue`（`timestamp_us` 付与） |
| SysEx 標準リセット | GM_SYSTEM_ON / XG_RESET / GS_RESET | `MidiEventType::Reset` に変換 | `gMidiQueue`（`timestamp_us` 付与） |
| SysEx 独自拡張 | `F0 7D 46 4D <cmd>…F7` | USB: CSM ユーザーバンクの登録・消去と音色セットの読み込み、SMF: Drop | なし |
| SysEx その他 | 上記以外 | Drop | なし |
| System Reset | 0xFF | `MidiEventType::Reset` に変換 | `gMidiQueue`（`timestamp_us` 付与） |
| System Realtime | 0xF8–0xFE | Drop | なし |
| System Common | Song Position 等 | Drop | なし |
| 不正フォーマット | — | Drop | なし |

### 2.1 Core1 へ転送する Channel Voice

対応 CC の番号と意味は `MidiController.h` の `ClassifyMidiController()` に集約し、`IsSupportedMidiEvent()` が Core1 への転送可否を決める。`MidiProcessor` も同じ `MidiControllerAction` を使うため、CC 番号を二重管理しない。

`IsSupportedMidiEvent()` が true になるのは、[midi_implementation_chart.md](../midi_implementation_chart.md) で受信 ◯、かつ `MidiProcessor::Exec` が実際にディスパッチするものである。音源が扱わないメッセージを Core0 で捨てることで、`gMidiQueue` に無効なイベントが混ざらない。

| 種別 | 判定 |
|---|---|
| NoteOn / NoteOff | Forward |
| Program Change | Forward |
| Pitch Bend | Forward |
| CC#0, 1, 6, 7, 10, 11, 16, 17, 32, 38, 64, 92, 98–101 | Forward |
| CC#120, 121, 123（Channel Mode） | Forward |
| Poly / Channel Aftertouch | Drop |
| 上記以外の CC / Channel Mode（CC#74 等、CC#124–127 等） | Drop |

CC#38（Data Entry LSB）は音響には使わないが、RPN/NRPN 経路として受信するため Forward する。

---

## 3. データ構造

ファイル位置: `src/midi/MidiMessage.h`

### 3.1 Core 間イベント（固定長）

```cpp
enum class MidiEventType : uint8_t {
    NoteOff,
    NoteOn,
    PolyAftertouch,
    ControlChange,
    ProgramChange,
    ChannelAftertouch,
    PitchBend,
    ChannelMode,
};

struct MidiEvent {
    MidiEventType type;
    uint8_t channel;        // 0–15
    uint8_t data1;          // note / cc / program 等
    uint8_t data2;          // velocity / value 等
    uint8_t size;           // 2 or 3
    uint32_t timestamp_us;  // gMidiQueue 投入時に time_us_64() を付与
};
```

### 3.2 制御イベント（SysEx 等）

```cpp
enum class MidiControlType : uint8_t {
    Reset,                 // GM_SYSTEM_ON / XG_RESET / GS_RESET
    DebugDumpChannel,      // デバッグ: チャンネルダンプ
    DebugDumpVoice,        // デバッグ: Voice ダンプ
    DebugDumpProgram,      // デバッグ: Program (Bank/PG) ダンプ
    DebugStats,            // デバッグ: 統計情報
    DebugVibratoOverride,  // デバッグ: ビブラート強制モード
    DebugTlTrim,           // デバッグ: FM TL Trim ON/OFF
    RhythmLevelOffset,     // リズムレベルオフセット（デバッガ rmix / LCD の RhythmVol）
    ToneBankUnload,        // 発音を止めて、読み込んだ音色バンクを捨てる
    ToneRomSelect,         // ROM の音色セットを固定する、または固定をやめる
};

struct MidiControlEvent {
    MidiControlType type;
    uint8_t         channel;    // 意味は type ごとに異なる（下表）
    uint8_t         profile;    // Reset: MidiProfile。それ以外は 0
    uint8_t         value;      // ToneRomSelect: 0 は固定をやめる（Auto）、1 以上は固定する FmToneRomId + 1。それ以外は 0
    uint32_t        timestamp_us;
};
```

`channel` はイベント種別ごとに意味が異なる汎用フィールドで、対象 MIDI チャンネルに限らない。

| `type` | `channel` の意味 |
|---|---|
| `Reset` | 未使用 |
| `DebugDumpChannel` | 対象 MIDI チャンネル (0–15)。`0xff` は全チャンネル |
| `DebugDumpVoice` | 未使用（全 Voice をダンプ） |
| `DebugDumpProgram` | 未使用（全チャンネルの Bank/PG をダンプ） |
| `DebugStats` | 未使用 |
| `DebugVibratoOverride` | ビブラート強制モード値（`VibOverride` 列挙） |
| `DebugTlTrim` | FM TL Trim の ON/OFF（0/1） |
| `RhythmLevelOffset` | リズムレベルオフセット（0–`RHYTHM_LEVEL_OFFSET_MAX`(31)）。範囲外は無視する |
| `ToneBankUnload` | 未使用 |
| `ToneRomSelect` | 未使用（`value` を使う） |

---

## 4. Parser / Controller / SysEx / StreamAssembler API

ファイル位置: `src/midi/MidiParser.h/.cpp`, `src/midi/MidiController.h`,
`src/midi/MidiSysEx.h/.cpp`, `src/midi/MidiStreamAssembler.h/.cpp`

```cpp
class MidiParser {
public:
    static bool TryParseEvent(const uint8_t* raw, uint8_t len, MidiEvent& out);
    static uint8_t MessageSizeForStatus(uint8_t status);
    static bool IsRealtimeStatus(uint8_t status);
};

enum class MidiControllerAction : uint8_t {
    Unsupported,
    BankSelectMsb,
    Modulation,
    // ...
    AllNotesOff,
};

constexpr MidiControllerAction ClassifyMidiController(uint8_t controller);
constexpr bool IsSupportedMidiEvent(const MidiEvent& event);

enum class MidiProfile : uint8_t { None, Gm, Xg, Gs };

enum class MidiSysExKind : uint8_t {
    Drop,
    GmReset,
    XgReset,
    GsReset,
    Vendor,
};

namespace MidiSysEx {
MidiSysExKind Classify(const uint8_t* raw, uint16_t len);
MidiProfile ProfileOf(MidiSysExKind kind);
}

class IMidiStreamSink {
public:
    virtual void OnMidiEvent(const MidiEvent& event) = 0;
    virtual void OnProfileReset(MidiProfile profile) = 0;
    virtual void OnVendorSysEx(uint8_t cmd, const uint8_t* payload, uint16_t len) = 0;
};

class MidiStreamAssembler {
public:
    explicit MidiStreamAssembler(IMidiStreamSink& sink);
    void PushByte(uint8_t value);
};
```

---

## 5. Core0 処理フロー

UsbMidiTask（`src/app/usb_midi_task.cpp`）は `tud_midi_n_stream_read` で最大 32 バイトのチャンクを一度に読み出し、バイトストリームを 1 バイトずつ `MidiStreamAssembler::PushByte()`（`src/midi/MidiStreamAssembler.h/.cpp`）でアセンブルする。これにより Running Status、SysEx の途中分割受信、長い SysEx（最大 256 バイト）を正しく処理できる。

`MidiStreamAssembler` は pico-sdk / FreeRTOS に依存しない（AGENTS.md の `midi/` レイヤ制約）。確定したイベント/SysEx は `IMidiStreamSink` インターフェース経由で通知し、IPC キュー送信・CSM ユーザーバンクや音色バンクへの書き込み・タイムスタンプ付与など副作用を伴う処理は、app 層の実装側に閉じる。演奏イベントとリセットの送信は USB と SMF で同じなので、共通の基底クラス `MidiIpcStreamSink` に置く。独自拡張 SysEx の扱いだけが異なる。

`PushByte()` のバイト処理規則:

| バイト種別 | 処理 |
|---|---|
| System Reset (0xFF) | Running Status と SysEx 受信状態を破棄し `sink.OnProfileReset(MidiProfile::None)` を呼ぶ（SysEx 受信中でも同様） |
| Realtime (0xF8–0xFE) | 即 Drop（Running Status に影響しない） |
| SysEx 開始 (0xF0) | SysEx 蓄積モードに入り Running Status をクリア |
| SysEx 終了 (0xF7) | SysEx 蓄積完了 → `HandleCompleteSysEx()` 呼び出し |
| **SysEx 受信中** の非リアルタイムステータス (0x80–0xF6) | SysEx を暗黙終了（バッファ破棄）し、受信バイトを新規メッセージの先頭として処理（MIDI 1.0 仕様準拠） |
| その他 System (0xF1–0xF6) | Running Status クリア |
| Channel Status (0x80–0xEF) | Running Status に保存、メッセージ長を設定 |
| Data byte (0x00–0x7F) | Running Status のメッセージに蓄積。揃ったら下記ルーティングへ |

メッセージ完成後のルーティング:

```mermaid
flowchart TD
    A["Channel Voice / Mode 完成"] --> B["MidiParser::TryParseEvent"]
    B --> C{"IsSupportedMidiEvent"}
    C -- true --> D["sink.OnMidiEvent →<br>timestamp_us 付与 → gMidiQueue"]
    C -- false --> G["破棄"]

    H["SysEx 完成"] --> I{"MidiSysEx::Classify"}
    I -- "GmReset / XgReset / GsReset" --> J["sink.OnProfileReset(profile) →<br>MidiEventType::Reset（data1 に profile） →<br>gMidiQueue"]
    I -- Vendor --> L["sink.OnVendorSysEx →<br>CSM ユーザーバンク / 音色セット"]
    I -- Drop --> G

    R["System Reset (0xFF)<br>（profile は None）"] --> J
```

`sink` は `MidiStreamAssembler` が受け取る `IMidiStreamSink&`。タイムスタンプ付与と
`gMidiQueue` への投入は `sink.OnMidiEvent` の実装（app 層）が行う。

キュー投入はすべてノンブロッキングで行い、満杯時は Drop と統計更新で処理を継続する。

---

## 6. Core1 処理フロー

Core1（MidiEngineTask）は構造化された `MidiEvent` を受け取り、`MidiProcessor::Exec(const MidiEvent&)` をエントリポイントとして処理する。メインループの構造と処理順序は [design_concurrency.md](design_concurrency.md#32-midienginetaskcore1-固定) を参照。

- `gPanelChannelBitmap` は「パネルのチャンネル有効状態」を表す 16 bit ビットマップ（`bit0 = MIDI ch1` … `bit15 = MIDI ch16`、`1 = 有効`）
- 処理順序は「到着順の演奏イベント → 制御 → ビブラート」とする。GM / XG / GS Reset と System Reset は演奏イベントと同じ列に並び、届いた順に実行する
- `gMidiQueue` の演奏イベントは Note / Effect に分類せず、到着順のまま処理する。Note 優先や Effect の間引きは行わない

---

## 7. SysEx 対応方針

### 7.1 標準リセット SysEx

| 名称 | バイト列 |
|---|---|
| GM System ON | `F0 7E 7F 09 01 F7` |
| XG RESET | `F0 43 10 4C 00 00 7E 00 F7` |
| GS RESET | `F0 41 10 42 12 40 00 7F 00 41 F7` |

処理規則:

- Core0 で完全一致判定
- 一致時は `MidiEventType::Reset` を `gMidiQueue` へ投入
- 実際の Reset 実行は Core1 の `MidiProcessor::Reset()` が担当

### 7.2 独自拡張 SysEx

フォーマット:

```
F0 7D 46 4D <cmd> <payload...> F7
```

処理規則:

- `midi/` はヘッダと終端だけを確かめ、`cmd` とその後のバイト列（`F7` を除く）を `sink.OnVendorSysEx()` に渡す。`cmd` の意味は解釈しない
- USB から受けたものは、`cmd` に応じて次のどちらかで処理する
  - CSM ユーザーバンクの登録・消去。メッセージは [spec_csm_sysex.md](../synth/spec_csm_sysex.md)、受信後の処理は [design_csm_user_bank.md](../synth/design_csm_user_bank.md)
  - 音色セットの読み込み。メッセージは [spec_tone_sysex.md](../synth/spec_tone_sysex.md)、受信後の処理は [design_tone_bank.md](../synth/design_tone_bank.md#4-sysex-による読み込み)
- SMF から受けたものは無視する
- SD カードの CSM データのファイルも `MidiStreamAssembler` で組み立てる。CSM の登録のメッセージだけを使い、演奏イベントとリセットは Core1 へ送らない（[design_csm_user_bank.md](../synth/design_csm_user_bank.md#52-sd-カードのファイル)）
- 最大長制限あり（256 バイト、`kMaxSysExLength`）
- F7 欠落などの異常フレームは破棄

---

## 8. エラー処理と監視

### 8.1 統計カウンタ（`MidiIpcStats` 構造体）

| フィールド名 | 内容 |
|---|---|
| `midi_queue_drop_count` | `gMidiQueue` Full による Drop 数 |
| `midi_control_queue_drop_count` | `gMidiControlQueue` Full による Drop 数（Reset 以外） |
| `midi_reset_queue_drop_count` | Reset の Queue Full Drop 数（`gPendingReset` フォールバック発火回数） |
| `midi_queue_high_water_mark` | `gMidiQueue` の最大滞留要素数（詳細計測時のみ） |
| `midi_*_queue_delay_max_us` | Note / NoteOff / Effect の最大キュー滞留時間（詳細計測時のみ） |
| `midi_*_execution_max_us` | Note / Effect / Vibrato の最大実行時間（詳細計測時のみ） |
| `delay_outliers` / `execution_outliers` | 遅延・実行時間の上位イベント（詳細計測時のみ） |

`MidiIpcGetStats()` で取得し、`MidiControlType::DebugStats` コマンドで出力する。
先頭 3 個の Drop カウンタは常にコンパイルする。それ以外のフィールドと更新処理は
`ENABLE_MIDI_TIMING_STATS=1` の診断ビルドだけに含める。OFF では時刻取得、上位値管理、
詳細表示をコンパイル対象から外し、通常の MIDI 処理経路へ計測コストを持ち込まない。
種別ごとの詳細な Drop カウント（Realtime Drop、パースエラー等）は持たない。

### 8.2 監視方針

- 通常運用では統計は出力しない
- Debugger コンソールで `stats` コマンド（`MidiControlType::DebugStats`）を実行すると MidiEngineTask が `MidiIpcGetStats()` の結果を出力する
- `ENABLE_MIDI_TIMING_STATS=0`（既定、`config.h`）では Drop カウンタとチャンネル統計だけを出力する
- `ENABLE_MIDI_TIMING_STATS=1` ではキュー滞留・実行時間・上位イベントを追加表示する
- `ENABLE_DEBUG_PRINT=1`（`config.h`）は Queue Full 発生時の即時ログを制御する

---

## 9. 動作保証

本設計が保証する不変条件。

- Core1 は SysEx 生バイト列を処理しない
- GM_SYSTEM_ON / XG_RESET / GS_RESET または System Reset (0xFF) を受信したとき、Core1 側で `MidiProcessor::Reset()` が実行される
- System Reset (0xFF) 以外の Realtime メッセージが `gMidiQueue` / `gMidiControlQueue` へ投入されない
- 未対応 CC / Channel Mode / Aftertouch は Core0 で Drop される
- Queue Full 時はイベント種別を問わず Drop + `MidiIpcStats` カウンタ更新
- 独自拡張 SysEx は Core0 で処理を終え、Core1 へイベントを送らない
- GM / XG / GS Reset と System Reset は、前後の演奏イベントとの順序を保って実行される（`gMidiQueue` が満杯のときを除く）
- キューが満杯でも Reset は `gPendingReset` フォールバックで失われず、MIDI イベント処理後に実行される
