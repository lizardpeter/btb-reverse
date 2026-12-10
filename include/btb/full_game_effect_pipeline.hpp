#pragma once

#include <optional>

#include "btb/retail_crt_random.hpp"

#include "btb/full_game_audio.hpp"
#include "btb/full_game_resources.hpp"
#include "btb/full_game_runtime.hpp"
#include "btb/original_asset_resolver.hpp"

#include <istream>
#include <utility>

namespace btb::full_game {

// A complete *source-level* bridge from GameRoot frame effects to the two
// platform providers used throughout the retail executable. No preview
// renderer, no synthesized WAVs, and no platform COM objects are used here.
//
// A future host owns the actual DirectDraw/DirectSound objects, supplies
// each slot's observed playback state, and consumes the ordered results.
struct PreparedGameFrame {
    GameFrame game{};
    AudioFramePlan audio_policy{};
    ResolvedGameEffects resources{};
    bool missing_catalog_ids{};
};

class GameEffectPipeline {
public:
    explicit GameEffectPipeline(OriginalAssetResolver resolver)
        : resolver_(std::move(resolver)) {}

    [[nodiscard]] CatalogLoadResult load_sound_catalog(std::istream& source) {
        return audio_.load_catalog(source);
    }

    [[nodiscard]] PreparedGameFrame prepare(
        GameFrame frame,
        ManagedSoundObservation observed,
        bool primary_input_pulse,
        bool secondary_input_pulse);

    // RunActiveGameFrame (00402440) step 4: ReapFinishedSounds runs before
    // RunMainGameFlow, so the game's IsSoundIdPlaying/AnyManagedSoundPlaying
    // queries already see voices an input pulse has just stopped. Updates
    // `observed` and defers the stop operations to the next prepare().
    // Returns whether any playing voice was stopped.
    bool reap_before_game(ManagedSoundObservation& observed,
                          bool primary_input_pulse, bool secondary_input_pulse);

    // Requests submitted during the game update (ActivityFrameInput::
    // immediate_audio) are planned as they arrive, from `observed` (the
    // post-reap observation); prepare() puts them after the reap and before
    // the frame's ordinary requests, which continue from the same state.
    void begin_game_audio(const ManagedSoundObservation& observed);
    void emit_now(const Audio& request);

    [[nodiscard]] const AudioEffectPlanner& audio() const noexcept {
        return audio_;
    }
    // CSound_GetFreeBuffer's rand() comes from the game's single CRT stream.
    void set_original_random(retail::OriginalRetailRandom* random) noexcept {
        audio_.set_original_random(random);
    }
    [[nodiscard]] const OriginalAssetResolver& assets() const noexcept {
        return resolver_;
    }

private:
    OriginalAssetResolver resolver_;
    AudioEffectPlanner audio_{};
    std::optional<AudioFramePlan> reaped_before_game_{};
    std::optional<AudioFramePlan> immediate_{};
    ManagedSoundObservation immediate_observed_{};
};

} // namespace btb::full_game
