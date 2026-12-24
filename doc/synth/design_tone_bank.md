# FM 音色バンク設計仕様

WOPN 形式の FM 音色を SD カードのファイルか SysEx から読み込み、Bank Select と Program Change で選んで発音させるための設計をまとめる。内蔵の音色の差し替えと、バンクの追加を同じ仕組みで扱う。電源投入時は内蔵の音色を使う。SD カードのファイル（音色セット）はメニューで選び、SysEx はホストから送る。

SysEx のメッセージは [spec_tone_sysex.md](spec_tone_sysex.md)。CSM のバンクは別の仕組みである（[design_csm_user_bank.md](design_csm_user_bank.md)）。方式を選んだ理由は [ADR 0011](../ADR/0011-fm-tone-bank.md) と [ADR 0012](../ADR/0012-tone-sysex-wopn-stream.md)。

## 目次

1. [責務の分担](#1-責務の分担)
2. [アドレスと検索順序](#2-アドレスと検索順序)
3. [音色セットの選択と読み込み](#3-音色セットの選択と読み込み)
4. [SysEx による読み込み](#4-sysex-による読み込み)
5. [発音](#5-発音)
6. [並行性](#6-並行性)
7. [設定値](#7-設定値)
8. [既知の制約](#8-既知の制約)

---

## 1. 責務の分担

FM 音色の中身の解釈は `drivers/fm`、MIDI のアドレスによる選び方は `synth` が受け持つ。`synth` は音色のレジスタ値を読まず、`drivers/fm` は MIDI のバンクと Program を扱わない。

| 層 | 知っていること | 持つもの |
|---|---|---|
| `drivers/fm/tone/` | FM 音色の意味 | 音色の型 `FmTone`、内蔵の音色、WOPN の解釈（`WopnReader`）、レジスタへの書き込み |
| `synth/` | MIDI のアドレス | `ToneBank`（アドレスと音色の対応、検索順序、上限の管理）、`ToneSysExReceiver`（SysEx の解釈と転送の状態） |
| `app/`、`platform/` | ファイルと送り元 | SD カードから読んで `ToneBank` に渡す。使用中の音色セットの管理、書き込みの排他、SysEx の応答の送信 |

```mermaid
flowchart LR
    SD["SmfPlayerTask<br/>（app）"] -- "WOPN のバイト列" --> TB["ToneBank<br/>（synth）"]
    USB["UsbMidiTask<br/>（app）"] -- "SysEx の payload" --> RX["ToneSysExReceiver<br/>（synth）"]
    RX -- "WOPN のバイト列" --> TB
    TB -- "バイト列" --> WR["WopnReader<br/>（drivers/fm）"]
    WR -- "バンク番号・音色番号・FmTone" --> TB
    NV["NoteVoice<br/>（synth）"] -- "MSB・LSB・Program" --> TB
    NV -- "FmTone" --> FM["fm_set_tone / fm_set_volume<br/>（drivers/fm）"]
```

`FmTone` は、29 バイトのレジスタ値、TL 補正、ノートオフセットを持つ。

- TL 補正は、内蔵の音色には `fm_tl_trim.inc` の値を、読み込んだ音色には [音量の調整](#音量の調整) で求めた値を入れる
- ノートオフセットは、発音する音程を半音単位でずらす量である。内蔵の音色にも、元の `fmmidi.wopn` の値を持たせる

---

## 2. アドレスと検索順序

アドレスは、WOPN のバンクが持つ MSB・LSB と、バンク内の音色番号（Program）で決まる。MIDI ch 10 のリズムは対象外である。

`CSM_BANK_MSB` は CSM が使うので、そのバンクは読み込まない（`ENABLE_CSM` が 1 のとき）。MSB ごとの割り当ての全体は [midi_implementation_chart.md](../midi_implementation_chart.md#バンクセレクトcc0--cc32) にまとめる。

Note On の音色は、次の順で最初に見つかったものを使う。

1. 指定された MSB・LSB のバンクの音色
2. 同じ MSB の LSB 0 の音色
3. 読み込んだ 0:0 の音色
4. 内蔵の音色

XG のバリエーションは LSB、GS のバリエーションは MSB で指定する。どちらの指定でも、定義がなければ基本の音色になる。

MSB 64（XG SFX）は Program の意味が GM と異なるので、3 と 4 を使わず無音にする。無音にするのは WOPN を読み込んだ場合に限る。読み込んでいなければ内蔵の音色で鳴らす。

---

## 3. 音色セットの選択と読み込み

使用中の音色セットは 1 つで、内蔵の音色（Built-in）、SD カードの `tone` フォルダ直下にある `.wopn` ファイル、SysEx で受け取った WOPN のどれかである。この章は内蔵とファイルの選択を扱い、SysEx は [4 章](#4-sysex-による読み込み)で扱う。

| 項目 | 内容 |
|---|---|
| 電源投入時 | Built-in。選択は保存しない |
| 番号 | 0 が Built-in。1 以上は `tone` フォルダのファイルを名前順（大文字小文字を区別しない）に数える |
| 一覧の上限 | `Platform::kToneFilesMax` 件。超える分と、名前が長すぎるファイルは載らない |
| 操作 | LCD の Tone Set 画面（[design_display_menu.md](../display/design_display_menu.md)）、デバッガの `tones` / `tone <n>` |
| 形式 | WOPN version 2 |
| 対象 | メロディバンクの、空でない音色 |

選択すると `SmfPlayerTask` が次の順で切り替える。読み込みの間は SMF のイベントを送れないので、再生中なら発音を止め、読み込みにかかった分だけ後ろにずらして続きから再生する。一時停止中は一時停止のままである。

```mermaid
sequenceDiagram
    participant S as SmfPlayerTask（Core0）
    participant E as MidiEngineTask（Core1）
    participant T as ToneBank

    opt 音色セットを読み込み済み
        S->>E: ToneBankUnload（gMidiControlQueue）
        E->>E: 全音を停止し、音色への参照を手放す
        E->>T: Unload()
        E-->>S: gToneBankUnloadSeq を進める
    end
    opt SMF を再生中
        S->>E: All Notes Off（gMidiQueue）
    end
    S->>T: BeginLoad() / Feed() / EndLoad()
    S->>S: SMF の再生中なら、発火時刻をずらして再開
```

- ファイル全体はバッファせず、読みながら `WopnReader` に渡す
- 発音時間の値（key on と key off）が両方 0 の音色は空とみなし、登録しない
- 同じ MSB・LSB のバンクが複数あれば、先のものを使う
- 上限を超えるバンクと音色は読み飛ばし、件数をシリアルに出力する
- チャンネルの Bank と Program は変えない。コントローラは、発音の停止で Hold1 が解除される以外は変えない
- MIDI のリセットでは音色セットは変わらない

FatFs へのアクセスを `SmfPlayerTask` にまとめているので、デバッガの一覧表示と読み込みもこのタスクで行う。LCD メニューの一覧は、SMF の一覧と同じく起動時に画面側で作る（[design_smf_player.md](../smf/design_smf_player.md#43-fatfsアクセスの一元化とff_fs_reentrant)）。

### 音量の調整

WOPN のバンクは作られた音量がそれぞれ違うので、読み込みの最後に内蔵の音色に合わせる。

1. 0:0 バンクの音色と、同じ Program の内蔵の音色について、実効の減衰量の差を求める
2. 差の中央値を打ち消す TL 補正値を 1 つ決める
3. 読み込んだすべての音色にその値を適用する。ファイル内の音色どうしの音量差は変わらない

実効の減衰量は、キャリアの TL と TL 補正から求める（`FmToneAttenuation()`）。0:0 の音色が `ToneBank::kMinLevelSamples` 個より少ないファイルは、一部の差し替えとみなして補正しない。`TONE_BANK_LEVEL_MATCH` を 0 にすると、ファイルの値のまま鳴らす。

### 内蔵の音色を使う場合

Built-in を選んでいる間と、次の場合は、何も登録せず、すべてのバンクを内蔵の音色で鳴らす。MSB 64 も無音にしない。

| 場合 | 動作 |
|---|---|
| `BUILD_SD_CARD` が OFF のビルド | 一覧は Built-in だけになる |
| SD カードがない、`tone` フォルダやファイルがない | 同上。カードの有無はハードウェアで検出できないので、区別しない |
| 選んだファイルがなくなっている | 何も変えない |
| 形式が違う、途中で終わる | 読んだ分も使わず、Built-in に戻る |
| 読み取り中に失敗する（カードの抜去を含む） | 同上 |

失敗してもシンセサイザは演奏できる。理由はシリアルに出力し、LCD のステータス行にも表示する。

---

## 4. SysEx による読み込み

ホストから WOPN ファイルの内容を送ると、SD カードのファイルと同じ処理で読み込み、音色セットにする。メッセージは [spec_tone_sysex.md](spec_tone_sysex.md)。

- 受け付けるのは USB MIDI だけである。SD カード上の SMF に含まれるメッセージは無視する
- `BUILD_SD_CARD` が OFF のビルドでも、`ENABLE_CSM` が 0 でも使える
- TONE_BEGIN を受け付けた時点で前の音色セットを捨てる（拒否した場合は残る）。読み込みが完了するまでと、失敗した後は内蔵の音色で鳴る
- 読み込み済みの音色セットがあれば、TONE_BEGIN で発音が止まる。SMF の再生は止めない
- 空の音色、上限、同じアドレスのバンク、音量の調整は、ファイルの読み込みと同じに扱う
- 電源を切ると消える。MIDI のリセットでは消えない

```mermaid
sequenceDiagram
    participant U as UsbMidiTask（Core0）
    participant E as MidiEngineTask（Core1）
    participant T as ToneBank

    Note over U: TONE_BEGIN
    opt 音色セットを読み込み済み
        U->>E: ToneBankUnload（gMidiControlQueue）
        E->>T: Unload()
        E-->>U: gToneBankUnloadSeq を進める
    end
    U->>T: BeginLoad()
    Note over U: TONE_DATA ごと
    U->>T: Feed()
    Note over U: 指定のバイト数を受信
    U->>T: EndLoad()
```

`UsbMidiTask` は、取り下げの完了を待ってから後続のメッセージを処理する。読み込みの完了も後続の Note On より先なので、転送の直後の Note On は送った音色で鳴る。

### 音色セットの切り替え

使用中の音色セットは 1 つで、内蔵、SD カードのファイル、SysEx のどれかである。

| 操作 | 結果 |
|---|---|
| SysEx を使用中にファイルを選ぶ | SysEx の音色を捨てて読み込む。失敗すると内蔵の音色になる |
| SysEx を使用中に Built-in を選ぶ、または TONE_ERASE | 内蔵の音色に戻る |
| 選んだファイルがなくなっている | 何も変えない |
| ファイルを使用中に TONE_BEGIN | ファイルの音色を捨てて受信を始める |
| 転送中に音色セットを選ぶ | 転送を破棄して、選んだ音色セットにする |
| ファイルの読み込み中に TONE_BEGIN か TONE_ERASE | 使用中（result 10）として拒否する |

SysEx の音色を使用中は、Tone Set 画面とデバッガの一覧のどの項目にも使用中の印を付けない。読み込みの開始と結果は LCD のステータス行に表示し、完了は `Tone: SysEx` とする。

---

## 5. 発音

- チャンネルは、受信したバンクを 0:0 に置き換えずに保持する。バンクが適用されるのは CC#32 を受けた時点で、Program Change はバンクを変えない
- `NoteVoice` は Note On のときに `ToneBank` で音色を引き、前回と違う場合だけレジスタに書く。読み込みの完了で引き当てる音色が変わった場合も、この比較で書き直される
- 無音と判定した Note On は、ボイスを確保しない
- ノートオフセットは、coarse tune と同じく音程の計算で足す。Note Off の対応付けには、受信した Note 番号を使う
- 足した結果が発音できる範囲（Note 12〜108）を超える場合は、オフセットを 1 オクターブずつ弱めて音名を保つ
- 発音中の音量変更は、Note On で引き当てた音色を使う

---

## 6. 並行性

| リソース | 書くタスク | 読むタスク |
|---|---|---|
| バンクの索引と音色の領域 | `SmfPlayerTask`（ファイル）か `UsbMidiTask`（SysEx）。どちらも Core0 で、公開していない間だけ | `MidiEngineTask`（Core1）。公開している間だけ |

書き込むタスクどうしは、`app` 層のミューテックスと使用中の音色セットの状態で排他する。

- ミューテックスは、状態の変更、取り下げ、SysEx の 1 メッセージの処理の間だけ持つ。ファイルを読む間は持たず、状態を「ファイルの読み込み中」にする。`UsbMidiTask` は待たずに使用中を返すので、演奏の MIDI は止まらない
- SysEx の転送中にファイルを選んだ場合は、`SmfPlayerTask` が状態を変えて転送を無効にする。以後の TONE_DATA は無視する

公開の状態は 1 つのフラグで表す。

- 読み込みは、すべて書き終えてからフラグを release で立てる。`ToneBank` は acquire で読み、立っていなければ内蔵の音色を返す
- 取り下げは、表を読む側の `MidiEngineTask` が行う。音色への参照を手放してからフラグを下ろすので、以後は表が読まれない

この順序を守ればロックは要らない。表を 2 面持って切り替える方法は、RAM の使用量が倍になるので採らない。

読み込みが終わる前の Note On は、内蔵の音色で鳴る。参照を手放した Voice はレジスタを書き換えず、次の Note On で必ず書き直す。余韻の途中で音色が変わらないようにするためである。

---

## 7. 設定値

`src/config.h` で定義する。

| 定数 | 既定 | 内容 |
|---|:-:|---|
| `TONE_BANK_MAX` | 32 | 読み込めるバンク数 |
| `TONE_BANK_TONE_MAX` | 512 | 読み込める音色数（全バンクの合計） |
| `TONE_BANK_LEVEL_MATCH` | 1 | 読み込んだ音色の音量を内蔵の音色に合わせる |

領域は静的に確保する。索引はバンクごとに 128 音色分の番号（各 2 バイト）を持ち、音色の領域は定義のある音色だけを詰めて置く。

---

## 8. 既知の制約

- 打楽器バンク、LFO 感度、LFO の周波数は使わない
- 一覧は起動時に作る。カードを差し替えた後は再起動する
- 切り替えると鳴っている音が切れる。ファイルを読み込む場合は、SMF の再生も読み込みの間だけ途切れる。時間は読み込む旋律バンクの数に比例する
- サスティンペダルの状態は解除される（次の CC#64 まで）
- 選択は保存しないので、電源を入れ直すと Built-in に戻る。SysEx で送った音色も残らない
- SysEx の転送時間はファイルの大きさに比例し、大きいファイルでは数秒かかる（[ADR 0012](../ADR/0012-tone-sysex-wopn-stream.md)）
- SysEx で 1 音だけを差し替えることはできない。一部の音色だけの WOPN を送ると、他の音色は内蔵になる
- `BUILD_SD_CARD` が OFF のビルドでは、SysEx の音色から内蔵に戻すのは TONE_ERASE か電源の入れ直しである
- 音量の調整は TL だけから求めるので、エンベロープによる聞こえ方の差は残る。TL が 0 に近いキャリアは、それ以上大きくできない
- 調整の値は TL 補正に入るので、デバッグ用の TL Trim を OFF にすると調整も外れる
