#pragma once

#include "btb/fireworks_layout.hpp"
#include "btb/fireworks_retail_core.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace btb::fireworks {

inline constexpr std::size_t kTimelineRows = 3;
inline constexpr std::size_t kTimelineColumns = 6;
inline constexpr std::size_t kTimelineSlots = kTimelineRows * kTimelineColumns;

// UpdateFireworksShowPlayback uses FileTimeDeltaCentiseconds (10 ms units)
// for the authored-show scheduler. The retail constants are 400/100/200
// ticks, so one timeline column is four seconds with rows staggered by one
// second. A separate millisecond helper is called by the function but its
// return value is discarded.
inline constexpr std::int32_t kRetailTimelineTickMs = 10;
inline constexpr std::int32_t kTimelineColumnPeriodTicks = 400;
inline constexpr std::int32_t kTimelineColumnPeriodMs =
    kTimelineColumnPeriodTicks * kRetailTimelineTickMs;
inline constexpr std::int32_t kInitialPreviousElapsedTicks = -401;

[[nodiscard]] constexpr std::int32_t retail_row_launch_offset_ticks(
    std::size_t row) noexcept {
    return row == 0 ? 0 : row == 1 ? 100 : row == 2 ? 200 : -1;
}

[[nodiscard]] constexpr std::int32_t retail_row_launch_offset_ms(
    std::size_t row) noexcept {
    const auto ticks = retail_row_launch_offset_ticks(row);
    return ticks < 0 ? -1 : ticks * kRetailTimelineTickMs;
}

[[nodiscard]] constexpr std::int32_t retail_scheduled_launch_ms(
    std::size_t row,
    std::size_t column) noexcept {
    const auto offset = retail_row_launch_offset_ms(row);
    return offset < 0 || column >= kTimelineColumns
        ? -1
        : static_cast<std::int32_t>(column) * kTimelineColumnPeriodMs + offset;
}

enum class InternalState : std::int32_t {
    Editor = 0,
    EditorDragRelease = 1,
    PreviewSetup = 2,
    PreviewPlayback = 3,
    PreviewFinish = 4,
    ShowSetup = 8,
    ShowPlayback = 9,
    DeleteSelected = 13,
    PreShowMovieSetup = 14,
    PreShowMoviePlayback = 15,
    Certificate = 16,
    LegacyCompleteAndExit = 17,
};

[[nodiscard]] constexpr bool internal_state_is_retail_noop(
    std::int32_t state) noexcept {
    return state == 5 || state == 6 || state == 7 ||
           state == 10 || state == 11 || state == 12;
}

// The jump table contains a state-17 handler, but exhaustive references to the
// retail state global show no write of value 17. State 16 is written directly
// by the show player; state 17 is therefore retained as dormant/legacy code.
[[nodiscard]] constexpr bool internal_state_has_direct_retail_writer(
    InternalState state) noexcept {
    return state != InternalState::LegacyCompleteAndExit;
}

// PE32 UpdateFireworksActivity (0x00413F10), state 14:
// while AnyManagedSoundPlaying() == 1, redraw editor and WAIT.
// Once all managed voices have finished (result == 0), stop soundtrack,
// disable input, and open Data/movies/fireworkcomplete.bik.
// Sound 880 is started on the Play control and must not be interrupted
// merely because it is already playing at entry to state 14.
[[nodiscard]] constexpr bool should_open_pre_show_movie(
    bool any_managed_sound_playing) noexcept {
    return !any_managed_sound_playing;
}

// When fireworkcomplete.bik finishes in state 15, retail re-enables input,
// returns to state 8, stops all managed sounds, plays ID 142 at priority 90
// with arbitration class 1, and marks that managed slot input-interruptible.
inline constexpr std::int32_t kPreShowMovieFollowupSoundId = 142; // CT_BOB_01
inline constexpr std::int32_t kPreShowMovieFollowupPriority = 90;
inline constexpr std::int32_t kPreShowMovieFollowupArbitrationClass = 1;

struct PreShowMovieCompletionAction {
    InternalState next_state{InternalState::ShowSetup};
    bool enable_input{true};
    bool stop_all_managed_sounds{true};
    std::int32_t sound_id{kPreShowMovieFollowupSoundId};
    std::int32_t sound_priority{kPreShowMovieFollowupPriority};
    std::int32_t arbitration_class{kPreShowMovieFollowupArbitrationClass};
    bool mark_sound_slot_input_interruptible{true};
};

[[nodiscard]] constexpr PreShowMovieCompletionAction
pre_show_movie_completion_action() noexcept {
    return {};
}

// The final show presentation uses the last three entries of the verified
// 23-movie bank. Index 20 (topmiddle.bik) is drawn continuously and rewound on
// completion. Crowd phase starts at 0 whenever LoadFireworkMovieBank runs.
// Phases 0,1,2 use index 21 (fireworkcrowdloop.bik); each completed loop
// increments the phase and rewinds that movie. Phases >=3 use index 22
// (fireworkcrowdend.bik); its completion writes terminal phase 7.
inline constexpr std::int32_t kCrowdLoopCompletions = 3;
inline constexpr std::int32_t kCrowdTerminalPhase = 7;
inline constexpr std::int32_t kCertificateEarliestColumn = 2;

inline constexpr std::int32_t kRandomCrowdSoundFirst = 323; // FD_ALL_01
inline constexpr std::int32_t kRandomCrowdSoundCount = 25;
inline constexpr std::int32_t kRandomCrowdSoundPriority = 50;
inline constexpr std::int32_t kRandomCrowdSoundArbitrationClass = 2;

inline constexpr std::int32_t kCrowdEndSoundId = 349; // binklist row 349: FD_ALL_08
inline constexpr std::int32_t kCrowdEndSoundPriority = 50;
inline constexpr std::int32_t kCrowdEndSoundArbitrationClass = 1;

[[nodiscard]] constexpr bool crowd_loop_branch(
    std::int32_t phase) noexcept {
    return phase < kCrowdLoopCompletions;
}

[[nodiscard]] constexpr std::int32_t crowd_movie_index_for_phase(
    std::int32_t phase) noexcept {
    return crowd_loop_branch(phase)
        ? kCrowdLoopMovieIndex
        : kCrowdEndMovieIndex;
}

struct CrowdPhaseStep {
    std::int32_t phase_before{};
    std::int32_t phase_after{};
    std::int32_t movie_index{};
    bool restart_movie{};
    bool random_sound_window{};
    bool ensure_end_sound{};
    bool enter_certificate{};
};

// Models the branch ordering in UpdateFireworksShowPlayback exactly. In
// particular, a frame that completes phase 2 still runs the phase<3 branch;
// the crowd-end movie/sound begins on the following frame.
[[nodiscard]] constexpr CrowdPhaseStep advance_crowd_phase(
    std::int32_t phase,
    bool current_crowd_movie_finished,
    std::int32_t current_timeline_column) noexcept {

    CrowdPhaseStep step;
    step.phase_before = phase;
    step.phase_after = phase;
    step.movie_index = crowd_movie_index_for_phase(phase);

    if (crowd_loop_branch(phase)) {
        step.random_sound_window = true;
        if (current_crowd_movie_finished) {
            ++step.phase_after;
            step.restart_movie = true;
        }
    } else {
        step.ensure_end_sound = true;
        if (current_crowd_movie_finished) {
            step.phase_after = kCrowdTerminalPhase;
        }
    }

    step.enter_certificate =
        current_timeline_column >= kCertificateEarliestColumn &&
        step.phase_after == kCrowdTerminalPhase;
    return step;
}

// Retail only attempts these random crowd/voice sounds while executing the
// phase<3 branch, only if no managed sound is playing, and only on rand()%10
// == 0. The second rand() chooses IDs 323..347 via rand()%25.
[[nodiscard]] constexpr std::optional<std::int32_t> random_crowd_sound_id(
    bool random_sound_window,
    bool any_managed_sound_playing,
    std::int32_t chance_roll_0_to_9,
    std::int32_t variant_roll_0_to_24) noexcept {

    if (!random_sound_window ||
        any_managed_sound_playing ||
        chance_roll_0_to_9 != 0 ||
        variant_roll_0_to_24 < 0 ||
        variant_roll_0_to_24 >= kRandomCrowdSoundCount) {
        return std::nullopt;
    }

    return kRandomCrowdSoundFirst + variant_roll_0_to_24;
}

inline constexpr std::int32_t kActivitySelectOuterState = 0x04;

struct ExternalExitDecision {
    bool exit_activity{};
    bool save_and_unload{};
    bool clear_leave_activity_request{};
    std::optional<std::int32_t> outer_state{};
};

// UpdateFireworksActivity checks the application-level quit flag and the
// shared leave-current-activity request (0x51C2E8) before dispatching any
// Fireworks internal state. Either request saves/unloads Fireworks. The leave
// request additionally clears itself and routes to outer state 4
// (Activity Select); application quit leaves outer-state routing untouched.
[[nodiscard]] constexpr ExternalExitDecision external_exit_decision(
    bool application_quit_requested,
    bool leave_activity_requested) noexcept {

    if (!application_quit_requested && !leave_activity_requested) {
        return {};
    }

    ExternalExitDecision decision;
    decision.exit_activity = true;
    decision.save_and_unload = true;

    if (leave_activity_requested) {
        decision.clear_leave_activity_request = true;
        decision.outer_state = kActivitySelectOuterState;
    }

    return decision;
}

struct PlaybackEvent {
    std::size_t row{};
    std::size_t column{};
    FireworkType type{};
    std::int32_t movie_index{};
    std::int32_t x{};
    std::int32_t y{};
    std::int32_t scheduled_launch_ms{};

    [[nodiscard]] bool movie_index_in_verified_bank() const noexcept {
        return movie_index_is_in_verified_bank(movie_index);
    }
};

struct ScheduleStep {
    std::int32_t column{-1};
    std::array<bool, kTimelineRows> launch_rows{};

    [[nodiscard]] bool in_authored_timeline() const noexcept {
        return column >= 0 &&
               column < static_cast<std::int32_t>(kTimelineColumns);
    }
};

// Exact retail threshold/gate scheduler from 0x00413450.
//
// previous_elapsed_ticks starts at -401 in show setup. Crossing a 400-tick
// boundary emits row 0 and arms row 1/2. Those rows fire once the current
// window reaches remainder 100/200. If a frame skips over a threshold, retail
// fires it on the first frame observed after the threshold.
class RetailShowScheduler {
public:
    RetailShowScheduler() noexcept = default;

    void reset() noexcept;
    [[nodiscard]] ScheduleStep advance(std::int32_t elapsed_ticks) noexcept;

    [[nodiscard]] std::int32_t previous_elapsed_ticks() const noexcept {
        return previous_elapsed_ticks_;
    }

private:
    std::int32_t previous_elapsed_ticks_{kInitialPreviousElapsedTicks};
    bool row1_pending_{false};
    bool row2_pending_{false};
};

inline constexpr std::size_t kActiveEventCapacity = 40;

// State 8 clears exactly 40 records at 0x005093F0..0x0050966F. Each record is
// 16 bytes. The show loop consumes only type and row; the middle dwords are
// zeroed on allocation and otherwise left as retail-owned auxiliary state.
struct ActiveEventRecord {
    std::int32_t type{-1};
    std::int32_t auxiliary0{};
    std::int32_t auxiliary1{};
    std::int32_t row{};

    [[nodiscard]] bool free() const noexcept {
        return type == -1;
    }
};

static_assert(sizeof(ActiveEventRecord) == 16);

class ActiveEventPool {
public:
    ActiveEventPool() noexcept;

    void reset() noexcept;

    [[nodiscard]] const std::array<ActiveEventRecord, kActiveEventCapacity>&
    records() const noexcept {
        return records_;
    }

    [[nodiscard]] std::optional<std::size_t> allocate(
        FireworkType type,
        std::size_t row) noexcept;

    // Retail rewinds the completed Bink, then frees the event by changing only
    // its type field back to -1. The other fields remain stale.
    bool complete(std::size_t slot) noexcept;

    [[nodiscard]] std::size_t active_count() const noexcept;

private:
    std::array<ActiveEventRecord, kActiveEventCapacity> records_{};
};

struct LaunchedEvent {
    std::size_t pool_slot{};
    PlaybackEvent event{};
};

class Sequence {
public:
    Sequence();

    // Compatibility view for existing rendering code. The sole owning
    // storage is the actual 18-cell retail int32_t grid below.
    [[nodiscard]] std::array<std::optional<FireworkType>, kTimelineSlots>
    slots() const noexcept {
        std::array<std::optional<FireworkType>, kTimelineSlots> values{};
        for (std::size_t row = 0; row < kTimelineRows; ++row)
            for (std::size_t col = 0; col < kTimelineColumns; ++col)
                values[index(row, col)] = at(row, col);
        return values;
    }

    // Exact original firedata1..5 representation. A failed import leaves
    // the existing sequence and active authoring session unchanged.
    [[nodiscard]] RetailGrid retail_grid() const noexcept {
        return original_grid_.raw();
    }
    [[nodiscard]] bool load_retail_grid(const RetailGrid& bytes) noexcept {
        return original_grid_.load(bytes);
    }

    [[nodiscard]] static constexpr std::size_t index(
        std::size_t row,
        std::size_t column) noexcept {
        return row * kTimelineColumns + column;
    }

    [[nodiscard]] bool in_bounds(std::size_t row, std::size_t column) const noexcept;
    [[nodiscard]] bool empty(std::size_t row, std::size_t column) const noexcept;
    [[nodiscard]] std::optional<FireworkType> at(
        std::size_t row,
        std::size_t column) const noexcept;

    // Retail CanPlace/Place helpers support per-type spans, but the verified
    // span table for all 12 shipped types is 1. This therefore tests one cell.
    [[nodiscard]] bool can_place(
        std::size_t row,
        std::size_t column,
        FireworkType type) const noexcept;

    // Mirrors the commit=false / commit=true split in 0x00411010.
    [[nodiscard]] bool validate_placement(
        std::size_t row,
        std::size_t column,
        FireworkType type) const noexcept;
    bool commit_placement(
        std::size_t row,
        std::size_t column,
        FireworkType type);

    // Editor replacement behavior removes the existing item before validating
    // the current palette selection.
    bool replace(
        std::size_t row,
        std::size_t column,
        FireworkType type);

    std::optional<FireworkType> remove(
        std::size_t row,
        std::size_t column) noexcept;

    void clear() noexcept;

    [[nodiscard]] std::size_t occupied_count() const noexcept;
    [[nodiscard]] bool full() const noexcept;

    // Returns all authored events in one column, independent of scheduler
    // timing. Runtime launch gating is modeled by RetailShowScheduler below.
    [[nodiscard]] std::vector<PlaybackEvent> events_for_column(
        std::size_t column) const;

private:
    OriginalFireworkGrid original_grid_{};
};

// Applies one exact scheduler step to the authored sequence and the first-free
// 40-record active-event pool. If the pool is full, retail silently drops that
// launch attempt.
[[nodiscard]] std::vector<LaunchedEvent> launch_scheduled_events(
    const Sequence& sequence,
    const ScheduleStep& step,
    ActiveEventPool& pool);

struct ShowFrameInput {
    std::int32_t elapsed_ticks{};
    bool crowd_movie_finished{};
    bool top_middle_movie_finished{};
    bool any_managed_sound_playing{};
    bool crowd_end_sound_playing{};
    std::int32_t random_chance_roll_0_to_9{-1};
    std::int32_t random_variant_roll_0_to_24{-1};
    std::array<bool, kActiveEventCapacity> active_event_movie_finished{};
};

struct ShowFrameOutput {
    std::int32_t timeline_column{};
    CrowdPhaseStep crowd{};

    // Audio commands are ordered like retail: the crowd-end branch can stop
    // all sounds and start 349, then a same-frame certificate transition can
    // stop all sounds again.
    bool stop_all_before_sound{};
    std::optional<std::int32_t> sound_id{};
    std::int32_t sound_priority{};
    std::int32_t sound_arbitration_class{};
    bool stop_all_for_certificate{};

    bool restart_top_middle_movie{};
    std::vector<std::size_t> completed_event_slots{};
    std::vector<LaunchedEvent> launched_events{};

    bool enter_certificate{};
};

// Source-level coordinator for the exact state-9 ordering in
// UpdateFireworksShowPlayback. Movie decode/blit work remains external; the
// caller reports which Binks completed this frame and receives the retail
// state/audio/restart/allocation decisions.
class RetailShowRuntime {
public:
    RetailShowRuntime() noexcept;

    void reset() noexcept;

    [[nodiscard]] std::int32_t crowd_phase() const noexcept {
        return crowd_phase_;
    }

    [[nodiscard]] const RetailShowScheduler& scheduler() const noexcept {
        return scheduler_;
    }

    [[nodiscard]] const ActiveEventPool& event_pool() const noexcept {
        return event_pool_;
    }

    [[nodiscard]] ShowFrameOutput update(
        const Sequence& sequence,
        const ShowFrameInput& input);

private:
    RetailShowScheduler scheduler_{};
    ActiveEventPool event_pool_{};
    std::int32_t crowd_phase_{0};
};

} // namespace btb::fireworks
