# synth ドメイン

MIDI メッセージをハードウェア非依存な形で FM 音源に変換するレイヤ（`src/synth/`）。FM デバイスへのアクセスは `drivers/fm` の `OpnBase`、パネルへのアクセスは `drivers/midi_panel` の `IMidiPanelDriver` を経由する。

関連設計書: [design_voice_allocation.md](../../synth/design_voice_allocation.md)、[design_pitch_effect.md](../../synth/design_pitch_effect.md)、[design_rhythm.md](../../synth/design_rhythm.md)、[design_csm_frame.md](../../synth/design_csm_frame.md)

## チャンネル・プロセッサ

```mermaid
classDiagram
    class MidiProcessor {
        -channels : MidiChannel*[16]
        -channel_enable_bits : uint16_t
        -note_on_bits : uint16_t
        +Exec(MidiEvent) uint16_t
        +SetChannelEnable(bits)
        +GetChannelEnableBits() uint16_t
        +Reset()
        +UnloadToneBank()
    }

    class MidiFactory {
        -modules_ : OpnBase*[4]
        -channels_ : MidiChannel*[16]
        +GetChannels() MidiChannel*[16]
        +GetCsmVoice() CsmVoice*
    }

    class MidiChannel {
        <<abstract>>
        #effect : ChannelEffects
        +NoteOn(key, velocity) int*
        +NoteOff(key) int*
        +AllNoteOff()*
        +AllSoundOff() / ReleaseAllNotes()
        +SetProgram(no)
        +SetVolume(vol) / SetExpression(val)
        +PitchBend(val) / SetModulation(val) / SetPan(val)
        +RPN_MSB/LSB(val) / NRPN_MSB/LSB(val) / DataEntry_MSB(val)
        +Hold1(val) / ResetAllController() / Reset()
        +TickVibrato(phase_ticks)
        +TickPercussion(now_us) bool
        +RefreshPitch()
        +RefreshActiveFmVolume()
        +IsActive() bool
    }

    class IVoiceReclaimable {
        <<interface>>
        +Reclaim(stage, mid, type) Voice*
        +ReclaimAll()*
    }

    class NoteChannel {
        -activeQueue / holdQueue / freeQueue : vector~Voice~
        -bCsmVoiceMode : bool
        -lfo_ : ChannelLfoState
        +NoteOn(key, velocity) int
        +NoteOff(key) int
        +ComputeVibCents() int16_t
        +ApplyPitchToVoices(vib_cents, allow_vib_dedup)
        +TickVibrato(phase_ticks)
        +Reclaim(stage, mid, type) Voice*
    }

    class RhythmChannel {
        -modules : vector~OpnBase*~
        -inst_module_ : int8_t[6]
        -last_exclusive_note[6] / last_exclusive_module[6]
        -last_rtm_on_module : int16_t[4]
        +MIDI_RHYTHM_CHANNEL = 9$
        +NoteOn(key, velocity) int
        +NoteOff(key) int
        +AllNoteOff()
        +TickPercussion(now_us) bool
    }

    class SsgPercussion {
        -slots_ : Slot[12]
        -hits_ : Hit[12]
        -noise_owner_ : int8_t[4]
        +NoteOn(key, tone, velocity, channel_volume) bool
        +StopNote(key)
        +AllStop()
        +SetChannelVolume(channel_volume)
        +Tick(now_us) bool
    }

    class MidiPanelController {
        -driver_ : unique_ptr~IMidiPanelDriver~
        +IsConnected() bool
        +Tick(midi_ch_active_bitmap)
        +GetChannelEnableBitmap() uint16_t
        +IsMidiReset() bool
        +FlashAllLeds()
        +GetJoystickDirection() JoystickDirection
        +IsJoystickPushed() bool
        +SetLedMode(note_reflect)
        +GetLedMode() bool
    }

    MidiProcessor o-- MidiChannel : 16ch
    MidiFactory ..> MidiChannel : creates
    MidiFactory ..> Voice : creates
    MidiChannel <|-- NoteChannel
    MidiChannel <|-- RhythmChannel
    IVoiceReclaimable <|.. NoteChannel
    IVoiceReclaimable <|.. RhythmChannel
    NoteChannel --> VoiceAllocator : allocate request
    RhythmChannel --> OpnBase : rtm_*
    RhythmChannel *-- SsgPercussion : ENABLE_SSG_PERCUSSION
    SsgPercussion --> OpnBase : ssg_*
    MidiPanelController --> IMidiPanelDriver
```

## Voice・アロケータ

```mermaid
classDiagram
    class Voice {
        <<abstract>>
        -type : bool
        -midi_ch : int
        #bk_program : int32_t
        #volume / velocity / key : int
        +NoteOff()*
        +ApplyPitch(fx, vib_cents)*
        +SetPan(lr)*
        +SetProgram(no)*
        +SetVolume(vol)*
        +DetachTone()
        +GetModuleId() int*
        +RefreshVolume()
        +ForceOff() / Mute()
    }

    class NoteVoice {
        -module : OpnBase&
        -fm_ch : uint8_t
        -tone_ : const FmTone*
        -tone_stale_ : bool
        +NoteOn(...)
        +ApplyPitch(fx, vib_cents)
    }

    class ToneBank {
        <<singleton>>
        +GetInstance() ToneBank$
        +Loaded() bool
        +BeginLoad() / Feed(byte) / EndLoad() bool
        +Resolve(msb, lsb, program) FmTone*
        +Unload()
        +SelectRomSet(id) bool
        +SelectProfile(profile) FmToneRomId
        +HoldRomSet(id) bool
        +ReleaseRomSet(last) FmToneRomId
    }

    class CsmVoice {
        -modules : OpnBase*[4]
        -phrase_ : const CsmPhrase*
        -frame / lastFrame : int
        -running : bool
        -event_sink_ : ICsmEventSink*
        +SetEventSink(sink)
        +NoteOn(...)  event_sink_->SignalCsmStart
        +AttachIrq() / Start(phrase, ...) / UpdateFrame() / Stop()
        -IrqTickThunk(ctx)$
    }

    class ICsmEventSink {
        <<interface>>
        +SignalCsmStart(phrase, note, program, volume, lr)*
        +SignalCsmStop()*
    }

    class CsmPhrase {
        <<interface>>
        +GetParams()* CsmPhraseParams
        +ReadFrame(index, frame)*
        +BeginUse(note) / EndUse()
        +IsRevoked() bool
    }

    class BuiltinCsmPhrase {
        -first_ / last_ : int
    }

    class CsmUserBank {
        <<singleton>>
        -phrases_ : Phrase[CSM_USER_PHRASE_MAX]
        -blocks_ / next_block_
        -selected_ / playing_ : atomic
        +GetInstance() CsmUserBank$
        +BeginLoad(info) / WriteNextBlock(frames, size) / CommitLoad() / AbortLoad()
        +Erase(scope, target) / Reclaim() bool
        +Contains(bk_program, note) bool
        +Select(bk_program, note) CsmPhrase* / ClearSelection()
    }

    class CsmSysExReceiver {
        -receiving_ / erasing_ : bool
        +Handle(source, cmd, payload, len, now_ms, status) Action
        +FinishErase(timed_out, status) bool
    }

    class ToneSysExReceiver {
        -receiving_ : bool
        +Handle(cmd, payload, len, file_loading, status) bool
        +Abort()
    }

    class VoiceAllocator {
        <<singleton>>
        -voice_pool : vector~Voice*~
        -reclaim_targets : vector~IVoiceReclaimableInfo~
        +GetInstance() VoiceAllocator$
        +AddVoice(voice)
        +AddReclaimTarget(channel, target)
        +AllocateVoice(channel, mid, type) Voice*
        +DetachTones()
        +Reset()
    }

    class VoiceLimits {
        <<namespace>>
        kMaxFmModules = 4$
        kMaxNoteVoices = 24$
        kMaxCsmVoices = 1$
        kCsmReservedModules$
    }

    Voice <|-- NoteVoice
    Voice <|-- CsmVoice
    VoiceAllocator o-- Voice : manages
    VoiceAllocator --> IVoiceReclaimable : cross-channel reclaim
    NoteVoice --> OpnBase : fm_set_*
    NoteVoice --> ToneBank : Resolve
    CsmVoice --> OpnBase : CH3 / Timer B
    CsmVoice --> ICsmEventSink : Start/Stop（app層が実装）
    CsmVoice --> CsmPhrase : 再生
    CsmPhrase <|.. BuiltinCsmPhrase
    CsmPhrase <|.. CsmUserBank : 内部クラス Phrase
    CsmVoice --> CsmUserBank : Select
    CsmSysExReceiver --> CsmUserBank : 登録・消去
    ToneSysExReceiver --> ToneBank : 読み込み
```

| 要素 | ファイル | 責務 |
|---|---|---|
| `MidiProcessor` | `MidiProcessor.h/cpp` | `MidiEvent` のディスパッチ、チャンネル有効管理 |
| `MidiFactory` | `MidiFactory.h/cpp` | チャンネルと Voice の生成・接続（静的ストレージ） |
| `MidiChannel` | `channel/MidiChannel.h/cpp` | チャンネル共通の CC / RPN / NRPN ステートマシン |
| `NoteChannel` | `channel/NoteChannel.h/cpp` | メロディ発音、Voice キュー、ソフトウェア LFO |
| `RhythmChannel` | `channel/RhythmChannel.h/cpp` | ch10 リズム。Voice を使わずチップを直接操作 |
| `SsgPercussion` | `channel/SsgPercussion.h/cpp`、`channel/SsgPercussionTones.cpp` | ch10 のうちリズム音源で鳴らせない打楽器を SSG で鳴らす（[design_ssg_percussion.md](../../synth/design_ssg_percussion.md)） |
| `Voice` / `NoteVoice` / `CsmVoice` | `voice/` | 発音単位の抽象と FM / CSM 実装 |
| `ToneBank` | `tone/ToneBank.h/cpp` | Bank / Program から FM 音色を選ぶ（[design_tone_bank.md](../../synth/design_tone_bank.md)）。`NoteChannel` は無音かどうかを `Resolve()` で調べる |
| `ICsmEventSink` | `voice/ICsmEventSink.h` | CSM Start/Stop 送信先インターフェース（実体は app 層の `CsmEventSink`、[design_csm_frame.md](../../synth/design_csm_frame.md)） |
| `CsmPhrase` | `voice/csm/CsmPhrase.h` | CSM の再生条件とフレームを読むインターフェース |
| `BuiltinCsmPhrase` | `voice/csm/BuiltinCsmPhrases.h/cpp` | 内蔵の音素片（`VOICE.dat` の区間）。`GetBuiltinCsmPhrase(note)` で選ぶ |
| `CsmUserBank` | `voice/csm/CsmUserBank.h/cpp` | SysEx で登録したフレーズの保持・検索・回収（[design_csm_user_bank.md](../../synth/design_csm_user_bank.md)）。`NoteChannel` は、鳴らすデータがあるかを `Contains()` で調べる |
| `CsmSysExReceiver` | `voice/csm/CsmSysExReceiver.h/cpp` | 登録用 SysEx の解釈と転送の状態管理。送り元には関わらない |
| `ToneSysExReceiver` | `tone/ToneSysExReceiver.h/cpp` | 音色の SysEx の解釈と転送の状態管理（[spec_tone_sysex.md](../../synth/spec_tone_sysex.md)） |
| `VoiceAllocator` | `voice/VoiceAllocator.h/cpp` | 未割り当て Voice のプールと横断調停（シングルトン） |
| `MidiPanelController` | `MidiPanelController.h/cpp` | `IMidiPanelDriver` API の仲介 |
