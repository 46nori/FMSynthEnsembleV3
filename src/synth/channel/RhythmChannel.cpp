//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#include <cstdio>
#include "RhythmChannel.h"
#include "OpnBase.h"
#include "SsgPercussion.h"

volatile int8_t g_rhythm_level_offset = RHYTHM_LEVEL_OFFSET;

namespace {

uint8_t RhythmLevelWithOffset(uint8_t level, uint8_t max_reg) {
    const int adjusted = static_cast<int>(level) - g_rhythm_level_offset;
    if (adjusted <= 0) {
        return 0;
    }
    return adjusted > max_reg ? max_reg : static_cast<uint8_t>(adjusted);
}

void DampInstrumentOnAllModules(const std::vector<IRhythm*>& modules, int rtm_inst) {
    for (auto* m : modules) {
        if (m != nullptr) {
            m->rtm_damp_key(rtm_inst);
        }
    }
}

constexpr int kAllRtmInst = RtmInst::BD | RtmInst::SD | RtmInst::TOP |
                            RtmInst::HH | RtmInst::TOM | RtmInst::RIM;

int InstSlotIndex(int rtm_inst) {
    switch (rtm_inst) {
    case RtmInst::BD:
        return 0;
    case RtmInst::SD:
        return 1;
    case RtmInst::TOP:
        return 2;
    case RtmInst::HH:
        return 3;
    case RtmInst::TOM:
        return 4;
    case RtmInst::RIM:
        return 5;
    default:
        return -1;
    }
}

void DampOnModule(IRhythm* module, int rtm_inst) {
    if (module != nullptr) {
        module->rtm_damp_key(rtm_inst);
    }
}

void DampAllOnModule(IRhythm* module) {
    DampOnModule(module, kAllRtmInst);
}

static constexpr int kRtmInstList[] = {
    RtmInst::BD,  RtmInst::SD,  RtmInst::TOP,
    RtmInst::HH,  RtmInst::TOM, RtmInst::RIM,
};

const char* RtmInstName(int rtm_inst) {
    switch (rtm_inst) {
    case RtmInst::BD:
        return "BD";
    case RtmInst::SD:
        return "SD";
    case RtmInst::TOP:
        return "TOP";
    case RtmInst::HH:
        return "HH";
    case RtmInst::TOM:
        return "TOM";
    case RtmInst::RIM:
        return "RIM";
    default:
        return "?";
    }
}

// 発音チップ上の IL を対象のみ有効にし、他楽器は 0 (mute) にする。
// init_volume で全種 IL が上がっているため、SD 発音時に TOM の IL が残ると音色が置き換わって聞こえる。
void SetInstLevelsOnModule(IRhythm* module, int rtm_inst, uint8_t il) {
    if (module == nullptr) {
        return;
    }
    for (int inst : kRtmInstList) {
        const uint8_t level = (inst == rtm_inst) ? il : 0;
        module->rtm_set_inst_level(inst, level);
    }
}

// 同一チップでの発音準備。毎回 DampAll すると連打時に誤音色になることがある。
void PrepareRhythmHit(IRhythm* module, int rtm_inst, uint8_t il, int16_t prev_on_chip) {
    if (module == nullptr) {
        return;
    }
    if (prev_on_chip < 0 || prev_on_chip != rtm_inst) {
        if (prev_on_chip >= 0) {
            DampOnModule(module, prev_on_chip);
        }
        SetInstLevelsOnModule(module, rtm_inst, il);
        DampOnModule(module, rtm_inst);
    } else {
        module->rtm_set_inst_level(rtm_inst, il);
        DampOnModule(module, rtm_inst);
    }
    module->rtm_turnon_key(rtm_inst);
}

}  // namespace

/** @brief パーカッションマップの 1 ノート */
struct PercussionEntry {
    RtmInst inst;  ///< リズム音源の楽器。SSG 音色のノートでは SSG を使わないときの割り当て
    int8_t  ssg;   ///< SSG 音色（SsgPercId）。SSG_NONE ならリズム音源で鳴らす
};

//
// GM Percussion map
// リズム音源の 6 種で表せる打楽器はリズム音源で、表せない打楽器は SSG 音色で鳴らす（design_rhythm.md 参照）。
// inst は SSG を使わないとき（ENABLE_SSG_PERCUSSION == 0）の割り当てを兼ねる。
// 代替音が破綻しやすい小物・効果音系は無理に鳴らさない。
//
static constexpr PercussionEntry percussion_map[54] = {
    // GM1
    {RtmInst::BD,   SSG_NONE          }, // #35(B0)   アコースティック・バスドラム(Acoustic Bass Drum)
    {RtmInst::BD,   SSG_NONE          }, // #36(C1)   バスドラム1(Bass Drum 1)
    {RtmInst::RIM,  SSG_NONE          }, // #37(C#1)  サイドスティック(Side Stick)
    {RtmInst::SD,   SSG_NONE          }, // #38(D1)   アコースティック・スネア(Acoustic Snare)
    {RtmInst::SD,   S01_HAND_CLAP     }, // #39(D#1)  手拍子(Hand Clap)
    {RtmInst::SD,   SSG_NONE          }, // #40(E1)   エレクトリック・スネア(Electric Snare)
    {RtmInst::TOM,  SSG_NONE          }, // #41(F1)   ロー・フロア・タム(Low Floor Tom)
    {RtmInst::HH,   SSG_NONE          }, // #42(F#1)  クローズド・ハイハット(Closed Hi-hat)
    {RtmInst::TOM,  SSG_NONE          }, // #43(G1)   ハイ・フロア・タム(High Floor Tom)
    {RtmInst::HH,   SSG_NONE          }, // #44(G#1)  ペダル・ハイハット(Pedal Hi-hat)
    {RtmInst::TOM,  SSG_NONE          }, // #45(A1)   ロー・タム(Low Tom)
    {RtmInst::HH,   SSG_NONE          }, // #46(A#1)  オープン・ハイハット(Open Hi-hat)
    {RtmInst::TOM,  SSG_NONE          }, // #47(B1)   ロー・ミッド・タム(Low-Mid Tom)
    {RtmInst::TOM,  SSG_NONE          }, // #48(C2)   ハイ・ミッド・タム(High Mid Tom)
    {RtmInst::TOP,  SSG_NONE          }, // #49(C#2)  クラッシュ・シンバル1(Crash Cymbal 1)
    {RtmInst::TOM,  SSG_NONE          }, // #50(D2)   ハイ・タム(High Tom)
    {RtmInst::TOP,  SSG_NONE          }, // #51(D#2)  ライド・シンバル1(Ride Cymbal 1)
    {RtmInst::TOP,  SSG_NONE          }, // #52(E2)   チャイニーズ・シンバル(Chinese Cymbal)
    {RtmInst::TOP,  SSG_NONE          }, // #53(F2)   ライド・ベル(Ride Bell)
    {RtmInst::HH,   S10_TAMBOURINE    }, // #54(F#2)  タンバリン(Tambourine)
    {RtmInst::TOP,  SSG_NONE          }, // #55(G2)   スプラッシュ・シンバル(Splash Cymbal)
    {RtmInst::NONE, S02_COWBELL       }, // #56(G#2)  カウベル(Cowbell)
    {RtmInst::TOP,  SSG_NONE          }, // #57(A2)   クラッシュ・シンバル2(Crash Cymbal 2)
    {RtmInst::NONE, SSG_NONE          }, // #58(A#2)  ヴィブラ・スラップ(Vibra-slap)
    {RtmInst::TOP,  SSG_NONE          }, // #59(B2)   ライドシンバル2(Ride Cymbal 2)
    {RtmInst::TOM,  S08_HI_BONGO      }, // #60(C3)   ハイ・ボンゴ(High Bongo)
    {RtmInst::TOM,  S09_LOW_BONGO     }, // #61(C#3)  ロー・ボンゴ(Low Bongo)
    {RtmInst::RIM,  S05_MUTE_HI_CONGA }, // #62(D3)   ミュート・ハイ・コンガ(Mute Hi Conga)
    {RtmInst::TOM,  S06_OPEN_HI_CONGA }, // #63(D#3)  オープン・ハイ・コンガ(Open Hi Conga)
    {RtmInst::TOM,  S07_LOW_CONGA     }, // #64(E3)   ロー・コンガ(Low Conga)
    {RtmInst::RIM,  S08_HI_BONGO      }, // #65(F3)   ハイ・ティンバレ(High Timbale)
    {RtmInst::TOM,  S09_LOW_BONGO     }, // #66(F#3)  ロー・ティンバレ(Low Timbale)
    {RtmInst::NONE, S13_HIGH_AGOGO    }, // #67(G3)   ハイ・アゴゴ(High Agogo)
    {RtmInst::NONE, S14_LOW_AGOGO     }, // #68(G#3)  ロー・アゴゴ(Low Agogo)
    {RtmInst::NONE, S11_MARACAS       }, // #69(A3)   カバサ(Cabasa)
    {RtmInst::NONE, S11_MARACAS       }, // #70(A#3)  マラカス(Maracas)
    {RtmInst::NONE, SSG_NONE          }, // #71(B3)   ショート・ホイッスル(Short Whistle)
    {RtmInst::NONE, SSG_NONE          }, // #72(C4)   ロング・ホイッスル(Long Whistle)
    {RtmInst::NONE, S15_SHORT_GUIRO   }, // #73(C#4)  ショート・ギロ(Short Guiro)
    {RtmInst::NONE, S16_LONG_GUIRO    }, // #74(D4)   ロング・ギロ(Long Guiro)
    {RtmInst::NONE, S12_CLAVES        }, // #75(D#4)  クラベス(Claves)
    {RtmInst::NONE, S03_HI_WOOD_BLOCK }, // #76(E4)   ハイ・ウッドブロック(Hi Wood Block)
    {RtmInst::NONE, S04_LOW_WOOD_BLOCK}, // #77(F4)   ロー・ウッドブロック(Low Wood Block)
    {RtmInst::NONE, SSG_NONE          }, // #78(F#4)  ミュート・クイーカ(Mute Cuica)
    {RtmInst::NONE, SSG_NONE          }, // #79(G4)   オープン・クイーカ(Open Cuica)
    {RtmInst::HH,   SSG_NONE          }, // #80(G#4)  ミュート・トライアングル(Mute Triangle)
    {RtmInst::HH,   SSG_NONE          }, // #81(A4)   オープン・トライアングル(Open Triangle)
    // GM2
    {RtmInst::HH,   SSG_NONE          }, // #82(A#4)  シェイカー(Shaker)
    {RtmInst::NONE, SSG_NONE          }, // #83(B4)   ジングルベル(Jingle Bell)
    {RtmInst::NONE, SSG_NONE          }, // #84(C5)   ベルツリー(Bell Tree)
    {RtmInst::NONE, SSG_NONE          }, // #85(C#5)  カスタネット(Castanets)
    {RtmInst::NONE, SSG_NONE          }, // #86(D5)   ミュート・スルド(Mute Surdo)
    {RtmInst::NONE, SSG_NONE          }, // #87(D#5)  オープン・スルド(Open Surdo)
    {RtmInst::NONE, SSG_NONE          }, // #88(E5)
};

// 排他ノート管理マップ（ノート範囲42～81）
static constexpr int exclusive_map[81 - 42 + 1] = {
    // 排他グループID:
    //   42/44/46 => 1: ハイハット クローズド/ペダル/オープン
    //   71/72    => 2: ショート/ロングホイッスル
    //   73/74    => 3: ショート/ロングギロ
    //   78/79    => 4: ミュート/オープンクイーカ
    //   80/81    => 5: ミュート/オープントライアングル
    //   上記以外  => 0: 排他なし
    /* 42-46 */ 1, 0, 1, 0, 1,
    /* 47-70 */ 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    /* 71-72 */ 2, 2,
    /* 73-74 */ 3, 3,
    /* 75-77 */ 0, 0, 0,
    /* 78-79 */ 4, 4,
    /* 80-81 */ 5, 5
};

//  RTL(Rhythm Total Level)音量テーブル
//  MIDI volume(x:0-127)を RTL(y:0-63)に変換する。
//          y = 63 - round(20*log10(127/x)/0.75), x=0は無音。
static constexpr uint8_t RTLvolume[128] = {
    0,  7,  15, 20, 23, 26, 28, 29, 31, 32, 34, 35, 36, 37, 37, 38,
    39, 40, 40, 41, 42, 42, 43, 43, 44, 44, 45, 45, 45, 46, 46, 47,
    47, 47, 48, 48, 48, 49, 49, 49, 50, 50, 50, 50, 51, 51, 51, 51,
    52, 52, 52, 52, 53, 53, 53, 53, 54, 54, 54, 54, 54, 55, 55, 55,
    55, 55, 55, 56, 56, 56, 56, 56, 56, 57, 57, 57, 57, 57, 57, 58,
    58, 58, 58, 58, 58, 58, 58, 59, 59, 59, 59, 59, 59, 59, 60, 60,
    60, 60, 60, 60, 60, 60, 60, 61, 61, 61, 61, 61, 61, 61, 61, 61,
    62, 62, 62, 62, 62, 62, 62, 62, 62, 62, 63, 63, 63, 63, 63, 63,
};

//  IL(Instrument Level)音量テーブル
//  MIDI NoteOn velocity(x:0-127)を IL(y:0-31)に変換する。
//          y = 31 - round(20*log10(127/x)/0.75), x=0は無音。
static constexpr uint8_t ILvolume[128] = {
    0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  2,  3,  4,  5,  5,  6,
    7,  8,  8,  9,  10, 10, 11, 11, 12, 12, 13, 13, 13, 14, 14, 15,
    15, 15, 16, 16, 16, 17, 17, 17, 18, 18, 18, 18, 19, 19, 19, 19,
    20, 20, 20, 20, 21, 21, 21, 21, 22, 22, 22, 22, 22, 23, 23, 23,
    23, 23, 23, 24, 24, 24, 24, 24, 24, 25, 25, 25, 25, 25, 25, 26,
    26, 26, 26, 26, 26, 26, 26, 27, 27, 27, 27, 27, 27, 27, 28, 28,
    28, 28, 28, 28, 28, 28, 28, 29, 29, 29, 29, 29, 29, 29, 29, 29,
    30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 31, 31, 31, 31, 31, 31,
};

RhythmChannel::RhythmChannel(std::array<OpnBase*, 4>& input_modules)
    : MidiChannel(MIDI_RHYTHM_CHANNEL) {
    // rhythm() が非 null のモジュールのみリズムチャンネルで使用する
    for (auto* m : input_modules) {
        if (m != nullptr && m->rhythm() != nullptr) {
            modules.push_back(m->rhythm());
        }
    }
#if ENABLE_SSG_PERCUSSION
    // SSG はリズム音源の有無によらず、接続されている全モジュールのものを使う
    ssg_ = std::make_unique<SsgPercussion>(input_modules);
#endif

    SetOutputLR(LR);        // L/R両チャンネル出力に設定
    init_volume(100, 127);  // デフォルト音量
}

RhythmChannel::~RhythmChannel() {
}

void RhythmChannel::ResetRouting() {
    for (auto& note : last_exclusive_note) {
        note = -1;
    }
    for (auto& module : last_exclusive_module) {
        module = 0;
    }
    for (auto& prev : last_rtm_on_module) {
        prev = -1;
    }
    for (auto& slot : inst_module_) {
        slot = -1;
    }
    next_assign_module_ = 0;
}

void RhythmChannel::Reset() {
    MidiChannel::Reset();
    if (ssg_) {
        ssg_->AllStop();
    }
    SetOutputLR(LR);
    init_volume(100, 127);
    ResetRouting();
}

uint8_t RhythmChannel::ResolvePlayModule(int rtm_inst) {
    if (modules.empty()) {
        return 0;
    }
    const int slot = InstSlotIndex(rtm_inst);
    if (slot < 0) {
        return 0;
    }
    if (inst_module_[slot] < 0) {
        int8_t chosen = -1;
        // 可能なら未使用チップ、または同じ打楽器種別が鳴っているチップを優先
        for (size_t i = 0; i < modules.size() && i < last_rtm_on_module.size(); ++i) {
            const int16_t prev = last_rtm_on_module[i];
            if (prev == -1 || prev == rtm_inst) {
                chosen = static_cast<int8_t>(i);
                break;
            }
        }
        if (chosen < 0) {
            chosen = static_cast<int8_t>(next_assign_module_);
            next_assign_module_ =
                static_cast<uint8_t>((next_assign_module_ + 1) % modules.size());
        }
        inst_module_[slot] = chosen;
    }
    return static_cast<uint8_t>(inst_module_[slot] % modules.size());
}

void RhythmChannel::RefreshRhythmLevels() {
    const int effective_volume = EffectiveVolume();
    if (ssg_) {
        ssg_->SetChannelVolume(effective_volume);
    }
    if (effective_volume < 0) {
        return;
    }
    const uint8_t rtl = RhythmLevelWithOffset(RTLvolume[effective_volume], 63);
    for (auto* m : modules) {
        m->rtm_set_total_level(rtl);
    }
}

void RhythmChannel::ResetAllController() {
    MidiChannel::ResetAllController();

    RefreshRhythmLevels();
    ResetRouting();
}

void RhythmChannel::init_volume(uint8_t rtl, uint8_t il) {
    SetVolume(rtl);
    const uint8_t il_reg = RhythmLevelWithOffset(ILvolume[il], 31);

    for (auto *m : modules) {
        for (int inst : kRtmInstList) {
            m->rtm_set_inst_level(inst, il_reg);
        }
    }
}

void RhythmChannel::SetVolume(int vol) {
    if (volume != vol) {
        volume = vol;
        RefreshRhythmLevels();
    }
}

void RhythmChannel::SetExpression(int val) {
    if (expression != val) {
        expression = val;
        RefreshRhythmLevels();
    }
}

int RhythmChannel::SsgToneOf(int key) const {
    if (!ssg_) {
        return SSG_NONE;
    }
    return percussion_map[key - 35].ssg;
}

void RhythmChannel::ChokeExclusive(int last_note) {
    const int prev_tone = SsgToneOf(last_note);
    if (prev_tone != SSG_NONE) {
        ssg_->StopNote(last_note);
        return;
    }
    const RtmInst prev_inst = percussion_map[last_note - 35].inst;
    if (prev_inst != RtmInst::NONE) {
        DampInstrumentOnAllModules(modules, prev_inst);
    }
}

int RhythmChannel::NoteOn(int key, int velocity) {
    if (key < 35 || key >= static_cast<int>(sizeof(percussion_map) / sizeof(PercussionEntry)) + 35) {
        return -1;
    }
    const int     ssg_tone = SsgToneOf(key);
    const RtmInst note     = percussion_map[key - 35].inst;
    if (ssg_tone == SSG_NONE && (note == RtmInst::NONE || modules.empty())) {
        return -1;  // マップ外、またはリズム音源がない
    }
    if (ssg_tone != SSG_NONE && !ssg_->HasChannels()) {
        return -1;
    }
    if (velocity == 0) {
        // GM: Note Off 相当だがリズムは減衰任せ。LED ホールドは vel>0 で延長済みのため無視。
        return 0;
    }

    int group = 0;
    if (key >= 42 && key <= 81) {
        group = exclusive_map[key - 42];
    }

    if (ssg_tone != SSG_NONE) {
        // 排他ノート: 同一グループの前の音を止めてから鳴らす
        if (group > 0) {
            int16_t& last_note = last_exclusive_note[group - 1];
            if (last_note != -1 && last_note != key) {
                ChokeExclusive(last_note);
            }
            last_note = static_cast<int16_t>(key);
        }
        return ssg_->NoteOn(key, ssg_tone, velocity, EffectiveVolume()) ? 1 : -1;
    }

    int eff_vol = velocity;
    if (eff_vol <= 0) {
        eff_vol = 1;
    }

    const int rtm_inst    = static_cast<int>(note);
    uint8_t   play_module = ResolvePlayModule(rtm_inst);

    // 排他ノート: 同一グループの前の音を全モジュールで damp、同じ play_module で再生
    if (group > 0) {
        const int group_index = group - 1;
        int16_t&  last_note   = last_exclusive_note[group_index];
        if (last_note != -1 && last_note != key) {
            ChokeExclusive(last_note);
        }
        if (last_note == -1) {
            last_exclusive_module[group_index] = play_module;
        } else {
            play_module = last_exclusive_module[group_index];
        }
        last_note = static_cast<int16_t>(key);
    }

    IRhythm* chip = modules[play_module];
    const int16_t prev_chip = (play_module < last_rtm_on_module.size())
                                  ? last_rtm_on_module[play_module]
                                  : static_cast<int16_t>(-1);

    uint8_t il = RhythmLevelWithOffset(ILvolume[eff_vol], 31);
    if (il == 0) {
        il = 1;  // velocity>0 なら無音化しない（IL テーブル低域 + rmix 対策）
    }
    PrepareRhythmHit(chip, rtm_inst, il, prev_chip);

    if (play_module < last_rtm_on_module.size()) {
        last_rtm_on_module[play_module] = static_cast<int16_t>(rtm_inst);
    }
    if (group > 0) {
        last_exclusive_module[group - 1] = play_module;
    }
    return 1;
}

int RhythmChannel::NoteOff(int key) {
    // GM 準拠: 個別 Note Off は音響に影響しない（シンバル等はチップ減衰で自然終了）。
    // チョークは排他グループの Note On 切替、CC#120/#123 の AllNoteOff のみ。
    (void)key;
    return 0;
}

void RhythmChannel::AllNoteOff() {
    for (auto* m : modules) {
        m->rtm_damp_key(kAllRtmInst);
    }
    if (ssg_) {
        ssg_->AllStop();
    }
    for (auto& prev : last_rtm_on_module) {
        prev = -1;
    }
}

bool RhythmChannel::TickPercussion(uint32_t now_us) {
    return ssg_ ? ssg_->Tick(now_us) : false;
}

Voice* RhythmChannel::Reclaim(VoiceReclaimStage /*stage*/, int /*mid*/, bool /*type*/) {
    return nullptr;
}

void RhythmChannel::ReclaimAll() {
}

// Debug
void RhythmChannel::dump() {
    MidiChannel::dump();
    std::printf("  TYPE=RTM\n");
    std::printf("  OPNA modules=%zu next_assign=%u\n", modules.size(), next_assign_module_);
    for (size_t i = 0; i < modules.size(); ++i) {
        const int16_t prev =
            (i < last_rtm_on_module.size()) ? last_rtm_on_module[i] : static_cast<int16_t>(-1);
        std::printf("    mod[%zu] chip_id=%d last_rtm=0x%02x(%s)\n", i,
                    modules[i]->module_id(), (prev < 0) ? 0 : prev,
                    (prev < 0) ? "-" : RtmInstName(prev));
    }
    static const char* slot_names[kRtmInstSlots] = {"BD", "SD", "TOP", "HH", "TOM", "RIM"};
    for (int s = 0; s < kRtmInstSlots; ++s) {
        if (inst_module_[s] < 0) {
            std::printf("    bind[%s] -> (unassigned)\n", slot_names[s]);
        } else {
            std::printf("    bind[%s] -> mod[%d]\n", slot_names[s],
                        static_cast<int>(inst_module_[s]));
        }
    }
    if (ssg_) {
        ssg_->dump();
    }
}
