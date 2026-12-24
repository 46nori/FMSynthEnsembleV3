# ADR 0014: ROM の音色セットを ToneBank が引き、GM / XG / GS のリセットで切り替える

- 状態: 採用
- 日付: 2026-12-23

## 1. 背景

FM 音色の読み込み元は SD カードの WOPN ファイルと SysEx で、どちらも読み込み操作が要る（[ADR 0011](0011-fm-tone-bank.md)、[ADR 0012](0012-tone-sysex-wopn-stream.md)）。[ADR 0013](0013-bundled-wopn-banks.md) で、XG の音色を変換して ROM に載せることにした（`tone_set_xg.inc`）。

この音色を、読み込みなしに使えるようにしたい。SMF や USB MIDI の演奏データは、先頭で GM System On、XG System On、GS Reset のどれかを送るので、そのメッセージで音色セットを切り替えれば、操作が要らない。

今は 3 つのメッセージを区別せず、すべて `ProfileReset` としてシンセ全体のリセットにしている（`MidiSysEx::Classify()`）。リセットでは音色セットは変わらない。

## 2. 決定

| 項目 | 決定 |
|---|---|
| ROM のデータ | `drivers/fm/tone/` に置く。1 件は MSB、LSB、Program と `FmTone`（レジスタ値、TL 補正、ノートオフセット）で、(MSB, LSB, Program) の昇順に並べる |
| 引き方 | `ToneBank::Resolve()` が二分探索で引き、ROM 上の `FmTone` へのポインタを返す。RAM にコピーしない |
| 使う音色セットの優先順位 | 1. SD カードか SysEx で読み込んだ音色セット、2. プロファイルが選んだ ROM セット、3. 内蔵の GM |
| 切り替えるメッセージ | GM System On は内蔵の GM、XG System On は XG、GS Reset は GS の ROM セットがあればそれ、なければ内蔵の GM |
| 切り替えない場合 | System Reset（0xFF）、MIDI パネル、デバッガのリセット、メニューで ROM の音色セットを固定している間。電源投入時は内蔵の GM |
| 切り替えるタスク | `MidiEngineTask`。リセットの処理で、`MidiProcessor::Reset()` の前に、プロファイルの ROM セットを選ぶ |
| メッセージの伝え方 | `MidiSysEx::Classify()` が GM、XG、GS のリセットを区別し、`MidiProfile` を `OnProfileReset()` から `MidiControlEvent` に載せて `MidiEngineTask` へ渡す。0xFF は `None`。規格を宣言するリセットは、処理の順序によらず最後に届いた規格（`gLatestResetProfile`）を使う |
| 検索順序 | ROM セットの中でも、同じ MSB・LSB、同じ MSB の LSB 0、0:0、内蔵の順。MSB 64 は無音にする（[design_tone_bank.md](../synth/design_tone_bank.md) の「アドレスと検索順序」と同じ） |
| 音量 | 生成時に、`ToneBank::MatchLevel()` と同じ式で TL 補正を求め、`FmTone` の `tl_trim` に入れる。`TONE_BANK_LEVEL_MATCH` は読み込む音色セットだけに効く |
| 適用範囲 | USB MIDI と SMF 再生の両方。`MidiIpcStreamSink` が共通なので、SMF が送る GM / XG / GS のメッセージでも切り替わる |
| メニューとデバッガ | 音色セットの位置は 0 が Auto、1 が GM、2 が XG、3 が GS（ROM）、4 以降が SD カードのファイル。Tone Set 画面はこの順に並べ、ファイルをその後ろに続ける。Auto はリセットに従う。GM、XG、GS を選ぶとその ROM の音色セットに固定し、Auto かファイルを選ぶまでリセットで切り替えない。Auto を選ぶと、最後に届いたリセットの規格に合わせ直す。ROM に登録がない音色セット（今は GS）は選べない項目にする。Auto か ROM を選ぶと、読み込んだ音色セットは捨てる |
| 切り替えの表示 | GM / XG / GS のリセットは、LCD のステータス行に `<規格> Reset  Tone: <音色セット>` を 2 秒間出す。固定していて切り替えなかったときは、`Tone` の代わりに `Held` を出す。System Reset などの規格を伴わないリセットは、これまでどおり `MIDI Reset`。メニューとデバッガでの選択は `Tone: <名前>` を出す |
| 設定の切り替え | ROM セットを無効にするビルドスイッチは設けない |

### 2.1 切り替えの流れ

```mermaid
sequenceDiagram
    participant S as MidiStreamAssembler
    participant K as MidiIpcStreamSink
    participant E as MidiEngineTask（Core1）
    participant T as ToneBank

    S->>K: OnProfileReset(GM / XG / GS / None)
    K->>E: MidiControlType::Reset（profile を載せる）
    E->>T: SelectProfile(profile)（None なら変えない。登録がなければ GM）
    E->>E: MidiProcessor::Reset()（全音を止め、チャンネルを初期化）
    E->>E: gResetStatus を更新し、gResetPulseSeq を進める
    Note over E: 次の Note On で音色を引き直す。LCD に Reset を表示する
```

### 2.2 音色の引き方

```mermaid
flowchart TD
    A["Resolve(msb, lsb, program)"] --> B{"読み込んだ音色セットがある"}
    B -- はい --> C["読み込んだ音色セットを引く<br/>（今の動作）"]
    B -- いいえ --> D{"プロファイルの ROM セットがある"}
    D -- はい --> E["ROM セットを二分探索<br/>msb:lsb、msb:0、0:0 の順"]
    D -- いいえ --> F["内蔵の GM"]
    E -- "見つからない（MSB 64 は無音）" --> F
    C -- "見つからない（MSB 64 は無音）" --> F
```

## 3. 根拠

### 3.1 ROM から直接引く

ROM のデータは読み込みの対象ではなく、書き換わらない。RAM にコピーする案は、`ToneBank` が持つ静的な領域（[ADR 0011](0011-fm-tone-bank.md) の約 24KB）を ROM セットの分も使うことになり、リセットのたびにコピーの時間もかかるので採らなかった。ROM に置いた `FmTone` を指せば、`Resolve()` の戻り値が今と同じ `const FmTone*` で済み、呼ぶ側（`NoteChannel`、`NoteVoice`）は変わらない。

読み込んだ音色セットの取り下げ（`ToneBankUnload`）のような、Core 間の手順も要らない。ROM は常に有効で、選択を書くのは `MidiEngineTask` だけである。メニューとデバッガも、制御キュー（`ToneRomSelect`）を通して `MidiEngineTask` に書かせる。

### 3.2 読み込んだ音色セットを優先する

利用者が SD カードや SysEx で入れた音色セットを、曲の先頭の GM System On で捨てると、意図した音色が使えない。SysEx で送り直すには、`xg.wopn` で約 4.6 秒かかる（[ADR 0012](0012-tone-sysex-wopn-stream.md)）。ROM セットは、読み込んだ音色セットがない間の既定の音色として扱う。

読み込んだ音色セットを消した（TONE_ERASE、Auto か ROM の音色セットの選択）後は、選んでいる ROM セットに戻る。

### 3.3 System Reset（0xFF）では切り替えない

GM、XG、GS のメッセージは、演奏データが使う音色の規格を宣言する。0xFF はその宣言を含まず、接続や停止のたびに送るホストがある。曲の途中で音色が変わらないように、今までの「リセットでは音色セットは変わらない」を保つ。

### 3.4 MidiEngineTask で切り替える

`Resolve()` を呼ぶのは `MidiEngineTask`（Core1）だけで、選択も同じタスクが書くので、排他が要らない。選択は `MidiProcessor::Reset()` の前に行うので、Reset が初期化するボイスは新しい音色セットを引く。`MidiProcessor::Reset()` は全音を止め、`NoteVoice::Reset()` は参照を手放して `tone_` を空にするので、切り替え後の最初の Note On で、新しい音色がレジスタに書かれる。

### 3.5 TL 補正を生成時に決める

ROM の `FmTone` は書き換えられないので、実行時に補正を足せない。内蔵の音色も、`fm_tl_trim.inc` に補正を焼き込んでいる。生成ツールで `ToneBank::MatchLevel()` と同じ式（0:0 バンクの音色の、内蔵の音色との実効の減衰量の差の中央値）を計算し、すべての音色の `tl_trim` に入れる。0:0 の音色が `kMinLevelSamples` 個より少ないセットは、補正しない。

2 つの実装が食い違わないように、ツールの値と `ToneBank` の計算が一致することをテストで確かめる。

### 3.6 GS の ROM セットがない間

GS Reset を受けても、ROM に GS のセットがなければ内蔵の GM にする。XG のセットを使うと、GS の曲の音色が違う楽器になる。GS のセットを足したときに、プロファイルとセットの対応を 1 行足せば済む。

### 3.7 メニューに Auto を置く

メニューで ROM の音色セットを選ぶのは、利用者が音色を決める操作である。曲の先頭の GM System On などで上書きされると、選んだ意図が消える。そこで、ROM の音色セットを選ぶと固定し、リセットに従う状態は Auto という項目で明示する。固定を暗黙に持つ案（Auto を置かず、ROM を選ぶと固定して、外す方法は GM を選び直す）は、今どちらの状態か分からないので採らなかった。

内蔵の音色は GM の ROM セットとして扱える。位置は 0 が Auto、1 から GM、XG、GS と続け、SD カードのファイルを 4 以降にした。以前の「0 が Built-in」に比べて、ファイルの位置が 3 つ後ろにずれる。選べない GS も位置を持つので、GS の音色セットを足したときに、位置とメニューの並びが変わらない。

Auto を選ぶと、最後に届いたリセットの規格の ROM の音色セットに合わせ直す。まだ届いていなければ GM にする。今の音色セットを残して次のリセットを待つ案は、固定する前に何を選んでいたかで Auto の結果が変わり、固定の間に届いたリセットも効かないので採らなかった。

ファイルか SysEx で音色セットを読み込むと、ROM の固定も外す。メニューで選べるのは 1 項目なので、読み込んだ音色セットを使っている裏に固定が残ると、表示と状態が食い違う。

Auto と ROM の音色セットを選ぶと、読み込んだ音色セットは捨てる。以前の Built-in の選択と同じで、「読み込んだ音色セットをやめる」操作でもある。Auto の項目は、今の ROM の音色セットを括弧で添える。

### 3.8 切り替えを表示する

GM / XG / GS のリセットは、以前は一律に `MIDI Reset` と表示していたので、音色が変わったかどうかが分からなかった。規格と切り替え後の音色セットを並べて出すと、GS の登録がなくて GM になった場合も、読み込んだ音色セットが優先された場合も、見て分かる。

### 3.9 採らなかった案

- **ROM セットを `ToneBank` の RAM に展開する**: 3.1 のとおり
- **ROM セット用に別の検索クラスを作る**: 検索順序と MSB 64 の規則が 2 か所に分かれる。`ToneBank::Resolve()` に両方の引き方を持たせて、規則を 1 か所にする
- **メニューの選択だけで ROM セットを決める（リセットでは切り替えない）**: 曲が宣言する規格に合わせる操作が毎回要る。既定は曲が宣言する規格に従い（Auto）、メニューで選んだときだけ固定する

## 4. 影響

- ROM の使用量が増える。XG は 1 件 34 バイト（MSB、LSB、Program で 3 バイト、`FmTone` で 31 バイト）で、217 件の約 7.4KB
- XG System On を受けると、(0, 0) の音色が内蔵の GM から XG のものに変わる。ホストが XG を宣言した曲だけが影響を受ける
- SMF の再生では、先頭のメッセージで音色セットが決まる。XG の曲の後に GM の曲を再生すると、内蔵の GM に戻る
- 内蔵の音色（`fm_tl_trim.inc`）と ROM セット（生成時に中央値で補正）では、補正の求め方が違う
- 変更したのは、`midi/`（`MidiSysEx` の分類、`IMidiStreamSink::OnProfileReset()`、`MidiControlEvent`）、`app/`（`MidiIpcStreamSink`、`MidiEngineTask`、音色セットの管理と LCD のメニュー・表示）、`synth/`（`ToneBank`）、`drivers/fm/tone/`（`FmToneRomSet`）、生成ツールとテスト。設計は [design_tone_bank.md](../synth/design_tone_bank.md) に書く
- メニューとデバッガの音色セットの位置は、SD カードのファイルが 3 つ後ろにずれる（以前の 1 以上は 4 以上）。`tone <n>` の番号が変わる
- XG の音色は、内蔵の GM より音量を 4 ステップ（TL）上げて焼き込んである。生成ツールが求めた値で、`ToneBank::MatchLevel()` の計算と一致することをテストで確かめている

## 5. 関連

- [ADR 0011](0011-fm-tone-bank.md)、[ADR 0012](0012-tone-sysex-wopn-stream.md)、[ADR 0013](0013-bundled-wopn-banks.md)
- [design_tone_bank.md](../synth/design_tone_bank.md)
- [tools/gen_tone_table/README.md](../../tools/gen_tone_table/README.md)
