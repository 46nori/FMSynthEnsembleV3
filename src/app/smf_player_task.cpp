//
// Copyright (c) 2026 46nori All rights reserved.
//
// This code is licensed under the MIT License.
// See LICENSE file for details.
//
#include "smf_player_task.h"

#include <atomic>
#include <cstdio>
#include <cstring>

#include "FreeRTOS.h"
#include "task.h"
#include "pico/time.h"

#include "midi_ipc.h"
#include "midi_ipc_stream_sink.h"
#include "MidiStreamAssembler.h"
#include "SmfParser.h"
#include "SmfMemoryByteSource.h"
#include "smf_sd_byte_source.h"
#include "smf_directory.h"
#include "init.h"
#include "task_config.h"
#include "tone_bank_loader.h"
#include "csm_bank_loader.h"
#include "config.h"
#include "PlaybackSequence.h"
#include "fixtures/smf_test_fixtures.h"

#if BUILD_I2C_DISPLAY
#include "info_screen_task.h"
#endif

namespace {

// 手持ちファイルの実測最大値(21)に余裕を見た値
constexpr uint8_t kMaxSmfTracks = 25;

// ---------------------------------------------------------------------------
// Debugger <-> SmfPlayerTask コマンド
// ---------------------------------------------------------------------------

enum class SmfCommand : uint8_t {
    Play, PlayPlaylist, Stop, Pause, Resume, Next, Prev, SetRepeat, SetShuffle, SetPlaybackMode, SetTempoScale, SetDefaultTempoScale, Ls, Mount, SelectToneSet, ToneList, SelectCsmSet, CsmList
};

struct SmfCommandMessage {
    SmfCommand type;
    uint16_t   arg;  // Play/PlayPlaylist: 位置、SetRepeat: RepeatMode、SetShuffle: 0/1、SetTempoScale/SetDefaultTempoScale: %
};

// コマンドは固定長のリングバッファに積む。SmfPlayerTaskは通知で起床したとき、
// 積まれているコマンドをすべて順に処理する。満杯のときは新しいコマンドを捨てる。
constexpr uint8_t kCommandQueueDepth = 8;

TaskHandle_t gSmfPlayerTaskHandle = nullptr;
SmfCommandMessage gCommandQueue[kCommandQueueDepth];
uint8_t gCommandHead = 0;
uint8_t gCommandCount = 0;

void SendCommand(SmfCommand type, uint16_t arg) {
    if (gSmfPlayerTaskHandle == nullptr) {
        return;  // SmfPlayerTask起動前は無視する
    }
    taskENTER_CRITICAL();
    if (gCommandCount < kCommandQueueDepth) {
        const uint8_t tail = static_cast<uint8_t>((gCommandHead + gCommandCount) % kCommandQueueDepth);
        gCommandQueue[tail] = {type, arg};
        ++gCommandCount;
    }
    taskEXIT_CRITICAL();
    xTaskNotifyGive(gSmfPlayerTaskHandle);
}

bool PopCommand(SmfCommandMessage* out) {
    bool popped = false;
    taskENTER_CRITICAL();
    if (gCommandCount > 0) {
        *out = gCommandQueue[gCommandHead];
        gCommandHead = static_cast<uint8_t>((gCommandHead + 1) % kCommandQueueDepth);
        --gCommandCount;
        popped = true;
    }
    taskEXIT_CRITICAL();
    return popped;
}

// ListFiles()の依頼。呼び出し元のスタックにあり、doneがtrueになるまで有効
struct ListFilesRequest {
    SmfPlayer::FileList      list;
    Platform::SmfFileVisitor visitor;
    void*                    context;
    bool                     result = false;
    std::atomic<bool>        done{false};
};

std::atomic<ListFilesRequest*> gListFilesRequest{nullptr};

// 依頼があれば走査する。SDカードがないと再マウントの待ちが長いので、その間に
// MidiPanelTaskなどを止めないよう、依頼元と同じ優先度に下げて走査する
void ServiceListFilesRequest() {
    ListFilesRequest* request = gListFilesRequest.exchange(nullptr, std::memory_order_acquire);
    if (request == nullptr) {
        return;
    }
    vTaskPrioritySet(nullptr, TASK_PRIORITY_INFO_SCREEN);
    switch (request->list) {
    case SmfPlayer::FileList::All:
        request->result = Platform::ForEachSmfFile(request->visitor, request->context);
        break;
    case SmfPlayer::FileList::Playlist:
        request->result = Platform::ForEachPlaylistFile(request->visitor, request->context);
        break;
    case SmfPlayer::FileList::Tone:
        request->result = Platform::ForEachToneFile(request->visitor, request->context);
        break;
    case SmfPlayer::FileList::Csm:
        request->result = Platform::ForEachCsmFile(request->visitor, request->context);
        break;
    }
    vTaskPrioritySet(nullptr, TASK_PRIORITY_SMF_PLAYER);
    request->done.store(true, std::memory_order_release);  // これ以降、requestに触れない
}

// 再生状態のスナップショット。SmfPlayerTaskだけが書き、GetStatus()がコピーを返す
SmfPlayer::Status gStatus;

// ---------------------------------------------------------------------------
// 実機組み込みフィクスチャ
// ---------------------------------------------------------------------------
// SDカードやファイル準備なしで実機上の全経路を確認するためのテストベンチ。
// バイト列本体は src/smf/fixtures/smf_test_fixtures.h に置く。

struct SmfFixture {
    const char*    name;
    const uint8_t* data;
    uint32_t       length;
};

constexpr SmfFixture kFixtures[] = {
    {"test_scale", kTestScaleBytes, sizeof(kTestScaleBytes)},
    {"test_format1_multitrack", kTestFormat1MultitrackBytes, sizeof(kTestFormat1MultitrackBytes)},
    {"test_vibrato", kTestVibratoBytes, sizeof(kTestVibratoBytes)},
    {"test_full_polyphony", kTestFullPolyphonyBytes, sizeof(kTestFullPolyphonyBytes)},
};
constexpr uint16_t kFixtureCount = sizeof(kFixtures) / sizeof(kFixtures[0]);

// 全16チャンネルの発音を止める。All Notes Off（CC#123）はHold1の間は音を保持するので、
// 先にHold1（CC#64）を解除する
// （Playing/Pausedから抜けるすべての経路で行う）
void SendAllNotesOff() {
    for (uint8_t ch = 0; ch < 16; ++ch) {
        MidiEvent evt{};
        evt.channel = ch;
        evt.data2 = 0;
        evt.size = 3;
        evt.timestamp_us = static_cast<uint32_t>(time_us_64());
        evt.type = MidiEventType::ControlChange;
        evt.data1 = 64;  // Hold1
        (void)MidiIpcSendMidiEventGuaranteed(evt);
        evt.type = MidiEventType::ChannelMode;
        evt.data1 = 123;  // All Notes Off
        (void)MidiIpcSendMidiEventGuaranteed(evt);
    }
}

// ---------------------------------------------------------------------------
// Ls / Play <index>
// ---------------------------------------------------------------------------
// インデックスはキャッシュしない。Lsは見つけた順に番号を振って列挙するだけ、
// Playは同じ走査をやり直してN番目のファイルを特定する。

struct LsContext {
    uint16_t next_index = 1;
};

bool LsVisitor(void* context, const char* path) {
    auto* ctx = static_cast<LsContext*>(context);
    std::printf("%u: %s\n", ctx->next_index, path);
    ++ctx->next_index;
    // 大量行を一気に送出するとUART送信/ターミナル受信側でマルチバイトUTF-8の
    // 境界を跨いだ文字化けが起きうるため、1行ごとに小休止してバーストを緩和する
    vTaskDelay(pdMS_TO_TICKS(2));
    return true;
}

constexpr size_t kMaxFoundPathLength = 256;

struct FindContext {
    uint16_t target_index;
    uint16_t current_index = 1;
    char     found_path[kMaxFoundPathLength] = {0};
    bool     found = false;
};

bool FindVisitor(void* context, const char* path) {
    auto* ctx = static_cast<FindContext*>(context);
    if (ctx->current_index == ctx->target_index) {
        std::strncpy(ctx->found_path, path, sizeof(ctx->found_path) - 1);
        ctx->found_path[sizeof(ctx->found_path) - 1] = '\0';
        ctx->found = true;
        return false;  // 打ち切り
    }
    ++ctx->current_index;
    return true;
}

// 範囲Allの開始用。全ファイル数を数えつつ、target_indexのパスを控える（打ち切らない）
struct ScanContext {
    uint16_t target_index;
    uint16_t total = 0;
    char     found_path[kMaxFoundPathLength] = {0};
    bool     found = false;
};

bool ScanVisitor(void* context, const char* path) {
    auto* ctx = static_cast<ScanContext*>(context);
    ++ctx->total;
    if (ctx->total == ctx->target_index) {
        std::strncpy(ctx->found_path, path, sizeof(ctx->found_path) - 1);
        ctx->found_path[sizeof(ctx->found_path) - 1] = '\0';
        ctx->found = true;
    }
    return true;
}

struct CountContext {
    uint16_t total = 0;
};

bool CountVisitor(void* context, const char* /*path*/) {
    ++static_cast<CountContext*>(context)->total;
    return true;
}

// 範囲Allの曲数の上限（LCDのPlay SMF一覧と同じ集合にする）
constexpr uint16_t kMaxAllCount = MENU_MAX_SMF_FILES;
static_assert(kMaxAllCount <= PlaybackSequence::kMaxCount,
              "MENU_MAX_SMF_FILES exceeds PlaybackSequence::kMaxCount");

// ---------------------------------------------------------------------------
// 再生ステートマシン
// ---------------------------------------------------------------------------

enum class PlayerState : uint8_t { Idle, Playing, Paused };

// 曲の終了（End of File / エラー）は、検知した箇所では処理せずここに記録し、
// メインループのProcessPending()でまとめて処理する。曲の開始処理の中から次の曲の
// 開始処理を呼ぶ再帰を避けるため。
enum class PendingEvent : uint8_t { None, TrackEnded, TrackFailed };

// 曲の開始の結果
enum class StartResult : uint8_t {
    Started,
    TrackFailed,  // この曲を開始できない。次の曲を試す
    ScanFailed,   // SDカードを走査できない。どの曲も開始できない
};

class SmfPlayerRunner {
public:
    explicit SmfPlayerRunner(IMidiStreamSink& sink) : assembler_(sink) {}

    void HandleLs() {
        LsContext ctx;
        if (!Platform::ForEachSmfFile(LsVisitor, &ctx)) {
            std::printf("smf: cannot enumerate SD card\n");
#if BUILD_I2C_DISPLAY
            InfoScreen::NotifyError("SD: scan failed");
#endif
            return;
        }
        for (uint16_t i = 0; i < kFixtureCount; ++i) {
            std::printf("%u: (builtin) %s\n", ctx.next_index, kFixtures[i].name);
            ++ctx.next_index;
        }
    }

    // SDカード抜き挿し後の手動復帰用。走査とOpenAtが自動で再マウントするので
    // 通常は不要だが、明示的に成否を確認したい場合に使う
    void HandleMount() {
        if (Platform::RemountSdCard()) {
            std::printf("smf: SD card mounted\n");
        } else {
            std::printf("smf: SD card mount failed\n");
        }
    }

    // 範囲All（Lsの連番）で新しいセッションを開始する。連番がSD側の総数を超えていれば
    // 組み込みフィクスチャ、SD側でも範囲の上限を超えていれば単発（Single）として再生する
    void HandlePlay(uint16_t index) {
        if (index == 0) {
            std::printf("smf: invalid index 0\n");
            return;
        }
        DiscardSession();

        ScanContext ctx{index};
        if (!Platform::ForEachSmfFile(ScanVisitor, &ctx)) {
            std::printf("smf: cannot enumerate SD card\n");
#if BUILD_I2C_DISPLAY
            InfoScreen::NotifyError("SD: scan failed");
#endif
            PublishStatus();
            return;
        }
        if (ctx.found) {
            const uint16_t all_count = ctx.total < kMaxAllCount ? ctx.total : kMaxAllCount;
            if (index <= all_count) {
                BeginSession(SmfPlayer::Scope::All, all_count, index);
            } else {
                std::snprintf(single_path_, sizeof(single_path_), "%s", ctx.found_path);
                single_fixture_ = 0;
                BeginSession(SmfPlayer::Scope::Single, 1, 1);
            }
            return;
        }

        // SD側で見つからなければ、組み込みフィクスチャ側のインデックスとみなす
        // （Lsが列挙する連番はSD側の後にフィクスチャが続く）
        if (index > ctx.total) {
            const uint16_t fixture_index = static_cast<uint16_t>(index - ctx.total);
            if (fixture_index >= 1 && fixture_index <= kFixtureCount) {
                single_fixture_ = fixture_index;
                BeginSession(SmfPlayer::Scope::Single, 1, 1);
                return;
            }
        }

        std::printf("smf: index %u not found\n", index);
#if BUILD_I2C_DISPLAY
        InfoScreen::NotifyError("SD: not found");
#endif
        PublishStatus();
    }

    // 範囲Playlist（playlistフォルダ内、名前昇順）で新しいセッションを開始する
    void HandlePlayPlaylist(uint16_t position) {
        DiscardSession();

        CountContext count_ctx;
        const bool opened = Platform::ForEachPlaylistFile(CountVisitor, &count_ctx);
        if (position == 0 || position > count_ctx.total) {
            std::printf(opened ? "smf: playlist position %u not found\n"
                               : "smf: playlist folder not found (position %u)\n", position);
#if BUILD_I2C_DISPLAY
            InfoScreen::NotifyError("SD: not found");
#endif
            PublishStatus();
            return;
        }
        BeginSession(SmfPlayer::Scope::Playlist, count_ctx.total, position);
    }

    void HandleStop() {
        if (state_ == PlayerState::Idle && !seq_.active()) {
            return;
        }
        EndSession(true);
    }

    void HandlePause() {
        if (state_ != PlayerState::Playing) {
            return;
        }
        const uint64_t now = time_us_64();
        paused_remaining_us_ = scheduled_time_us_ > now ? scheduled_time_us_ - now : 0;
        state_ = PlayerState::Paused;
        SendAllNotesOff();
        PublishStatus();
    }

    void HandleResume() {
        if (state_ != PlayerState::Paused) {
            return;
        }
        state_ = PlayerState::Playing;
        scheduled_time_us_ = time_us_64() + paused_remaining_us_;
        PublishStatus();
    }

    // Next/Prev。Pause中でもPlayingになって移動先の曲を再生する
    void HandleStep(SequenceAdvance kind) {
        if (!seq_.active()) {
            return;
        }
        const SequenceStep step = seq_.Advance(kind, Seed());
        if (step == SequenceStep::Stay) {
            return;
        }
        StopTrack();
        fail_count_ = 0;
        StartFromCursor();
    }

    void HandleSetRepeat(RepeatMode mode) {
        seq_.SetRepeat(mode);
        PublishStatus();
    }

    void HandleSetShuffle(bool on) {
        seq_.SetShuffle(on, Seed());
        PublishStatus();
    }

    void HandleSetPlaybackMode(PlaybackMode mode) {
        seq_.SetPlaybackMode(mode);
        PublishStatus();
    }

    // テンポ倍率を変える。待ち中のイベントの残り時間も新しい倍率で計算し直し、
    // 長い休符の途中でもすぐ効くようにする
    void HandleSetTempoScale(uint16_t percent) {
        if (state_ == PlayerState::Idle || percent == tempo_scale_percent_) {
            return;
        }
        if (state_ == PlayerState::Playing) {
            const uint64_t now = time_us_64();
            if (scheduled_time_us_ > now) {
                scheduled_time_us_ = now + Rescale(scheduled_time_us_ - now, percent);
            }
        } else {
            paused_remaining_us_ = Rescale(paused_remaining_us_, percent);
        }
        tempo_scale_percent_ = percent;
        PublishStatus();
    }

    // 曲開始時のテンポ倍率を変える。再生中の曲の倍率には影響しない
    void HandleSetDefaultTempoScale(uint16_t percent) {
        default_tempo_scale_percent_ = percent;
        PublishStatus();
    }

    // 音色セットか CSM データのセットを切り替える（selectはSelectToneSet()かSelectCsmSet()）。
    // 読み込みの間はイベントを送れないので、再生中なら発音を止め、
    // 読み込みにかかった分だけ以降の発火時刻を後ろにずらす
    void HandleSelectSet(bool (*select)(uint16_t, void (*)(void*), void*), uint16_t position) {
        const bool playing = state_ == PlayerState::Playing;
        uint64_t remaining_us = 0;
        if (playing) {
            const uint64_t now = time_us_64();
            remaining_us = scheduled_time_us_ > now ? scheduled_time_us_ - now : 0;
        }
        bool stop_notes = playing;
        const bool selected = select(
            position,
            [](void* arg) {
                if (*static_cast<bool*>(arg)) {
                    SendAllNotesOff();
                }
            },
            &stop_notes);
        if (playing) {
            scheduled_time_us_ = time_us_64() + remaining_us;
        }
#if !BUILD_I2C_DISPLAY
        (void)selected;
#else
        // 再生中はステータス行が自動で消えないので、成功したら曲名の表示に戻す。
        // 失敗の表示は、次の曲まで残す
        if (state_ != PlayerState::Idle && selected) {
            if (song_title_[0] != '\0') {
                InfoScreen::NotifyPlay(song_title_);
            } else {
                InfoScreen::NotifyTrackStart();
            }
        }
#endif
    }

    void HandleToneList() { PrintToneSets(); }

    // メインループのulTaskNotifyTake()に渡す待ちtick数
    TickType_t WaitTicks() const {
        if (pending_ != PendingEvent::None) {
            return 0;
        }
        if (state_ != PlayerState::Playing) {
            return portMAX_DELAY;
        }
        const uint64_t now = time_us_64();
        if (scheduled_time_us_ <= now) {
            return 0;
        }
        const uint64_t wait_us = scheduled_time_us_ - now;
        const uint64_t wait_ms = (wait_us + 999) / 1000;
        const TickType_t wait_ticks = pdMS_TO_TICKS(wait_ms);
        return wait_ticks > 0 ? wait_ticks : 1;
    }

    // ulTaskNotifyTake()がタイムアウトした（=次のイベント発火時刻に到達した）ときに呼ぶ
    void FireScheduledEvent() {
        if (state_ != PlayerState::Playing || pending_ != PendingEvent::None) {
            return;
        }
        if (scheduled_time_us_ > time_us_64()) {
            return;
        }

        switch (pending_event_.kind) {
        case SmfEventKind::TempoChange:
            current_tempo_us_per_qn_ = pending_event_.tempo_us_per_qn;
            PublishStatus();
            break;
        case SmfEventKind::ChannelMessage:
        case SmfEventKind::SysEx:
            for (uint8_t i = 0; i < pending_event_.length; ++i) {
                assembler_.PushByte(pending_event_.bytes[i]);
            }
            break;
        case SmfEventKind::TrackName:
            if (song_title_[0] == '\0') {
                const uint8_t len = pending_event_.length;
                std::memcpy(song_title_, pending_event_.bytes, len);
                song_title_[len] = '\0';
#if BUILD_I2C_DISPLAY
                // 空のTrack Nameイベント（FF 03 00）では通知しない。NotifyPlay()は
                // 曲名確定としてゲートに関わらずステータス行を上書きするため、空文字列を
                // 渡すとNotifyTrackStart()によるクリアが行われないまま上書きされ、
                // 古い曲名が残ってしまう。
                if (len != 0) {
                    InfoScreen::NotifyPlay(song_title_);
                }
#endif
            }
            break;
        case SmfEventKind::EndOfTrack:
        case SmfEventKind::EndOfFile:
            break;
        }

        FetchAndSchedule();
    }

    // 再生中の各トラックのSmfByteSourceにI/Oエラーが出ていないか確認する
    void CheckIoErrors() {
        if (state_ != PlayerState::Playing || pending_ != PendingEvent::None) {
            return;
        }
        if (HasSdIoError()) {
            AbortWithError("smf: SD card I/O error");
        }
    }

    // 記録された曲の終了（End of File / エラー）を処理し、次の曲へ進むか、セッションを終える
    void ProcessPending() {
        if (pending_ == PendingEvent::None) {
            return;
        }
        const PendingEvent event = pending_;
        StopTrack();  // pending_も消える
        if (event == PendingEvent::TrackEnded) {
            fail_count_ = 0;
            if (seq_.Advance(SequenceAdvance::TrackEnded, Seed()) == SequenceStep::Finished) {
                EndSession(true);
            } else {
                StartFromCursor();
            }
        } else if (AdvanceAfterFailure()) {
            StartFromCursor();
        }
    }

private:
    static uint32_t Seed() { return static_cast<uint32_t>(time_us_64()); }

    // 現在の倍率で計算した待ち時間を、新しい倍率での待ち時間に換算する
    uint64_t Rescale(uint64_t remaining_us, uint16_t new_percent) const {
        return remaining_us * tempo_scale_percent_ / new_percent;
    }

    // 全トラックのSmfByteSourceのいずれかがIoErrorを報告しているか
    // （SmfMemoryByteSourceはIoErrorを返さないため、using_sd_のときのみ意味を持つ）
    bool HasSdIoError() const {
        if (!using_sd_) {
            return false;
        }
        for (uint8_t i = 0; i < track_count_; ++i) {
            if (sd_track_sources_[i].LastStatus() == SmfByteSourceStatus::IoError) {
                return true;
            }
        }
        return false;
    }

    void PublishStatus() {
        SmfPlayer::Status status;
        switch (state_) {
        case PlayerState::Idle:    status.state = SmfPlayer::State::Idle; break;
        case PlayerState::Playing: status.state = SmfPlayer::State::Playing; break;
        case PlayerState::Paused:  status.state = SmfPlayer::State::Paused; break;
        }
        if (seq_.active()) {
            status.scope = scope_;
            status.position = seq_.position();
            status.count = seq_.count();
        }
        status.repeat = seq_.repeat();
        status.playback_mode = seq_.playback_mode();
        status.shuffle = seq_.shuffle();
        if (state_ != PlayerState::Idle) {
            status.tempo_us_per_qn = current_tempo_us_per_qn_;
        }
        status.tempo_scale_percent = tempo_scale_percent_;
        status.default_tempo_scale_percent = default_tempo_scale_percent_;
        status.track_serial = track_serial_;
        taskENTER_CRITICAL();
        gStatus = status;
        taskEXIT_CRITICAL();
    }

    // 再生中の曲を止める。Playing/Pausedからは全ノートを止めて抜ける。セッションは残す
    void StopTrack() {
        if (state_ == PlayerState::Playing || state_ == PlayerState::Paused) {
            SendAllNotesOff();
        }
        state_ = PlayerState::Idle;
        pending_ = PendingEvent::None;
        CloseTracks();
    }

    // 再生中の曲とセッションを、状態の公開や通知なしで破棄する（新しいセッションを作る前に使う）
    void DiscardSession() {
        StopTrack();
        seq_.End();
    }

    // セッションを終了してIdleへ戻る。notify_stopは、LCDのステータス行に停止を伝えるか
    // （エラーで終わったときは、エラー表示を残すためfalse）
    void EndSession(bool notify_stop) {
        DiscardSession();
        PublishStatus();
#if BUILD_I2C_DISPLAY
        if (notify_stop) {
            InfoScreen::NotifyStop();
        }
#else
        (void)notify_stop;
#endif
    }

    void BeginSession(SmfPlayer::Scope scope, uint16_t count, uint16_t position) {
        scope_ = scope;
        fail_count_ = 0;
        if (!seq_.Begin(count, position, Seed())) {
            std::printf("smf: invalid session (count %u, position %u)\n", count, position);
            PublishStatus();
            return;
        }
        StartFromCursor();
    }

    // 順序のカーソル位置の曲を開始する。開始できなければ失敗を記録するだけにして、
    // 次の曲はProcessPending()で試す（続けて失敗する間も、Stopなどのコマンドを処理するため）。
    // SDカードを走査できなければ、残りの曲は試さずにセッションを終了する
    void StartFromCursor() {
        switch (StartCurrent()) {
        case StartResult::Started:
            PublishStatus();
#if BUILD_I2C_DISPLAY
            InfoScreen::NotifyTrackStart();
#endif
            break;
        case StartResult::TrackFailed:
            pending_ = PendingEvent::TrackFailed;
            break;
        case StartResult::ScanFailed:
            EndSession(false);
            break;
        }
    }

    // 曲の開始/再生の失敗を数え、次に試す曲へカーソルを進める。
    // 進められればtrue。連続失敗が範囲の曲数に達した、または順序の終わりならセッションを終えてfalse
    bool AdvanceAfterFailure() {
        ++fail_count_;
        if (fail_count_ < seq_.count() &&
            seq_.Advance(SequenceAdvance::TrackFailed, Seed()) != SequenceStep::Finished) {
            return true;
        }
        EndSession(false);
        return false;
    }

    // カーソル位置の曲を、範囲に応じて位置からパスへ解決して開始する
    StartResult StartCurrent() {
        const uint16_t position = seq_.position();
        switch (scope_) {
        case SmfPlayer::Scope::All:
        case SmfPlayer::Scope::Playlist: {
            FindContext ctx{position};
            bool enumerated = false;
            if (scope_ == SmfPlayer::Scope::All) {
                enumerated = Platform::ForEachSmfFile(FindVisitor, &ctx);
            } else {
                enumerated = Platform::ForEachPlaylistFile(FindVisitor, &ctx);
            }
            if (!enumerated) {
                std::printf("smf: cannot enumerate SD card\n");
#if BUILD_I2C_DISPLAY
                InfoScreen::NotifyError("SD: scan failed");
#endif
                return StartResult::ScanFailed;
            }
            if (!ctx.found) {
                std::printf("smf: position %u not found\n", position);
#if BUILD_I2C_DISPLAY
                InfoScreen::NotifyError("SD: not found");
#endif
                return StartResult::TrackFailed;
            }
            return PlaySdFile(ctx.found_path) ? StartResult::Started : StartResult::TrackFailed;
        }
        case SmfPlayer::Scope::Single:
            if (single_fixture_ != 0 ? PlayFixture(kFixtures[single_fixture_ - 1])
                                     : PlaySdFile(single_path_)) {
                return StartResult::Started;
            }
            return StartResult::TrackFailed;
        }
        return StartResult::TrackFailed;
    }

    // 曲の再生中にエラーを検知した。エラーを通知し、曲の終了として記録する
    void AbortWithError(const char* message) {
        std::printf("%s\n", message);
#if BUILD_I2C_DISPLAY
        InfoScreen::NotifyError("SD: I/O error");
#endif
        pending_ = PendingEvent::TrackFailed;
    }

    void CloseTracks() {
        if (using_sd_) {
            for (uint8_t i = 0; i < track_count_; ++i) {
                sd_track_sources_[i].Close();
            }
        }
        track_count_ = 0;
        using_sd_ = false;
    }

    bool PlaySdFile(const char* path) {
        Platform::SmfSdByteSource header_source;
        if (!header_source.OpenAt(path, 0)) {
            std::printf("smf: cannot open %s\n", path);
#if BUILD_I2C_DISPLAY
            InfoScreen::NotifyError("SD: open failed");
#endif
            return false;
        }

        SmfTrackInfo track_infos[kMaxSmfTracks];
        uint8_t track_count = 0;
        bool trailing_garbage = false;
        const SmfScanResult scan_result = parser_.ScanChunks(
            header_source, track_infos, kMaxSmfTracks, track_count, &trailing_garbage);
        header_source.Close();

        if (scan_result == SmfScanResult::TooManyTracks) {
            std::printf("smf: too many tracks (limit %u) in %s\n", kMaxSmfTracks, path);
#if BUILD_I2C_DISPLAY
            InfoScreen::NotifyError("SD: too many trk");
#endif
            return false;
        }
        if (scan_result != SmfScanResult::Ok) {
            std::printf("smf: format error in %s\n", path);
#if BUILD_I2C_DISPLAY
            InfoScreen::NotifyError("SD: bad format");
#endif
            return false;
        }
        if (trailing_garbage) {
            std::printf("smf: warning: ignored malformed trailing data in %s\n", path);
        }

        SmfByteSource* sources[kMaxSmfTracks];
        for (uint8_t i = 0; i < track_count; ++i) {
            if (!sd_track_sources_[i].OpenAt(path, track_infos[i].start_offset,
                                              track_infos[i].end_offset)) {
                std::printf("smf: cannot open track %u of %s\n", i, path);
#if BUILD_I2C_DISPLAY
                InfoScreen::NotifyError("SD: open failed");
#endif
                for (uint8_t j = 0; j < i; ++j) {
                    sd_track_sources_[j].Close();
                }
                return false;
            }
            sources[i] = &sd_track_sources_[i];
        }

        track_count_ = track_count;
        using_sd_ = true;
        if (!StartPlayback(sources, track_count)) {
            return false;
        }
        std::printf("smf: playing %s (%u track%s)\n", path, track_count,
                    track_count == 1 ? "" : "s");
        return true;
    }

    bool PlayFixture(const SmfFixture& fixture) {
        SmfMemoryByteSource header_source(fixture.data, fixture.length);

        SmfTrackInfo track_infos[kMaxSmfTracks];
        uint8_t track_count = 0;
        bool trailing_garbage = false;
        const SmfScanResult scan_result = parser_.ScanChunks(
            header_source, track_infos, kMaxSmfTracks, track_count, &trailing_garbage);

        if (scan_result != SmfScanResult::Ok) {
            std::printf("smf: format error in builtin fixture %s\n", fixture.name);
            return false;
        }
        if (trailing_garbage) {
            std::printf("smf: warning: ignored malformed trailing data in builtin fixture %s\n",
                        fixture.name);
        }

        SmfByteSource* sources[kMaxSmfTracks];
        for (uint8_t i = 0; i < track_count; ++i) {
            fixture_track_sources_[i] = SmfMemoryByteSource(
                fixture.data, track_infos[i].end_offset, track_infos[i].start_offset);
            sources[i] = &fixture_track_sources_[i];
        }

        track_count_ = track_count;
        using_sd_ = false;
        if (!StartPlayback(sources, track_count)) {
            return false;
        }
        std::printf("smf: playing builtin fixture %s (%u track%s)\n", fixture.name, track_count,
                    track_count == 1 ? "" : "s");
        return true;
    }

    // 再生を開始できればtrue。開始できなければトラックを閉じてfalse（stateはIdleのまま）
    bool StartPlayback(SmfByteSource* const* sources, uint8_t track_count) {
        song_title_[0] = '\0';
        current_tempo_us_per_qn_ = kSmfDefaultTempoUsPerQuarterNote;
        tempo_scale_percent_ = default_tempo_scale_percent_;
        ++track_serial_;
        if (!parser_.Begin(sources, track_count)) {
            std::printf("smf: no playable events\n");
#if BUILD_I2C_DISPLAY
            InfoScreen::NotifyError("SD: bad format");
#endif
            CloseTracks();
            state_ = PlayerState::Idle;
            return false;
        }
        state_ = PlayerState::Playing;
        scheduled_time_us_ = time_us_64();
        paused_remaining_us_ = 0;
        FetchAndSchedule();
        return true;
    }

    // parser_からpending_event_を1件取得し、その発火予定時刻(scheduled_time_us_)を
    // 現在の再生位置に積算する。EndOfFileなら曲の終了として記録する
    void FetchAndSchedule() {
        if (!parser_.NextEvent(pending_event_)) {
            AbortWithError("smf: parser internal error");
            return;
        }
        if (pending_event_.kind == SmfEventKind::EndOfFile) {
            // 全トラックが同一呼び出し内で同時に読み取り失敗すると、正常なEOFと
            // 区別できずここに来る。CheckIoErrors()が走る前にI/Oエラーとして
            // 検知しておかないと、正常終了として握り潰されてしまう
            if (HasSdIoError()) {
                AbortWithError("smf: SD card I/O error");
                return;
            }
            std::printf("smf: playback finished\n");
            pending_ = PendingEvent::TrackEnded;
            return;
        }

        const uint32_t ticks_per_qn = parser_.TicksPerQuarterNote();
        // 倍率が大きいほど速く（待ちが短く）なる
        const uint64_t delta_us =
            (static_cast<uint64_t>(pending_event_.delta_ticks) * current_tempo_us_per_qn_ * 100) /
            (static_cast<uint64_t>(ticks_per_qn) * tempo_scale_percent_);
        scheduled_time_us_ += delta_us;
    }

    SmfParser    parser_;
    MidiStreamAssembler assembler_;
    PlayerState  state_ = PlayerState::Idle;
    PendingEvent pending_ = PendingEvent::None;

    // セッション
    PlaybackSequence seq_;
    SmfPlayer::Scope scope_ = SmfPlayer::Scope::All;
    uint16_t single_fixture_ = 0;             // Singleで組み込みフィクスチャなら1始まりの番号、SDファイルなら0
    char     single_path_[kMaxFoundPathLength] = {0};  // SingleでSDファイルのときのパス
    uint16_t fail_count_ = 0;                 // 曲が正常に終わるまでの連続失敗数

    uint8_t  track_count_ = 0;
    bool     using_sd_ = false;
    Platform::SmfSdByteSource sd_track_sources_[kMaxSmfTracks];
    SmfMemoryByteSource       fixture_track_sources_[kMaxSmfTracks];

    SmfEvent pending_event_{};
    uint32_t current_tempo_us_per_qn_ = kSmfDefaultTempoUsPerQuarterNote;
    uint16_t tempo_scale_percent_ = SmfPlayer::kTempoScaleDefaultPercent;
    uint16_t default_tempo_scale_percent_ = SmfPlayer::kTempoScaleDefaultPercent;  // 曲開始時に読み込む倍率
    uint16_t track_serial_ = 0;
    uint64_t scheduled_time_us_ = 0;
    uint64_t paused_remaining_us_ = 0;

    // 最初に現れたTrack Nameメタイベント（曲名として扱われることが多い）。
    // LCD表示用に最初の1件だけ保持する
    char song_title_[33] = {0};
};

}  // namespace

void SmfPlayer::RequestPlay(uint16_t index)            { SendCommand(SmfCommand::Play, index); }
void SmfPlayer::RequestPlayPlaylist(uint16_t position) { SendCommand(SmfCommand::PlayPlaylist, position); }
void SmfPlayer::RequestStop()                          { SendCommand(SmfCommand::Stop, 0); }
void SmfPlayer::RequestPause()                         { SendCommand(SmfCommand::Pause, 0); }
void SmfPlayer::RequestResume()                        { SendCommand(SmfCommand::Resume, 0); }
void SmfPlayer::RequestNext()                          { SendCommand(SmfCommand::Next, 0); }
void SmfPlayer::RequestPrev()                          { SendCommand(SmfCommand::Prev, 0); }
void SmfPlayer::RequestSetRepeat(RepeatMode mode)      { SendCommand(SmfCommand::SetRepeat, static_cast<uint16_t>(mode)); }
void SmfPlayer::RequestSetShuffle(bool on)             { SendCommand(SmfCommand::SetShuffle, on ? 1 : 0); }
void SmfPlayer::RequestSetPlaybackMode(PlaybackMode mode) { SendCommand(SmfCommand::SetPlaybackMode, static_cast<uint16_t>(mode)); }
void SmfPlayer::RequestSetTempoScale(uint16_t percent) { SendCommand(SmfCommand::SetTempoScale, percent); }
void SmfPlayer::RequestSetDefaultTempoScale(uint16_t percent) { SendCommand(SmfCommand::SetDefaultTempoScale, percent); }
void SmfPlayer::RequestLs()                            { SendCommand(SmfCommand::Ls, 0); }
void SmfPlayer::RequestMount()                         { SendCommand(SmfCommand::Mount, 0); }
void SmfPlayer::RequestSelectToneSet(uint16_t position) { SendCommand(SmfCommand::SelectToneSet, position); }
void SmfPlayer::RequestToneList()                      { SendCommand(SmfCommand::ToneList, 0); }
void SmfPlayer::RequestSelectCsmSet(uint16_t position) { SendCommand(SmfCommand::SelectCsmSet, position); }
void SmfPlayer::RequestCsmList()                       { SendCommand(SmfCommand::CsmList, 0); }

bool SmfPlayer::ListFiles(FileList list, Platform::SmfFileVisitor visitor, void* context) {
    while (gSmfPlayerTaskHandle == nullptr) {
        vTaskDelay(1);
    }
    ListFilesRequest request{list, visitor, context};
    gListFilesRequest.store(&request, std::memory_order_release);
    xTaskNotifyGive(gSmfPlayerTaskHandle);
    while (!request.done.load(std::memory_order_acquire)) {
        vTaskDelay(pdMS_TO_TICKS(5));
    }
    return request.result;
}

SmfPlayer::Status SmfPlayer::GetStatus() {
    Status status;
    taskENTER_CRITICAL();
    status = gStatus;
    taskEXIT_CRITICAL();
    return status;
}

void SmfPlayerTask(void* /*param*/) {
    gSmfPlayerTaskHandle = xTaskGetCurrentTaskHandle();

    static MidiIpcStreamSink sink;
    static SmfPlayerRunner runner(sink);

#if ENABLE_CSM
    // 読み込みの間、MIDIパネルなどを止めないように優先度を下げる
    vTaskPrioritySet(nullptr, TASK_PRIORITY_INFO_SCREEN);
    LoadDefaultCsmSet();
    vTaskPrioritySet(nullptr, TASK_PRIORITY_SMF_PLAYER);
#endif

    for (;;) {
        const TickType_t wait = runner.WaitTicks();
        if (ulTaskNotifyTake(pdTRUE, wait) > 0) {
            ServiceListFilesRequest();
            SmfCommandMessage cmd;
            while (PopCommand(&cmd)) {
                switch (cmd.type) {
                case SmfCommand::Play:         runner.HandlePlay(cmd.arg); break;
                case SmfCommand::PlayPlaylist: runner.HandlePlayPlaylist(cmd.arg); break;
                case SmfCommand::Stop:         runner.HandleStop(); break;
                case SmfCommand::Pause:        runner.HandlePause(); break;
                case SmfCommand::Resume:       runner.HandleResume(); break;
                case SmfCommand::Next:         runner.HandleStep(SequenceAdvance::UserNext); break;
                case SmfCommand::Prev:         runner.HandleStep(SequenceAdvance::UserPrev); break;
                case SmfCommand::SetRepeat:
                    if (cmd.arg <= static_cast<uint16_t>(RepeatMode::Loop)) {
                        runner.HandleSetRepeat(static_cast<RepeatMode>(cmd.arg));
                    }
                    break;
                case SmfCommand::SetShuffle:   runner.HandleSetShuffle(cmd.arg != 0); break;
                case SmfCommand::SetPlaybackMode:
                    if (cmd.arg <= static_cast<uint16_t>(PlaybackMode::Continuous)) {
                        runner.HandleSetPlaybackMode(static_cast<PlaybackMode>(cmd.arg));
                    }
                    break;
                case SmfCommand::SetTempoScale:
                    if (cmd.arg >= SmfPlayer::kTempoScaleMinPercent &&
                        cmd.arg <= SmfPlayer::kTempoScaleMaxPercent) {
                        runner.HandleSetTempoScale(cmd.arg);
                    }
                    break;
                case SmfCommand::SetDefaultTempoScale:
                    if (cmd.arg >= SmfPlayer::kTempoScaleMinPercent &&
                        cmd.arg <= SmfPlayer::kTempoScaleMaxPercent) {
                        runner.HandleSetDefaultTempoScale(cmd.arg);
                    }
                    break;
                case SmfCommand::Ls:           runner.HandleLs(); break;
                case SmfCommand::Mount:        runner.HandleMount(); break;
                case SmfCommand::SelectToneSet: runner.HandleSelectSet(SelectToneSet, cmd.arg); break;
                case SmfCommand::ToneList:     runner.HandleToneList(); break;
#if ENABLE_CSM
                case SmfCommand::SelectCsmSet: runner.HandleSelectSet(SelectCsmSet, cmd.arg); break;
                case SmfCommand::CsmList:      PrintCsmSets(); break;
#else
                case SmfCommand::SelectCsmSet:
                case SmfCommand::CsmList:      break;
#endif
                }
            }
        } else {
            runner.FireScheduledEvent();
        }
        runner.CheckIoErrors();
        runner.ProcessPending();
    }
}
