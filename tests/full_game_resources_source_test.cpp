#include "btb/full_game_resources.hpp"

#include <cassert>
#include <filesystem>
#include <fstream>
#include <vector>

int main() {
    using namespace btb::full_game;
    namespace fs = std::filesystem;

    const auto root = fs::temp_directory_path() /
                      "btb_full_game_resource_resolution";
    fs::remove_all(root);
    fs::create_directories(root / "Data" / "SubGameOpen");
    fs::create_directories(root / "Data" / "sound");
    std::ofstream(root / "Data" / "SubGameOpen" /
                  "music_01.bmp", std::ios::binary) << "bitmap";
    std::ofstream(root / "Data" / "sound" /
                  "MP_BOB_01.wav", std::ios::binary) << "RIFF";

    OriginalAssetResolver resolver(root);
    std::vector<Draw> draws{
        {BitmapRef::load("data\\subgameopen\\music_01.BMP"),0,0,std::nullopt,false},
        {BitmapRef::load("Data\\SubGameOpen\\missing.bmp"),42,30,
            Rect{0,0,16,16},true},
    };

    AudioFramePlan plan;
    plan.operations = {
        {SoundEffectKind::LoadManagedWav,0,510,
            "Data/sound/MP_BOB_01.wav"},
        {SoundEffectKind::PlayManagedSlot,0,510},
        {SoundEffectKind::StartBackingWav,-1,-1,
            "Data/SubGameOpen/missing.wav"},
        {SoundEffectKind::StopBackingWav},
    };

    const auto frame = resolve_game_frame_assets(
        resolver, draws, plan);
    assert(frame.draws.size() == 2);
    assert(frame.sound.size() == 4);
    assert(frame.unresolved_draws == 1);
    assert(frame.unresolved_audio_assets == 1);
    assert(!frame.ready_for_submission());
    assert(frame.draws[0].source.found());
    assert(frame.draws[1].original.color_keyed);
    assert(frame.draws[1].original.source_rectangle->right == 16);
    assert(frame.sound[0].source &&
           frame.sound[0].source->found());
    assert(!frame.sound[1].source);
    assert(frame.sound[2].source &&
           !frame.sound[2].source->found());
    assert(!frame.sound[3].source);
    fs::create_directories(root/"Data"/"SubGameMaze");
    std::ofstream(root/"Data"/"SubGameMaze"/"lofty engine.wav")<<"RIFF";
    AudioFramePlan loop;
    loop.operations={
        {SoundEffectKind::EnsureActivityLoopWav,-1,-1,"Data/SubGameMaze/lofty engine.wav"},
        {SoundEffectKind::StopActivityLoopWav}
    };
    const auto resolved=resolve_game_frame_assets(resolver,{},loop);
    assert(resolved.ready_for_submission());
    assert(resolved.sound[0].source&&resolved.sound[0].source->found());
    assert(!resolved.sound[1].source);
    fs::remove(root/"Data"/"SubGameMaze"/"lofty engine.wav");
    // A found file stays resolved for this resolver (no per-frame disk
    // lookups); a fresh resolver sees it is gone.
    assert(resolve_game_frame_assets(resolver,{},loop).ready_for_submission());
    assert(!resolve_game_frame_assets(OriginalAssetResolver(root),{},loop).ready_for_submission());
    // Repeated requests retain the same resolved source and draw order.
    const std::vector<Draw> repeated{
        {BitmapRef::load("Data/SubGameOpen/music_01.bmp"),7,8},
        {BitmapRef::load("Data/SubGameOpen/music_01.bmp"),17,18}
    };
    const auto repeated_frame=resolve_game_frame_assets(resolver,repeated,{});
    assert(repeated_frame.ready_for_submission());
    assert(repeated_frame.draws.size()==2);
    assert(repeated_frame.draws[0].source.absolute_path==
           repeated_frame.draws[1].source.absolute_path);
    assert(repeated_frame.draws[0].original.x==7);
    assert(repeated_frame.draws[1].original.x==17);
    fs::remove(root/"Data"/"SubGameOpen"/"music_01.bmp");
    const auto deleted_frame=resolve_game_frame_assets(OriginalAssetResolver(root),repeated,{});
    assert(deleted_frame.unresolved_draws==2);
    assert(!deleted_frame.ready_for_submission());
    fs::remove_all(root);
}
