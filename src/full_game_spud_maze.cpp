#include "btb/full_game_spud_maze.hpp"

#include "btb/full_game_resources.hpp"
#include "btb/spud_maze_data.hpp"

#include <array>
#include <cstdint>
#include <fstream>
#include <stdexcept>

namespace btb::full_game {
namespace {

namespace sm = spud_maze_retail;

std::string spot_filename(int screen,int spot) {
    return "Data\\SubGameSpudMaze\\"+std::to_string(screen+1)+"-"+
        std::to_string(spot+1)+".bmp";
}

std::string surface_name(sm::Surface surface,int index) {
    switch(surface) {
    case sm::Surface::Screen:
        return "Data\\SubGameSpudMaze\\screen"+std::to_string(index+1)+".bmp";
    case sm::Surface::Spot:
        return spot_filename(index/sm::kSpotsPerScreen,index%sm::kSpotsPerScreen);
    case sm::Surface::Repair: return "Data\\SubGameSpudMaze\\repair.bmp";
    case sm::Surface::Pilchard: return "Data\\SubGameSpudMaze\\pilchard.bmp";
    case sm::Surface::Hammer: return "Data\\SubGameSpudMaze\\hammer.bmp";
    case sm::Surface::Bentley: return "Data\\SubGameSpudMaze\\bentley.bmp";
    case sm::Surface::ScreenBorder: return "Data\\SubGameSpudMaze\\screenborder.bmp";
    case sm::Surface::Timer: return "Data\\SubGameSpudMaze\\timer.bmp";
    case sm::Surface::ToolbarHammer: return "Data\\SubGameSpudMaze\\toolbarhammer.bmp";
    case sm::Surface::ToolbarHammerGrey: return "Data\\SubGameSpudMaze\\toolbarhammergrey.bmp";
    }
    return {};
}

// The 004207E0 loader queries each repair BMP's surface description;
// the DIB header holds the same dimensions.
std::pair<int,int> bitmap_dimensions(const std::filesystem::path& path) {
    std::ifstream f(path,std::ios::binary);
    std::array<unsigned char,26> b{};
    if(!f.read(reinterpret_cast<char*>(b.data()),b.size())||b[0]!='B'||b[1]!='M')
        throw std::runtime_error("invalid repair BMP header: "+path.string());
    const auto le=[&](std::size_t o) {
        return std::uint32_t(b[o])|(std::uint32_t(b[o+1])<<8)|
            (std::uint32_t(b[o+2])<<16)|(std::uint32_t(b[o+3])<<24);
    };
    const auto w=static_cast<std::int32_t>(le(18)),h=static_cast<std::int32_t>(le(22));
    if(le(14)<40||w<=0||w>8192||h==0||h>8192||h< -8192)
        throw std::runtime_error("invalid repair BMP dimensions: "+path.string());
    return {w,h<0?-h:h};
}

// Spud Maze's loaded surfaces (registered once, then by index).
BitmapRef surface_bitmap(sm::Surface s,int index) {
    static BitmapTable table;
    return table.get(static_cast<std::size_t>(s),static_cast<std::size_t>(index),
                     [&]{return surface_name(s,index);});
}

class FrameHost final : public sm::Host {
public:
    FrameHost(retail::OriginalRetailRandom& random,const ActivityFrameInput& input,
              ActivityFrameOutput& out)
        :random_(random),out_(out),immediate_(input.immediate_audio),any_(input.managed_sound_playing),
         now_ms_(std::int64_t(input.elapsed_centiseconds)*10) {
        if(input.spud_voice_playing)
            for(std::size_t i=0;i<voices_.size();++i)voices_[i]=(*input.spud_voice_playing)[i];
    }
    int rand() override { return random_.next_rand(); }
    void blt_fast(sm::Surface s,int index,int x,int y,
                  const std::optional<sm::Rect>& r,bool keyed) override {
        std::optional<Rect> source;
        if(r) {
            // BltFast refuses an empty or inverted source rectangle.
            if(r->right<=r->left||r->bottom<=r->top)return;
            source=Rect{r->left,r->top,r->right,r->bottom};
        }
        out_.draws.push_back({surface_bitmap(s,index),x,y,source,keyed});
    }
    void blit_keyed_clipped(sm::Surface s,int index,int x,int y,
                            const std::optional<sm::Rect>& r) override {
        std::optional<Rect> source;
        if(r)source=Rect{r->left,r->top,r->right,r->bottom};
        // 00415E50 clips to the 640x480 back buffer and blits keyed.
        out_.draws.push_back({surface_bitmap(s,index),x,y,source,true,Rect{0,0,640,480}});
    }
    void play(int id,int priority,int sound_class,bool interruptible) override {
        submit({AudioOperation::ManagedSoundId,{},id,priority,sound_class,interruptible});
        any_=true;
        if(id>=0x2D0&&id<0x2D0+static_cast<int>(voices_.size()))
            voices_[static_cast<std::size_t>(id-0x2D0)]=true;
    }
    void stop_all() override {
        submit({AudioOperation::StopManagedSounds});
        any_=false;
        voices_.fill(false);
    }
    bool any_playing() override { return any_; }
    bool id_playing(int id) override {
        if(id>=0x2D0&&id<0x2D0+static_cast<int>(voices_.size()))
            return voices_[static_cast<std::size_t>(id-0x2D0)];
        return false;
    }
    void start_activity_music() override {
        submit({AudioOperation::StartBackingTrack,"Data/music/Skateboardfix.wav"});
    }
    std::int64_t system_time_ms() override { return now_ms_; }

private:
    // PlayManagedSoundById runs inside the game logic: its buffer rand()
    // falls between the game's own draws.
    void submit(const Audio& request) {
        if(immediate_)immediate_->emit(request);
        else out_.audio.push_back(request);
    }
    retail::OriginalRetailRandom& random_;
    ActivityFrameOutput& out_;
    ImmediateAudio* immediate_{};
    bool any_{};
    std::array<bool,6> voices_{};   // 0x2D0..0x2D5
    std::int64_t now_ms_{};
};

} // namespace

void SpudMazeDriver::configure_menu_state(
    const RetailMenuState& menu) noexcept {
    if((menu.variant_selection_origin==
            game_flow::State::SpudMazePregameUpdate ||
        menu.variant_selection_origin==
            game_flow::State::PlayAgainDifficultyUpdate) &&
       menu.source_variant>=0 && menu.source_variant<=2)
        difficulty_=menu.source_variant;
}

void SpudMazeDriver::observe_init_input(const ActivityFrameInput& input) noexcept {
    init_input_=input;
}

bool SpudMazeDriver::initialize(int player,std::string& error) {
    if(tables_) {error="Spud Maze already initialized";return false;}
    if(player<0||player>=static_cast<int>(progress::kPlayerCount) ||
       difficulty_<0||difficulty_>2) {
        error="invalid Spud Maze player or difficulty";
        return false;
    }
    std::ifstream source(root_/"loaddata"/"spudmaze_nodes.txt");
    if(!source) {
        error="original loaddata/spudmaze_nodes.txt unavailable";
        return false;
    }
    try {
        const auto data=spud_maze::parse_data(source);
        auto tables=std::make_unique<sm::Tables>();
        for(std::size_t s=0;s<sm::kScreens;++s) {
            for(const auto& n:data.screens[s]) {
                if(n.index<0||n.index>=sm::kNodesPerScreen)
                    throw std::runtime_error("Spud Maze node outside the 30 retail slots");
                tables->nodes[s][static_cast<std::size_t>(n.index)]=
                    {n.x,n.y,n.direction_bits,n.node_type,n.links};
                tables->defined[s][static_cast<std::size_t>(n.index)]=true;
            }
            if(data.repair_points[s].size()<static_cast<std::size_t>(sm::kRepairCounts[s]))
                throw std::runtime_error("missing Spud Maze repair positions");
            for(int i=0;i<sm::kRepairCounts[s];++i) {
                const auto name=spot_filename(static_cast<int>(s),i);
                const auto file=OriginalAssetResolver(root_).resolve(name);
                if(!file.found())throw std::runtime_error("missing original repair bitmap: "+name);
                const auto [w,h]=bitmap_dimensions(file.absolute_path);
                const auto& p=data.repair_points[s][static_cast<std::size_t>(i)];
                tables->spots[s][static_cast<std::size_t>(i)]={p[0],p[1],w,h};
            }
        }
        tables->player_speed=data.retail_player_speed;
        tables->pilchard_speed=data.spud_speed_regular;
        tables->pilchard_roam_speed=data.spud_speed_package;
        tables->timer_seconds=data.timer_values;
        tables->spawn_delay=data.spud_spawn_times;
        ActivityFrameOutput sink;
        FrameHost host(random_stream(),init_input_,sink);
        sm::load_shared(state_,statics_,*shared_globals_);
        // The data load at the start of 004207E0.
        state_.pil_anim_delay=data.spud_animation_delay;   // 0x005107EC
        sm::initialize(state_,*tables,host,difficulty_,
                       init_input_.pointer_x,init_input_.pointer_y);
        sm::store_shared(state_,statics_,*shared_globals_);
        tables_=std::move(tables);
        player_=player;
        error.clear();
        return true;
    } catch(const std::exception& e) {
        error=std::string("cannot initialize original Spud Maze: ")+e.what();
        return false;
    }
}

ActivityFrameOutput SpudMazeDriver::advance(const ActivityFrameInput& input) {
    ActivityFrameOutput out;
    if(!tables_)return out;
    FrameHost host(random_stream(),input,out);
    sm::Input in;
    in.cursor_x=input.pointer_x;
    in.cursor_y=input.pointer_y;
    // PollDirectInputAndUpdateState (004084B0) builds 0x004FBE5C from the
    // DirectInput key array: Left, Right, Up, Down, Space.
    const auto& k=input.keyboard_state;
    in.keys=input.directional_input_bits|
        ((k[0xCB]&0x80)?0x01u:0u)|((k[0xCD]&0x80)?0x02u:0u)|
        ((k[0xC8]&0x80)?0x04u:0u)|((k[0xD0]&0x80)?0x08u:0u)|
        ((k[0x39]&0x80)?0x10u:0u);
    in.click=input.click_pulse;
    in.windowed=input.original_windowed_display;
    const auto result=sm::update_activity(state_,statics_,*tables_,host,in);
    sm::store_shared(state_,statics_,*shared_globals_);
    if(result==sm::Frame::Continue)
        return out;
    // 00423F40: Bentley has finished. Completion is recorded only when every
    // repair was made (0x0051B5BC), then PreparePlayAgainTransition.
    ActivityFrameOutput exit;
    if(state_.remaining<1)
        exit.progress_writes.push_back({progress::Slot::SpudMaze,1});
    exit.save_and_unload=true;
    exit.next_outer_state=static_cast<int>(game_flow::State::PlayAgainYesNoSetup);
    exit.next_saved_state=static_cast<int>(game_flow::State::SpudMazeInit);
    exit.next_replay_class=1;
    return exit;
}

bool SpudMazeDriver::unload(std::string& error) {
    tables_.reset();
    // The retail globals outlive the play; the next init overwrites only
    // what the original init writes.
    player_=-1;
    error.clear();
    return true;
}

} // namespace btb::full_game
