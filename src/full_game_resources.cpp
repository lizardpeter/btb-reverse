#include "btb/full_game_resources.hpp"

#include <utility>
#include <unordered_map>

namespace btb::full_game {
namespace {

bool needs_asset(SoundEffectKind kind) noexcept {
    switch (kind) {
    case SoundEffectKind::LoadManagedWav:
    case SoundEffectKind::StartBackingWav:
    case SoundEffectKind::EnsureActivityLoopWav:
    case SoundEffectKind::PlayDirectSample:
    case SoundEffectKind::PlayUiClick:
    case SoundEffectKind::LoopLoadingSting:
        return true;
    case SoundEffectKind::StopRewindManagedSlot:
    case SoundEffectKind::ReleaseManagedSlot:
    case SoundEffectKind::PlayManagedSlot:
    case SoundEffectKind::StopActivityLoopWav:
    case SoundEffectKind::StopBackingWav:
    case SoundEffectKind::StopLoadingSting:
        return false;
    }
    return false;
}

} // namespace

ResolvedGameEffects resolve_game_frame_assets(
    const OriginalAssetResolver& resolver,
    const std::vector<Draw>& draws,
    const AudioFramePlan& audio) {

    ResolvedGameEffects out;
    out.draws.reserve(draws.size());
    out.sound.reserve(audio.operations.size());

    // Each draw names a registered bitmap; its file is resolved once per run
    // and then found by id. Layer order is significant: never reorder.
    for (const auto& draw : draws) {
        auto source = resolver.resolve(draw.bitmap);
        if (!source.found()) {
            ++out.unresolved_draws;
        }
        out.draws.push_back({draw, std::move(source)});
    }

    // Managed buffer slot commands and backing-stop commands do not carry a
    // filename; trying to resolve them as files would be an integration bug.
    for (const auto& effect : audio.operations) {
        ResolvedSoundEffect resolved;
        resolved.original = effect;
        if (needs_asset(effect.kind)) {
            resolved.source = resolver.resolve(effect.filename);
            if (!resolved.source->found()) {
                ++out.unresolved_audio_assets;
            }
        }
        out.sound.push_back(std::move(resolved));
    }
    return out;
}

} // namespace btb::full_game
