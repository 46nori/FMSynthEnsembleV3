# ADR 0016: MIDI の流れに含まれる Reset を、演奏イベントと同じ FIFO で運ぶ

- 状態: 採用（ADR 0001 のうち、Reset を `gMidiControlQueue` に分ける部分を変更）
- 日付: 2026-12-24（Issue #159）

## 1. 背景

ADR 0001 では、演奏イベントを `gMidiQueue` に、Reset・デバッグ・パネルの制御イベントを `gMidiControlQueue` に分けた。`MidiEngineTask` は `gMidiQueue` で待ち、演奏イベントを処理してから制御キューを見る。このため Reset は少し遅れるが、許容するとしていた。

遅れるだけでは済まず、順序も入れ替わる。GM / XG / GS Reset の直後に届いた Program Change、CC、Note が先に実行され、あとから処理した Reset がそれを消す。待機中の `MidiEngineTask` を起こすのは演奏イベントなので、演奏が止まっている曲の先頭ほど起きやすい。SMF が Reset と同じ tick に Program Change を置くと、その音色の指定が失われる。

## 2. 決定

| 項目 | 決定 |
|---|---|
| GM / XG / GS Reset の SysEx、System Reset（0xFF） | `MidiEventType::Reset` として `gMidiQueue` に到着順で入れる。規格は `data1` に載せる |
| パネル、デバッガのリセット | これまでどおり `gMidiControlQueue` の先頭に入れる。`MidiControlEvent` から規格のフィールドをなくす |
| `gMidiQueue` が満杯のとき | これまでどおり `gPendingReset` で補う。このときだけは順序が保証されない |
| 使う規格 | イベントの規格をそのまま使う。`gPendingReset` で補った分だけ、最後に届いた規格（`gLatestResetProfile`）を使う |

## 3. 根拠

- Reset は MIDI ストリームの一部で、前後のイベントとの順序に意味がある。ADR 0001 が演奏イベントを到着順のまま渡すとした理由は、Reset にも当てはまる
- 制御キューを先に見る方法では、Reset より前に届いた演奏イベントが残っているときに、逆向きの入れ替わりが起きる
- Reset のあとに待ちを入れる方法は、SMF 再生では使えても、USB で受けた分には効かない
- パネルとデバッガのリセットは利用者の操作で、演奏イベントとの順序に意味がない。溜まった演奏イベントの後ろに並べるより、別のキューで早く処理する方がよい

## 4. 影響

- `MidiEngineTask` は、演奏イベントのドレインの途中で Reset を実行する。Reset 1 件で全チャンネルと全ボイスを初期化するので、その間は後続のイベントが待つ
- 続けて届く GM Reset と XG Reset などは、届いた順に 1 件ずつ実行される
- `MidiIpcStats` の Reset の Drop 数は、`gMidiQueue` と `gMidiControlQueue` の両方の分を数える

## 5. 関連

- [ADR 0001](0001-single-midi-event-fifo.md)、[ADR 0014](0014-rom-tone-set-by-profile-reset.md)
- [design_concurrency.md](../architecture/design_concurrency.md)
- [design_midi_pipeline.md](../architecture/design_midi_pipeline.md)
