#include "btb/full_game_maze.hpp"

#include "btb/maze_data.hpp"

#include <array>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <stdexcept>

namespace btb::full_game {
namespace {

namespace mr = maze_retail;

std::string surface_name(mr::Surface surface,int index) {
    switch(surface) {
    case mr::Surface::Screen: {
        static constexpr const char* names[]{"LEFT_MAZE","MID_MAZE","RIGHT_MAZE"};
        return std::string("Data\\SubGameMaze\\")+names[index]+".bmp";
    }
    case mr::Surface::Player: return "Data\\SubGameMaze\\player.bmp";
    case mr::Surface::Spud: return "Data\\SubGameMaze\\spud.bmp";
    case mr::Surface::Box: return "Data\\SubGameMaze\\box.bmp";
    case mr::Surface::BoxGhost: return "Data\\SubGameMaze\\boxghost.bmp";
    case mr::Surface::SmallBox: return "Data\\SubGameMaze\\smallbox.bmp";
    case mr::Surface::Timer: return "Data\\SubGameSpudMaze\\timer.bmp";
    }
    return {};
}

// The maze's loaded surfaces (registered once, then by index).
BitmapRef surface_bitmap(mr::Surface s,int index) {
    static BitmapTable table;
    return table.get(static_cast<std::size_t>(s),static_cast<std::size_t>(index),
                     [&]{return surface_name(s,index);});
}

class FrameHost final : public mr::Host {
public:
    FrameHost(retail::OriginalRetailRandom& random,const ActivityFrameInput& input,
              ActivityFrameOutput& out,int difficulty)
        :random_(random),out_(out),immediate_(input.immediate_audio),
         any_(input.managed_sound_playing),now_ms_(std::int64_t(input.elapsed_centiseconds)*10) {
        if(input.maze_intro_voice_playing)
            intro_=(*input.maze_intro_voice_playing)[static_cast<std::size_t>(difficulty)];
        else
            intro_=input.managed_sound_playing;
        intro_id_=0x49+difficulty;
    }
    int rand() override { return random_.next_rand(); }
    void blt_fast(mr::Surface s,int index,int x,int y,
                  const std::optional<mr::Rect>& r,bool keyed) override {
        std::optional<Rect> source;
        if(r) {
            if(r->right<=r->left||r->bottom<=r->top)return;   // BltFast refuses it
            source=Rect{r->left,r->top,r->right,r->bottom};
        }
        out_.draws.push_back({surface_bitmap(s,index),x,y,source,keyed});
    }
    void blit_keyed_clipped(mr::Surface s,int x,int y,const std::optional<mr::Rect>& r) override {
        std::optional<Rect> source;
        if(r)source=Rect{r->left,r->top,r->right,r->bottom};
        out_.draws.push_back({surface_bitmap(s,0),x,y,source,true,Rect{0,0,640,480}});
    }
    void play(int id,int priority,int sound_class,bool interruptible) override {
        submit({AudioOperation::ManagedSoundId,{},id,priority,sound_class,interruptible});
        any_=true;
        if(id==intro_id_)intro_=true;
    }
    void stop_all() override {
        submit({AudioOperation::StopManagedSounds});
        any_=false;
        intro_=false;
    }
    bool any_playing() override { return any_; }
    bool id_playing(int id) override { return id==intro_id_&&intro_; }
    void ensure_engine_loop() override {
        // The original disc spells the filename with a literal space.
        submit({AudioOperation::EnsureActivityLoop,"Data/SubGameMaze/lofty engine.wav"});
    }
    void start_activity_music() override {
        submit({AudioOperation::StartBackingTrack,"Data/music/maze.wav"});
    }
    std::int64_t system_time_ms() override { return now_ms_; }

private:
    void submit(const Audio& request) {
        if(immediate_)immediate_->emit(request);
        else out_.audio.push_back(request);
    }
    retail::OriginalRetailRandom& random_;
    ActivityFrameOutput& out_;
    ImmediateAudio* immediate_{};
    bool any_{};
    bool intro_{};
    int intro_id_{};
    std::int64_t now_ms_{};
};

} // namespace

void MazeDriver::configure_menu_state(
    const RetailMenuState& menu) noexcept {
    if((menu.variant_selection_origin==
            game_flow::State::MazePregameUpdate ||
        menu.variant_selection_origin==
            game_flow::State::PlayAgainDifficultyUpdate) &&
       menu.source_variant>=0 && menu.source_variant<=2)
        difficulty_=menu.source_variant;
}

void MazeDriver::observe_init_input(const ActivityFrameInput& input) noexcept {
    init_input_=input;
}

bool MazeDriver::initialize(int player_index,std::string& error) {
    if(tables_) {
        error="original Maze activity already initialized";
        return false;
    }
    if(player_index<0||player_index>=static_cast<int>(progress::kPlayerCount) ||
       difficulty_<0||difficulty_>2) {
        error="invalid original Maze player or difficulty";
        return false;
    }
    std::ifstream file(install_root_/"loaddata"/"maze_nodes.txt",std::ios::binary);
    if(!file) {
        error="original loaddata/maze_nodes.txt is missing";
        return false;
    }
    try {
        const std::string source{std::istreambuf_iterator<char>{file},std::istreambuf_iterator<char>{}};
        const auto data=maze::parse_data(source);
        auto tables=std::make_unique<mr::Tables>();
        for(std::size_t s=0;s<mr::kScreens;++s) {
            for(const auto& n:data.screens[s].nodes) {
                if(n.id<0||n.id>=mr::kNodesPerScreen)
                    throw std::runtime_error("Maze node outside the 30 retail slots");
                tables->nodes[s][static_cast<std::size_t>(n.id)]=
                    {n.retail_position.x,n.retail_position.y,n.direction_bits,n.node_type,n.links};
                tables->defined[s][static_cast<std::size_t>(n.id)]=true;
            }
            for(std::size_t i=0;i<mr::kSlots;++i) {
                const auto& b=data.box_locations[s][i];
                tables->spots[s][i]={b.position.x,b.position.y,b.node_id};
            }
        }
        tables->player_speed=data.player_speed;
        tables->spud_speed=data.spud_speed_regular;
        tables->spud_roam=data.spud_speed_package;
        tables->timer_seconds=data.timer_by_difficulty;
        tables->spawn_delay=data.spud_spawn_frames_by_difficulty;
        ActivityFrameOutput sink;
        FrameHost host(random_stream(),init_input_,sink,difficulty_);
        mr::load_shared(state_,statics_,*shared_globals_);
        // LoadMazeData (0041A4E0), the first call in 0041A730.
        state_.anim_delay=data.spud_animation_delay;   // 0x005107EC
        mr::initialize(state_,statics_,*tables,host,difficulty_,
                       init_input_.pointer_x,init_input_.pointer_y);
        mr::store_shared(state_,statics_,*shared_globals_);
        tables_=std::move(tables);
        player_index_=player_index;
        error.clear();
        return true;
    } catch(const std::exception& e) {
        error=std::string("cannot initialize original Maze: ")+e.what();
        return false;
    }
}

ActivityFrameOutput MazeDriver::advance(const ActivityFrameInput& input) {
    ActivityFrameOutput out;
    if(!tables_)return out;
    FrameHost host(random_stream(),input,out,difficulty_);
    mr::Input in;
    in.cursor_x=input.pointer_x;
    in.cursor_y=input.pointer_y;
    const auto& k=input.keyboard_state;
    in.keys=input.directional_input_bits|
        ((k[0xCB]&0x80)?0x01u:0u)|((k[0xCD]&0x80)?0x02u:0u)|
        ((k[0xC8]&0x80)?0x04u:0u)|((k[0xD0]&0x80)?0x08u:0u)|
        ((k[0x39]&0x80)?0x10u:0u);
    const auto result=mr::update_activity(state_,statics_,*tables_,host,in);
    mr::store_shared(state_,statics_,*shared_globals_);
    if(result==mr::Frame::Continue)
        return out;
    // 0041D4D0: the result voice has drained. Completion (0x0051B5C4) only
    // when every box was loaded; then PreparePlayAgainTransition.
    ActivityFrameOutput exit;
    if(state_.remaining<1)
        exit.progress_writes.push_back({progress::Slot::Maze,1});
    exit.save_and_unload=true;
    exit.next_outer_state=static_cast<int>(game_flow::State::PlayAgainYesNoSetup);
    exit.next_saved_state=static_cast<int>(game_flow::State::MazeInit);
    exit.next_replay_class=1;
    return exit;
}

bool MazeDriver::unload(std::string& error) {
    tables_.reset();
    // The retail globals outlive the play; the next init overwrites only
    // what the original init writes.
    player_index_=-1;
    error.clear();
    return true;
}

} // namespace btb::full_game
