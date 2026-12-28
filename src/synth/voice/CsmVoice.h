//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#pragma once

#include <array>
#include <cstdint>
#include "config.h"
#include "ICsmEventSink.h"
#include "OpnBase.h"
#include "Voice.h"
#include "csm/CsmPhrase.h"

class CsmVoice : public Voice {
private:
    std::array<OpnBase*, 4>& modules;
    int operators;                      // 再生中のデータが使用するオペレータ数
    int num_modules;                    // 使用するFM音源モジュール数 (Init()で確定)
    int modTB;                          // Timer Bを使用するFM音源モジュールの物理Dockインデックス
    std::array<int, 4> dock_indices;    // CSM対応モジュールの物理Dockインデックス一覧 (コンストラクタで確定)

    // 再生状態。CsmFrameTask だけが読み書きする
    const CsmPhrase* phrase_ = nullptr;  // 再生中のデータ（再生していなければ nullptr）
    int frame;                           // 現在再生中のフレーム
    int interp_count;                    // 現在の補間回数
    int interpolate;                     // 1 フレームの補間の分割数
    int lastFrame;                       // 最終フレーム
    bool isLastFrame;                    // 最終フレームの最後の段を再生中
    CsmFrame data{};                     // チップへ書く値（補間後）
    CsmFrame from{};                     // 補間の起点（直前のフレームの値）
    CsmFrame target{};                   // 補間の目標（再生中のフレームの値）
    bool prev_silent = true;             // 直前のフレームが無音
    bool running;

    // 最後に発音を依頼したデータの Note Off の動作。MidiEngineTask だけが読み書きする
    bool stop_on_note_off_ = false;

    int irq_gpio_ = -1;
    static void IrqTickThunk(void* ctx);

    // Start/Stop の送信先（app層が実体を持つ。ISR経由のFrameTickは対象外）
    ICsmEventSink* event_sink_ = nullptr;

public:
    /**
     * @brief コンストラクタ
     * @param modules   FM音源モジュールのリスト
     * @param id        Voice ID (for debug)
     */
    CsmVoice(std::array<OpnBase*, 4>& modules, int id);
    CsmVoice() = delete;

    /**
     * @brief デストラクタ
     */
    virtual ~CsmVoice();

    /**
     * @brief Voice内部状態をリセットする
     */
    void Reset() override;

    /**
     * @brief Module IDを返す
     * @return Module ID
     */
    int GetModuleId() override;

    /**
     * @brief MIDI Program を記録する
     * @param no MIDI Bank/Program No.
     * @details 発音するデータは NoteOn() / TryRetrigger() の引数で選ぶ
     */
    void SetProgram(int32_t no) override;

    /**
     * @brief MIDI Volumeのセット
     * @param vol        MIDI Volume (0-127)
     * @param trem_atten 未使用（CSM はトレモロ非対応）
     * @details 値を記録するだけで、発音中の音量は変えない。負の値は無視する
     */
    void SetVolume(int vol, int16_t trem_atten) override;

    /**
     * @brief Note On
     * @param note       MIDI Note No.
     * @param program    MIDI Bank/Program No.
     * @param volume     MIDI Volume (0-127)
     * @param effect     Voice effect（csm_align_note と csm_flatten だけを使う）
     * @param lr         Output Both(0xc0), Left(0x80), Right(0x40)
     * @param vib_cents  未使用（CSM はビブラート非対応）
     * @param trem_atten 未使用（CSM はトレモロ非対応）
     * @details FM音源の発音を開始する。ピッチベンド・ビブラート・トレモロは非対応。
     */
    void NoteOn(int note, int32_t program, int volume, ChannelEffects& effect, uint8_t lr,
                int16_t vib_cents, int16_t trem_atten) override;

    /**
     * @brief CSM音素片を新しいNoteとして再開始する
     */
    bool TryRetrigger(int note, int32_t program, int volume, ChannelEffects& effect,
                      uint8_t lr, int16_t vib_cents, int16_t trem_atten) override;

    /**
     * @brief Note Off
     * @details Note Off の動作が「停止」のデータのときだけ Stop を投入する。
     *          「最後まで」のデータはフレーム終端まで再生を続ける。
     */
    void NoteOff() override;

    /**
     * @brief All Sound Off / ボイス奪取などで CSM を直ちに停止する
     * @details データの Note Off の動作に関わらず Stop イベントを投入する。
     */
    void ForceOff() override;

    /**
     * @brief 現在のkeyを基準にPitchを設定する
     * @param effect Voice effect
     *               effect.pbv PitchBend値 (-8192-8191)
     *               effect.pbs PitchBend Sensitivity (0-127)
     * @details PitchBendを指定しない場合はeffect.pbv=0とする
     */
    void ApplyPitch(const ChannelEffects& fx, int16_t vib_cents,
                    bool allow_vib_dedup) override;

    void SetPan(uint8_t lr) override;

    /**
     * @brief CSMモードの初期化（CH3。Timer B は Start、IRQ 登録は AttachIrq）
     */
    void Init();

    /**
     * @brief FM /IRQ を現在コアへ登録する
     * @details Pico SDK の GPIO IRQ は登録コアで走る。CsmFrameTask（Core1）起動時に呼ぶ。
     *          Init()（main / Core0）では登録しない。
     */
    void AttachIrq();

    /**
     * @brief Start/Stopイベントの送信先を設定する
     * @param sink app層が実装するICsmEventSink（所有権は呼び出し側）
     * @details CsmFrameTask生成前、MidiFactory構築後に一度だけ呼ぶ想定。
     */
    void SetEventSink(ICsmEventSink* sink);

    /**
     * @brief フレームの更新処理
     * @details Timer Bのオーバーフローごとに呼び出す。最初のフレームは Start() が処理する。
     */
    void UpdateFrame();

    /**
     * @brief CsmFrameTask 上でCSM再生を開始し、最初のフレームを処理する
     * @param phrase 再生データ。再生が終わるまで参照する
     * @param pitch  声の高さの補正
     */
    void Start(const CsmPhrase& phrase, int note, int32_t program, int volume, uint8_t lr,
               const CsmPitchAdjust& pitch);

    /**
     * @brief 全てのTimer A/BとCH3の発音を停止
     */
    void Stop();

    // Debug
    void dump() override;

    /**
     * @brief 周波数から CH3 の BLOCK / F-Number を求める
     * @param freq  周波数 (Hz)
     * @param fnum  [out] (BLOCK << 11) | F-Number。範囲外のときは 0
     * @return true:BLOCK 7 までで表現できた（約 6.9kHz まで）
     * @details F-Number が 11bit に収まる最小の BLOCK を選ぶ
     */
    static bool CalcFNumber(uint16_t freq, uint16_t& fnum);

private:
    void stop_playback_locked();

    /**
     *  @brief CH3の初期化
     */
    void init_ch3(OpnBase& opn);

    /** 
     * @brief フレームパラメータの更新
     * @details 最終フレームなら、次回のTimer Bのオーバーフローで再生を終了する
     */
    void update();

    /**
     * @brief 発音するデータを選び、CsmFrameTask へ再生開始を依頼する
     * @return true:依頼した, false:ユーザーバンクに該当するデータがなく、何もしなかった
     */
    bool requestStart(int note, int32_t program, int vol, uint8_t lr, const ChannelEffects& effect);

    /**
     * @brief phrase_ の再生条件を設定し、最初のフレームの前の状態にする
     */
    void setupPhrase();

    /**
     * @brief 予約した全オペレータを消音する
     */
    void muteOperators();

    /**
     * @brief 次のフレームを読み、補間の起点と目標を決める
     * @details 無音と発音の境目では TL だけを補間し、ピッチと周波数は発音する側の値を使う
     */
    void readNextFrame();

    void interpolateStep();
    void writeFrameParametersToModules();
    void restartTimersAllDocks();
    void advanceContentStep();
};
