#include "btb/full_game_profile_screen_native.hpp"

#include <array>
#include <cstdio>
#include <cstdlib>
#undef assert
#define assert(expr) do { if(!(expr)) { \
  std::fprintf(stderr,"retail profile selector: %s at %s:%d\\n", \
      #expr,__FILE__,__LINE__);std::abort();} } while(false)
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace {
namespace fs=std::filesystem;
using namespace btb::full_game;
using btb::game_flow::State;

void create_file(const fs::path& path) {
    fs::create_directories(path.parent_path());
    std::ofstream(path,std::ios::binary).put('x');
}
void create_font(const fs::path& path) {
    fs::create_directories(path.parent_path());
    std::ofstream file(path);
    for(int i=0;i<191;++i) {
        const int x=(i%20)*12,y=(i/20)*22;
        file<<x<<" "<<y<<" "<<x+8<<" "<<y+18<<"\n";
    }
}
fs::path setup_assets() {
    const auto root=fs::temp_directory_path()/
        "btb_profile_selector_retail_native_regression";
    fs::remove_all(root);
    create_font(root/"loaddata"/"fontdatabrown.txt");
    create_font(root/"loaddata"/"fontdatablue.txt");
    for(const auto name:{
        "name signs.bmp","enter name boxed font.bmp",
        "blue name boxed font.bmp","fonttools.bmp","enter name.bmp",
        "textcursor.bmp","deletegame.bmp",
        "helpred.bmp","backred.bmp","enternamedeletered.bmp"})
        create_file(root/"Data"/"ui"/name);
    return root;
}
bool drawn(const ActivityFrameOutput& output,std::string_view file) {
    for(const auto& layer:output.draws)
        if(layer.bitmap.name()==file)return true;
    return false;
}
std::unique_ptr<NativeProfileScreenAdapter> adapter(
    const fs::path& root) {
    auto value=std::make_unique<NativeProfileScreenAdapter>(
        root,root/"profiles");
    std::string error;
    assert(value->initialize(error));
    assert(value->blue_font_rectangles().size()==191);
    assert(value->badge_rectangles().size()==6);
    return value;
}
}

int main() {
    const auto root=setup_assets();
    {
        // Original profile action gates are per-sound ID. Playing an
        // unrelated hover/voice sample must not make every gate busy.
        auto screen=adapter(root);
        ActivityFrameOutput output;
        std::string error;
        ActivityFrameInput input{};
        input.managed_sound_playing=true;
        assert(screen->begin_frame(input,output,error));
        assert(screen->any_managed_playing());
        for(const int id:kProfileGateSoundIds)
            assert(!screen->sound_playing(id));
        assert(screen->end_frame(error));

        input.profile_sound_playing={false,true,false,false,true};
        assert(screen->begin_frame(input,output,error));
        assert(!screen->sound_playing(0x12f));
        assert(screen->sound_playing(0x130));
        assert(!screen->sound_playing(0x131));
        assert(!screen->sound_playing(0x136));
        assert(screen->sound_playing(0x137));
        assert(screen->end_frame(error));
    }
    {
        GameRoot game;
        game.globals().profile_metadata[2].name_length=1;
        game.globals().profile_metadata[2].badge_index=0;
        game.globals().profile_metadata[2].name_glyph_codes[0]=32;
        game.install_profile_screen(adapter(root));
        game.set_outer_state(State::PlayerProfileAndNameEntry);
        auto frame=game.advance({});
        assert(frame.kind==FrameKind::FrontEndUpdated);
        assert(drawn(frame.effects,"Data/ui/name signs.bmp"));
        assert(drawn(frame.effects,"Data/ui/enter name boxed font.bmp"));
        assert(drawn(frame.effects,"Data/ui/fonttools.bmp"));
        assert(!game.globals().active_profile);
        frame=game.advance({.pointer_x=280,.pointer_y=195,
                            .click_pulse=true});
        assert(frame.kind==FrameKind::FrontEndUpdated);
        assert(!frame.state_changed);
        assert(!game.globals().active_profile);
        frame=game.advance({});
        assert(frame.kind==FrameKind::FrontEndUpdated);
        assert(frame.state_changed);
        assert(game.globals().active_profile==2);
        assert(game.globals().dispatcher.current_state==
               static_cast<int>(State::ActivitySelectSetup));
        assert(game.globals().player_progress[2].values[0]==1);
        // Re-enter the same selector (no new driver) and choose every
        // other player. The previous state=4 cannot suppress transitions.
        for(int player:{4,0,1,3,2}){
            auto& p=game.globals().profile_metadata[static_cast<std::size_t>(player)];
            p.name_length=1;p.badge_index=player;p.name_glyph_codes[0]=32;
            game.set_outer_state(State::PlayerProfileAndNameEntry);
            const auto& rect=btb::profiles::kProfileHitRects[static_cast<std::size_t>(player)];
            frame=game.advance({.pointer_x=(rect.left+rect.right)/2,
                                .pointer_y=(rect.top+rect.bottom)/2,.click_pulse=true});
            assert(!frame.state_changed);
            frame=game.advance({});
            assert(frame.state_changed);
            assert(game.globals().active_profile==player);
            assert(game.globals().dispatcher.current_state==static_cast<int>(State::ActivitySelectSetup));
        }
    }
    {
        GameRoot game;
        game.install_profile_screen(adapter(root));
        game.set_outer_state(State::PlayerProfileAndNameEntry);
        auto frame=game.advance({.pointer_x=80,.pointer_y=175,
                                 .click_pulse=true});
        assert(frame.kind==FrameKind::FrontEndUpdated);
        assert(!game.globals().active_profile);
        frame=game.advance({});
        assert(frame.kind==FrameKind::FrontEndInitialized);
        frame=game.advance({});
        assert(frame.kind==FrameKind::FrontEndUpdated);
        assert(drawn(frame.effects,"Data/ui/enter name.bmp"));
        btb::full_game::ActivityFrameInput typed;
        typed.keyboard_state[0x1e]=0x80;
        typed.translated_character='A';
        frame=game.advance(typed);
        assert(frame.kind==FrameKind::FrontEndUpdated);
        frame=game.advance({});
        assert(drawn(frame.effects,
            "Data/ui/blue name boxed font.bmp"));
    }
    {
        // Real user scenario: the empty profile sign is clicked while its
        // unrelated 0x135 hover narration is still playing. The source gate
        // checks 0x12f/0x130/0x131 specifically and MUST open name entry.
        GameRoot game;
        game.install_profile_screen(adapter(root));
        game.set_outer_state(State::PlayerProfileAndNameEntry);
        auto frame=game.advance({.pointer_x=80,.pointer_y=175,
                                 .click_pulse=true,
                                 .managed_sound_playing=true});
        assert(frame.kind==FrameKind::FrontEndUpdated);
        frame=game.advance({.managed_sound_playing=true});
        assert(frame.kind==FrameKind::FrontEndInitialized);
        frame=game.advance({});
        assert(drawn(frame.effects,"Data/ui/enter name.bmp"));
    }
    // Exercise the complete five-sign -> name popup -> accept -> saved
    // playerinfo/playerN round trip for *every* slot. Prior regressions
    // stopped after typing a character and never accepted a new profile.
    for(int player=0;player<5;++player) {
        const auto save_dir=root/("create_player_"+std::to_string(player+1));
        GameRoot game;
        std::string error;
        assert(game.load_profile_files(save_dir,error));
        game.install_profile_screen(adapter(root));
        game.set_outer_state(State::PlayerProfileAndNameEntry);
        const auto& hit=btb::profiles::kProfileHitRects[
            static_cast<std::size_t>(player)];
        const int x=(hit.left+hit.right)/2;
        const int y=(hit.top+hit.bottom)/2;
        auto frame=game.advance({.pointer_x=x,.pointer_y=y,
                                  .click_pulse=true});
        assert(frame.kind==FrameKind::FrontEndUpdated);
        assert(!game.globals().active_profile);
        frame=game.advance({});
        assert(frame.kind==FrameKind::FrontEndInitialized);
        frame=game.advance({});
        assert(drawn(frame.effects,"Data/ui/enter name.bmp"));
        ActivityFrameInput typed{};
        typed.keyboard_state[0x1e]=0x80; // original physical DIK_A
        typed.translated_character='A'+player;
        frame=game.advance(typed);
        assert(frame.kind==FrameKind::FrontEndUpdated);
        frame=game.advance({}); // release the physical keyboard scan
        frame=game.advance({.pointer_x=315,.pointer_y=333,
                            .click_pulse=true}); // original Start rect
        assert(frame.kind==FrameKind::FrontEndUpdated);
        assert(!game.globals().active_profile);
        // Original accept voice completes before source state 0x41.
        frame=game.advance({});
        assert(frame.profile_saved);
        assert(frame.state_changed);
        assert(game.globals().active_profile==player);
        assert(game.globals().dispatcher.current_state==
               static_cast<int>(State::SceneSetMovieTransition));
        assert(game.globals().player_progress[
            static_cast<std::size_t>(player)].values[0]==1);
        GameRoot reopened;
        assert(reopened.load_profile_files(save_dir,error));
        const auto& restored=reopened.globals().profile_metadata[
            static_cast<std::size_t>(player)];
        assert(restored.name_length==1);
        assert(restored.name_glyph_codes[0]=='A'+player-0x21);
        assert(reopened.globals().player_progress[
            static_cast<std::size_t>(player)].values[0]==1);
        for(int other=0;other<5;++other)
            if(other!=player)
                assert(reopened.globals().profile_metadata[
                    static_cast<std::size_t>(other)].name_length==0);
    }
    {
        // Confirmed delete must be durable even if the user quits without
        // finishing another activity; original per-player data is truncated.
        GameRoot game;
        const auto profile_dir=root/"profiles";
        fs::create_directories(profile_dir);
        std::string error;
        assert(game.load_profile_files(profile_dir,error));
        game.globals().profile_metadata[1].name_length=1;
        game.globals().profile_metadata[1].badge_index=2;
        game.globals().profile_metadata[1].name_glyph_codes[0]=32;
        game.globals().player_progress[1].values[0]=1;
        assert(game.save_profile_files(profile_dir,error));
        for(const auto& file:btb::profiles::activity_files_for_profile(1))
            create_file(profile_dir/file);
        game.install_profile_screen(adapter(root));
        game.set_outer_state(State::PlayerProfileAndNameEntry);
        auto frame=game.advance({.pointer_x=310,.pointer_y=445,
                                 .click_pulse=true});
        assert(frame.kind==FrameKind::FrontEndUpdated);
        frame=game.advance({.pointer_x=130,.pointer_y=310,
                            .click_pulse=true});
        assert(frame.kind==FrameKind::FrontEndUpdated);
        assert(frame.effects.open_yes_no_confirmation);
        frame=game.advance({.confirmation_resolved=true,
                            .confirmation_yes=true});
        assert(frame.kind==FrameKind::FrontEndUpdated);
        assert(frame.profile_saved);
        for(const auto& file:btb::profiles::activity_files_for_profile(1))
            assert(fs::file_size(profile_dir/file)==0);
        GameRoot restarted;
        assert(restarted.load_profile_files(profile_dir,error));
        assert(restarted.globals().profile_metadata[1].name_length==0);
        assert(restarted.globals().profile_metadata[1].badge_index==-1);
    }
    // Original 004282C0 uses 00446F18 on the five-sign screen and
    // 00446F28 on the name popup; both enter the shared Help controller
    // without accidentally selecting, cancelling or accepting a profile.
    {
        GameRoot game;
        game.install_profile_screen(adapter(root));
        game.set_outer_state(State::PlayerProfileAndNameEntry);
        std::istringstream info("signs\n49 137 592 353 316\n-1 -1 -1 -1 -1\npopup\n194 188 451 237 312\n-1 -1 -1 -1 -1\nEND\n");
        std::string error;
        assert(game.configure_contextual_help(info,error));
        ActivityFrameInput input{};
        input.pointer_position_valid=true;input.pointer_x=30;input.pointer_y=440;
        input.pointer_release_pulse=true;
        auto frame=game.advance(input);
        assert(frame.effects.capture_original_help);
        assert(!game.globals().active_profile);
        input.pointer_release_pulse=false;input.pointer_x=200;input.pointer_y=200;
        frame=game.advance(input);
        assert(frame.dispatch.intercept==btb::game_flow::Intercept::ContextualHelp);
        assert(frame.effects.audio.back().sound_id==316);
        input.pointer_x=30;input.pointer_y=440;input.pointer_release_pulse=true;
        frame=game.advance(input);
        assert(frame.effects.original_help_background_count);
        assert(!frame.state_changed);
        // Let the original 50-frame Help exit delay expire.
        for(int i=0;i<50;++i)frame=game.advance({});
        frame=game.advance({.pointer_x=80,.pointer_y=175,.click_pulse=true});
        assert(frame.kind==FrameKind::FrontEndUpdated);
        frame=game.advance({});
        assert(frame.kind==FrameKind::FrontEndInitialized);
        input.pointer_x=110;input.pointer_y=330;input.pointer_release_pulse=true;
        frame=game.advance(input);
        assert(frame.effects.capture_original_help);
        assert(drawn(frame.effects,"Data/ui/enter name.bmp"));
        input.pointer_x=220;input.pointer_y=210;input.pointer_release_pulse=false;
        frame=game.advance(input);
        assert(frame.dispatch.intercept==btb::game_flow::Intercept::ContextualHelp);
        assert(frame.effects.audio.back().sound_id==312);
        input.pointer_x=110;input.pointer_y=330;input.pointer_release_pulse=true;
        frame=game.advance(input);
        assert(frame.effects.original_help_background_count);
        assert(!game.globals().active_profile);
        frame=game.advance({});
        assert(drawn(frame.effects,"Data/ui/enter name.bmp"));
    }
    {
        const auto missing=root/"loaddata"/"fontdatablue.txt";
        fs::remove(missing);
        NativeProfileScreenAdapter driver(root,root/"profiles");
        std::string error;
        assert(!driver.initialize(error));
        assert(error.find("original profile font")!=std::string::npos);
    }
    fs::remove_all(root);
}
