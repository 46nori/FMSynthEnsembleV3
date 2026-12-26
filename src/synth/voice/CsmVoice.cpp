//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#include <algorithm>
#include <cstdio>
#include <iterator>
#include "CsmVoice.h"
#include "VoiceLimits.h"
#include "config.h"
#include "isr.h"
#include "csm_ipc.h"
#include "csm/BuiltinCsmPhrases.h"
#include "csm/CsmUserBank.h"

namespace {

/** 最初に発音するフレームまでの、消音中のピッチ周期（Timer A の設定値、約 10ms） */
constexpr uint16_t kLeadingSilenceTimerA = 468;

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
      interpolate(1),
      lastFrame(0),
      isLastFrame(false),
      running(false) {
    // CSM対応 (has_csm()) の物理Dockを先頭から順にスキャンし、dock_indicesに記録する。
    // 中間Dockが欠けた構成 (例: Dock0=null, Dock1=null, Dock2=valid) にも対応。
    // has_csm()==falseのモジュール (YMF288等) はここで除外する。MidiFactoryのCH3(ch2)予約判定
    // (has_csm() && csm_reserved_modules_ < VoiceLimits::kCsmReservedModules) と同じ条件・同じdock順で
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
    key = note;
    (void)requestStart(note, bk_program, volume, lr);
}

bool CsmVoice::TryRetrigger(int note, int32_t program, int vol, ChannelEffects& effect, uint8_t lr,
                            int16_t vib_cents, int16_t trem_atten) {
    (void)effect;
    (void)vib_cents;
    (void)trem_atten;
    if (!requestStart(note, program, vol, lr)) {
        return false;  // 前の発音が続くので、その Note Off を受けられるように key を変えない
    }
    key = note;
    SetProgram(program);
    SetVolume(vol, 0);
    return true;
}

bool CsmVoice::requestStart(int note, int32_t program, int vol, uint8_t lr) {
    const auto start = [&](const CsmPhrase& phrase) {
        stop_on_note_off_ = phrase.GetParams().stop_on_note_off;
        if (event_sink_) {
            event_sink_->SignalCsmStart(phrase, note, program, vol, lr);
        }
    };

    if (!CsmUserBank::IsUserProgram(program)) {
        start(GetBuiltinCsmPhrase(note));
        return true;
    }
    CsmUserBank& bank = CsmUserBank::GetInstance();
    const CsmPhrase* phrase = bank.Select(program, note);
    if (phrase == nullptr) {
        return false;
    }
    start(*phrase);
    // CsmFrameTask は優先度が高いので、ここでは BeginUse() が済んでいる
    bank.ClearSelection();
    return true;
}

void CsmVoice::NoteOff() {
    if (stop_on_note_off_) {
        ForceOff();
    }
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
    // CSM対応モジュールが1台も無い場合は初期化をスキップする
    if (num_modules == 0) {
        return;
    }

    // 予約モジュール数にそろえる。実装済み数 (コンストラクタで確定) を上限とする
    num_modules = std::min(num_modules, VoiceLimits::kCsmReservedModules);

    // 使用するFM音源モジュールのCH3を初期化 (使用するモジュールのみ)
    for (int d = 0; d < num_modules; d++) {
        init_ch3(*modules[dock_indices[d]]);
    }
}

void CsmVoice::AttachIrq() {
    if (num_modules == 0 || irq_gpio_ >= 0) {
        return;
    }
    // FM /IRQ は Wired-OR で各 Dock とも同一 GPIO（isr.h）
    irq_gpio_ = FM_IRQ;
    Platform::AttachIsrCallback(FM_IRQ, &CsmVoice::IrqTickThunk, this);
}

void CsmVoice::UpdateFrame() {
    if (!running) {
        return;
    }

    if (isLastFrame || phrase_->IsRevoked()) {
        // 最終フレームか、データが消去されたのでTimerB割り込み信号の発生を停止
        stop_playback_locked();
        running = false;
    } else {
        update();
    }
}

void CsmVoice::Start(const CsmPhrase& phrase, int note, int32_t program, int vol, uint8_t lr) {
    Stop();
    key = note;
    SetProgram(program);
    SetVolume(vol, 0);
    SetPan(lr);

    phrase_ = &phrase;
    phrase_->BeginUse(note);
    if (phrase_->IsRevoked()) {
        Stop();  // 発音を依頼してからここまでの間に消去された
        return;
    }
    setupPhrase();
    running = true;
    update();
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
            // Key Off の後に Timer A のオーバーフローで Key ON されないよう、先にタイマを止める
            opn->set_timer_mode(0x30);
            opn->fm_turnoff_key(2);
        }
    }
    isLastFrame  = false;
    frame        = 0;
    interp_count = 0;
    lastFrame    = 0;

    if (phrase_ != nullptr) {
        phrase_->EndUse();
        phrase_ = nullptr;
    }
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

void CsmVoice::muteOperators() {
    for (int d = 0; d < num_modules; d++) {
        for (uint8_t op = 0; op < 4; op++) {
            modules[dock_indices[d]]->fm_set_total_level(2, op, 0x7f);
        }
    }
}

void CsmVoice::setupPhrase() {
    const CsmPhraseParams& params = phrase_->GetParams();

    interpolate  = params.interpolate;
    lastFrame    = params.frame_count - 1;
    frame        = 0;
    interp_count = 0;
    isLastFrame  = false;

    // 予約したオペレータに入らない分は鳴らさない
    operators = params.csm_n;
    if (operators > num_modules * 4) {
        operators = num_modules * 4;
    }

    // 補間の起点は消音（TL=0 は最大音量なので、0 から補間すると発音直後が大きくなる）
    data = CsmFrame{};
    for (auto& tl : data.tl) {
        tl = 0x7f;
    }
    data.timer_a = kLeadingSilenceTimerA;
    prev_silent  = true;  // 再生開始の前は無音とみなす

    // このデータで使わないオペレータに、前に鳴らしたデータの音量を残さない
    muteOperators();

    if (num_modules > 0) {
        modules[modTB]->set_timer_b(static_cast<uint8_t>(kCsmTimerBCountMax - params.timer_b_count));
    }
}

namespace {

/** @brief from から to へ steps 段で直線補間したときの step 段目（0 始まり）の値
 *  @details 段ごとに起点から計算し直すので、差が steps より小さくても途中の段で値が動き、
 *           最後の段（step = steps - 1）は必ず to になる。
 */
constexpr int32_t InterpolateValue(int32_t from, int32_t to, int step, int steps) {
    return from + (to - from) * (step + 1) / steps;
}

}  // namespace

void CsmVoice::readNextFrame() {
    // 補間の起点は直前のフレームの値（再生開始時は setupPhrase() の初期値）
    from = data;
    phrase_->ReadFrame(frame, target);

    // 無音フレーム（timer_a が 0）のピッチと周波数には意味がないので、補間の起点にも目標にもしない。
    // 0 を Timer A に書くと最長の約 18.4ms 周期で動き、次に発音するときの Key ON が遅れる。
    const bool silent = (target.timer_a == 0);
    if (silent) {
        // 直前の値を保つ
        target.timer_a = from.timer_a;
        std::copy(std::begin(from.freq), std::end(from.freq), std::begin(target.freq));
    } else if (prev_silent) {
        // 最初の段から発音するフレームの値にする
        from.timer_a = target.timer_a;
        std::copy(std::begin(target.freq), std::end(target.freq), std::begin(from.freq));
    }
    prev_silent = silent;
}

void CsmVoice::interpolateStep() {
    const auto lerp = [this](int32_t start, int32_t end) {
        return InterpolateValue(start, end, interp_count, interpolate);
    };

    // ピッチ (Timer A)
    data.timer_a = static_cast<uint16_t>(lerp(from.timer_a, target.timer_a));

    // 振幅 (Total Level) と周波数
    for (int j = 0; j < operators; j++) {
        data.tl[j]   = static_cast<uint8_t>(lerp(from.tl[j], target.tl[j]));
        data.freq[j] = static_cast<uint16_t>(lerp(from.freq[j], target.freq[j]));
    }
}

void CsmVoice::writeFrameParametersToModules() {
    // フレームパラメータの更新
    // dock_indices[d] が物理Dockインデックス (非nullのみ保証済み、nullチェック不要)
    for (int d = 0; d < num_modules; d++) {
        const int dock = dock_indices[d];
        modules[dock]->set_timer_a(data.timer_a);  // ピッチ (Timer A)

        for (uint8_t op = 0; op < 4; op++) {
            const int n = d * 4 + op;
            if (n >= operators) {
                continue;
            }

            const uint8_t  tl   = data.tl[n];
            const uint16_t freq = data.freq[n];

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
    // 1 フレームを interpolate 回の更新で再生する
    if (++interp_count == interpolate) {
        interp_count = 0;
        frame++;
    }
}

void CsmVoice::update() {
    if (interp_count == 0) {
        readNextFrame();
    }
    // 最終フレームの補間を最後の段まで再生してから終了する
    isLastFrame = (frame == lastFrame) && (interp_count == interpolate - 1);

    interpolateStep();
    writeFrameParametersToModules();

    restartTimersAllDocks();
    advanceContentStep();
}

void CsmVoice::dump() {
    std::printf("ID=%02d CH=%02d PG=%04x %04x VOL=%3d KEY=%3d TYPE=%s\n", id, GetChannel(),
           bk_program >> 16, bk_program & 0xffff, volume, GetKey(), GetType() ? "CSM " : "Note");
}
