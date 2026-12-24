//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#include <cstdio>
#include "CsmVoice.h"
#include "config.h"
#include "isr.h"
#include "csm_ipc.h"

namespace {

/** 話題ごとの frame_data シンボル区間（開始インデックスと長さ） */
struct VoiceSpan {
    int start;
    int length;
};

constexpr VoiceSpan kVoiceSpans[] = {
    {  6, 54}, // T
    { 54, 54}, // E
    {100, 54}, // C
    {156, 54}, // H
    {190, 54}, // N
    {260, 54}, // O
    {316, 50}, // P
    {364, 54}, // O
    {420, 48}, // L
    {458, 54}, // I
    {512, 54}, // S
    {680, 96}, // TOKIO
};
constexpr int kVoiceSpanCount = static_cast<int>(sizeof(kVoiceSpans) / sizeof(kVoiceSpans[0]));

constexpr int kFrameDataCount = static_cast<int>(sizeof(frame_data) / sizeof(frame_data[0]));

/** @brief kVoiceSpans の全区間が frame_data[] の範囲に収まっているか
 *  @details VOICE.dat 再生成時に区間がはみ出すと frame_data[frame] の配列外
 *           読み出しになるため、ビルド時に検出する。
 */
constexpr bool AllSpansInRange() {
    for (const auto& s : kVoiceSpans) {
        if (s.start < 0 || s.length < 0 || s.start + s.length >= kFrameDataCount) {
            return false;
        }
    }
    return true;
}
static_assert(AllSpansInRange(), "kVoiceSpans must fit within frame_data[]");

// INTERPOLATE（1 フレームを補間する分割数、1 は補間なし）は VOICE.dat が定義する
static_assert(INTERPOLATE >= 1, "INTERPOLATE in VOICE.dat must be 1 or more");

/** @brief 補間 1 段あたりの Timer B のカウント数（1 カウント 288us） */
constexpr float TimerBCountPerStep() {
    return 125.f * static_cast<float>(FRAME_PERIOD) / (static_cast<float>(INTERPOLATE) * 36.f);
}
static_assert(TimerBCountPerStep() <= 256.f, "FRAME_PERIOD / INTERPOLATE exceeds the Timer B range");

/** Timer B リロード値（VOICE.dat の FRAME_PERIOD と INTERPOLATE に連動） */
constexpr uint8_t TimerBReloadByte() {
    return static_cast<uint8_t>(256.f - TimerBCountPerStep());
}

}  // namespace

CsmVoice::CsmVoice(std::array<OpnBase*, 4>& modules, int id)
    : Voice(true, id),  // CSM type
      modules(modules),
      num_modules(0),
      operators(0),
      modTB(0),
      dock_indices{},
      frame(0),
      interp_count(0),
      lastFrame(0),
      isLastFrame(false),
      running(false) {
    // CSM対応 (has_csm()) の物理Dockを先頭から順にスキャンし、dock_indicesに記録する。
    // 中間Dockが欠けた構成 (例: Dock0=null, Dock1=null, Dock2=valid) にも対応。
    // has_csm()==falseのモジュール (YMF288等) はここで除外する。MidiFactoryのCH3(ch2)予約判定
    // (has_csm() && csm_reserved_modules < kCsmReservedModules) と同じ条件・同じdock順で
    // 選ばないと、CSM未予約のch2 (NoteVoice化済み) をCsmVoiceが上書きしてしまう。
    for (int i = 0; i < static_cast<int>(modules.size()); ++i) {
        if (modules[i] != nullptr && modules[i]->has_csm()) {
            dock_indices[num_modules++] = i;
        }
    }
    // Timer Bは最初の実装済みDockが担当する。CSM対応モジュールが0台のときは -1（無効）。
    modTB = (num_modules > 0) ? dock_indices[0] : -1;
    SetProgram(0);      // デフォルト音色
    SetVolume(100, 0);  // デフォルト音量
}

void CsmVoice::IrqTickThunk(void* /*ctx*/) {
    CsmSignalFrameTick();
}

CsmVoice::~CsmVoice() {
    if (irq_gpio_ >= 0) {
        Platform::DisableIsrCallback(irq_gpio_);
        irq_gpio_ = -1;
    }
}

void CsmVoice::SetEventSink(ICsmEventSink* sink) {
    event_sink_ = sink;
}

void CsmVoice::Reset() {
    // CSM再生状態はCsmFrameTaskが所有するため、停止は順序付きイベントで依頼する。
    ForceOff();

    // コンストラクタと同じ設定にする
    SetChannel(-1);
    bk_program   = -1;
    volume       = -1;
    velocity     = -1;
    key          = -1;
    SetProgram(0);
    SetVolume(100, 0);
}

int CsmVoice::GetModuleId() {
    // NoteVoiceと動作を合わせるために、便宜的にModule IDを返す
    if (modTB < 0 || modules[modTB] == nullptr) {
        return -1;
    }
    return modules[modTB]->id;
}

void CsmVoice::SetProgram(int32_t no) {
    bk_program = no;
}

void CsmVoice::SetVolume(int vol, int16_t trem_atten) {
    (void)trem_atten;  // CSM はトレモロ非対応
    if (vol < 0) return;  // volume=-1は現在の設定を維持（NoteVoiceと同じ扱い）
    volume = vol;
}

void CsmVoice::NoteOn(int note, int32_t bk_program, int volume, ChannelEffects& effect, uint8_t lr,
                      int16_t vib_cents, int16_t trem_atten) {
    (void)effect;
    (void)vib_cents;
    (void)trem_atten;
    if (event_sink_) {
        event_sink_->SignalCsmStart(note, bk_program, volume, lr);
    }
}

bool CsmVoice::TryRetrigger(int note, int32_t program, int vol, ChannelEffects& effect, uint8_t lr,
                            int16_t vib_cents, int16_t trem_atten) {
    (void)effect;
    (void)vib_cents;
    (void)trem_atten;
    key = note;
    SetProgram(program);
    SetVolume(vol, 0);
    if (event_sink_) {
        event_sink_->SignalCsmStart(note, program, vol, lr);
    }
    return true;
}

void CsmVoice::NoteOff() {
#if ENABLE_CSM_STOP_IMMEDIATE != 0
    ForceOff();
#endif
}

void CsmVoice::ForceOff() {
    if (event_sink_) {
        event_sink_->SignalCsmStop();
    }
}

void CsmVoice::ApplyPitch(const ChannelEffects& /*fx*/, int16_t /*vib_cents*/,
                          bool /*allow_vib_dedup*/) {
    // ピッチベンド・ビブラートは非対応
}

void CsmVoice::SetPan(uint8_t lr) {
    for (int d = 0; d < num_modules; d++) {
        modules[dock_indices[d]]->fm_set_output_lr(2, lr);
    }
}

void CsmVoice::Init() {
    static_assert(CSM_N_MAX >= 1 && CSM_N_MAX <= 16, "CSM_N_MAX must be in range 1..16.");
    static_assert(CSM_N <= CSM_N_MAX, "CSM_N must not exceed CSM_N_MAX.");

    // CSM対応モジュールが1台も無い場合は初期化をスキップする
    if (num_modules == 0) {
        return;
    }

    // CSM_N_MAXから予約モジュール数を算出し、実装済み数 (コンストラクタで確定) を上限とする
    const int required = (CSM_N_MAX - 1) / 4 + 1;
    num_modules = (required < num_modules) ? required : num_modules;

    // 実際に使用するオペレータ数
    operators = CSM_N;
    const int max_operators = num_modules * 4;
    if (operators > max_operators) {
        operators = max_operators;
    }
    if (operators < 4) {
        operators = 4;
    }

    // 使用するFM音源モジュールのCH3を初期化 (使用するモジュールのみ)
    for (int d = 0; d < num_modules; d++) {
        init_ch3(*modules[dock_indices[d]]);
    }

    // フレーム周期をTimer Bに設定
    modules[modTB]->set_timer_b(TimerBReloadByte());
}

void CsmVoice::AttachIrq() {
    if (num_modules == 0 || irq_gpio_ >= 0) {
        return;
    }
    // FM /IRQ は Wired-OR で各 Dock とも同一 GPIO（isr.h）
    irq_gpio_ = FM_IRQ;
    Platform::AttachIsrCallback(FM_IRQ, &CsmVoice::IrqTickThunk, this);
}

void CsmVoice::UpdateFrame(bool isFirst) {
    if (isFirst) {
        running = true;
        update(true);
        return;
    }

    if (!running) {
        return;
    }

    if (isLastFrame) {
        // 最終フレームなのでTimerB割り込み信号の発生を停止
        stop_playback_locked();
        running = false;
    } else {
        // 2回目以降の更新処理
        update(false);
    }
}

void CsmVoice::Start(int note, int32_t program, int vol, uint8_t lr) {
    Stop();
    key = note;
    SetProgram(program);
    SetVolume(vol, 0);
    SetPan(lr);
    UpdateFrame(true);
}

bool CsmVoice::IsFrameOver() {
    if (modTB < 0 || modules[modTB] == nullptr) {
        return false;
    }
    return modules[modTB]->read_status() & 0x02;
}

void CsmVoice::Stop() {
    stop_playback_locked();
    running = false;
}

void CsmVoice::stop_playback_locked() {
    // CSM 予約 Dock（dock_indices[0..num_modules)）のみ KeyOff / Timer リセットする。
    // modules 全走査だと未予約 Dock の CH3（NoteVoice 使用中）やタイマを巻き込む。
    for (int d = 0; d < num_modules; d++) {
        OpnBase* opn = modules[dock_indices[d]];
        if (opn) {
            opn->fm_turnoff_key(2);
            opn->set_timer_mode(0x30);
        }
    }
    isLastFrame  = false;
    frame        = 0;
    interp_count = 0;
    lastFrame    = 0;
}

void CsmVoice::init_ch3(OpnBase& opn) {
    constexpr int ch3 = 2;  // CH3

    // CH3のKey ON時のエンベロープパターン
    constexpr OpnBase::fm_env env = {
        0x00,  // KS
        0x1f,  // AR max
        0x1f,  // DR max
        0x1f,  // SR max
        0x00,  // SL = 0 makes no DR effect
        0x0a,  // RR
    };

    opn.set_timer_mode(0x30);  // Timer A/B をリセット

    opn.set_fmch3_mode(2);                          // CH3をCSMモードにセット
    opn.fm_turnoff_key(ch3);                        // CH3の全オペレータをOFF
    opn.fm_set_algorithm(ch3, 0, 7);                // Feedback=0, Algorithm=7
    for (int op = 0; op < 4; op++) {                // Init Operaters
        opn.fm_set_detune_multiple(ch3, op, 0, 1);  // Detune=0, Multiple=1
        opn.fm_set_total_level(ch3, op, 0x7f);      // Total Level (-96dB)
        opn.fm_set_envelope(ch3, op, env);          // Envelope
        opn.fm_set_fnumber_ch3(op, 0, 0);           // Block/F-Number
    }
    opn.fm_set_output_lr(ch3, 0xc0);  // LR両方に出力(YM2608の場合)
}

void CsmVoice::phraseSetupFromKey(bool isFirst) {
    // 初回呼び出し処理
    if (!isFirst) {
        return;
    }
    interp_count = 0;
    const VoiceSpan& span = kVoiceSpans[key % kVoiceSpanCount];
    frame       = span.start;
    lastFrame   = frame + span.length;
    isLastFrame = false;
    data        = frame_format{};
    // 補間の起点は消音（TL=0 は最大音量なので、0 から補間すると発音直後が大きくなる）
    for (auto& tl : data.TL) {
        tl = 0x7f;
    }
}

uint16_t CsmVoice::loadFramePitchAndMarkLast() {
    uint16_t pitch = frame_data[frame].Pitch;
    // 最終フレームの補間を最後のステップまで再生してから終了する
    const bool isLastStep = (interp_count == INTERPOLATE - 1);
#if 1
    if (frame == lastFrame) {
        pitch &= 0x7fff;
        isLastFrame = isLastStep;
    }
#else
    // Pitchの最上位ビットが立っている場合は最終フレーム
    if (pitch & 0x8000) {
        pitch &= 0x7fff;
        isLastFrame = isLastStep;
    }
#endif
    return pitch;
}

namespace {

/** @brief from から to へ INTERPOLATE 段で直線補間したときの step 段目（0 始まり）の値
 *  @details 段ごとに起点から計算し直すので、差が INTERPOLATE より小さくても途中の段で値が動き、
 *           最後の段（step = INTERPOLATE - 1）は必ず to になる。
 */
constexpr int32_t InterpolateValue(int32_t from, int32_t to, int step) {
    return from + (to - from) * (step + 1) / INTERPOLATE;
}

}  // namespace

void CsmVoice::interpolateStep(uint16_t pitch_from_table) {
    if (interp_count == 0) {
        // 補間の起点は直前のフレームの値（再生開始時は phraseSetupFromKey() の初期値）
        from = data;
    }

    // ピッチ (Timer A)
    //   無声フレームの Pitch 0 は Timer A の最長周期にあたり、ピッチ周期ではないので、
    //   有声と無声の境界では補間しない。
    //   有声→無声は最後の段まで有声のピッチを保ち、無声→有声は最初の段から有声のピッチにする。
    if (pitch_from_table == 0) {
        data.Pitch = (interp_count == INTERPOLATE - 1) ? 0 : from.Pitch;
    } else if (from.Pitch == 0) {
        data.Pitch = pitch_from_table;
    } else {
        data.Pitch = static_cast<uint16_t>(InterpolateValue(from.Pitch, pitch_from_table, interp_count));
    }

    // 振幅 (Total Level) と周波数
    for (int j = 0; j < operators; j++) {
        data.TL[j]   = static_cast<uint8_t>(InterpolateValue(from.TL[j], frame_data[frame].TL[j], interp_count));
        data.Freq[j] = static_cast<uint16_t>(InterpolateValue(from.Freq[j], frame_data[frame].Freq[j], interp_count));
    }
}

void CsmVoice::writeFrameParametersToModules(uint16_t timer_a_pitch) {
    // フレームパラメータの更新
    // dock_indices[d] が物理Dockインデックス (非nullのみ保証済み、nullチェック不要)
    for (int d = 0; d < num_modules; d++) {
        const int dock = dock_indices[d];
        modules[dock]->set_timer_a(timer_a_pitch);  // ピッチ (Timer A)

        for (uint8_t op = 0; op < 4; op++) {
            const int n = d * 4 + op;
            if (n >= operators) {
                continue;
            }

            const uint8_t  tl   = data.TL[n];
            const uint16_t freq = data.Freq[n];

            uint16_t     fnum      = 0;
            const bool   isInRange = CalcFNumber(freq, fnum);
            // BLOCK 7でも表現できない周波数(約6.9kHz以上)のオペレータは消音する
            modules[dock]->fm_set_total_level(2, op, isInRange ? tl : 0x7f);  // 振幅
            modules[dock]->fm_set_fnumber_ch3(op, fnum >> 8, fnum & 0xff);    // 周波数
        }
    }
}

bool CsmVoice::CalcFNumber(uint16_t freq, uint16_t& fnum) {
    // F-Number = csm_f * (2**20) / fs / (2 ** (blk - 1)),  fs = 55.5kHz（YM2203 は 4MHz/72、YM2608 は 8MHz/144）
    //          = 37.75 * csm_f / (2 ** blk),  37.75 = 2416 / 64
    const uint32_t f64 = static_cast<uint32_t>(2416) * freq;
    for (int blk = 0; blk <= 7; blk++) {
        const uint32_t f = f64 >> (blk + 6);
        if (f < 2048) {
            fnum = static_cast<uint16_t>((blk << 11) | f);
            return true;
        }
    }
    fnum = 0;
    return false;
}

void CsmVoice::restartTimersAllDocks() {
    // Timer B(フレーム)とTimer A(ピッチ)をスタート
    // dock_indices[0] が modTB dock (Timer A & B)、それ以降 (Timer A のみ)
    for (int d = 0; d < num_modules; d++) {
        const int dock = dock_indices[d];
        if (d == 0) {
            modules[dock]->set_timer_mode(0x2b);  // Timer A & B
        } else {
            modules[dock]->set_timer_mode(0x01);  // Timer A
        }
    }
}

void CsmVoice::advanceContentStep() {
    // 1 フレームを INTERPOLATE 回の更新で再生する
    if (++interp_count == INTERPOLATE) {
        interp_count = 0;
        frame++;
    }
}

bool CsmVoice::update(bool isFirst) {
    phraseSetupFromKey(isFirst);

    const uint16_t pitch_table = loadFramePitchAndMarkLast();

    interpolateStep(pitch_table);
    writeFrameParametersToModules(data.Pitch);

    restartTimersAllDocks();
    advanceContentStep();
    return isLastFrame;
}

void CsmVoice::dump() {
    std::printf("ID=%02d CH=%02d PG=%04x %04x VOL=%3d KEY=%3d TYPE=%s\n", id, GetChannel(),
           bk_program >> 16, bk_program & 0xffff, volume, GetKey(), GetType() ? "CSM " : "Note");
}
