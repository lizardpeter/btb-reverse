#pragma once

#include "btb/retail_crt_random.hpp"

#include "btb/full_game_runtime.hpp"
#include "btb/sound_manager.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <istream>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace btb::full_game {

// The retail SoundManager constructor (0x00402B00) reads
// Data/sound/binklist.txt as filename, number pairs. A sound ID is the row
// position; the listed number is stored but never used for playback. IDs and
// filename bytes are independent of the 80 simultaneously acquired slots.
// The installed game also ships a shorter loaddata/binklist.txt variant.
struct CatalogEntry {
    bool present{};
    std::string filename{};
};

struct CatalogLoadResult {
    bool success{};
    std::size_t entries{};
    std::size_t error_line{};
    std::string error{};
};

class SoundCatalog {
public:
    [[nodiscard]] CatalogLoadResult read(std::istream& stream);
    [[nodiscard]] const CatalogEntry* find(int sound_id) const noexcept;
    [[nodiscard]] std::size_t size() const noexcept { return count_; }

private:
    std::array<CatalogEntry, sound::kSoundCatalogCount> entries_{};
    std::size_t count_{};
};

// Source-neutral physical DirectSound operations. These are not synthesized
// audio waveforms or stand-in playback. They must be consumed, in order, by
// a real platform audio device. A command can be traced back to one native
// game-frame AudioOperation and the recovered sound-manager policy.
enum class SoundEffectKind {
    StopRewindManagedSlot,
    ReleaseManagedSlot,
    LoadManagedWav,
    PlayManagedSlot,
    StartBackingWav,
    StopBackingWav,
    PlayDirectSample,
    EnsureActivityLoopWav,
    StopActivityLoopWav,
    // PollDirectInputAndUpdateState's shared Data\ui\click.wav CSound
    // (0x004FBF8C), played with CSound_Play(0,0) on a new click.
    PlayUiClick,
    LoopLoadingSting,   // CSound_Reset + CSound_Play(0,1) on 0x0051C2B8
    StopLoadingSting,   // CSound_Stop on 0x0051C2B8
};

struct SoundEffect {
    SoundEffectKind kind{};
    int slot{-1};
    int sound_id{-1};
    std::string filename{};
    bool play_once{};  // StartBackingWav: no DSBPLAY_LOOPING
};

struct AudioFramePlan {
    std::vector<SoundEffect> operations{};
    std::vector<sound::ManagedPlayResult> managed_results{};
    std::vector<int> missing_catalog_sound_ids{};
    std::size_t invalid_requests{};
};

// Observations come from the actual audio device BEFORE the game-frame audio
// commands. They are not guessed from submitted effects: a sample may end
// asynchronously while the game is running.
struct ManagedSoundObservation {
    std::array<bool,sound::kManagedSlotCount> playing{};
    // Each native load is allowed to fail independently. The caller supplies
    // the status for a pending *new* buffer-group allocation (if attempted).
    bool next_managed_load_succeeds{true};
};

// Maps GameRoot's source-neutral Audio effects to the original 80-slot
// manager without making fake playing-status or timing assumptions.
//
// The collector is a planning state machine: its output is not proof that
// DirectSound played anything. The device layer must execute operations,
// supply current statuses next frame, and report a real load result.
class AudioEffectPlanner {
public:
    AudioEffectPlanner() noexcept {
        sound::initialize_retail_metadata(manager_);
    }

    void reset() noexcept;

    [[nodiscard]] CatalogLoadResult load_catalog(std::istream& input);

    [[nodiscard]] const SoundCatalog& catalog() const noexcept {
        return catalog_;
    }
    [[nodiscard]] const sound::RetailSoundManager32& manager() const noexcept {
        return manager_;
    }
    // CSound_GetFreeBuffer (004042F0) draws rand()%buffers whenever every
    // buffer of the CSound is already playing; managed voices have one
    // buffer, so the second Play of a fresh voice consumes one draw.
    void set_original_random(retail::OriginalRetailRandom* random) noexcept { random_=random; }

    [[nodiscard]] AudioFramePlan plan(
        const std::vector<Audio>& requests,
        ManagedSoundObservation observed);
    // One request against a running observation (what plan() does per item).
    void plan_into(AudioFramePlan& frame, ManagedSoundObservation& observed,
                   const Audio& request);

    // Original 0x00401000 PlayHelpVoice: optional StopAllManagedSounds,
    // then PlayManagedSoundById(sound_id, priority 50, arbitration class 2).
    // Use real device observations; do not fabricate a playing voice.
    [[nodiscard]] AudioFramePlan plan_help_voice(
        std::int32_t sound_id,
        bool stop_existing_sounds,
        ManagedSoundObservation observed);

    // 00410F70: original Park Designer voice defers the first requested
    // followup only when a managed sound is already playing and context!=0.
    // The voice itself is played with priority 50/class 1, and its managed
    // slot is marked input-interruptible. Device observations are mandatory.
    [[nodiscard]] AudioFramePlan plan_park_designer_voice(
        std::int32_t sound_id,std::int32_t context,
        ManagedSoundObservation observed);
    [[nodiscard]] std::int32_t deferred_park_voice_id() const noexcept {
        return deferred_park_voice_id_;
    }
    [[nodiscard]] std::int32_t deferred_park_context() const noexcept {
        return deferred_park_context_;
    }

    // 0042CFD0: movie surface blit and UI latch are host actions, while
    // music stop, StopAllManagedSounds, voice 573 priority50/class1 and
    // input-interruptible marker are emitted through the real audio planner.
    struct PlayAgainPlan {
        AudioFramePlan audio{};
        bool blit_movie_to_backbuffer{true};
        bool set_play_again_latch{true};
    };
    [[nodiscard]] PlayAgainPlan plan_play_again_transition(
        ManagedSoundObservation observed);

    // Model the original 0x00402B? managed-slot reap pass on a new frame.
    // Actual buffer-group Stop/Rewind calls must be issued from the returned
    // plan, and stopped slots remain cached for replay until reused.
    [[nodiscard]] AudioFramePlan reap(
        const ManagedSoundObservation& observed,
        bool primary_input_pulse,
        bool secondary_input_pulse);

private:
    void populate_retail_filename_records() noexcept;
    [[nodiscard]] std::string sound_file(int sound_id) const;
    retail::OriginalRetailRandom* random_{};
    // Exact PlayManagedSoundById planning; false if the ID is not catalogued.
    bool play_managed(AudioFramePlan& frame, ManagedSoundObservation& observed,
                      std::int32_t sound_id, std::int32_t priority,
                      std::int32_t arbitration_class, bool input_interruptible);
    void mark_interruptible_by_id(std::int32_t sound_id) noexcept;

    std::int32_t deferred_park_voice_id_{-1};
    std::int32_t deferred_park_context_{};
    SoundCatalog catalog_{};
    sound::RetailSoundManager32 manager_{};
};

} // namespace btb::full_game
