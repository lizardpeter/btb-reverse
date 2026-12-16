#include "btb/full_game_herding.hpp"

#include <fstream>
#include <iterator>

namespace btb::full_game {
namespace {

namespace hr = herding_retail;

const char* surface_name(hr::Surface s) {
    switch(s) {
    case hr::Surface::Background: return "Data\\SubGame1\\bk)1_revised_01.bmp";
    case hr::Surface::Pickles: return "Data\\SubGame1\\Pickles_1_8bit.bmp";
    case hr::Surface::Duck: return "Data\\SubGame1\\DUCK_01.bmp";
    case hr::Surface::Rabbit: return "Data\\SubGame1\\bunny.bmp";
    case hr::Surface::Sheep: return "Data\\SubGame1\\sheep_shadow.bmp";
    case hr::Surface::Scruffty: return "Data\\SubGame1\\scrufty_sprite_8bit.bmp";
    case hr::Surface::DuckBag: return "Data\\SubGame1\\duckbag.bmp";
    case hr::Surface::RabbitBag: return "Data\\SubGame1\\rabbitbag.bmp";
    case hr::Surface::SheepBag: return "Data\\SubGame1\\sheepbag.bmp";
    case hr::Surface::Surround: return "Data\\SubGame1\\uisurround.bmp";
    case hr::Surface::Cab: return "Data\\SubGame1\\traviscab.bmp";
    case hr::Surface::Trailer1: return "Data\\SubGame1\\trailer1.bmp";
    case hr::Surface::Trailer2: return "Data\\SubGame1\\trailer2.bmp";
    case hr::Surface::GateLeft: return "Data\\SubGame1\\gateleft.bmp";
    case hr::Surface::GateRight: return "Data\\SubGame1\\gateright.bmp";
    case hr::Surface::DuckToolbar: return "Data\\SubGame1\\ducktoolbar.bmp";
    case hr::Surface::RabbitToolbar: return "Data\\SubGame1\\rabbittoolbar.bmp";
    case hr::Surface::SheepToolbar: return "Data\\SubGame1\\sheeptoolbar.bmp";
    case hr::Surface::None: break;
    }
    return "";
}

std::optional<Rect> as_rect(const std::optional<std::array<int,4>>& r) {
    if(!r)return std::nullopt;
    return Rect{(*r)[0],(*r)[1],(*r)[2],(*r)[3]};
}

// Pets Corner's loaded surfaces (registered once, then by index).
BitmapRef surface_bitmap(hr::Surface s) {
    static BitmapTable table;
    return table.get(static_cast<std::size_t>(s),0,[&]{return surface_name(s);});
}

class FrameHost final : public hr::Host {
public:
    FrameHost(retail::OriginalRetailRandom& random,const ActivityFrameInput& input,ActivityFrameOutput& out)
        :random_(random),out_(out),immediate_(input.immediate_audio),any_(input.managed_sound_playing),
         playing_(input.herding_grumble_playing) {}
    int rand() override { return random_.next_rand(); }
    void blt_fast(hr::Surface s,int x,int y,const std::optional<std::array<int,4>>& r,bool keyed) override {
        if(r && ((*r)[2]<=(*r)[0]||(*r)[3]<=(*r)[1]))return;   // BltFast refuses it
        out_.draws.push_back({surface_bitmap(s),x,y,as_rect(r),keyed});
    }
    void blit_clipped(hr::Surface s,int x,int y,const std::optional<std::array<int,4>>& r) override {
        if(s==hr::Surface::None)return;
        out_.draws.push_back({surface_bitmap(s),x,y,as_rect(r),true,Rect{0,0,640,480}});
    }
    void play(int id,int priority,int sound_class,bool interruptible) override {
        submit({AudioOperation::ManagedSoundId,{},id,priority,sound_class,interruptible});
        any_=true;
        started_.push_back(id);
    }
    bool any_playing() override { return any_; }
    bool id_playing(int id) override {
        for(const int s:started_)if(s==id)return true;
        if(!playing_ || id<0x331 || id>0x339)return false;
        return (*playing_)[static_cast<std::size_t>(id-0x331)];
    }
    void start_activity_music() override {
        submit({AudioOperation::StartBackingTrack,"Data\\music\\petscorner.wav"});
    }

private:
    void submit(const Audio& request) {
        if(immediate_)immediate_->emit(request);
        else out_.audio.push_back(request);
    }
    retail::OriginalRetailRandom& random_;
    ActivityFrameOutput& out_;
    ImmediateAudio* immediate_{};
    bool any_{};
    std::optional<std::array<bool,9>> playing_{};
    std::vector<int> started_{};
};

} // namespace

bool HerdingDriver::initialize(int player_index,std::string& error) {
    if(loaded_) {
        error="original Pets Corner already initialized";
        return false;
    }
    if(player_index<0||player_index>=static_cast<int>(progress::kPlayerCount)||difficulty_<0||difficulty_>2) {
        error="invalid original Pets Corner player or difficulty";
        return false;
    }
    std::ifstream file(directory_/"herd.txt",std::ios::binary);
    if(!file) {
        error="original Data/SubGame1/herd.txt is missing";
        return false;
    }
    herd_=hr::load_points(std::string{std::istreambuf_iterator<char>{file},std::istreambuf_iterator<char>{}});
    ActivityFrameOutput sink;
    FrameHost host(random_stream(),{},sink);
    hr::initialize(*state_,herd_,host,difficulty_,windowed_);
    player_index_=player_index;
    loaded_=true;
    error.clear();
    return true;
}

ActivityFrameOutput HerdingDriver::advance(const ActivityFrameInput& input) {
    ActivityFrameOutput out;
    if(!loaded_)return out;
    FrameHost host(random_stream(),input,out);
    hr::Input in;
    in.cursor_x=input.pointer_x;
    in.cursor_y=input.pointer_y;
    const auto& k=input.keyboard_state;
    in.keys=input.directional_input_bits|
        ((k[0xCB]&0x80)?0x01u:0u)|((k[0xCD]&0x80)?0x02u:0u)|
        ((k[0xC8]&0x80)?0x04u:0u)|((k[0xD0]&0x80)?0x08u:0u)|
        ((k[0x39]&0x80)?0x10u:0u);
    if(hr::update_activity(*state_,host,in)==hr::Frame::Continue)return out;
    // 004182B0: every animal penned and the last voice drained. The Pets
    // Corner completion (0x0051B598) is set; then PreparePlayAgainTransition,
    // and UnloadHerdingActivityResources stops the music (004280A0).
    out.progress_writes.push_back({progress::Slot::PetsCorner,1});
    out.audio.push_back({AudioOperation::StopBackingTrack});
    out.next_saved_state=static_cast<int>(game_flow::State::HerdingInit);
    out.shared_completion_code=0;
    out.next_replay_class=1;
    out.next_outer_state=static_cast<int>(game_flow::State::PlayAgainYesNoSetup);
    out.save_and_unload=true;
    loaded_=false;
    return out;
}

bool HerdingDriver::unload(std::string& error) {
    loaded_=false;
    player_index_=-1;
    error.clear();
    return true;
}

} // namespace btb::full_game
