#include "btb/full_game_golf.hpp"

#include <cassert>
#include <cstdio>
#include <cstdlib>
#undef assert
#define assert(expr) do { if(!(expr)) { \
    std::fprintf(stderr,"native Golf test failed: %s at %s:%d\\n", \
        #expr,__FILE__,__LINE__);std::abort();} } while(false)
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>

int main() {
    using namespace btb::full_game;
    namespace fs = std::filesystem;

    const auto root = fs::temp_directory_path() /
                      "btb_golf_full_game_source_test";
    fs::remove_all(root);
    fs::create_directories(root);
    {
        std::ofstream file(root / "golfdata.txt");
        file << R"(98 195
data\subgamegolf\golfsprite_8bit.bmp
45
159 184
16
91 140
330 178
data\subgamegolf\flag.bmp
99 160
22 143
15
3
230 15
data\subgamegolf\windmill.bmp
129 164
62 151
15
3
429 31
data\subgamegolf\clown.bmp
103 129
33 117
15
3
data\subgamegolf\wendy.bmp
20 105
88 130
100
data\subgamegolf\spud.bmp
92 20
97 100
100
data\subgamegolf\wendy.bmp
53 54
85 118
100
5 4 3
2 4 6
10 10
1
105 247
// Comments)";
    }

    // ---- InitializeGolfActivity (004145F0) and the first frame.
    GameRoot game;
    assert(game.select_profile(0));
    auto golf = std::make_unique<GolfDriver>(root,1);
    GolfDriver* handle = golf.get();
    game.install(ActivityId::Golf, std::move(golf));
    game.set_outer_state(btb::game_flow::State::GolfInit);
    auto step = game.advance({});
    assert(step.kind == FrameKind::ActivityInitialized);
    assert(game.globals().dispatcher.current_state == 0x37);
    const auto& g = handle->state();
    assert(handle->loaded() && g.shots == 5 && g.aim == 60 && g.phase == 0);
    // The ball sits at Bob plus the file's offset less (2, 5).
    assert(g.ball_x == 187.0f && g.ball_y == 330.0f);
    assert(handle->tables()->bob_w == 133 && handle->tables()->bob_h == 174);

    step = game.advance({.pointer_x=196});
    assert(step.kind == FrameKind::ActivityUpdated);
    const auto& d = step.effects.draws;
    // golfbg, the ones digit, five toolbar balls, marker, shadow, ball,
    // Bob, two spectators and three course objects; all colour keyed.
    assert(d.size() == 16);
    for (const auto& draw : d) assert(draw.color_keyed);
    assert(d[0].bitmap.name() == "Data\\SubGameGolf\\golfbg.bmp");
    assert(d[1].bitmap.name() == "Data\\SubGameGolf\\golfnumbers.bmp");
    assert(d[1].x == 535 && d[1].y == 426);
    // 0x004437E8: the 0 cell is the last column, 31 px high.
    assert(d[1].source_rectangle->left == 135 && d[1].source_rectangle->right == 150);
    assert(d[1].source_rectangle->bottom == 31);
    assert(d[2].bitmap.name() == "Data\\SubGameGolf\\toolbar ball.bmp" && d[2].x == 373);
    assert(d[6].x == 453);
    assert(d[7].bitmap.name() == "Data\\SubGameGolf\\marker.bmp");
    assert(d[8].bitmap.name() == "Data\\SubGameGolf\\shadow.bmp" && d[8].x == 191 && d[8].y == 338);
    assert(d[9].bitmap.name() == "Data\\SubGameGolf\\golfballstop.bmp" && d[9].x == 187 && d[9].y == 330);
    assert(d[10].bitmap.name() == handle->tables()->bob_path);
    assert(d[10].source_rectangle->top == 14*174);   // aim 60: row 44 - 30
    assert(d[11].source_rectangle->left == 1);       // the first spectator's 1 px inset
    assert(d[13].bitmap.name() == "data\\subgamegolf\\flag.bmp");
    assert(d[15].bitmap.name() == "data\\subgamegolf\\clown.bmp");
    // The draw runs before the gameplay step: the aim follows the cursor now.
    assert(g.aim == 88 - 196/7);
    // Retail: each activity update first stops the loading sting.
    auto audio = step.effects.audio;
    assert(audio.front().operation == AudioOperation::StopLoadingSting);
    audio.erase(audio.begin());
    assert(audio.size() == 2);
    assert(audio[0].operation == AudioOperation::StartBackingTrack);
    assert(audio[0].source_asset == "Data/music/golf.wav");
    assert(audio[1].sound_id == 0x7B && audio[1].input_interruptible);
    // Only the flag animates while idle, one frame every four ticks.
    for (int i = 0; i < 3; ++i) step = game.advance({.pointer_x=196,.managed_sound_playing=true});
    assert(step.effects.draws[13].source_rectangle->left == 99);
    assert(step.effects.draws[14].source_rectangle->left == 0);
    for (const auto& a : step.effects.audio) assert(a.operation != AudioOperation::ManagedSoundId);
    // Once the bank drains: the second intro line, also interruptible.
    step = game.advance({.pointer_x=196});
    bool second = false;
    for (const auto& a : step.effects.audio) second |= a.sound_id == 0x65 && a.input_interruptible;
    assert(second && g.intro_stage == 2);

    // ---- Aiming (00415080 state 0): 88 - x/7, then one step by key.
    step = game.advance({.pointer_x=616});
    assert(g.aim == 0);
    step = game.advance({.pointer_x=616,.directional_input_bits=0x02});
    assert(g.aim == 0);
    step = game.advance({.pointer_x=350,.directional_input_bits=0x02});
    assert(g.aim == 37);
    step = game.advance({.pointer_x=0,.directional_input_bits=0x01});
    assert(g.aim == 88);

    // ---- Five shots. The power bar starts on the button-up edge and
    // locks on the next press; Bob's swing is 8 frames of 9 ticks.
    const int flight_before = g.flight_counter;
    for (int shot = 0; shot < 5; ++shot) {
        step = game.advance({.pointer_x=210,.pointer_release_pulse=true});
        assert(g.phase == 1 && g.aim == 58);
        if (shot == 0) {
            // Medium adds 4 a frame: after 31 frames the bar is drawn
            // for power 120, floor(120*257/1000) = 30 px at (83, 416).
            for (int charge = 0; charge < 31; ++charge) step = game.advance({});
            const auto& bar = step.effects.draws.back();
            assert(bar.bitmap.name() == "Data\\SubGameGolf\\powerbar.bmp");
            assert(bar.x == 83 && bar.y == 416);
            assert(bar.source_rectangle->right == 30 && bar.source_rectangle->bottom == 53);
        } else {
            for (int charge = 0; charge < 60 + shot * 20; ++charge) step = game.advance({});
        }
        step = game.advance({.click_pulse=true});
        assert(g.phase == 2);
        step = game.advance({});
        assert(g.phase == 99);
        int swing = 0;
        while (g.phase == 99) { step = game.advance({}); ++swing; }
        assert(swing == 72 && g.phase == 3);
        int flight = 0;
        while (g.phase == 3) { step = game.advance({}); assert(++flight < 2000); }
        assert(g.phase == 4);
        step = game.advance({});
        assert(g.phase == 5);
        step = game.advance({});
        int voice = -1;
        for (const auto& a : step.effects.audio)
            if (a.operation == AudioOperation::ManagedSoundId) voice = a.sound_id;
        assert(voice >= 0x66 && voice <= 0x87);
        assert(g.phase == 6);
        step = game.advance({.managed_sound_playing=true});
        assert(g.phase == 0 && g.shots == 4 - shot);
        assert(g.ball_x == 187.0f && g.ball_y == 330.0f);
        assert(step.effects.progress_writes.empty());
    }
    assert(g.flight_counter > flight_before);
    // No shots left: the screen stays up while the last voice plays.
    step = game.advance({.managed_sound_playing=true});
    assert(!step.effects.save_and_unload && !step.effects.draws.empty());
    step = game.advance({});
    // Every finished game sets Golf's completion (0x0051B5C8).
    assert(step.effects.save_and_unload);
    assert(step.replay_preparation && step.replay_preparation->voice_sound_id == 573);
    assert(step.effects.progress_writes.size() == 1);
    assert(step.effects.progress_writes[0].slot == btb::progress::Slot::Golf);
    assert(game.globals().player_progress[0].get(btb::progress::Slot::Golf) == 1);
    assert(game.globals().dispatcher.current_state == 0x3C);
    assert(game.globals().dispatcher.saved_state == 0x36);
    assert(game.globals().menu.replay_class == 1);
    assert(!handle->loaded());

    // ---- Replay at Hard: 0x3F writes 2 into 0x0051C284 and re-enters
    // 0x36. The flight counter 0x0050AF08 is never reset.
    const int counter = g.flight_counter;
    game.globals().menu.variant_selection_origin = btb::game_flow::State::PlayAgainDifficultyUpdate;
    game.globals().menu.source_variant = 2;
    game.set_outer_state(btb::game_flow::State::GolfInit);
    auto again = game.advance({});
    assert(again.kind == FrameKind::ActivityInitialized);
    assert(handle->loaded() && g.difficulty == 2 && g.shots == 5 && g.score == 0);
    assert(g.flight_counter == counter);
    std::string error;
    assert(game.unload_current(error));
    fs::remove_all(root);
}
