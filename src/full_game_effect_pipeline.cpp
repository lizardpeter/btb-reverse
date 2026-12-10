#include "btb/full_game_effect_pipeline.hpp"

#include <iterator>
#include <utility>

namespace btb::full_game {

bool GameEffectPipeline::reap_before_game(ManagedSoundObservation& observed,
                                          bool primary_input_pulse,
                                          bool secondary_input_pulse) {
    auto reaped = audio_.reap(observed, primary_input_pulse, secondary_input_pulse);
    bool stopped_playing = false;
    for (const auto& stop : reaped.operations)
        if (stop.kind == SoundEffectKind::StopRewindManagedSlot && stop.slot >= 0 &&
            stop.slot < static_cast<int>(sound::kManagedSlotCount)) {
            stopped_playing |= observed.playing[static_cast<std::size_t>(stop.slot)];
            observed.playing[static_cast<std::size_t>(stop.slot)] = false;
        }
    if (reaped_before_game_) {
        // A frame that returned before prepare(): keep its stops in order.
        auto& pending = reaped_before_game_->operations;
        pending.insert(pending.end(), reaped.operations.begin(), reaped.operations.end());
    } else {
        reaped_before_game_ = std::move(reaped);
    }
    return stopped_playing;
}

void GameEffectPipeline::begin_game_audio(const ManagedSoundObservation& observed) {
    immediate_.emplace();
    immediate_observed_ = observed;
}

void GameEffectPipeline::emit_now(const Audio& request) {
    if (!immediate_) begin_game_audio({});
    audio_.plan_into(*immediate_, immediate_observed_, request);
}

PreparedGameFrame GameEffectPipeline::prepare(
    GameFrame frame,
    ManagedSoundObservation observed,
    bool primary_input_pulse,
    bool secondary_input_pulse) {

    // Native RunActiveGameFrame reaps completed managed buffers ahead of
    // RunMainGameFlow. Preserve that ordering on the output bus as well.
    auto reaped = reaped_before_game_
        ? std::move(*std::exchange(reaped_before_game_, std::nullopt))
        : audio_.reap(observed, primary_input_pulse, secondary_input_pulse);

    // The host's observation describes the instant before reaping. If a slot
    // was stopped by an input pulse, later effects in this SAME frame must
    // not continue treating it as an exclusive, currently playing blocker.
    for (const auto& stop : reaped.operations) {
        if (stop.kind == SoundEffectKind::StopRewindManagedSlot &&
            stop.slot >= 0 &&
            stop.slot < static_cast<int>(sound::kManagedSlotCount)) {
            observed.playing[static_cast<std::size_t>(stop.slot)] = false;
        }
    }

    AudioFramePlan immediate;
    if (immediate_) {
        immediate = std::move(*std::exchange(immediate_, std::nullopt));
        observed = immediate_observed_;
    }
    auto requested = audio_.plan(frame.effects.audio, observed);
    AudioFramePlan combined;
    combined.operations = std::move(reaped.operations);
    combined.operations.insert(
        combined.operations.end(),
        std::make_move_iterator(immediate.operations.begin()),
        std::make_move_iterator(immediate.operations.end()));
    requested.managed_results.insert(requested.managed_results.begin(),
        immediate.managed_results.begin(), immediate.managed_results.end());
    requested.missing_catalog_sound_ids.insert(requested.missing_catalog_sound_ids.begin(),
        immediate.missing_catalog_sound_ids.begin(), immediate.missing_catalog_sound_ids.end());
    requested.invalid_requests += immediate.invalid_requests;
    combined.operations.insert(
        combined.operations.end(),
        std::make_move_iterator(requested.operations.begin()),
        std::make_move_iterator(requested.operations.end()));
    combined.managed_results = std::move(requested.managed_results);
    combined.missing_catalog_sound_ids =
        std::move(requested.missing_catalog_sound_ids);
    combined.invalid_requests = requested.invalid_requests;

    auto resources = resolve_game_frame_assets(
        resolver_, frame.effects.draws, combined);

    PreparedGameFrame prepared;
    prepared.game = std::move(frame);
    prepared.missing_catalog_ids =
        !combined.missing_catalog_sound_ids.empty();
    prepared.audio_policy = std::move(combined);
    prepared.resources = std::move(resources);
    return prepared;
}

} // namespace btb::full_game
