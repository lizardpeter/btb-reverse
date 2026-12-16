#include "btb/full_game_maze.hpp"

#include <cstdio>
#include <cstdlib>
#undef assert
#define assert(expr) do { if(!(expr)) { \
    std::fprintf(stderr,"original Maze CTest: %s at %s:%d\\n", \
        #expr,__FILE__,__LINE__);std::abort();} } while(false)
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>

namespace {

namespace fs=std::filesystem;
namespace fg=btb::full_game;
using btb::game_flow::State;

// Synthetic fixtures in the original maze_nodes.txt grammar (node y is
// stored +11 and corrected at load). No retail map is copied here.
constexpr const char* kTables=R"(2.0
1 1 2
5 6 7
240 180 120
1500 1000 200
6
)";

const std::string kGraph=R"(header
west0 0 587 188 8 512 -1 -1 -1 -1
NEXT_MiddleScreen
middle0 0 40 182 2 128 -1 8 -1 -1
middle8 8 247 278 10 0 -1 9 -1 0
middle9 9 270 278 10 0 -1 15 -1 8
middle15 15 603 182 8 256 -1 -1 -1 9
NEXT_EastScreen
east0 0 40 180 2 512 -1 -1 -1 -1
END
)";

// A straight corridor: left screen <- middle -> right screen.
const std::string kCorridor=R"(header
west0 0 180 278 8 512 -1 -1 -1 1
west1 1 80 278 2 0 -1 0 -1 -1
NEXT_MiddleScreen
mid0 0 40 278 2 128 -1 8 -1 -1
mid8 8 247 278 10 0 -1 15 -1 0
mid15 15 600 278 8 256 -1 -1 -1 8
NEXT_EastScreen
east0 0 40 278 2 512 -1 1 -1 -1
east1 1 150 278 8 0 -1 -1 -1 0
END
80 267 1 80 267 1 80 267 1 80 267 1
247 267 8 247 267 8 247 267 8 247 267 8
150 267 1 150 267 1 150 267 1 150 267 1
)";

void write_fixture(const fs::path& root,const std::string& graph,const std::string& spots) {
    std::ofstream(root/"loaddata"/"maze_nodes.txt")<<graph<<spots<<kTables;
}

// 0041A730's box placement: per screen, distinct rand()&3 spot indices.
int pick_boxes(btb::retail::OriginalRetailRandom& r,int difficulty) {
    constexpr int per_screen[3][3]{{1,2,1},{3,3,2},{4,4,4}};
    int total=0;
    for(const int count:per_screen[difficulty]) {
        int picked[4]{};
        for(int i=0;i<count;++i) {
            int value;
            bool repeat;
            do {
                value=r.next_rand()&3;
                repeat=false;
                for(int k=0;k<i;++k)repeat|=picked[k]==value;
            } while(repeat);
            picked[i]=value;
        }
        total+=count;
    }
    return total;
}

bool has_sound(const fg::ActivityFrameOutput& out,int id) {
    for(const auto& a:out.audio)
        if(a.operation==fg::AudioOperation::ManagedSoundId&&a.sound_id==id)return true;
    return false;
}

std::array<bool,3> intro_playing(bool playing) { return {playing,playing,playing}; }

} // namespace

int main() {
    const auto root=fs::temp_directory_path()/"btb_retail_maze_native_fixture";
    fs::remove_all(root);
    fs::create_directories(root/"loaddata");
    const std::string spots=
        "87 67 0 548 67 0 66 320 0 568 320 0\n"
        "89 98 8 549 98 9 60 314 8 563 314 9\n"
        "526 69 0 89 323 0 392 249 0 546 323 0\n";
    write_fixture(root,kGraph,spots);

    // ---- InitializeMazeActivity (0041A730) for each difficulty.
    for(int difficulty=0;difficulty<3;++difficulty) {
        fg::GameRoot game;
        assert(game.select_profile(1));
        btb::retail::OriginalRetailRandom rng{0x12345u},reference{0x12345u};
        const int total=pick_boxes(reference,difficulty);
        auto driver=std::make_unique<fg::MazeDriver>(root,difficulty,&rng);
        auto* maze=driver.get();
        game.install(fg::ActivityId::Maze,std::move(driver));
        game.set_outer_state(State::MazeInit);
        assert(game.advance({}).kind==fg::FrameKind::ActivityInitialized);
        assert(rng.state()==reference.state());
        assert(game.globals().dispatcher.current_state==static_cast<int>(State::MazeRun));
        const auto& g=maze->state();
        assert(g.screen==1&&g.node==8);
        assert(g.x==247.0f&&g.y==267.0f);       // 0x43770000 / 0x43858000
        assert(g.remaining==total&&total==4*(difficulty+1));
        assert(g.budget==240-difficulty*60&&g.timer==300);
        assert(g.spud_phase==0&&g.spud_screen==1);
        assert(g.spud_spawn==(difficulty==0?1500:difficulty==1?1000:200));
        // LoadMazeData keeps the file's speed (only the Spud Maze forces 4.0).
        assert(maze->tables()->player_speed==2.0f);
        constexpr int per_screen[3][3]{{1,2,1},{3,3,2},{4,4,4}};
        for(int s=0;s<3;++s) {
            int used=0;
            for(int i=0;i<4;++i) {
                const auto& slot=g.slots[std::size_t(s)][std::size_t(i)];
                if(slot.location<0)continue;
                ++used;
                assert(slot.status==1);
                for(int k=0;k<i;++k)assert(g.slots[std::size_t(s)][std::size_t(k)].location!=slot.location);
            }
            assert(used==per_screen[difficulty][s]);
        }
    }

    // ---- The first frames: intro gate, keyboard and mouse input, timeout.
    {
        fg::GameRoot game;
        assert(game.select_profile(1));
        auto driver=std::make_unique<fg::MazeDriver>(root,0);
        auto* maze=driver.get();
        game.install(fg::ActivityId::Maze,std::move(driver));
        game.set_outer_state(State::MazeInit);
        assert(game.advance({}).kind==fg::FrameKind::ActivityInitialized);
        const auto& g=maze->state();
        auto frame=game.advance({.elapsed_centiseconds=100});
        assert(frame.kind==fg::FrameKind::ActivityUpdated);
        const auto& d=frame.effects.draws;
        assert(d[0].bitmap.name()=="Data\\SubGameMaze\\MID_MAZE.bmp"&&!d[0].color_keyed);
        assert(d[1].bitmap.name()=="Data\\SubGameMaze\\box.bmp"&&d[1].color_keyed);
        assert(d[2].bitmap.name()=="Data\\SubGameMaze\\box.bmp");
        assert(d[3].bitmap.name()=="Data\\SubGameMaze\\player.bmp");
        assert(d[3].x==182&&d[3].y==203);       // ftol(x-65), ftol(y-64)
        assert(d[4].bitmap.name()=="Data\\SubGameSpudMaze\\timer.bmp");
        // Engine loop every frame, then music 5, StopAll and the intro voice.
        std::size_t loop=99,music=99,stop=99,voice=99;
        const auto& audio=frame.effects.audio;
        for(std::size_t i=0;i<audio.size();++i) {
            if(audio[i].operation==fg::AudioOperation::EnsureActivityLoop) {
                assert(audio[i].source_asset=="Data/SubGameMaze/lofty engine.wav");
                loop=i;
            }
            if(audio[i].operation==fg::AudioOperation::StartBackingTrack) {
                assert(audio[i].source_asset=="Data/music/maze.wav");
                music=i;
            }
            if(audio[i].operation==fg::AudioOperation::StopManagedSounds)stop=i;
            if(audio[i].operation==fg::AudioOperation::ManagedSoundId) {
                assert(audio[i].sound_id==0x49&&audio[i].input_interruptible);
                voice=i;
            }
        }
        assert(loop<music&&music<stop&&stop<voice&&voice<audio.size());
        // Movement waits for the difficulty's own intro voice (0x49+d).
        frame=game.advance({.elapsed_centiseconds=200,.directional_input_bits=0x02,
                            .maze_intro_voice_playing=intro_playing(true)});
        assert(g.x==247.0f&&g.intro==1);
        frame=game.advance({.managed_sound_playing=true,.elapsed_centiseconds=300,
                            .maze_intro_voice_playing=std::array<bool,3>{false,true,true}});
        assert(g.x==247.0f&&g.intro==0);
        frame=game.advance({.elapsed_centiseconds=310,.directional_input_bits=0x02});
        assert(g.x==249.0f&&g.facing==1);
        assert(frame.effects.draws[3].x==184);
        // 0041AF60: moving the cursor in keyboard mode only switches the
        // mode; the mouse path then needs three stable debounced samples.
        frame=game.advance({.pointer_x=450,.pointer_y=267,.elapsed_centiseconds=320});
        assert(g.x==249.0f&&g.mouse_mode==1);
        for(int pass=0;pass<2;++pass) {
            frame=game.advance({.pointer_x=450,.pointer_y=267,.elapsed_centiseconds=330+pass*10});
            assert(g.x==249.0f);
        }
        frame=game.advance({.pointer_x=450,.pointer_y=267,.elapsed_centiseconds=350});
        assert(g.x==251.0f);
        // A key in mouse mode writes keyboard mode but this frame still steers by mouse.
        frame=game.advance({.pointer_x=450,.pointer_y=267,.elapsed_centiseconds=360,
                            .directional_input_bits=0x02});
        assert(g.mouse_mode==0&&g.x==253.0f);
        // Out of time, one second per frame (a longer jump is a pause and
        // is added to the budget). 0x53 while the clock reads 15, then
        // 0x56, which must drain before the play-again transition.
        bool hurry=false,timeout=false;
        int t=360;
        while(!timeout) {
            t+=100;
            frame=game.advance({.elapsed_centiseconds=t});
            hurry|=has_sound(frame.effects,0x53);
            timeout=has_sound(frame.effects,0x56);
            assert(!frame.effects.save_and_unload&&t<40000);
        }
        assert(hurry&&g.timer<0);
        frame=game.advance({.managed_sound_playing=true,.elapsed_centiseconds=t+10});
        assert(!frame.effects.save_and_unload);
        frame=game.advance({.elapsed_centiseconds=t+20});
        assert(!frame.effects.save_and_unload);
        frame=game.advance({.elapsed_centiseconds=t+30});
        assert(frame.effects.save_and_unload);
        assert(frame.effects.progress_writes.empty());
        assert(game.globals().dispatcher.current_state==static_cast<int>(State::PlayAgainYesNoSetup));
        assert(!maze->loaded());
    }

    // ---- Loading boxes: every box in range is taken in the same frame,
    // Bob is held for the loading animation, then voice 0x4D.
    {
        write_fixture(root,kGraph,
            "87 67 0 548 67 0 66 320 0 568 320 0\n"
            "247 267 8 247 267 9 247 267 8 247 267 9\n"
            "526 69 0 89 323 0 392 249 0 546 323 0\n");
        fg::GameRoot game;
        assert(game.select_profile(1));
        auto driver=std::make_unique<fg::MazeDriver>(root,0);
        auto* maze=driver.get();
        game.install(fg::ActivityId::Maze,std::move(driver));
        game.set_outer_state(State::MazeInit);
        assert(game.advance({}).kind==fg::FrameKind::ActivityInitialized);
        const auto& g=maze->state();
        (void)game.advance({.elapsed_centiseconds=100});
        (void)game.advance({.elapsed_centiseconds=110});   // intro voice over
        assert(g.intro==0&&g.remaining==4);
        auto frame=game.advance({.elapsed_centiseconds=120});
        assert(g.remaining==2&&g.frozen==1);
        // The two intro frames ran the drive animation (the previous
        // position starts at 0, so Bob counts as moving): wait 0 -> 10 -> 9.
        // The pickup sets frame 3 and the draw only counts the wait down.
        assert(g.frame==3&&g.frame_wait==8);
        int held=0;
        while(!has_sound(frame.effects,0x4D)) {
            frame=game.advance({.elapsed_centiseconds=130+held,.directional_input_bits=0x02});
            assert(g.x==247.0f&&++held<200);
        }
        assert(held==8+4*20);                  // frame 4 after the wait, then 20 frames a tick
        assert(g.frozen==0&&g.frame==0&&g.collected_voices==1);
        assert(frame.effects.progress_writes.empty());
    }

    // ---- A whole Easy game across the three screens, then a replay with
    // the same data block: 0041A730 does not reset Bob's facing.
    {
        write_fixture(root,kCorridor,"");
        auto globals=std::make_shared<btb::retail_maze::SharedMazeGlobals>();
        fg::GameRoot game;
        assert(game.select_profile(0));
        auto driver=std::make_unique<fg::MazeDriver>(root,0,nullptr,globals);
        auto* maze=driver.get();
        game.install(fg::ActivityId::Maze,std::move(driver));
        game.set_outer_state(State::MazeInit);
        assert(game.advance({}).kind==fg::FrameKind::ActivityInitialized);
        const auto& g=maze->state();
        int t=100;
        auto tick=[&](std::uint8_t keys) {
            t+=1;
            auto f=game.advance({.elapsed_centiseconds=t,.directional_input_bits=keys});
            assert(f.kind==fg::FrameKind::ActivityUpdated&&!f.effects.fatal_error);
            return f;
        };
        tick(0);tick(0);tick(0);
        assert(g.remaining==2);                 // both middle boxes at the start
        while(g.frozen)tick(0);
        int slides=0;
        while(g.remaining==2) {
            const bool sliding=g.sliding!=0;
            auto f=tick(0x01);
            if(sliding&&g.sliding) {
                ++slides;
                for(const auto& d:f.effects.draws)
                    assert(d.bitmap.name()!="Data\\SubGameMaze\\player.bmp");
            }
            assert(t<5000);
        }
        assert(slides>1&&g.screen==0);
        while(g.frozen)tick(0);
        fg::GameFrame last;
        while(maze->loaded()) {
            last=tick(0x02);
            assert(t<20000);
        }
        assert(last.effects.save_and_unload);
        assert(game.globals().player_progress[0].get(btb::progress::Slot::Maze)==1);
        assert(game.globals().dispatcher.current_state==static_cast<int>(State::PlayAgainYesNoSetup));
        assert(globals->facing==1&&globals->screen==2);

        // A second driver sharing the block (as the Maze and Spud Maze do).
        fg::GameRoot again;
        assert(again.select_profile(0));
        globals->facing=3;
        auto replay=std::make_unique<fg::MazeDriver>(root,0,nullptr,globals);
        auto* second=replay.get();
        again.install(fg::ActivityId::Maze,std::move(replay));
        again.set_outer_state(State::MazeInit);
        assert(again.advance({}).kind==fg::FrameKind::ActivityInitialized);
        assert(second->state().facing==3&&second->state().screen==1);
        const auto first=again.advance({.elapsed_centiseconds=100});
        for(const auto& d:first.effects.draws)
            if(d.bitmap.name()=="Data\\SubGameMaze\\player.bmp")
                assert(d.source_rectangle&&d.source_rectangle->top==3*128);
    }
    fs::remove_all(root);
}
