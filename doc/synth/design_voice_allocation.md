# 動的ボイスアロケーション設計仕様

`VoiceAllocator` と `NoteChannel` による Voice（発音単位）の動的割り当てを定義する。実装は `src/synth/voice/VoiceAllocator.cpp` と `src/synth/channel/NoteChannel.cpp`。

## 目次

1. [前提](#1-前提)
2. [目的](#2-目的)
3. [システム構成](#3-システム構成)
4. [動作フェーズ](#4-動作フェーズ)
5. [調停ポリシー](#5-調停ポリシー)
6. [状態と不変条件](#6-状態と不変条件)
7. [イベント処理](#7-イベント処理)
8. [検証観点](#8-検証観点)
9. [実装時の注意](#9-実装時の注意)

---

## 1. 前提

チップ混在時の NoteVoice 上限（最大 24）と CSM の CH3 リザーブは [spec_fm_chip.md](../hardware/spec_fm_chip.md)。

この仕様の前提は次の 3 点である。

1. 起動直後、全 Voice はどの MIDI チャンネルにも割り当てられていない
2. 全 Voice の割り当て先は VoiceAllocator が管理する（実体は `MidiFactory` の静的領域にあり、起動時に VoiceAllocator へ登録する）
3. 各 MIDI Channel の Active/Hold/Free キューは初期状態で空である

したがって、最初の Note On は必ず VoiceAllocator から Voice を取得し、要求元チャンネルの Active キューに追加して開始する。

## 2. 目的

FM 音源における音色変更コストを抑えるため、同一チャンネル内再利用を優先しつつ、Voice 枯渇時には VoiceAllocator がチャンネル横断で調停する手順を明確化する。

割り当ての優先順位は次の 3 段階とする。

1. 同一チャンネル内の再利用
2. 同一 FM 音源（`module_id` 一致）の空き Voice
3. それ以外の空き Voice

## 3. システム構成

### 3.1 VoiceAllocator

- 全 Voice の割り当てを管理する唯一の主体（Voice の生成と破棄は `MidiFactory` が受け持つ）
- 未割り当て Voice プールを保持
- NoteChannel からの割り当て要求を受け付け
- 必要時にチャンネル横断調停を実行

### 3.2 NoteChannel (ch=0..15)

各チャンネルは割り当て済み Voice だけを管理する。

| キュー | 内容 |
|--------|------|
| `activeQueue[ch]` | 発音中 Voice |
| `holdQueue[ch]` | Hold1（CC64）により保持中の Voice |
| `freeQueue[ch]` | 同一チャンネル内で再利用可能な Voice |

初期状態では 3 キューはすべて空。

## 4. 動作フェーズ

### 4.1 フェーズ A: 初期割り当て

1. `NoteChannel::NoteOn(key, velocity)` を受信
2. 要求元チャンネルの freeQueue/holdQueue/activeQueue を探索
3. 初期状態では全キュー空なのでローカル再利用不可
4. `VoiceAllocator::AllocateVoice(channel, mid, type)` へ要求
5. 取得した Voice を Active へ追加して発音開始

### 4.2 フェーズ B: 通常運用

Note On ごとに以下を実施する。

1. 同一チャンネル内再利用を優先する。優先順は holdQueue の同音再利用（NoteVoice のみ）、activeQueue の同音再利用（NoteVoice のみ）、freeQueue からの再利用（`module_id` 一致優先）の順
2. 失敗時のみ `VoiceAllocator::AllocateVoice()` を呼び出す
3. Allocator 内では `module_id` 一致を優先探索し、一致がなければ type 一致の空き Voice を割り当てる
4. 未割り当ての空きが確保できた場合は、横断調停を行わない
5. 未割り当ての空きが尽きた場合のみ、横断調停へ進む
6. Note Off / CC64 により Voice は hold/free へ遷移する。ローカル free が育つほど Allocator への依存は減る

### 4.3 フェーズ C: 枯渇と調停開始

以下を満たすと調停フェーズに入る。

1. 要求元チャンネル内で再割り当て不能
2. VoiceAllocator の未割り当て空き Voice が枯渇している

この時点で VoiceAllocator はチャンネル横断調停を開始する。

## 5. 調停ポリシー

要求元チャンネルを req_ch とする。どこかに未使用の Voice があるうちは発音中の音を奪わないように、Voice の状態ごとに全チャンネルを走査する。

| 段階（`VoiceReclaimStage`） | 対象 | 奪い方 |
|---|---|---|
| 1. `Free` | freeQueue（`module_id` 一致を優先） | KeyOff は不要 |
| 2. `Hold` | holdQueue の先頭（最も古い、離鍵済みでペダル保持中の Voice） | 発音を止めて奪う |
| 3. `Active` | activeQueue の先頭（最も古い発音中の Voice） | 発音を止めて奪う |

1. 各段階では、ch=15 → ch=0 の順に `IVoiceReclaimable::Reclaim(stage, mid, type)` を要求する。req_ch は飛ばし、ほかのチャンネルにないときだけ最後に要求する
2. 回収できた時点で req_ch に割り当て、走査を終える
3. 3 段階とも回収できなければ失敗とする。NO_VOICE を返し、当該 Note On は破棄する

CsmVoice は req_ch からは回収しない。req_ch が CsmVoice を持っていれば、割り当てを要求する前に Retrigger を試みている。それが失敗したときは前の発音を続けるためである。

実装では `AddReclaimTarget()` を ch=0..15 の昇順で登録し、逆順に走査する。この登録順序を崩してはならない。

## 6. 状態と不変条件

Voice の状態は ACTIVE（`activeQueue`）/ HOLD（`holdQueue`）/ FREE（`freeQueue`）の 3 つ。どのキューに属するかがそのまま状態を表す。補助属性として `midi_ch`, `note_no`, `module_id` を持つ。

不変条件:

- CsmVoice は本節のフェーズ A〜C・7.1 節の Note On フローを通らない。CSM モードのチャンネルでは、鳴らすデータがない Note On（[design_csm_user_bank.md](design_csm_user_bank.md#61-note-on)）はボイスを確保せずに終わる。データがある Note On はチャンネルの activeQueue 先頭 CsmVoice への無条件 Retrigger（key 一致判定なし）で処理する専用経路を持つ。CsmVoice が holdQueue にあれば、Retrigger した後に activeQueue へ戻す。詳細は [design_csm_frame.md](design_csm_frame.md) を参照

## 7. イベント処理

### 7.1 Note On

```mermaid
flowchart TD
    A["NoteOn(key, velocity)"] --> B{"velocity == 0?"}
    B -- yes --> OFF["NoteOff(key) と等価処理"]
    B -- no --> C{"holdQueue に同音?<br>(NoteVoice のみ)"}
    C -- yes --> R1["Retrigger して active へ移動"]
    C -- no --> D{"activeQueue に同音?<br>(NoteVoice のみ)"}
    D -- yes --> R2["Retrigger（キュー移動なし）"]
    D -- no --> E{"freeQueue に空き?<br>(module_id 一致優先)"}
    E -- yes --> F["再利用して発音"]
    E -- no --> G["VoiceAllocator::AllocateVoice"]
    G --> H{"同一 module_id の<br>空き Voice?"}
    H -- yes --> F
    H -- no --> I{"type 一致の<br>空き Voice?"}
    I -- yes --> F
    I -- no --> J["横断調停:<br>Free → Hold → Active の段階ごとに<br>ch15 → ch0、最後に req_ch へ Reclaim 要求"]
    J --> K{"回収できた?"}
    K -- yes --> F
    K -- no --> L["NO_VOICE<br>Note On 破棄"]
    F --> M["activeQueue へ追加して発音"]
```

### 7.2 Note Off

1. activeQueue から一致 Voice を取得する
2. Hold1 が OFF なら、KeyOff を実行して freeQueue へ遷移する
3. Hold1 が ON なら、KeyOff は送らず holdQueue へ移動するのみ
4. activeQueue に一致がなく Hold1 が OFF なら holdQueue も探索し、一致すれば同様に freeQueue へ遷移する

### 7.3 CC64 (Hold1)

1. ON 中は Note Off 済み Voice を holdQueue へ退避する
2. OFF 遷移時は holdQueue を freeQueue へ移動する

## 8. 検証観点

1. 起動直後の最初の Note On が必ず Allocator 経由になる
2. チャンネルローカルの free が空でも動作継続できる
3. 未割り当て空き Voice 枯渇時のみ横断調停が開始される
4. 未使用の Voice がある間は発音中の音を奪わず、同じ段階の中では調停順序が ch=15 → ch=0 で安定している
5. CsmVoice が非 CSM チャンネルの同音再利用経路（7.1 節）に入らない
6. `module_id` 一致がない場合に未割り当ての他候補へフォールバックできる
7. req_ch がすべての Voice を使っているときは、req_ch の最も古い Voice を奪って発音する
8. 全走査失敗で NO_VOICE になる

## 9. 実装時の注意

- 本実装のチャンネル番号は 0..15 前提で扱う
- キューと未割り当てプールを触るのは `MidiEngineTask` だけなので、排他制御はしない。他のタスクから直接操作しない
- `AddReclaimTarget()` の登録順は ch 昇順を維持し、調停順序 ch=15 → ch=0 を不変に保つ
- 7.1 節の同音再利用経路で Retrigger を使うのは NoteVoice のみに限定する。CSM モードチャンネルの Note On はこの経路を通らない専用処理を持つ（[design_csm_frame.md](design_csm_frame.md) 参照）
