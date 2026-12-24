# SSG パーカッション設計（SsgPercussion）

MIDI ch 10 で、リズム音源の 6 種では鳴らせない GM パーカッション（Hand Clap、Cowbell、Conga など）を SSG で鳴らす。SSG はこの用途だけに使い、旋律やベースには使わない。どのノートを SSG で鳴らすかは [design_rhythm.md のパーカッションマップ](design_rhythm.md#5-パーカッションマップ) に書く。この方式を選んだ理由は [ADR 0015](../ADR/0015-ssg-percussion.md)。

## 目次

1. [スコープ](#1-スコープ)
2. [SSG の制約](#2-ssg-の制約)
3. [構成](#3-構成)
4. [音色セット](#4-音色セット)
5. [エンベロープとティック](#5-エンベロープとティック)
6. [チャンネルの割り当て](#6-チャンネルの割り当て)
7. [音量](#7-音量)
8. [Note Off・排他・リセット](#8-note-off排他リセット)
9. [設定値](#9-設定値)
10. [既知の制約](#10-既知の制約)

## 1. スコープ

| 項目 | 内容 |
|---|---|
| 実装クラス | `SsgPercussion`（`src/synth/channel/SsgPercussion.cpp`）。`RhythmChannel` が持つ |
| MIDI | ch 10 のみ。パーカッションマップで SSG 音色（`S01`〜`S16`）を割り当てたノート |
| 音源 | 接続されている全モジュールの SSG（YM2608 / YM2203 / YMF288）。1 台あたり 3 ch、最大 4 台で 12 ch |
| 有効化 | `ENABLE_SSG_PERCUSSION`（`src/config.h`）。0 のときはクラスを作らず、パーカッションマップは無効時の列を使う |
| Voice | `VoiceAllocator` の `Voice` は使わない。チャンネルの割り当ては `SsgPercussion` が閉じて持つ |

リズム音源の有無とは独立している。YM2203 だけの構成では、リズム音源のノートは鳴らないが SSG 音色のノートは鳴る。リズム音源のノートを SSG で代わりに鳴らすことはしない。

## 2. SSG の制約

レジスタは [spec_opn.md](../hardware/spec_opn.md) を参照。設計に効く点は次のとおり。

| 項目 | 制約 | 設計での扱い |
|---|---|---|
| チャンネル | トーン 3 ch（A/B/C） | 1 ch を 1 音の部分音（パーシャル）として使う |
| ノイズ | ノイズ周期（`0x06`）はチップに 1 つで、3 ch が共有する | ノイズを使う音はチップあたり同時に 1 つ（[6 章](#6-チャンネルの割り当て)） |
| ハードウェアエンベロープ | 周期と形（`0x0b`〜`0x0d`）はチップに 1 つ | 使わない。音量は固定レベル（M=0）で、減衰はソフトウェアで作る |
| 音量 | 4 bit（0〜15）、1 段約 3 dB | エンベロープもこの 16 段で表す |
| ミキサ（`0x07`） | D0–D5 がトーン / ノイズの許可、D6–D7 が I/O ポートの入出力方向 | 書き換えは読み出して変更する（D6–D7 を保つ）。I/O ポートの方向を書くのは MIDI パネルの初期化だけで、タスク起動前に終わる |
| SSG クロック | トーン周波数は 3 チップとも φM / (64 × TP)（YM2203 / YM2608 はプリスケーラ 1/6 時）。φM は YM2203 が 4 MHz、YM2608 / YMF288 が 8 MHz なので（[spec_system.md](../hardware/spec_system.md) の「マスタークロック」）、同じ TP でも YM2203 は 1 オクターブ低い | 音色は周波数（Hz）で持ち、`OpnBase` がチップの φM で周期に換算する |
| 出力経路 | YM2608 / YM2203 はアナログの SSG 出力が NJU72343 の SSG 入力に入る。YMF288 は FM 出力へディジタルミックスし、SSG 1 ch（Level=15）は FM 1 スロット（TL=0）の 0.25 倍に固定 | YMF288 の SSG は NJU72343 で個別に調整できない（[10 章](#10-既知の制約)） |

SSG クロックを φM / 4 とすると、トーン周波数は SSG クロック / (16 × TP)、ノイズ周波数は SSG クロック / (16 × NP) で決まる。SSG クロックは YM2203 が 1 MHz、YM2608 / YMF288 が 2 MHz になる。TP は 12 bit（1〜4095）、NP は 5 bit（1〜31）。YMF288 は TP が 0〜7 だとトーンが出ず直流になる。周波数から TP と NP への換算と、これらの範囲への丸めは `OpnBase` が行い（[3 章](#3-構成)）、YMF288 では TP を 8 以上にする。ノイズ周波数は 62.5 kHz / NP（NP = 1〜15）の値から選ぶ。この値なら 1 MHz と 2 MHz のどちらのチップでも NP が整数になり、2 MHz のチップでも 31 を超えない。

## 3. 構成

```mermaid
classDiagram
    class RhythmChannel {
        +NoteOn(key, velocity)
        +AllNoteOff()
        +TickPercussion(now_us)
    }
    class SsgPercussion {
        +NoteOn(key, tone, velocity, channel_volume)
        +StopNote(key)
        +AllStop()
        +Tick(now_us)
        +SetChannelVolume(channel_volume)
    }
    class OpnBase {
        +SSG_CHANNELS
        +SSG_VOLUME_MAX
        +ssg_tone_period(hz)
        +ssg_noise_period(hz)
        +ssg_set_tone_period(ch, tp)
        +ssg_set_noise(np)
        +ssg_set_volume(ch, vol)
        +ssg_set_mixer(ch, tone_on, noise_on)
    }
    RhythmChannel *-- SsgPercussion : ENABLE_SSG_PERCUSSION
    SsgPercussion --> OpnBase : 全モジュール
```

- `RhythmChannel::NoteOn` はパーカッションマップを引き、SSG 音色なら `SsgPercussion::NoteOn` に、リズム音源の楽器なら [design_rhythm.md](design_rhythm.md#7-発音シーケンスと-damp-方針) の処理に渡す。1 ノートが両方を鳴らすことはない
- `SsgPercussion` は `drivers/fm` の `OpnBase` の SSG API だけを使う（[architecture.md](../architecture/architecture.md) の依存制約どおり）。周波数とレベル（0〜`SSG_VOLUME_MAX`）で考え、レジスタ値の範囲やチップごとの違いは `OpnBase` に任せる
- `SsgPercussion` が使う `OpnBase` の API は次のとおり。`ssg_set_pitch` は 12 音の表とオクターブで周期を決めるので、任意の周波数とピッチの変化には使えない

| API | 内容 |
|---|---|
| `SSG_CHANNELS`、`SSG_VOLUME_MAX` | SSG のトーン ch 数（3）と、エンベロープなしの音量の最大値（15） |
| `ssg_tone_period(hz)` | 周波数に最も近い TP。12 bit に丸め、下限はチップで決まる（YMF288 は 8、ほかは 1） |
| `ssg_noise_period(hz)` | 周波数に最も近い NP。1〜31 に丸める |
| `ssg_set_tone_period(ch, tp)` | TP を `0x00`〜`0x05` に書く |
| `ssg_set_mixer(ch, tone_on, noise_on)` | `0x07` を読み、その ch のトーンとノイズの許可だけを 1 回の書き込みで変える。D6–D7 は保つ |

`MidiEngineTask` は ch 10 の `TickPercussion` を、ch 10 のイベントを実行する前と後、および発音が残っている間は `ServicePercussionIfDue` で `SSG_PERCUSSION_TICK_MS` ごとに呼ぶ（[design_concurrency.md](../architecture/design_concurrency.md#32-midienginetaskcore1-固定)）。発音が残っている間は、イベント待ちの時間を次のティックまでに縮める。`TickPercussion` は `MidiChannel` の仮想関数で、既定は何もしない。SSG のレジスタに書くのは `MidiEngineTask` だけなので、`SsgPercussion` の状態に排他は要らない。

## 4. 音色セット

### 4.1 音色の定義

音色は `ssg_perc_tones[]`（`src/synth/channel/SsgPercussionTones.cpp`）の定数で、次の項目を持つ。

| 項目 | 内容 |
|---|---|
| `mix` | `Tone` / `Noise` / `ToneNoise` |
| `partials` | 使う ch の数（1 または 2）。2 のときは周波数の違う 2 つのトーンを同じエンベロープで鳴らす。ノイズを使う音色は 1 |
| `freq_start_hz` / `freq_end_hz` | パーシャルごとの開始と終了の周波数。同じ値なら固定 |
| `sweep_ms` | 開始から終了まで周波数を動かす時間。周波数の対数で直線的に動かし、その後は終了の周波数を保つ |
| `noise_hz` | ノイズ周波数（62.5 kHz / NP） |
| `noise_ms` | `ToneNoise` でノイズを鳴らす時間。過ぎたらノイズを止め、トーンだけ残す。0 なら最後まで鳴らす。`Noise` では使わない |
| `env[]` | 振幅エンベロープの折れ点（時刻 ms、レベル 0〜15）。最大 8 点。最初の点は 0 ms、最後の点はレベル 0 |
| `am_period_ms` / `am_depth` | 周期的な振幅変調（Guiro のこすり音）。各周期の頭で 0、周期の終わりで `am_depth` 段まで直線的に下げる。0 なら使わない |

エンベロープのレベル 15 がその発音のピーク（velocity と音量で決まる。[7 章](#7-音量)）にあたる。

### 4.2 初期値

数値は初期値で、実機で調整する。エンベロープは「時刻:レベル」を並べて書く。

| ID | 楽器 | mix | パーシャル | 周波数（Hz） | ノイズ | エンベロープ | AM |
|---|---|---|:---:|---|---|---|---|
| S01 | Hand Clap | Noise | 1 | — | 10.4 kHz（NP 6） | 0:15, 7:7, 8:15, 15:7, 16:15, 23:7, 24:14, 140:0 | — |
| S02 | Cowbell | Tone | 2 | 540 / 800（固定） | — | 0:15, 20:11, 220:0 | — |
| S03 | Hi Wood Block | Tone | 1 | 1200 → 1100（10 ms） | — | 0:15, 50:0 | — |
| S04 | Low Wood Block | Tone | 1 | 800 → 740（10 ms） | — | 0:15, 60:0 | — |
| S05 | Mute Hi Conga | ToneNoise | 1 | 360 → 330（20 ms） | 31.25 kHz（NP 2）、4 ms | 0:15, 80:0 | — |
| S06 | Open Hi Conga | Tone | 1 | 350 → 320（60 ms） | — | 0:15, 30:12, 280:0 | — |
| S07 | Low Conga | Tone | 1 | 250 → 225（80 ms） | — | 0:15, 30:12, 320:0 | — |
| S08 | Hi Bongo | Tone | 1 | 500 → 460（30 ms） | — | 0:15, 20:12, 160:0 | — |
| S09 | Low Bongo | Tone | 1 | 370 → 340（40 ms） | — | 0:15, 20:12, 200:0 | — |
| S10 | Tambourine | Noise | 1 | — | 62.5 kHz（NP 1） | 0:15, 10:12, 220:0 | — |
| S11 | Maracas / Shaker | Noise | 1 | — | 62.5 kHz（NP 1） | 0:11, 4:15, 45:0 | — |
| S12 | Claves | Tone | 1 | 2500（固定） | — | 0:15, 70:0 | — |
| S13 | High Agogo | Tone | 1 | 950（固定） | — | 0:15, 15:12, 300:0 | — |
| S14 | Low Agogo | Tone | 1 | 650（固定） | — | 0:15, 15:12, 350:0 | — |
| S15 | Short Guiro | Noise | 1 | — | 15.6 kHz（NP 4） | 0:10, 20:15, 90:13, 110:0 | 10 ms、8 段 |
| S16 | Long Guiro | Noise | 1 | — | 15.6 kHz（NP 4） | 0:10, 60:15, 330:13, 380:0 | 14 ms、8 段 |

- S01 は 3 回の短い破裂のあとに尾を引く形で、手拍子を重ねた音にする
- S02 は 540 Hz と 800 Hz の矩形波を重ねて、カウベルの金属的な響きを出す。2 ch を使う
- S05 は頭の 4 ms だけノイズを混ぜ、皮を叩いたアタックを出す

## 5. エンベロープとティック

```mermaid
sequenceDiagram
    participant E as MidiEngineTask
    participant R as RhythmChannel
    participant S as SsgPercussion
    participant O as OpnBase
    E->>R: TickPercussion(now_us)
    Note over S: 時刻を今に進める
    E->>R: NoteOn(key, vel)
    R->>S: NoteOn(key, tone, vel, channel_volume)
    S->>O: ノイズ周期、TP、音量、ミキサ
    E->>R: TickPercussion(now_us)
    loop SSG_PERCUSSION_TICK_MS ごと（発音中のみ）
        E->>R: TickPercussion(now_us)
        R->>S: Tick(now_us)
        S->>O: 値が変わったレジスタだけ書く
    end
    Note over S: 最後の折れ点を過ぎたら音量 0、ミキサを止めて ch を空ける
```

- 発音ごとに Note On の時刻を持ち、ティックでは経過時間からレベル、周波数、ノイズの有無を求める。ティックが遅れても音の長さは延びない
- Note On の時刻は、直前の `Tick` の時刻。`MidiEngineTask` が ch 10 のイベントの前に `TickPercussion` を呼ぶので、イベントを実行した時刻になる。発音中の音があるあいだは時刻を戻さない（前回より前の時刻で呼ばれても進めない）。発音中の音がないときは、前回と比べずに今の時刻を採る。音がない間は ch 10 のイベントがなければ `Tick` が呼ばれないので、2^31 µs（約 35.8 分）を超えて空くと、比べると前回より前に見えるため
- レベルは折れ点の間を直線で補い、整数に丸める。SSG の 1 段は約 3 dB なので、レベルの直線は振幅の指数減衰になる
- ティックで書くのは、前回から変わった TP、音量、ミキサだけ。発音中の音がないときはティックで何も書かない
- 音を止めるときの音量 0 とミキサ off は、前回の値にかかわらず必ず書く
- Note On では最初のティックを待たず、0 ms の値をその場で書く

## 6. チャンネルの割り当て

チャンネルはモジュールの順（`modules_` の添字）、その中で A、B、C の順に並べたスロットとして扱う。

```mermaid
flowchart TD
    A[NoteOn: SSG 音色] --> B{同じノートが鳴っている?}
    B -->|yes| C[その発音を止める]
    B -->|no| D{排他グループの別ノートが鳴っている?}
    C --> D
    D -->|yes| E[その発音を止める]
    D -->|no| F{ノイズを使う?}
    E --> F
    F -->|yes| G{ノイズの空いたチップがある?}
    G -->|no| H[ノイズを使っている発音のうち最も古いものを止める]
    G -->|yes| I[候補 = ノイズの空いたチップ]
    H --> I
    F -->|no| J[候補 = 全チップ]
    I --> K{候補に空き ch がある?}
    J --> K
    K -->|yes| L[先頭の空き ch を使う]
    K -->|no| M[候補の中で最も古い発音を止めて、その ch を使う]
    L --> N{パーシャルが残っている?}
    M --> N
    N -->|yes| K
    N -->|no| O[発音]
```

- 「ノイズを使っている」は、`Noise` の発音全体と、`ToneNoise` の発音の `noise_ms` までを指す。`noise_ms` を過ぎたらそのチップのノイズは空く
- 「最も古い」は Note On の順で最も早いもの
- 発音を止めるときは、その発音が使っているすべての ch（S02 なら 2 ch）を空ける
- S02 の 2 つのパーシャルは別のチップに割り当ててもよい。エンベロープはソフトウェアなのでチップをまたいでもずれない
- 止めるときは音量を 0 にしてミキサを止める。フェードはしない

## 7. 音量

ピークのレベル（エンベロープの 15 に当たる値）は Note On の velocity と、CC#7 / CC#11 から求める。換算の考え方は [spec_opn.md の「MIDI値からTL追加減衰への変換」](../hardware/spec_opn.md#midi値からtl追加減衰への変換) と同じで、1 段を 3 dB とする。

| 値 | 求め方 |
|---|---|
| チャンネル音量 | `EffectiveVolume`（CC#7 × CC#11）。0 なら SSG 音色はすべて無音 |
| 有効音量 | チャンネル音量 × velocity / 127（整数丸め） |
| 減衰段数 | round(20 × log10(127 / 有効音量) / 3) + `SSG_PERCUSSION_LEVEL_OFFSET` |
| ピーク | 15 − 減衰段数。チャンネル音量と velocity が 0 でないのに 1 未満になるときは 1 |
| 書き込むレベル | ピーク − (15 − エンベロープのレベル) − AM の減衰。0 未満は 0 |

- velocity は Note On のときだけ使う。CC#7 / CC#11 の変化は、鳴っている音にも次のティックから効く
- `g_rhythm_level_offset`（`rmix`、LCD の RhythmVol）は SSG には効かない
- 実行時のバランス調整は NJU72343 の SSG 入力（LCD の Volume 画面）で行う。YM2608 / YM2203 の SSG はこの用途にしか使わないので、その行がそのまま SSG パーカッションの音量になる

## 8. Note Off・排他・リセット

| 操作 | SSG 音色の動き |
|---|---|
| Note Off / Note On velocity=0 | 何もしない。エンベロープの終わりまで鳴る（リズム音源と同じく GM 準拠） |
| 同じノートの Note On | 前の発音を止めて、最初から鳴らし直す |
| 排他グループの別ノートの Note On | 前のノートの発音を止める。SSG 音色で効くのはグループ 3（#73 / #74 Short / Long Guiro） |
| CC#120 / CC#123（`AllNoteOff`） | すべての発音を止める |
| `Reset()` | すべての発音を止め、排他グループの状態を空にする |
| CC#121（`ResetAllController()`） | 発音は止めない。CC#11 を戻した音量を鳴っている音にも反映し、排他グループの状態を空にする |
| パネルの CH10 LED | 鳴らす音源によらず、これまでどおり vel > 0 の Note On で点く |

排他グループの定義は [design_rhythm.md の「排他ノートマップ」](design_rhythm.md#6-排他ノートマップ) を参照。

## 9. 設定値

`src/config.h` に置く。

| 定数 | 既定 | 内容 |
|---|:---:|---|
| `ENABLE_SSG_PERCUSSION` | 1 | 1 で SSG パーカッションを使う。0 ではパーカッションマップの無効時の列を使い、SSG は鳴らさない |
| `SSG_PERCUSSION_TICK_MS` | 1 | エンベロープを進める周期（ms）。`MidiEngineTask` の待ちは FreeRTOS の tick（1 ms）単位なので、1 より短くはできない |
| `SSG_PERCUSSION_LEVEL_OFFSET` | 0 | SSG のピークから引く段数（1 段約 3 dB、0〜15） |

## 10. 既知の制約

| 項目 | 内容 |
|---|---|
| YMF288 の SSG の音量 | FM 出力の中で 0.25 倍に固定され、NJU72343 で個別に調整できない。YM2608 / YM2203 の SSG と音量がそろわないことがある |
| チップ間の音量差 | YM2608 / YM2203 の SSG はアナログ出力、YMF288 はディジタルミックスなので、同じレベルでも音量が違う。割り当てはチップの種類を区別しない |
| 同時発音数 | 1 台あたり 3 ch。ノイズを使う音はチップあたり 1 つ。足りないときは最も古い音を止める |
| パン（CC#10） | 効かない。SSG の出力はモノラル |
| エンベロープの分解能 | 時間は `SSG_PERCUSSION_TICK_MS`、音量は 3 dB 刻み。短い音（S03、S11 など）の減衰は段が聞こえることがある |
| リズム音源の代わり | リズム音源がない構成で、BD / SD などを SSG で代わりに鳴らすことはしない |
