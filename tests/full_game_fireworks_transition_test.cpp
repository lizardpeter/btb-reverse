#include "btb/full_game_fireworks.hpp"

#include <array>
#include <cassert>
#include <filesystem>
#include <fstream>
#include <string>

namespace fs=std::filesystem;
namespace fg=btb::full_game;
namespace fw=btb::fireworks;

static void write_source_geometry(const fs::path& original) {
    fs::create_directories(original/"graph");
    std::ofstream cells(original/"graph"/"fireworks.txt");
    std::ofstream palette(original/"graph"/"fireworkboxes.txt");
    for(int i=0;i<18;++i) {
        const int x=100+i*10,y=20+i;
        cells<<x<<' '<<y<<'\n'
             <<x+30<<' '<<y<<'\n'
             <<x+30<<' '<<y+60<<'\n'
             <<x<<' '<<y+60<<"\n\n";
    }
    for(int i=0;i<12;++i) {
        const int x=40+i*5,y=300;
        palette<<x<<' '<<y<<'\n'
               <<x+50<<' '<<y<<'\n'
               <<x+50<<' '<<y+90<<'\n'
               <<x<<' '<<y+90<<"\n\n";
    }
}

int main() {
    const auto root=fs::temp_directory_path()/
        "btb_native_fireworks_real_movie_transition_test";
    fs::remove_all(root);
    const auto original=root/"Data"/"SubGameFirework";
    write_source_geometry(original);
    const auto save=root/"BTB-Saves";
    int opens=0;
    int closes=0;
    fs::path observed_movie;
    fg::FireworksDriver activity(original,save,
        [&](const fs::path& movie,std::string& error) {
            ++opens;
            observed_movie=movie;
            error.clear();
            return true;
        },
        [&]() {++closes;});
    std::string error;
    assert(activity.initialize(2,error));
    assert(activity.editor().internal_state==fw::InternalState::Editor);

    // Authored Play control 27 enters state 14 with managed sound 880.
    const auto clicked=activity.advance({
        .pointer_x=320,.pointer_y=440,.click_pulse=true});
    assert(!clicked.fatal_error);
    assert(activity.editor().internal_state==
           fw::InternalState::PreShowMovieSetup);
    bool played_voice=false;
    for(const auto& sound:clicked.audio)
        if(sound.operation==fg::AudioOperation::ManagedSoundId &&
           sound.sound_id==880)played_voice=true;
    assert(played_voice);
    assert(clicked.audio[0].operation==fg::AudioOperation::StartBackingTrack);
    assert(clicked.audio[0].source_asset=="Data/music/grandopening.wav");
    assert(clicked.audio[2].sound_id==861&&clicked.audio[2].input_interruptible);

    // Original 0x00413F10 state 14 waits WHILE sound 880 is playing.
    // The Bink opens only after its actual DirectSound status goes idle.
    const auto waiting=activity.advance({
        .pointer_x=320,.pointer_y=440,.managed_sound_playing=true});
    assert(!waiting.fatal_error);
    assert(!waiting.draws.empty());
    assert(opens==0);

    const auto wendy=activity.advance({.managed_sound_playing=false});
    assert(!wendy.fatal_error&&opens==0&&wendy.audio.size()==1);
    assert(wendy.audio[0].sound_id==898&&wendy.audio[0].input_interruptible);
    const auto started=activity.advance({
        .pointer_x=320,.pointer_y=440,.managed_sound_playing=false});
    assert(!started.fatal_error);
    assert(opens==1);
    assert(started.audio.back().operation==fg::AudioOperation::StopBackingTrack);
    assert(observed_movie==root/"Data"/"movies"/"fireworkcomplete.bik");
    assert(activity.editor().internal_state==
           fw::InternalState::PreShowMoviePlayback);

    // Original decoded pixel surface is preserved for presentation while
    // Bink reports no real EOS, not erased by empty editor drawing.
    const auto playback=activity.advance({});
    assert(!playback.fatal_error);
    assert(playback.retain_original_global_movie_pixels);
    assert(playback.draws.empty());
    assert(opens==1);

    const auto finished=activity.advance({
        .original_global_movie_finished=true});
    assert(!finished.fatal_error);
    assert(!finished.retain_original_global_movie_pixels);
    assert(activity.editor().internal_state==fw::InternalState::ShowSetup);
    assert(finished.audio.size()==2);
    assert(finished.audio[0].operation==
           fg::AudioOperation::StopManagedSounds);
    assert(finished.audio[1].sound_id==142);
    assert(finished.audio[1].priority==90);
    assert(finished.audio[1].arbitration_class==1);
    assert(finished.audio[1].input_interruptible);

    // The unhosted 23-movie bank still fails closed; never claim that the
    // authored show or certificate actually finished.
    const auto missing_bank=activity.advance({});
    assert(missing_bank.fatal_error);
    assert(!missing_bank.save_and_unload);
    assert(missing_bank.progress_writes.empty());
    assert(activity.unload(error));
    assert(closes==0); // already BinkClosed by real decoder EOS
    assert(fs::is_regular_file(save/"firedata3.txt"));
    assert(fs::file_size(save/"firedata3.txt")==72);

    // Mid-movie exit must cancel the original handle, rather than leak
    // its frame service into the next activity or menus.
    fg::FireworksDriver cancelled(original,save,
        [&](const fs::path&,std::string& e) {
            e.clear();return true;
        },
        [&]() {++closes;});
    assert(cancelled.initialize(1,error));
    assert(!cancelled.advance({
        .pointer_x=320,.pointer_y=440,.click_pulse=true}).fatal_error);
    assert(!cancelled.advance({.managed_sound_playing=false}).fatal_error); // Wendy intro
    assert(!cancelled.advance({.managed_sound_playing=false}).fatal_error); // real voice idle
    assert(cancelled.editor().internal_state==
           fw::InternalState::PreShowMoviePlayback);
    assert(cancelled.unload(error));
    assert(closes==1);
    assert(cancelled.unload(error)); // safe idempotent teardown
    assert(closes==1);

    // State 8 opens all 23 source movies through their own decoder bank
    // after the actual pre-show reaches EOS, then enters source state 9.
    int bank_opens=0,bank_closes=0;
    fs::path original_bank_source;
    fg::FireworksDriver ready_bank(original,save,
        [&](const fs::path&,std::string& e) {e.clear();return true;},
        [&]() {},
        [&](const fs::path& source,std::string& e) {
            original_bank_source=source;
            ++bank_opens;
            e.clear();return true;
        },
        [&]() {++bank_closes;});
    assert(ready_bank.initialize(0,error));
    assert(!ready_bank.advance({
        .pointer_x=320,.pointer_y=440,.click_pulse=true}).fatal_error);
    assert(!ready_bank.advance({.managed_sound_playing=false}).fatal_error); // Wendy intro
    assert(!ready_bank.advance({.managed_sound_playing=false}).fatal_error); // real voice idle
    assert(!ready_bank.advance({
        .original_global_movie_finished=true}).fatal_error);
    assert(ready_bank.editor().internal_state==fw::InternalState::ShowSetup);
    const auto opening=ready_bank.advance({});
    assert(!opening.fatal_error);
    assert(opening.audio.size()==2);
    assert(opening.audio[0].operation==fg::AudioOperation::StopManagedSounds);
    assert(opening.audio[1].operation==fg::AudioOperation::StartBackingTrack);
    assert(opening.audio[1].source_asset=="Exe/tune.wav");
    assert(bank_opens==1);
    assert(original_bank_source==original);
    assert(ready_bank.editor().internal_state==fw::InternalState::ShowPlayback);
    const auto still_unsupported=ready_bank.advance({});
    assert(still_unsupported.fatal_error);
    assert(!still_unsupported.save_and_unload);
    assert(ready_bank.unload(error));
    assert(bank_closes==1);
    assert(ready_bank.unload(error));
    assert(bank_closes==1);

    // Full GameRoot production driver now runs source state 9 instead of
    // failing right after the bank opens. The fixture callback observes
    // physical decoder input and returns native show output, not fake time.
    int source_show_calls=0,source_bank_close=0;
    int observed_elapsed=-1;
    std::array<fg::Rect,191> brown_font{};
    brown_font[0]={0,0,10,18};
    brown_font[1]={20,0,40,18};
    fg::FireworksDriver shows(original,save,
        [&](const fs::path&,std::string& e) {e.clear();return true;},
        [&]() {},
        [&](const fs::path&,std::string& e) {e.clear();return true;},
        [&]() {++source_bank_close;},
        [&](const fw::Sequence&,fw::RetailShowRuntime&,
            fw::ShowFrameInput in,fw::ShowFrameOutput& result,
            std::string& error)->bool {
            ++source_show_calls;
            observed_elapsed=in.elapsed_ticks;
            assert(in.random_chance_roll_0_to_9==-1);
            if(source_show_calls==2)
                assert(in.crowd_end_sound_playing);
            result={};
            if(source_show_calls==1) {
                result.stop_all_before_sound=true;
                result.sound_id=fw::kCrowdEndSoundId;
                result.sound_priority=50;
                result.sound_arbitration_class=1;
            } else if(source_show_calls==3) {
                result.enter_certificate=true;
            }
            error.clear();return true;
        },
        nullptr,
        [&](int player,btb::profiles::ProfileInfo& profile,
            std::span<const fg::Rect>& font,std::string& error)->bool {
            assert(player==0);
            profile.name_length=2;
            profile.badge_index=4;
            profile.name_glyph_codes[0]=0;
            profile.name_glyph_codes[1]=1;
            font=brown_font;
            error.clear();return true;
        });
    assert(shows.initialize(0,error));
    assert(!shows.advance({
        .pointer_x=320,.pointer_y=440,.click_pulse=true}).fatal_error);
    assert(!shows.advance({.managed_sound_playing=false}).fatal_error); // Wendy intro
    assert(!shows.advance({.managed_sound_playing=false}).fatal_error); // real voice idle
    assert(!shows.advance({
        .original_global_movie_finished=true}).fatal_error);
    assert(!shows.advance({.elapsed_centiseconds=440}).fatal_error);
    const auto playing=shows.advance({.elapsed_centiseconds=455});
    assert(!playing.fatal_error);
    assert(source_show_calls==1);
    assert(observed_elapsed==15);
    assert(playing.audio.size()==2);
    assert(playing.audio[0].operation==fg::AudioOperation::StopManagedSounds);
    assert(playing.audio[1].sound_id==fw::kCrowdEndSoundId);
    assert(shows.editor().internal_state==fw::InternalState::ShowPlayback);
    assert(shows.shared_back_available()&&shows.shared_back_starts_replay());
    assert(playing.draws.back().bitmap.name()=="Data/SubGameFirework/minimised.bmp");
    assert(playing.draws.back().color_keyed&&playing.draws.back().after_activity_movie);
    assert(!shows.advance({
        .managed_sound_playing=true,.elapsed_centiseconds=461,
        .fireworks_crowd_end_sound_playing=true}).fatal_error);
    assert(source_show_calls==2);
    assert(observed_elapsed==21);
    const auto finale=shows.advance({.elapsed_centiseconds=500});
    assert(!finale.fatal_error);
    assert(source_show_calls==3);
    assert(finale.audio.back().operation==fg::AudioOperation::StopBackingTrack);
    assert(shows.editor().internal_state==fw::InternalState::Certificate);
    const auto certificate=shows.advance({
        .pointer_x=320,.pointer_y=440});
    assert(!certificate.fatal_error);
    assert(certificate.draws.size()==5);
    assert(certificate.draws[0].bitmap.name()==
           "Data/SubGameFirework/certificate.bmp");
    assert(certificate.draws[1].bitmap.name()==
           "Data/ui/enter name boxed font.bmp");
    assert(certificate.draws[1].x==476);
    assert(certificate.draws[3].bitmap.name()==
           "Data/ui/fonttools.bmp");
    assert(certificate.draws[4].bitmap.name()==
           "Data/SubGameFirework/certprint.bmp");
    assert(certificate.audio.size()==1);
    assert(certificate.audio[0].sound_id==143);
    const auto hovered_again=shows.advance({
        .pointer_x=320,.pointer_y=440});
    assert(!hovered_again.fatal_error);
    assert(hovered_again.audio.empty());
    const auto printing=shows.advance({
        .pointer_x=320,.pointer_y=440,.click_pulse=true});
    assert(!printing.fatal_error);
    assert(printing.request_original_frame_print);
    assert(printing.draws.back().bitmap.name()==
           "Data/ui/printbar.bmp");
    assert(printing.draws.back().x==0);
    assert(printing.draws.back().y==0);
    assert(printing.audio.size()==1);
    assert(printing.audio[0].operation==
           fg::AudioOperation::StopManagedSounds);
    assert(!printing.save_and_unload);
    assert(printing.progress_writes.empty());
    assert(shows.editor().internal_state==fw::InternalState::Certificate);
    assert(shows.shared_back_available()&&shows.shared_back_starts_replay());
    fg::ActivityFrameOutput edit{};
    assert(shows.resume_fireworks_replay(false,edit,error));
    assert(shows.editor().internal_state==fw::InternalState::Editor);
    assert(source_bank_close==1&&shows.initialized());
    assert(edit.audio.size()==1&&edit.audio[0].source_asset=="Data/music/grandopening.wav");
    assert(shows.unload(error));
    assert(source_bank_close==1);

    // Missing Bink provider cannot silently complete or advance state 14.
    fg::FireworksDriver absent(original,save);
    assert(absent.initialize(1,error));
    const auto play=absent.advance({
        .pointer_x=320,.pointer_y=440,.click_pulse=true});
    assert(!play.fatal_error);
    assert(!absent.advance({.managed_sound_playing=false}).fatal_error); // second intro voice
    const auto rejected=absent.advance({.managed_sound_playing=false});
    assert(rejected.fatal_error);
    assert(absent.editor().internal_state==
           fw::InternalState::PreShowMovieSetup);
    assert(absent.unload(error));
    fs::remove_all(root);
}
