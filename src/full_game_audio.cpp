#include "btb/full_game_audio.hpp"

#include <algorithm>
#include <cstdint>
#include <sstream>
#include <string>
#include <utility>

namespace btb::full_game {

CatalogLoadResult SoundCatalog::read(std::istream& stream) {
    std::array<CatalogEntry, sound::kSoundCatalogCount> candidate{};
    std::size_t count = 0;
    std::size_t line_number = 0;
    std::string line;

    while (std::getline(stream, line)) {
        ++line_number;
        std::istringstream row(line);
        std::string filename;
        if (!(row >> filename)) {
            continue;
        }
        int id = -1;
        std::string extra;
        if (!(row >> id) || (row >> extra) ||
            id < 0 || id >= static_cast<int>(sound::kSoundCatalogCount) ||
            filename.empty() ||
            filename.size() >= sound::kFilenameRecordBytes) {
            return {
                false, count, line_number,
                "invalid retail binklist filename, numeric sound ID or extra field"
            };
        }
        // 0x00402B85: fscanf("%s %d") writes the filename into record
        // count (this+0x1018+count*0x14) and the listed number into a parallel
        // array at this+0x6608 that playback never reads. A sound ID is the
        // record position, not the listed number: 43 retail rows disagree
        // (e.g. row 938 is ZPC_PIC_06.wav listed as 939).
        if (count >= candidate.size()) {
            return {false, count, line_number, "retail binklist has too many rows"};
        }
        candidate[count] = {true, std::move(filename)};
        ++count;
    }

    if (stream.bad() || count == 0) {
        return {false, count, line_number,
                "sound catalog read failure or empty binklist"};
    }

    // Commit atomically so a malformed update cannot erase the previous
    // complete original catalog.
    entries_ = std::move(candidate);
    count_ = count;
    return {true,count,0,{}};
}

const CatalogEntry* SoundCatalog::find(int sound_id) const noexcept {
    if (sound_id < 0 ||
        sound_id >= static_cast<int>(sound::kSoundCatalogCount)) {
        return nullptr;
    }
    const auto& entry = entries_[static_cast<std::size_t>(sound_id)];
    return entry.present ? &entry : nullptr;
}

void AudioEffectPlanner::populate_retail_filename_records() noexcept {
    for (std::size_t i = 0; i < sound::kSoundCatalogCount; ++i) {
        const auto* entry = catalog_.find(static_cast<int>(i));
        if (!entry) {
            continue;
        }
        auto& fixed = manager_.filename_by_sound_id[i].bytes;
        // The retail object owns a 20-byte filename record. Catalog::read
        // guarantees at most 19 ASCII filename bytes, leaving a NUL terminator.
        std::copy(entry->filename.begin(), entry->filename.end(),
                  fixed.begin());
    }
}

void AudioEffectPlanner::reset() noexcept {
    deferred_park_voice_id_=-1;
    deferred_park_context_=0;
    manager_ = {};
    sound::initialize_retail_metadata(manager_);
    // Reset transient playback slots, not the installed WAV catalog.
    populate_retail_filename_records();
}

CatalogLoadResult AudioEffectPlanner::load_catalog(std::istream& input) {
    auto result = catalog_.read(input);
    if (result.success) {
        reset();
    }
    return result;
}

std::string AudioEffectPlanner::sound_file(int sound_id) const {
    const auto* record = catalog_.find(sound_id);
    if (!record) {
        return {};
    }
    return "Data/sound/" + record->filename;
}

AudioFramePlan AudioEffectPlanner::plan_park_designer_voice(
    std::int32_t sound_id,std::int32_t context,
    ManagedSoundObservation observed) {

    const bool any_playing=sound::any_managed_sound_playing(
        manager_,observed.playing);
    if(any_playing && context!=0 && deferred_park_voice_id_==-1) {
        deferred_park_voice_id_=sound_id;
        deferred_park_context_=context;
    }
    return plan({{
        AudioOperation::ManagedSoundId,{},sound_id,50,1,true
    }},observed);
}

AudioEffectPlanner::PlayAgainPlan AudioEffectPlanner::plan_play_again_transition(
    ManagedSoundObservation observed) {

    PlayAgainPlan result;
    result.audio=plan({
        {AudioOperation::StopBackingTrack},
        {AudioOperation::StopManagedSounds},
        {AudioOperation::ManagedSoundId,{},573,50,1,true}
    },observed);
    return result;
}

AudioFramePlan AudioEffectPlanner::plan_help_voice(
    std::int32_t sound_id,
    bool stop_existing_sounds,
    ManagedSoundObservation observed) {

    std::vector<Audio> requests;
    requests.reserve(stop_existing_sounds ? 2U : 1U);
    if (stop_existing_sounds) {
        requests.push_back({AudioOperation::StopManagedSounds});
    }
    requests.push_back({
        AudioOperation::ManagedSoundId, {}, sound_id, 50, 2
    });
    return plan(requests, observed);
}

AudioFramePlan AudioEffectPlanner::plan(
    const std::vector<Audio>& requests,
    ManagedSoundObservation observed) {
    AudioFramePlan frame;
    for (const auto& request : requests) plan_into(frame, observed, request);
    return frame;
}

void AudioEffectPlanner::plan_into(AudioFramePlan& frame,
                                   ManagedSoundObservation& observed,
                                   const Audio& request) {
    switch (request.operation) {
    case AudioOperation::StartBackingTrack:
        if (request.source_asset.empty()) {
            ++frame.invalid_requests;
            break;
        }
        frame.operations.push_back({
            SoundEffectKind::StartBackingWav, -1, -1,
            request.source_asset, request.play_once
        });
        break;

    case AudioOperation::StopBackingTrack:
        frame.operations.push_back({
            SoundEffectKind::StopBackingWav
        });
        break;

    case AudioOperation::PlaySampleFile:
        if (request.source_asset.empty()) {
            ++frame.invalid_requests;
            break;
        }
        frame.operations.push_back({
            SoundEffectKind::PlayDirectSample, -1, -1,
            request.source_asset
        });
        break;

    case AudioOperation::EnsureActivityLoop:
        if (request.source_asset.empty()) {
            ++frame.invalid_requests;
            break;
        }
        frame.operations.push_back({
            SoundEffectKind::EnsureActivityLoopWav,-1,-1,request.source_asset
        });
        break;
    case AudioOperation::StopActivityLoop:
        frame.operations.push_back({SoundEffectKind::StopActivityLoopWav});
        break;
    case AudioOperation::StopManagedSounds:
        // Exact 0x00402C90: walk sound_id_by_slot[80], ask
        // IsSoundIdPlaying(sound_id) through the reverse ID->slot map,
        // and stop only voices which the actual DirectSound observation
        // says are playing. A cached stopped sound is NOT stopped again.
        for (std::size_t i = 0; i < sound::kManagedSlotCount; ++i) {
            const int id = manager_.sound_id_by_slot[i];
            if (!sound::is_sound_id_playing(
                    manager_, id, observed.playing)) {
                continue;
            }
            const auto mapped_index =
                static_cast<std::size_t>(manager_.mapped_slot(id));
            static_cast<void>(sound::stop_slot_metadata(manager_, i));
            observed.playing[mapped_index] = false;
            frame.operations.push_back({
                SoundEffectKind::StopRewindManagedSlot,
                static_cast<int>(i)
            });
        }
        break;

    case AudioOperation::StartLoadingSting:
        frame.operations.push_back({SoundEffectKind::LoopLoadingSting, -1, -1,
                                    "Data/sound/sting_1_out.wav"});
        break;
    case AudioOperation::StopLoadingSting:
        frame.operations.push_back({SoundEffectKind::StopLoadingSting});
        break;

    case AudioOperation::RetailProfileIntroduction: {
        // 0042A572: PlayManagedSoundById(0x12E,0x5A,1) every frame; the
        // enable byte +0x7FA is cleared right after, so it plays once.
        play_managed(frame, observed, 0x12E, 0x5A, 1, false);
        manager_.sound_enabled[0x12E] = 0;
        mark_interruptible_by_id(0x12E);
        // 0042A59E: +0x7FB (ID 0x12F) gates the single follow-up, chosen
        // once 0x12E is no longer playing (after this frame's request).
        if (manager_.sound_enabled[0x12F] != 0 &&
            !sound::is_sound_id_playing(manager_, 0x12E, observed.playing)) {
            const int named = request.named_profiles;
            const int follow = named == 0 ? 0x12F : named < 5 ? 0x130 : named == 5 ? 0x134 : -1;
            if (follow >= 0) {
                play_managed(frame, observed, follow, 0x5A, 1, false);
                mark_interruptible_by_id(follow);
            }
            manager_.sound_enabled[0x12F] = 0;
            manager_.sound_enabled[0x130] = 0;
            manager_.sound_enabled[0x134] = 0;
        }
        break;
    }

    case AudioOperation::ManagedSoundId:
        static_cast<void>(play_managed(frame, observed, request.sound_id, request.priority,
                                       request.arbitration_class, request.input_interruptible));
        break;
    }
}

void AudioEffectPlanner::mark_interruptible_by_id(std::int32_t sound_id) noexcept {
    // Retail writes [manager + slot*4 + 0xD98] = 1 with the signed byte slot
    // from the reverse map. An unmapped ID (-1) therefore lands on +0xD94,
    // which is slot_state[79]; keep that exact store.
    const auto slot = manager_.mapped_slot(sound_id);
    if (slot >= 0 && slot < static_cast<int>(sound::kManagedSlotCount))
        manager_.input_interruptible[static_cast<std::size_t>(slot)] = 1;
    else if (slot == -1)
        manager_.slot_state[sound::kManagedSlotCount - 1] = 1;
}

bool AudioEffectPlanner::play_managed(AudioFramePlan& frame, ManagedSoundObservation& observed,
                                      std::int32_t sound_id, std::int32_t priority,
                                      std::int32_t arbitration_class, bool input_interruptible) {
        {
            const int id = sound_id;
            const auto filename = sound_file(id);
            if (filename.empty()) {
                frame.missing_catalog_sound_ids.push_back(id);
                return false;
            }
            sound::ManagedPlayEnvironment environment{};
            for (std::size_t i = 0; i < sound::kManagedSlotCount; ++i) {
                environment.group_exists[i] =
                    manager_.buffer_group_ptr32[i] != 0;
            }
            environment.group_is_playing = observed.playing;
            environment.acquired_group_load_succeeds =
                observed.next_managed_load_succeeds;

            const auto playing_before = environment.group_is_playing;
            const auto played = sound::play_managed_sound(
                manager_, environment, id, priority, arbitration_class);
            frame.managed_results.push_back(played);

            // Native PreparePlayAgainTransition marks the new 573 voice's
            // managed buffer slot +0xD98=1, so an input pulse can stop it.
            // Keep this out of the normal hover/feedback voice policy.
            if (input_interruptible && played.status != 0 &&
                played.slot >= 0 &&
                played.slot < static_cast<int>(sound::kManagedSlotCount)) {
                manager_.input_interruptible[
                    static_cast<std::size_t>(played.slot)] = 1;
            }

            for (std::size_t i = 0; i < played.preempted_count; ++i) {
                frame.operations.push_back({
                    SoundEffectKind::StopRewindManagedSlot,
                    played.preempted_slots[i]
                });
            }

            if (played.released_slot) {
                frame.operations.push_back({
                    SoundEffectKind::ReleaseManagedSlot,
                    *played.released_slot
                });
            }

            if (played.load_attempted && played.slot >= 0) {
                frame.operations.push_back({
                    SoundEffectKind::LoadManagedWav,
                    played.slot, id, filename
                });
            }

            // Each CSound_Play that finds the voice's one buffer already
            // playing makes CSound_GetFreeBuffer draw rand() (0040434B). A
            // freshly loaded buffer is idle for the first call only; a failed
            // load leaves no buffer and GetFreeBuffer returns before rand().
            if (random_ && played.slot >= 0 && played.low_level_play_calls > 0 &&
                !(played.load_attempted && !environment.acquired_group_load_succeeds)) {
                const bool fresh = played.load_attempted || played.released_slot.has_value();
                bool busy = !fresh && playing_before[static_cast<std::size_t>(played.slot)];
                for (int i = 0; i < played.low_level_play_calls; ++i) {
                    if (busy) (void)random_->next_rand();
                    busy = true;
                }
            }
            // The retail helper calls CSound::Play twice on new groups,
            // once when acquiring and once in PlayManagedSoundById.
            for (int i = 0; i < played.low_level_play_calls; ++i) {
                frame.operations.push_back({
                    SoundEffectKind::PlayManagedSlot, played.slot, id
                });
            }
            observed.playing = environment.group_is_playing;
        }
        return true;
}

AudioFramePlan AudioEffectPlanner::reap(
    const ManagedSoundObservation& observed,
    bool primary_input_pulse,
    bool secondary_input_pulse) {

    AudioFramePlan frame;
    const auto reaped = sound::reap_finished_slots(
        manager_, observed.playing,
        primary_input_pulse,
        secondary_input_pulse);

    for (std::size_t i = 0; i < reaped.stopped_count; ++i) {
        frame.operations.push_back({
            SoundEffectKind::StopRewindManagedSlot,
            reaped.stopped_slots[i]
        });
    }
    return frame;
}

} // namespace btb::full_game
