# CSM フレーム処理設計仕様

OPN の CSM（複合正弦波音声合成）におけるフレーム処理の設計仕様である。`MidiEngineTask` の Note On でトリガされるフレーム処理を、**専用タスクと FM `/IRQ` 割り込み**で並列実行するための設計をまとめる。再生データの作成条件と、フレームごとに FM 音源 LSI へ書き込むパラメータもここで扱う。データの登録とバンクへの割り当ては [design_csm_user_bank.md](design_csm_user_bank.md)。CSM 対応チップと CH3 リザーブによる FM 発音数の減少は [spec_fm_chip.md](../hardware/spec_fm_chip.md)。

## 目次

1. [実装との対応](#1-実装との対応)
2. [前提: NoteVoice との相違点](#2-前提-notevoice-との相違点)
3. [並行性](#3-並行性)
4. [コンポーネント構成](#4-コンポーネント構成)
5. [データフロー](#5-データフロー)
6. [同期プリミティブ](#6-同期プリミティブ)
7. [ISR→CsmFrameTask レイテンシと音質](#7-isrcsmframetask-レイテンシと音質)
8. [再生データとフレームパラメータ](#8-再生データとフレームパラメータ)
9. [アンチパターン（明示的な非目標）](#9-アンチパターン明示的な非目標)
10. [既知の制約](#10-既知の制約)

---

## 1. 実装との対応

本書の論理構成は、現行コードの次にマッピングできる。

| 論理 | 主な実装ファイル |
|------|------------------|
| CSM 用 IPC（キュー・シグナル API） | `src/app/csm_ipc.h`, `src/app/csm_ipc.cpp` |
| フレーム専用タスク | `src/app/csm_frame_task.h`, `src/app/csm_frame_task.cpp` |
| ボイス／ISR／`UpdateFrame` | `src/synth/voice/CsmVoice.h`, `CsmVoice.cpp` |
| 再生データのインターフェース | `src/synth/voice/csm/CsmPhrase.h` |
| 再生データの管理 | `src/synth/voice/csm/CsmUserBank.h`, `CsmUserBank.cpp`（[design_csm_user_bank.md](design_csm_user_bank.md)） |
| FM IRQ GPIO・ISR 登録 | `src/platform/isr.h`（`FM_IRQ`）、`CsmVoice::AttachIrq()` → `Platform::AttachIsrCallback`（CsmFrameTask 起動時 / Core1） |
| Start/Stop 送信先インターフェース | `src/synth/voice/ICsmEventSink.h`（synth 側が定義）、`src/app/csm_ipc.h` の `CsmEventSink`（app 側が実装、`CsmSignalStart`/`CsmSignalStop` へ転送） |
| タスク優先度・スタック・コア | `src/app/task_config.h`、`src/app/main.cpp` |

MIDI コア間キュー（`gMidiQueue` / `gMidiControlQueue`）は `midi_ipc.h` で定義され、CSM フレームティックとは別系統である（[3 章](#3-並行性)）。

---

## 2. 前提: NoteVoice との相違点

- **NoteOn まで**: `CsmVoice` は NoteOn がトリガになるまで、`NoteVoice` と同様の契約でよい（チャンネル／ボイス割当・パラメータ適用など）。ただし CSM モードのチャンネルにおける Note On は、まず鳴らすデータを決める（[design_csm_user_bank.md](design_csm_user_bank.md#61-note-on)）。データがある Note On は [design_voice_allocation.md 7.1 節](design_voice_allocation.md#71-note-on) の同音再利用フロー（holdQueue/activeQueue の key 一致判定・Allocator 経由の調停）を通らず、チャンネルの activeQueue 先頭 CsmVoice への無条件 Retrigger で処理する専用経路を持つ。CsmVoice はチップあたり最大 1 個（`VoiceLimits::kMaxCsmVoices`）のため、この簡略化による音の欠落・二重発音は生じない
- **NoteOn 以降**: 発音を FM 音源 LSI 任せにできる NoteVoice と異なり、CsmVoice ではフレーム制御が必要になる

---

## 3. 並行性

- **MidiEngineTask**: USB／midi_ipc 経由の MIDI イベント、`MidiProcessor::Exec`、パネル連動など
- **CSM フレーム処理**: FM 音源のタイマ周期にロックされた **リアルタイムストリーム**。「MidiEngineTask と別の並列処理」として扱う

したがって、Timer B に同期したフレーム処理を MIDI イベントキューに投入して順番に処理する発想は **設計上の誤り** とする（キューは MIDI のドメインであり、CSM のフレームティックではない）。

---

## 4. コンポーネント構成

### 4.1 CsmFrameTask（専用タスク）

| 項目 | 設計 | 実装 |
|------|------|------|
| 役割 | CSM の **再生開始・フレーム処理・停止** を担当する。起動時に FM `/IRQ` を Core1 へ登録する | `AttachIrq()`、`Start()`、`UpdateFrame()`、`Stop()` を集約 |
| アフィニティ | **Core1**（`MidiEngineTask` と同コアでよいが別タスク） | `main.cpp` で `AFFINITY_CORE1` |
| 優先度 | **`MidiEngineTask` より高い**（フレーム処理を MIDI 処理に食わせない） | `TASK_PRIORITY_CSM` > `TASK_PRIORITY_MIDI_ENGINE`（`task_config.h`） |
| 待機 | CSM 専用キューで複数イベントを順序付きで待つ（[6 章](#6-同期プリミティブ)） | `CsmIpcReceive(..., portMAX_DELAY)` |
| 起床時の動作 | イベント種別に応じて `Start()`・`UpdateFrame()`・停止処理を実行 | [5.3 節](#53-起床後の分岐) |

FreeRTOS 上のタスク名は `"CsmFrame"`。スタックオーバーフロー時の表示やデバッガでタスクを見分けるための名前で、動作には影響しない。

CSM イベントは `FrameTick` / `Start` / `Stop` の順序が意味を持つため、FreeRTOS の EventGroup は使わない。EventGroup はイベントの種類ごとに 1 ビットを立てるだけなので、同じ種類のイベントが続けて届くと 1 つにまとまり、どの順に届いたかも残らない。代わりにキューを使い、キュー長は実装側で固定する。

`ENABLE_CSM_START_PREEMPT != 0` の場合、`Start` は新しい発音の境界として扱う。Start 投入時に世代を進め、Start 処理が完了するまで FM IRQ 由来の `FrameTick` は投入しない。すでにキューに残っていた古い世代の `FrameTick` / `Stop` / `Start` は `CsmFrameTask` 側で無視する。`ENABLE_CSM_START_PREEMPT == 0` の場合は通常の FIFO 順で処理する。

### 4.2 MidiEngineTask（既存）

| 項目 | 内容 |
|------|------|
| CSM NoteOn 時 | MIDI 経路でのチャンネル／ボイス処理のうち MidiEngineTask に残す部分を実行したうえで、ボイス側が `CsmSignalStart` により CsmFrameTask へ再生開始を依頼する。初回フレーム処理とタイマ開始は CsmFrameTask 側で行う |
| しないこと | フレームティックを `gMidiQueue` に載せない。CSM 向けの開始／停止は `csm_ipc` で CsmFrameTask に渡す |

### 4.3 FM `/IRQ` 割り込み（ISR）

| 項目 | 内容 |
|------|------|
| トリガ | FM `/IRQ`（全 Dock の Wired-OR を GPIO26 に接続、`isr.h` の `FM_IRQ`） |
| 登録 | Pico SDK の GPIO IRQ は登録コアで走る。`CsmVoice::Init()`（main / Core0）では登録せず、`CsmFrameTask` 起動時に `CsmVoice::AttachIrq()` → `Platform::AttachIsrCallback` で Core1 へ登録する。Core1 は SDK の per-core IRQ priority 初期化を通らないため、`IO_IRQ_BANK0` を `PICO_DEFAULT_IRQ_PRIORITY` にする（優先度 0 のまま `xQueueSendToBackFromISR` すると FreeRTOS が assert する） |
| ISR でやること | フレーム処理は行わない。`CsmSignalFrameTick()` で `FrameTick` イベントを投入し CsmFrameTask を起床させるのみ。実装では `CsmVoice::IrqTickThunk` → `CsmSignalFrameTick()` |
| ISR でやらないこと | 重い FM アクセス、長い処理、ミューテックス |

---

## 5. データフロー

```mermaid
sequenceDiagram
    participant ENGINE as MidiEngineTask
    participant VOICE as CsmVoice
    participant ISR as FM /IRQ ISR
    participant Q as gCsmEventQueue
    participant TASK as CsmFrameTask

    ENGINE->>VOICE: NoteOn
    VOICE->>Q: CsmSignalStart()
    Q->>TASK: Start
    TASK->>VOICE: Start()（最初のフレームを含む）
    loop Timer B 周期
        ISR->>Q: CsmSignalFrameTick()
        Q->>TASK: FrameTick
        TASK->>VOICE: UpdateFrame()
    end
    ENGINE->>VOICE: NoteOff（通常）
    Note over VOICE: Note Off の動作が「停止」のデータのみ Stop
    ENGINE->>VOICE: AllNoteOff / ForceOff / Reset
    VOICE->>Q: CsmSignalStop()
    Q->>TASK: Stop
    TASK->>VOICE: Stop()
```

再生データの終端・停止条件を満たせば CsmFrameTask 側で自動的に発音を停止する（フレーム終端・`stop_playback_locked` 等）。このループが CSM 再生中は Timer B に同期して繰り返される。

通常の NoteOff は、再生データが持つ Note Off の動作（「最後まで」か「停止」）に従う。動作はフレーズの登録時に指定する（[design_csm_user_bank.md](design_csm_user_bank.md#64-note-off)）。一方 CC#120 All Sound Off / CC#123 All Note Off / チャンネル無効化 / `ForceOff` / `Reset` / ボイス奪取は、この動作に関わらず `SignalCsmStop()` を投入する。

### 5.1 CSM 専用キューによる統合

`CsmFrameTask` は単一のブロック点で `gCsmEventQueue` を待ち、次のイベントを投入順に処理する。

| イベント | 公開 API | 発行元 | 意味 |
|----------|---------|--------|--------------|
| `FrameTick` | `CsmSignalFrameTick()` | ISR | Timer B 周期に相当する `UpdateFrame()` 用の 1 ステップ |
| `Stop` | `CsmSignalStop()` | `CsmVoice::ForceOff` / `Reset`、および Note Off の動作が「停止」のデータの `NoteOff` | 再生中断・ボイス停止を CsmFrameTask に依頼（`voice->Stop()`） |
| `Start` | `CsmSignalStart()` | `CsmVoice::NoteOn` | 最初のフレームの処理を含む再生開始の起動。再生データ（`CsmPhrase`）と、チャンネルの声の高さの補正（CC#16・CC#17）を渡す |

待ち合わせには `CsmIpcReceive()` を使用する。FreeRTOS の `xQueueReceive()` でイベントを 1 件ずつ取り出し、1 タスクが一本の待機ループでティック・停止・開始をまとめて扱う。

### 5.2 MidiEngineTask / CsmVoice から CsmFrameTask へ渡すもの

`CsmVoice` は Start/Stop を `ICsmEventSink`（`src/synth/voice/ICsmEventSink.h`）越しに送る。実体は app 層の `CsmEventSink`（`src/app/csm_ipc.h`/`.cpp`）で、`main.cpp` が `CsmVoice::SetEventSink()` で注入する。`synth` は `csm_ipc.h` の関数を直接呼ばない（FrameTick を除く。[4.3 節](#43-fm-irq-割り込みisr)）。

- All Sound Off・リセット・ボイス奪取等の強制停止は `ForceOff()` → `event_sink_->SignalCsmStop()` で順序付きイベントとして伝える。実際の停止処理は `CsmFrameTask` が行う
- 通常 NoteOff は、Note Off の動作が「停止」のデータのときだけ Stop を投入する。「最後まで」のデータはフレーム終端まで再生を続ける
- CSM の NoteOn は `CsmVoice::NoteOn` が `event_sink_->SignalCsmStart()` で開始イベントを投入し、最初のフレームの処理を含む `Start()` を CsmFrameTask に集約する。`CsmEventSink::SignalCsmStart()` が `CsmSignalStart()` へ転送する

### 5.3 起床後の分岐

`csm_frame_task.cpp` は `gCsmEventQueue` から `CsmEvent` を 1 件ずつ受け取り、投入順に処理する。

1. `FrameTick` → `voice->UpdateFrame()`
2. `Start` → `voice->Start(...)`
3. `Stop` → `voice->Stop()`

`Start` と `FrameTick` では、発音するフレーズがユーザーバンクから消去されていないかも調べ、消去されていれば発音を止める（[design_csm_user_bank.md](design_csm_user_bank.md#7-並行性と所有権)）。

EventGroup ではなくキューで受け取るため、STOP→START、START→STOP、古い tick→START のような順序はキュー投入順のまま保持される。再生前または停止後に届いた `FrameTick` は `running == false` のため無視される。

`ENABLE_CSM_START_PREEMPT != 0` で新しい `Start` が来た場合は、現在の発音と残りのフレーム処理を捨てる。`Start` はキュー先頭へ投入され、世代番号が一致しない古い `FrameTick` は処理しない。キュー満杯で `Start` を投入できない場合は、古いキュー内容を破棄して `Start` を再投入する。

---

## 6. 同期プリミティブ

| 機構 | 順序保持 | 備考 |
|------|----------|------|
| FreeRTOS Queue | あり | `gCsmEventQueue`。ISR は `xQueueSendToBackFromISR`（`CsmSignalFrameTick`）。タスク側は `xQueueSendToBack`（`CsmSignalStop` / `CsmSignalStart`）。START/STOP/TICK の順序と回数を保持する |

初期化は `CsmIpcInitialize()`（`main` で `MidiIpcInitialize()` の後に呼ぶ）。

`ENABLE_CSM_START_PREEMPT != 0` の `Start` については通常 FIFO ではなく `xQueueSendToFront` を使う。音素片の再トリガを発音境界として扱い、古いフレーム更新より新しい発音開始を優先するためである。

---

## 7. ISR→CsmFrameTask レイテンシと音質

### 7.1 なぜレイテンシがクリティカルか

フレーム境界は FM音源LSI のタイマにロックされている。FM `/IRQ` ISR で通知してから `UpdateFrame()` が実際に走り始めるまでの時間（スケジューラ遅延＋コンテキストスイッチ）が揺れると、チップへのパラメータ書き込みタイミングがフレーム周期からずれ、**ジッタ／タイミング誤差として音質に直結する**。したがってこの経路は極小レイテンシ・極小ジッタを設計目標とする。評価指標としては、CSM 有効時のフレーム間隔ジッタ（IRQ エッジ発生から `UpdateFrame` 先頭までの分布）を用いる。

### 7.2 レイテンシの構成要素

おおまかに次の区間の和として捉える。

1. **ISR 内処理時間**: イベント投入（およびカーネルへの起床通知）のみとし、できるだけ短く固定長に近づける
2. **IRQ 終了から CsmFrameTask が実行可能になるまで**: 同一コア上のより高優先タスク・クリティカルセクションの有無
3. **CsmFrameTask へのコンテキストスイッチ**: 優先度・レディキュー実装・マルチコア時のコア間の関係

### 7.3 優先度・スケジューリング

- **CsmFrameTask は `MidiEngineTask` より必ず高優先度**とする。これにより、Core1 上で MIDI の長い処理列が `UpdateFrame` の開始を後ろへ押し出すことを避ける
- CSM 再生中に CsmFrameTask と同優先度のタスクを増やさない。同一コア上で同優先度が並ぶと時間分割になり、フレームごとの開始時刻がブレる
- ISR と CsmFrameTask は同一コア（Core1）に寄せる。クロスコアでのタスク割り当てはスケジューリングとキャッシュの観点で追加のばらつき要因になる。そのため FM `/IRQ` の登録は `CsmFrameTask` 起動時（`CsmVoice::AttachIrq()`）に行う

具体的な優先度値とスタックサイズは `task_config.h` を唯一の定義元とする。本書では「CsmFrameTask を MidiEngineTask より高優先度に置く」という相対方針だけを固定する。

### 7.4 ISR と通知プリミティブの実装方針

- ISR では CSM イベント投入＋起床に必要な最小のカーネル API のみを使う（`xQueueSendToBackFromISR` と適切な yield 処理）。長い割り込み禁止区間を増やさない
- `xQueueSendToBackFromISR` を呼ぶ GPIO IRQ は、NVIC 優先度の数値が `configMAX_SYSCALL_INTERRUPT_PRIORITY` 以上であること（Cortex-M では数値が大きいほど優先度が低い）。Core1 登録時は `irq_set_priority(IO_IRQ_BANK0, PICO_DEFAULT_IRQ_PRIORITY)` で明示する
- FreeRTOS Queue は START/STOP/TICK の順序を保持するために使う
- ISR から複数タスクを無関係に起こさない（通知対象は CsmFrameTask に限定）

### 7.5 クリティカルセクション・ブロック要因の排除

- Core1／FM IRQ と共有するデータへの `portENTER_CRITICAL` の範囲と時間を監視する。長いクリティカルセクションは IRQ マスク時間を伸ばし、ISR→タスクのレイテンシ尾部を肥大化させる
- `MidiEngineTask` 側で FM バスを長時間ロックしない（NoteOn 時の設定バーストはタスク側だが、CSM 再生中のフレーム処理との競合がないよう責務を分離する）

### 7.6 FM /IRQ 間隔の実測値

YM2608（8MHz）でフレーム周期 20ms、補間なしのとき、ISR 入口で測った FM `/IRQ` の間隔は平均 20,159μs で、最小と最大の差は 15μs 以下だった。ISR から `UpdateFrame` が始まるまでの遅れは測っていない。計測方法・条件・計測コードのコミットは [ADR 0005](../ADR/0005-opna-timer-count.md) に残している。

---

## 8. 再生データとフレームパラメータ

再生データは、ユーザーバンクに登録したフレーズである。`CsmVoice` は、再生条件とフレームを `CsmPhrase` インターフェース越しに読む。フレーズは次の再生条件を持つ。値の範囲と符号化は [spec_csm_sysex.md](spec_csm_sysex.md#31-csm_begin)。

| 再生条件 | 項目 |
|---|---|
| CSM 次数 | `csm_n` |
| フレーム周期 | `period` |
| 補間の分割数 | `interpolate` |

フレームは、Timer A の設定値（`timer_a`）と、オペレータごとの Total Level（`tl`）・周波数（`freq`、Hz）を持つ。無音のフレームは `timer_a` が 0 になる。

再生条件はデータごとに違うので、`CsmVoice` は発音を始めるたびに次の設定をする。

- Timer B に、フレーム周期と補間の分割数から求めた値を設定する
- 予約した全オペレータの Total Level を `0x7f`（消音）にしてから、最初のフレームを書く。次数の大きいデータの後に小さいデータを鳴らしたとき、使わないオペレータに前の音量を残さないためである

CSM 次数が予約したオペレータ数より大きいデータは、並び順の先頭（周波数の低い正弦波）から割り当て、残りは鳴らさない。

### 8.1 データの作成条件

再生データは、音声をホスト側で CSM 分析して作る。本機は受け取った値をそのまま再生するので、次の条件は分析のときに満たしておく。

| 項目 | 推奨 | 理由 |
|---|---|---|
| CSM 次数 | `CSM_N_MAX`（`src/config.h`）以下 | 予約したオペレータより多い正弦波は鳴らない |
| 分析時のサンプリング周波数 | 11.025kHz（44.1kHz を 1/4 に間引く） | 分析は、サンプリング周波数の 1/2 までの帯域に正弦波を配置する。間引かないと、発音できる上限（[8.2 節](#82-フレームパラメータの書き込み)）を超える正弦波が増える（[ADR 0006](../ADR/0006-voice-dat-decimation-4.md)） |
| フレーム周期 | 10ms | 破裂音のように短い時間で変わる音を表す（[ADR 0008](../ADR/0008-voice-dat-frame-period-10ms.md)） |
| 補間の分割数 | 1（補間なし） | フレーム周期 20ms のデータで、補間の有無の差が聴き取れなかった（[ADR 0007](../ADR/0007-csm-interpolation-steps-from-analysis.md)） |
| ピッチ軌跡 | オクターブ誤りと外れ値を補正する | 声の高さが急に跳ぶのを防ぐ |

- 補間する場合は、補間 1 段の時間（Timer B のカウント数 × 288μs）が有声フレームの最短のピッチ周期以下になる、最小の分割数を目安とする
- `timer_a` は、Timer A の 1 カウントを 18μs として、ピッチ周期 P（μs）から `1024 − P / 18` で求める。Timer B のカウント数は、刻みを 288μs として、`period` を `interpolate` で割った時間から換算する（`CsmPhrase.h` の `CsmTimerBCount()`、端数は切り上げ）。Timer A の刻みはその 1/16 の 18μs にあたる。本機の前提（YM2608 を 8MHz、YM2203 を 4MHz）では、いずれもこの μs になる（[spec_opn.md](../hardware/spec_opn.md#71-機能差分)、[ADR 0005](../ADR/0005-opna-timer-count.md)）

### 8.2 フレームパラメータの書き込み

`CsmVoice::writeFrameParametersToModules()` は、補間の 1 段ごとに（Timer B のオーバーフローごとに）予約した各 Dock の CH3 へ次を書き込む。値は [8.3 節](#83-フレーム間の補間) で補間したもの。オペレータはフレーム内の並び順に、予約 Dock の先頭から 4 個ずつ割り当てる。

| パラメータ | 書き込む値 |
|------------|------------|
| Timer A | `timer_a` を、全ての予約 Dock に書く。無音のフレームの 0 は書かず、直前の値を保つ（[8.3 節](#83-フレーム間の補間)）。相対モードのフレーズでは Note 番号に応じて、固定モードのフレーズでは CC#16・CC#17 に応じて変換した値を使う（[design_csm_user_bank.md](design_csm_user_bank.md#62-ピッチモード)） |
| Total Level | `tl` を書く。ただし BLOCK 7 でも F-Number が収まらないオペレータは `0x7f`（消音） |
| Block / F-Number | `freq` から換算する |

F-Number は `CsmVoice::CalcFNumber()` が `37.75 × freq / 2^BLOCK` で求め、11bit に収まる最小の BLOCK を選ぶ。係数は YM2203（4MHz）と YM2608（8MHz）で同じになる。BLOCK 7 でも収まらない約 6.9kHz を超える周波数は発音できない（[10 章](#10-既知の制約)）。

### 8.3 フレーム間の補間

`CsmVoice` は 1 フレームを `interpolate` 段に分けて再生する。各段で `CsmVoice::interpolateStep()` が、直前のフレームの値からそのフレームの値へ `timer_a`・`tl`・`freq` を直線補間する。無音との境目の扱いは下に示す。

- 1 段目で直前のフレームの値を起点として保存し、k 段目（0 始まり）の値を `起点 + (目標 − 起点) × (k + 1) / interpolate` で求める。段ごとに起点から計算し直すので、差が `interpolate` より小さくても途中の段で値が動き、最後の段は必ず目標の値になる
- 無音のフレーム（`timer_a` が 0）と発音するフレームの境目では、`tl` だけを補間する。無音のフレームの `timer_a` と `freq` には意味がなく、補間の起点や目標にすると、音の高さや音色が滑るためである
  - 無音のフレームでは、`timer_a` と `freq` は直前の値を保つ。`timer_a` の 0 をそのまま書くと、Timer A が最も長い約 18.4ms の周期で動く。Timer A は設定値をオーバーフローのときに読み直すので、次に発音するときの Key ON が遅れる。これは補間しないデータでも起きる
  - 無音から発音に移るフレームでは、`timer_a` と `freq` を最初の段からそのフレームの値にする
  - 再生開始の前は無音とみなす。先頭の無音のフレームには保つ値がないので、約 10ms の固定周期（`kLeadingSilenceTimerA`）を使う。フレームは番号順に 1 回ずつ読む（`CsmPhrase::ReadFrame()`）ので、最初に発音するフレームのピッチを先読みすることはしない
- フレーズの再生開始時は、補間の起点の `tl` を `0x7f`（消音）にする。最初のフレームの値に届くのは `interpolate` 段目である
- 最終フレームも `interpolate` 段すべてを再生してから停止する
- `interpolate` が 1 のときは補間せず、1 フレームを 1 段で再生する

`tl` は振幅の対数に比例するので、`tl` の直線補間は、振幅を対数領域で直線補間することにあたる。

---

## 9. アンチパターン（明示的な非目標）

- Timer B／FM IRQ のティックを `gMidiQueue` に詰め、`MidiEngineTask` が `UpdateFrame` を実行する設計
- ISR 内で `UpdateFrame` を直接呼ぶ設計（処理時間・再入・ロックの観点で分割する）
- レイテンシ要件を計測せずに起床プリミティブや優先度だけを決める設計
- 停止／開始を CsmFrameTask に伝えず、共有状態のみを変えてフレーム処理と競合させる設計

---

## 10. 既知の制約

- 約 6.9kHz を超える周波数のオペレータは、Total Level を `0x7f` にして消音する（[8.2 節](#82-フレームパラメータの書き込み)）
- MIDI の音量（Volume / Expression / ベロシティ）は CSM の発音に反映しない。`CsmVoice::SetVolume()` は値を保持するだけで、Total Level には再生データの値をそのまま書く
- Timer A / Timer B の刻みは 18μs / 288μs に固定して換算する。本機の前提（YM2608 を 8MHz、YM2203 を 4MHz）ではチップの刻み幅と一致する。マスタークロックがそれ以外だと、フレーム周期とピッチがずれる
- CSM キュー満杯時は投入失敗を破棄する（`Start` のみ古いキュー内容を破棄して再投入）

