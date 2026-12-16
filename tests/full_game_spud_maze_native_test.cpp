#include "btb/full_game_spud_maze.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#undef assert
#define assert(expr) do { if(!(expr)) { \
    std::fprintf(stderr,"native Spud Maze: %s at %s:%d\\n", \
        #expr,__FILE__,__LINE__);std::abort();} } while(false)
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

int main() {
    namespace fs=std::filesystem;
    namespace fg=btb::full_game;
    using btb::game_flow::State;
    const auto root=fs::temp_directory_path()/
        "btb_spud_maze_native_source_fixture";
    fs::remove_all(root);
    fs::create_directories(root/"loaddata");
    fs::create_directories(root/"Data/SubGameSpudMaze");
    // Metadata-only synthetic repair surfaces, no shipped artwork.
    for(int screen=0;screen<5;++screen){
        for(std::size_t i=0;i<btb::spud_maze_retail::kRepairCounts[std::size_t(screen)];++i){
            std::array<unsigned char,26> bmp{};bmp[0]='B';bmp[1]='M';
            bmp[14]=40;bmp[18]=2;bmp[22]=20;
            std::ofstream image(root/"Data/SubGameSpudMaze"/
                (std::to_string(screen+1)+"-"+std::to_string(i+1)+".bmp"),std::ios::binary);
            image.write(reinterpret_cast<const char*>(bmp.data()),bmp.size());
        }
    }
    {
        std::ofstream f(root/"loaddata"/"spudmaze_nodes.txt");
        f<<"WestScreen_NODE_NUM_X_Y_DIR_TYPE_LINKS\n"
         <<"start 2 76 386 7 0 4 -1 -1 -1\n"
         <<"upper 4 76 300 4 0 -1 -1 2 -1\n"
         <<"NEXT_2nd Screen\n"
         <<"middle 0 606 300 8 256 -1 -1 -1 -1\n"
         <<"NEXT_3rdScreen\n"
         <<"third 0 606 300 8 256 -1 -1 -1 -1\n"
         <<"NEXT_4thScreen\n"
         <<"fourth 0 606 300 8 256 -1 -1 -1 -1\n"
         <<"NEXT_LastRightScreen\n"
         <<"last 0 434 136 2 0 -1 -1 -1 -1\n"
         <<"END\n";
        for(int screen=0;screen<5;++screen)
            for(int location=0;location<4;++location)
                f<<100+location*20<<" "<<100+screen*25<<" 0 ";
        f<<"\n2.0\n1 1 2\n1 1 2\n500 400 300\n-1 1000 200\n6\n";
        constexpr int point_counts[]{8,5,4,6,9};
        for(int screen=0;screen<5;++screen)
            for(int index=0;index<point_counts[screen];++index)
                f<<(screen==0?76:100+index*25)<<" "
                 <<(screen==0?335:120+screen*30)<<"\n";
    }
    for(int difficulty=0;difficulty<3;++difficulty) {
        fg::GameRoot game;
        assert(game.select_profile(0));
        btb::retail::OriginalRetailRandom rng{7};
        btb::retail::OriginalRetailRandom reference{7};
        // 004207E0: counter=rand()&3, a spot is damaged when counter%{8,5,3}==0.
        int counter=reference.next_rand()&3,expected=0;
        for(int k=0;k<32;++k)expected+=(counter+k)%(difficulty==0?8:difficulty==1?5:3)==0;
        // ...then the Maze route-table picks: per group, distinct rand()&3.
        constexpr int groups[3][3]{{2,2,0},{3,3,2},{4,4,4}};
        for(const int count:groups[difficulty]) {
            int picked[4]{};
            for(int i=0;i<count;++i) {
                int value;
                bool repeat;
                do {
                    value=reference.next_rand()&3;
                    repeat=false;
                    for(int j=0;j<i;++j)repeat|=picked[j]==value;
                } while(repeat);
                picked[i]=value;
            }
        }
        auto driver=std::make_unique<fg::SpudMazeDriver>(root,difficulty,&rng);
        auto* live=driver.get();
        game.install(fg::ActivityId::SpudMaze,std::move(driver));
        game.set_outer_state(State::SpudMazeInit);
        auto step=game.advance({});
        assert(step.kind==fg::FrameKind::ActivityInitialized);
        assert(rng.state()==reference.state());
        assert(game.globals().dispatcher.current_state==
               static_cast<int>(State::SpudMazeRun));
        const auto& g=live->state();
        assert(live->loaded());
        assert(g.screen==0&&g.bob_node==2);
        assert(g.bob_x==76.f&&g.bob_y==375.f);   // node 2, y-11 at load
        assert(live->tables()->player_speed==4.f); // the loader forces 4.0
        assert(g.hammer_held==1);
        assert(live->tables()->spots[0][0].width==2&&live->tables()->spots[0][0].height==20);
        assert(g.remaining==expected&&g.total==expected);
        assert(g.timer==300);                     // 0x005109C8 before the first frame
        assert(g.budget==500-difficulty*100);
        // Easy's spawn delay is the file's -1: the Pilchard comes out at once.
        assert(g.pil_spawn==(difficulty==0?-1:difficulty==1?1000:200));
        step=game.advance({.elapsed_centiseconds=0});
        assert(step.kind==fg::FrameKind::ActivityUpdated);
        assert(!step.effects.fatal_error);
        assert(step.effects.draws[0].bitmap.name()=="Data\\SubGameSpudMaze\\screen1.bmp");
        bool drew_border=false,drew_spot=false,drew_bob=false;
        for(const auto& d:step.effects.draws) {
            drew_border|=d.bitmap.name()=="Data\\SubGameSpudMaze\\screenborder.bmp";
            drew_spot|=d.bitmap.name()=="Data\\SubGameSpudMaze\\1-1.bmp";
            if(d.bitmap.name()=="Data\\SubGameSpudMaze\\repair.bmp") {
                drew_bob=true;
                // Facing right with the hammer: row 0, column 30+frame.
                assert(d.source_rectangle&&d.source_rectangle->top==0&&
                       d.source_rectangle->bottom==0x53);
                assert(d.source_rectangle->left==30*0x53);
                assert(d.x==76-41&&d.y==375-94);
            }
        }
        assert(drew_border&&drew_bob);
        (void)drew_spot;
        assert(g.timer==500-difficulty*100);
        // The startup music and voice come after the Pilchard update.
        const auto& audio=step.effects.audio;
        std::size_t music=audio.size();
        for(std::size_t i=0;i<audio.size();++i)
            if(audio[i].operation==fg::AudioOperation::StartBackingTrack)music=i;
        assert(music+1<audio.size());
        assert(audio[music].source_asset=="Data/music/Skateboardfix.wav");
        assert(audio[music+1].sound_id==0x2B6&&audio[music+1].input_interruptible);
        if(difficulty==0) {
            // Phase 0 -> 1 on the first frame, 1 -> 2 (spawned) on the next.
            step=game.advance({.elapsed_centiseconds=1});
            assert(g.pil_phase==2&&g.pil_screen==0);
            bool hello=false;
            for(const auto& a:step.effects.audio)hello|=a.sound_id==0x2CE||a.sound_id==0x2CF;
            assert(hello);
        }
        // Out of time: Mr Bentley walks in, then 0x2C9, 0x2CA (repairs
        // left), then 0x2CC/0x2CD, then the play-again transition.
        std::vector<int> narration;
        bool bentley_drawn=false;
        // One second per frame: a jump of more than a second is treated as
        // a pause and added to the budget (0x00510D08).
        for(int tick=0;tick<40000;++tick) {
            step=game.advance({.elapsed_centiseconds=100+tick*100});
            assert(step.kind==fg::FrameKind::ActivityUpdated);
            for(const auto& a:step.effects.audio)
                if(a.operation==fg::AudioOperation::ManagedSoundId&&a.sound_id>=0x2C9&&a.sound_id<=0x2CD)
                    narration.push_back(a.sound_id);
            for(const auto& d:step.effects.draws)
                bentley_drawn|=d.bitmap.name()=="Data\\SubGameSpudMaze\\bentley.bmp";
            if(step.effects.save_and_unload)break;
        }
        assert(bentley_drawn);
        assert(narration.size()==3&&narration[0]==0x2C9&&narration[1]==0x2CA);
        assert(narration[2]==0x2CC||narration[2]==0x2CD);
        assert(step.effects.save_and_unload);
        assert(step.effects.progress_writes.empty());
        assert(game.globals().dispatcher.current_state==
               static_cast<int>(State::PlayAgainYesNoSetup));
        assert(!live->loaded());
        assert(game.globals().player_progress[0].get(btb::progress::Slot::SpudMaze)==0);
    }
    for(const bool windowed:{false,true}) {
        // A click next to a damaged spot with the hammer starts a repair:
        // 00422400 runs frames 9..14 five times (one step every four frames,
        // or every frame windowed) and only the last pass decrements 0x005144C8.
        fg::GameRoot game;
        assert(game.select_profile(1));
        auto driver=std::make_unique<fg::SpudMazeDriver>(root,0);
        auto* live=driver.get();
        game.install(fg::ActivityId::SpudMaze,std::move(driver));
        game.set_outer_state(State::SpudMazeInit);
        assert(game.advance({.original_windowed_display=windowed}).kind==fg::FrameKind::ActivityInitialized);
        const auto& g=live->state();
        (void)game.advance({.original_windowed_display=windowed});
        const int before=g.remaining;
        auto frame=game.advance({.click_pulse=true,.elapsed_centiseconds=1,.original_windowed_display=windowed});
        assert(g.repairing==1);
        bool repair_voice=false;
        for(const auto& a:frame.effects.audio)repair_voice|=a.sound_id>=0x2BE&&a.sound_id<=0x2C4;
        assert(repair_voice);
        int steps=0,last=g.bob_frame,frames=0;
        while(g.repairing) {
            assert(g.bob_frame>=9&&g.bob_frame<=14&&g.remaining==before);
            frame=game.advance({.elapsed_centiseconds=2+frames,.original_windowed_display=windowed});
            assert(frame.kind==fg::FrameKind::ActivityUpdated);
            if(g.bob_frame!=last){++steps;last=g.bob_frame;}
            assert(++frames<1000);
        }
        // 30 animation steps; the click frame's own step is not counted here.
        assert(steps>=28&&steps<=30);
        assert(g.remaining==before-1&&g.bob_frame==0);
        assert(frames<=(windowed?30:120));
        assert(frame.effects.progress_writes.empty());
    }
    fs::remove_all(root);
}
