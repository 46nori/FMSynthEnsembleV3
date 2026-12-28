# SMF Player 設計仕様

SD カード上の Standard MIDI File（SMF）を読み、USB MIDI と同じ受信パイプラインに合流させて再生する `SmfPlayerTask` の設計を定める。複数の曲にまたがる再生制御（プレイリスト、リピート、シャッフル、Next / Prev）は [design_smf_playback.md](design_smf_playback.md) が扱う。

---

## 目次

- [1. 位置づけ](#1-位置づけ)
- [2. 全体構成](#2-全体構成)
  - [2.1 優先度](#21-優先度)
- [3. SmfPlayerTask の責務](#3-smfplayertask-の責務)
- [4. SmfPlayerTask への指示](#4-smfplayertask-への指示)
  - [4.1 コマンドの受け渡し](#41-コマンドの受け渡し)
  - [4.2 Lsとインデックス指定](#42-lsとインデックス指定)
  - [4.3 FatFsアクセスの一元化とFF_FS_REENTRANT](#43-fatfsアクセスの一元化とff_fs_reentrant)
- [5. gMidiQueue への合流](#5-gmidiqueue-への合流)
- [6. SDカードI/O・バッファリング](#6-sdカードioバッファリング)
- [7. SMFパーサー設計](#7-smfパーサー設計)
  - [7.1 レイヤ配置](#71-レイヤ配置)
  - [7.2 SmfByteSource（バイト列抽象化）](#72-smfbytesourceバイト列抽象化)
  - [7.3 SmfParser（フォーマット解釈）](#73-smfparserフォーマット解釈)
  - [7.4 再生開始の手順とトラック数の上限](#74-再生開始の手順とトラック数の上限)
  - [7.5 テストベンチとしての利用](#75-テストベンチとしての利用)
- [8. 状態遷移](#8-状態遷移)
- [9. メモリ使用量](#9-メモリ使用量)
- [10. 既知の制約](#10-既知の制約)
- [11. 関連ドキュメント](#11-関連ドキュメント)

---

## 1. 位置づけ

USB MIDI からの演奏と SMF の再生は、同時に鳴らせる。どちらも対等な入力として `gMidiQueue` に合流し、Core1 の `MidiEngineTask` は入力元を区別しない。

再生の操作は、デバッガと LCD メニュー（[design_display_menu.md](../display/design_display_menu.md#72-初期メニュー構成)）から行う。同時に再生できるファイルは 1 つである。

---

## 2. 全体構成

SD カードの I/O とファイルのパースは I/O 処理なので、`SmfPlayerTask` は Core0 に置く（[design_concurrency.md 2.2](../architecture/design_concurrency.md#22-core1-の責務)）。

```mermaid
flowchart LR
    subgraph Core0["Core0 (I/O)"]
        USB["UsbMidiTask"]
        SMF["SmfPlayerTask<br>SD読込 + SMFパース + delta-timeスケジューリング"]
        UI["DebugTask / InfoScreenTask"]
    end
    subgraph Core1["Core1 (Audio)"]
        ENGINE["MidiEngineTask"]
    end
    USB -- "gMidiQueue" --> ENGINE
    SMF -- "gMidiQueue" --> ENGINE
    UI -. "コマンド + Task Notification" .-> SMF
```

### 2.1 優先度

`TASK_PRIORITY_SMF_PLAYER` は `UsbMidiTask` より低く、`MidiPanelTask` より高い。USB の取りこぼしを防ぐのを優先し、SMF のイベントの発火はパネルの周期スキャンより優先する。値の一覧は [design_concurrency.md](../architecture/design_concurrency.md)、定義元は `src/app/task_config.h`。

---

## 3. SmfPlayerTask の責務

| 項目 | 内容 |
|---|---|
| SD カードアクセス | ファイルを開く、ディレクトリを走査する、順に読む処理を `Platform::` 経由で行う。**SD カードにアクセスするのはこのタスクだけである**（[4.3](#43-fatfsアクセスの一元化とff_fs_reentrant)）。FM 音色の WOPN の一覧と読み込み（[design_tone_bank.md](../synth/design_tone_bank.md)）、CSM データの一覧と読み込み（[design_csm_user_bank.md](../synth/design_csm_user_bank.md#52-sd-カードのファイル)）もここで行う |
| SMF の解釈 | `SmfParser` に任せる（[7.3](#73-smfparserフォーマット解釈)） |
| スケジューリング | delta-time を、現在のテンポとテンポ倍率（[design_smf_playback.md 6.4](design_smf_playback.md#64-テンポ倍率)）で µs に換算し、その時刻にイベントを送る |
| MIDI バイト列の投入 | チャンネルメッセージと SysEx を `MidiStreamAssembler::PushByte()` に渡す。MIDI としての意味の解釈は `MidiParser` / `MidiController` に任せ、独自に実装しない（[Single Parse Rule](../architecture/design_midi_pipeline.md#11-single-parse-rule)） |
| 再生制御 | コマンドを受け付け、曲の終了時に次の曲を決める（[design_smf_playback.md](design_smf_playback.md)） |
| LCD への通知 | 曲の開始、曲名の確定、終了、エラーを `InfoScreen::Notify*()` で伝える（`BUILD_I2C_DISPLAY=ON` 時。[design_display_menu.md](../display/design_display_menu.md#71-演奏状態の表示)） |

FM レジスタ、`VoiceAllocator`、`MidiProcessor` には触れない。これらは Core1 が扱う。

---

## 4. SmfPlayerTask への指示

### 4.1 コマンドの受け渡し

デバッガと LCD メニューは、同じ `SmfPlayer::Request*()` を呼ぶ。コマンドは種別と 16 ビットの引数だけの固定長で、リングバッファに積み、FreeRTOS の Task Notification で `SmfPlayerTask` を起こす（[design_smf_playback.md 3 章](design_smf_playback.md#3-コマンドと状態の公開)）。どちらのタスクも Core0 にあるので、バッファは短いクリティカルセクションで守る。

```mermaid
sequenceDiagram
    participant D as DebugTask / InfoScreenTask
    participant S as SmfPlayerTask
    D->>D: コマンドを積む（クリティカルセクション）
    D->>S: xTaskNotifyGive()
    Note over S: ulTaskNotifyTake() が待ちを打ち切って返る
    S->>S: 積まれたコマンドをすべて実行し、結果を標準出力と LCD に出す
```

- `SmfPlayerTask` は、`ulTaskNotifyTake()` で次のイベントの時刻まで待つ。通知で起きればコマンドを処理し、時間切れならイベントを送る。待ちとコマンドの受信を 1 か所で兼ねるので、Stop や Pause は次のイベントを待たずに効く
- コマンドは送りきり（fire-and-forget）で、送った側は結果を待たない。`stats` などのほかのデバッガコマンドと同じ方式である。結果の表示は、デバッガのプロンプトと前後することがある
- 例外は `SmfPlayer::ListFiles()` で、一覧ができるまで呼び出し元が待つ（[4.3](#43-fatfsアクセスの一元化とff_fs_reentrant)）

### 4.2 Lsとインデックス指定

デバッガの `play` は、ファイル名ではなく `ls` が表示した連番で曲を指定する。デバッガの入力行は 32 バイトで、ASCII 以外の文字を受け付けないので、日本語のファイル名を入力させないためである。

- `ls` は SD カードをルートから再帰的に走査し、`.mid` / `.midi` / `.smf` に 1 から番号を振って表示する。続けて、組み込みフィクスチャ（[7.5](#75-テストベンチとしての利用)）を `(builtin)` を付けて並べる
- **番号とパスの対応は保存しない。** `play` は同じ走査をやり直し、その番号のファイルを探す。走査の順序は FatFs のディレクトリエントリの順で決まるので、カードの内容が同じなら結果も同じになる。対応表のメモリが要らず、ファイル数の上限も要らない

### 4.3 FatFsアクセスの一元化とFF_FS_REENTRANT

**FatFs に触れるのは `SmfPlayerTask` だけである。** ほかのタスクは、ディレクトリの走査も含めてこのタスクに頼む。

- LCD メニューの一覧を作る `InfoScreenTask` は、`SmfPlayer::ListFiles()` で走査を頼み、終わるまで待つ。一覧を受け取るコールバックは `SmfPlayerTask` の中で呼ばれる
- SD カードがないと再マウントの待ちが長い。頼まれた走査の間だけ、`SmfPlayerTask` は優先度を `InfoScreenTask` と同じに下げ、`MidiPanelTask` などを止めない
- 起動時の `csm/default.syx` の読み込みは、コマンドと走査の依頼を受け付ける前に行う。走査と同じく、その間は優先度を下げる。カードがないと、再マウントの待ちの分だけメニューの一覧ができるのが遅れる
- FatFs の API を呼ぶコードは `src/platform/` に置く

`FF_FS_REENTRANT` は `0` なので、FatFs 自身は同時アクセスを防がない。`1` にはできない。ライブラリの `ffsystem.c` が `OS_TYPE` を Win32 に固定していて ARM GCC でビルドできず、`extern/` は編集しないためである。同時アクセスが起きないことは、この一元化だけで保証している。

FatFs の設定は、`src/drivers/storage/ffconf.h` がライブラリの `ffconf.h` より先に見つかるようにして差し替える。既定値から変えているのは次の 2 つである。

| 設定 | 値 | 理由 |
|---|---|---|
| `FF_USE_LFN` | 2 | 長いファイル名の作業バッファを、ヒープではなくスタックに置く。FatFs を呼ぶタスクが 1 つなので、スタックの増加もそのタスクだけで済み、ヒープの断片化も起きない |
| `FF_FS_LOCK` | 32 | 同時に開くファイル数。`kMaxSmfTracks` より多くする |

---

## 5. gMidiQueue への合流

`SmfPlayerTask` は、`UsbMidiTask` と並ぶ `gMidiQueue` の送信元である。USB 経路と同じ `MidiIpcStreamSink` を使い、タイムスタンプも同じところで付ける。独自拡張 SysEx は無視する。

FreeRTOS のキューは複数のタスクから安全に送れる。到着順の単一 FIFO という性質（[ADR 0001](../ADR/0001-single-midi-event-fifo.md)）は変わらない。

---

## 6. SDカードI/O・バッファリング

SD カードは SPI0 の 12.5MHz で接続し（`src/drivers/storage/hw_config.c`）、速度は SMF の再生に十分である。注意が要るのは、カードの内部処理で 1 回のアクセスが数 ms から数十 ms 止まることがある点で、これを演奏のタイミングに出さないようにする。

そのため、トラックごとに FatFs の `FIL` を持つ（[ADR 0017](../ADR/0017-smf-file-handle-per-track.md)）。

- シークは再生を始めるときに 1 トラックにつき 1 回だけ行い、再生中は順に読むだけにする
- `FIL` が内蔵する 512 バイトのセクタウィンドウ（`FF_FS_TINY=0`）を先読みバッファとして使う。ウィンドウはトラックごとに残るので、読むトラックが変わっても SD カードにはアクセスしない

---

## 7. SMFパーサー設計

### 7.1 レイヤ配置

SMF の解釈は SD カードにも FatFs にも依存しない。`src/smf/` に置き、pico-sdk と FreeRTOS に依存させない。

```mermaid
flowchart TD
    subgraph "src/smf/（pico-sdk / FreeRTOS に依存しない）"
        PARSER["SmfParser<br>チャンク・VLQ・ランニングステータス・<br>メタイベントの解釈、トラックのマージ"]
        SRC["SmfByteSource（抽象）"]
        MEM["SmfMemoryByteSource<br>固定バイト列"]
        FIX["組み込みフィクスチャ"]
        PARSER --> SRC
        MEM -.実装.-> SRC
        FIX --> MEM
    end
    subgraph "src/platform/"
        SD["SmfSdByteSource<br>トラックごとに FIL を持つ"]
    end
    SD -.実装.-> SRC
    subgraph "src/app/"
        TASK["SmfPlayerTask"]
    end
    TASK --> PARSER
    TASK -->|SD カード| SD
    TASK -->|組み込みフィクスチャ| MEM
```

### 7.2 SmfByteSource（バイト列抽象化）

`ReadByte()` で 1 バイトずつ読むだけのインターフェースである。再生中にシークしない設計なので `Seek()` は持たず、開始位置と終了位置は実装ごとの初期化で決める。

| 実装 | 配置 | 用途 |
|---|---|---|
| `SmfSdByteSource` | `src/platform/` | SD カードのファイル。`OpenAt()` で位置を決める |
| `SmfMemoryByteSource` | `src/smf/` | 固定のバイト列。ホストのテストと組み込みフィクスチャに使う |

`ReadByte()` が `false` を返す理由は、`LastStatus()` で区別する。

| 状態 | 意味 | 扱い |
|---|---|---|
| `EndOfFile` | ファイルかトラックの終わり | そのトラックの終端とする |
| `IoError` | 読み取りエラー（カードの抜去など）。`SmfSdByteSource` だけが返す | 再生を中断する（[8 章](#8-状態遷移)） |

### 7.3 SmfParser（フォーマット解釈）

| 関数 | 役割 |
|---|---|
| `ScanChunks()` | `MThd` と `MTrk` の見出しだけを順に読み、各トラックの範囲（`start_offset` 〜 `end_offset`）を返す |
| `Begin()` | 各トラックの範囲だけを読む `SmfByteSource` を受け取り、再生を始める |
| `NextEvent()` | 全トラックの中で次に来るイベントを 1 件返す |

`NextEvent()` は呼び出し側が取りに行く形にする。`SmfPlayerTask` は 1 件ごとに実時間で待つ必要があり、コールバックで渡すと待ちのタイミングを扱いにくいためである。

**`ScanChunks()` の結果**

- format 0 と 1 を受け付ける。format 2 と、SMPTE 形式の division は `FormatError` にする
- トラックが `max_tracks` を超えたら `TooManyTracks` を返す
- 1 つ以上のトラックを読んだあとに、チャンクとして解釈できないデータが残っていれば、それを無視して正常終了とする（`out_trailing_garbage` で知らせ、警告を出す）。トラックが 1 つもなければ `FormatError` にする

**イベントの扱い**

| SMF の内容 | 返すイベント |
|---|---|
| チャンネルメッセージ | `ChannelMessage`。ランニングステータスは解決して返す |
| SysEx（`F0` / `F7`） | `SysEx`。バイト列をそのまま返す。`kMaxPendingEventBytes`（32 バイト）を超えるものは読み飛ばす |
| Set Tempo（`FF 51 03`） | `TempoChange` |
| Sequence / Track Name（`FF 03`） | `TrackName`。32 バイトを超える分は捨てる。最初の 1 件を曲名として LCD に出す |
| End of Track（`FF 2F`） | `EndOfTrack`。ないトラックは、チャンクの終わりで終端になる |
| その他のメタイベント | 読み飛ばす |
| 全トラックの終端 | `EndOfFile` |

**時刻の基準**

- `delta_ticks` は、直前に `NextEvent()` が返したイベントからの tick 数である。トラックごとの差ではないので、呼び出し側はそのまま待ち時間に換算できる
- 同じ tick では `TempoChange` を先に返す。以降の換算の基準が変わるためである。それ以外はトラック番号の順に返す
- 最初の `TempoChange` までは 120BPM とする（`kSmfDefaultTempoUsPerQuarterNote`）

### 7.4 再生開始の手順とトラック数の上限

```mermaid
flowchart TD
    A["曲の開始"] --> B["ファイルを開き ScanChunks()"]
    B --> C{"結果"}
    C -- "TooManyTracks / FormatError" --> D["エラーを表示する<br>トラック用の FIL は開いていない"]
    C -- "Ok" --> E["トラックごとに<br>OpenAt(path, start_offset, end_offset)"]
    E -- "開けないトラックがある" --> F["開いた分を閉じ、エラーを表示する"]
    E -- "すべて開けた" --> G["Begin()"]
    G --> H["以降は NextEvent() で順に読む"]
```

トラック数の上限は `kMaxSmfTracks`（25）である。`FIL` を静的に確保するので、固定の上限を置く。手持ちのファイルのトラック数は `tools/count_smf_tracks/` で調べられる。

### 7.5 テストベンチとしての利用

`SmfByteSource` を差し替えると、SD カードなしで同じコードを試せる。

- **ホストのユニットテスト**: `tests/unit/smf/` が、`SmfMemoryByteSource` に手書きのバイト列を渡して `SmfParser` を検証する
- **組み込みフィクスチャ**: `src/smf/fixtures/smf_test_fixtures.h` の短い SMF をファームに入れてある。`play` の番号が SD カードのファイル数を超えると、これを再生する（[4.2](#42-lsとインデックス指定)）。カードの準備なしで、`gMidiQueue` から FM 音源までの経路を実機で確かめられる

---

## 8. 状態遷移

1 つの曲の再生状態を示す。曲の終了後に次の曲へ進むか、`Idle` に戻るかは [design_smf_playback.md 5 章](design_smf_playback.md#5-セッションと状態遷移) が決める。

```mermaid
stateDiagram-v2
    [*] --> Idle
    Idle --> Playing: Play（開始できたとき）
    Playing --> Idle: End of File / Stop / I/Oエラー
    Playing --> Paused: Pause
    Paused --> Playing: Resume
    Paused --> Idle: Stop
    Playing --> Playing: 別の曲の Play<br>現在の曲を止めて切り替える
```

- **発音の停止**: `Playing` と `Paused` から抜けるすべての経路と `Pause` で、全チャンネルに CC#64=0 と CC#123 を送る。鳴りっぱなしの音を残さないためである。CC#123 は Hold1 が ON の間は音を保持するので、先に Hold1 を解除する
- **Resume**: 無音から再開する。Pause で止めた音は鳴らし直さない
- **再生中の I/O エラー**: 現在の曲を直ちに止め、エラーを標準出力と LCD に出す。続きの動作は [design_smf_playback.md 5.2](design_smf_playback.md#52-曲の終了時の動作) に従う

---

## 9. メモリ使用量

`BUILD_SD_CARD=ON` で増える主なものを示す。

| 項目 | 大きさ |
|---|---|
| タスクのスタック（`TASK_STACK_SMF_PLAYER`） | 6KB。FatFs のパス操作が、呼び出しごとに LFN 512 バイトと exFAT 608 バイトの作業バッファを使う。実機での最小残量はデバッガの `stats` で見られる |
| `SmfSdByteSource`（`FIL` 約 590 バイト × `kMaxSmfTracks`） | 約 14.4KB。トラックの少ない曲でも変わらない |
| ディレクトリ走査の作業表（`smf_directory.cpp`） | 約 4KB。階層ごとの `DIR` / `FILINFO` / パスを静的に持つ。スタックに置くと、深い階層で `SmfPlayerTask` のスタックに収まらない |

---

## 10. 既知の制約

- format 2 と SMPTE 形式の division の SMF は再生できない
- トラック数は `kMaxSmfTracks` まで、ディレクトリの階層はルートの下 6 段まで、パスは 191 バイトまで。超えるファイルやフォルダは再生できないか、一覧に出ない
- `ls` と `play` の間でカードの内容を変えると、番号がずれて別の曲が再生される
- 32 バイトを超える SysEx は送られない
- macOS が FAT / exFAT のカードに作る `._` で始まるファイルは、SMF ではないので一覧から除く
- 名前が `.` で始まるフォルダの中は走査しない。macOS で消した曲が、ゴミ箱のフォルダ（`.Trashes`）に残っていても一覧に出さないためである
- `ls` は 1 行ごとに 2ms 待つ。続けて出力すると、ターミナルで日本語のファイル名が文字化けすることがある。原因がファームの送信側かターミナル側かは分かっていない
- **カードの抜き差し**: Card Detect が配線されていないので、カードにアクセスするまで抜去に気づかない。一覧の走査を始める前に、カードが応答するかをコマンドで確かめ、応答がなければ再マウントする（`Platform::EnsureSdCardReady()`）。マウント済みのルートを開く `f_opendir()` はカードを読まずに成功するので、その結果では判定できない。ファイルを開くときは、`FR_DISK_ERR` / `FR_NOT_READY` になれば 1 回だけ再マウントして試し直す。再生中の読み取りでは試し直さない。デバッガの `mount` で手動の再マウントもできる
- **再マウントの方法**: ライブラリは初期化済みのカードを `f_mount()` で初期化し直さないので、先に `sd_card_t` の状態に `STA_NOINIT` を立てる。`sd_card_t::deinit()` は使わない。Chip Select を入力に戻したまま復元せず、以降のマウントがすべて失敗するためである

---

## 11. 関連ドキュメント

| ファイル | 内容 |
|---|---|
| [design_smf_playback.md](design_smf_playback.md) | プレイリスト・リピート・シャッフル・Stop / Pause / Next / Prev の再生制御 |
| [design_concurrency.md](../architecture/design_concurrency.md) | タスク配置・優先度・Single Writer Rule |
| [design_midi_pipeline.md](../architecture/design_midi_pipeline.md) | `MidiParser` / `MidiStreamAssembler` / `IMidiStreamSink` |
| [ADR 0001](../ADR/0001-single-midi-event-fifo.md) | `gMidiQueue` / `gMidiControlQueue` の設計判断 |
| [ADR 0017](../ADR/0017-smf-file-handle-per-track.md) | トラックごとのファイルハンドルの設計判断 |
| [tests/README.md](../../tests/README.md) | ホストユニットテストの実行方法 |
| [build.md](../build.md) / [build_ja.md](../build_ja.md) | `BUILD_SD_CARD` オプション |
