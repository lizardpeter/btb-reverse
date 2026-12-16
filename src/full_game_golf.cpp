#include "btb/full_game_golf.hpp"

#include <fstream>
#include <iterator>

namespace btb::full_game {
namespace {

namespace gr = golf_retail;

std::string surface_name(const gr::Tables& t,gr::Surface surface,int index) {
    const auto i=static_cast<std::size_t>(index);
    switch(surface) {
    case gr::Surface::Background: return "Data\\SubGameGolf\\golfbg.bmp";
    case gr::Surface::Numbers: return "Data\\SubGameGolf\\golfnumbers.bmp";
    case gr::Surface::ToolbarBall: return "Data\\SubGameGolf\\toolbar ball.bmp";
    case gr::Surface::Marker: return "Data\\SubGameGolf\\marker.bmp";
    case gr::Surface::Shadow: return "Data\\SubGameGolf\\shadow.bmp";
    case gr::Surface::Ball: return "Data\\SubGameGolf\\golfballstop.bmp";
    case gr::Surface::Bob: return t.bob_path;
    case gr::Surface::Spectator: return t.spectators[i].path;
    case gr::Surface::Object: return t.objects[i].path;
    case gr::Surface::ObjectHit: {
        // 0x004436F4: names fixed in the executable, not read from the file.
        static constexpr const char* names[]{"Data\\SubGameGolf\\flag01.bmp",
            "Data\\SubGameGolf\\windmill.bmp","Data\\SubGameGolf\\clown.bmp"};
        return names[i];
    }
    case gr::Surface::PowerBar: return "Data\\SubGameGolf\\powerbar.bmp";
    }
    return {};
}

// Golf's loaded surfaces (registered once, then by index). The names of
// Bob, spectators and objects come from the course file, the same each play.
BitmapRef surface_bitmap(const gr::Tables& t,gr::Surface s,int index) {
    static BitmapTable table;
    return table.get(static_cast<std::size_t>(s),static_cast<std::size_t>(index),
                     [&]{return surface_name(t,s,index);});
}

class FrameHost final : public gr::Host {
public:
    FrameHost(retail::OriginalRetailRandom& random,const gr::Tables& tables,
              const ActivityFrameInput& input,ActivityFrameOutput& out)
        :random_(random),tables_(tables),out_(out),immediate_(input.immediate_audio),
         any_(input.managed_sound_playing) {}
    int rand() override { return random_.next_rand(); }
    void blt_fast(gr::Surface s,int index,int x,int y,const std::optional<gr::Rect>& r) override {
        std::optional<Rect> source;
        if(r) {
            if(r->right<=r->left||r->bottom<=r->top)return;   // BltFast refuses it
            source=Rect{r->left,r->top,r->right,r->bottom};
        }
        out_.draws.push_back({surface_bitmap(tables_,s,index),x,y,source,true});
    }
    void play(int id,int priority,int sound_class,bool interruptible) override {
        submit({AudioOperation::ManagedSoundId,{},id,priority,sound_class,interruptible});
        any_=true;
    }
    bool any_playing() override { return any_; }
    void start_activity_music() override {
        submit({AudioOperation::StartBackingTrack,"Data/music/golf.wav"});
    }

private:
    void submit(const Audio& request) {
        if(immediate_)immediate_->emit(request);
        else out_.audio.push_back(request);
    }
    retail::OriginalRetailRandom& random_;
    const gr::Tables& tables_;
    ActivityFrameOutput& out_;
    ImmediateAudio* immediate_{};
    bool any_{};
};

} // namespace

bool GolfDriver::initialize(int player_index,std::string& error) {
    if(tables_) {
        error="Golf is already initialized; unload the current activity";
        return false;
    }
    if(player_index<0||player_index>=static_cast<int>(progress::kPlayerCount)||
       difficulty_<0||difficulty_>2) {
        error="invalid original Golf player or difficulty";
        return false;
    }
    std::ifstream file(golf_data_dir_/"golfdata.txt",std::ios::binary);
    if(!file) {
        error="original Data/SubGameGolf/golfdata.txt is missing";
        return false;
    }
    const std::string text{std::istreambuf_iterator<char>{file},std::istreambuf_iterator<char>{}};
    tables_=std::make_unique<gr::Tables>(gr::load_tables(text));
    gr::initialize(state_,*tables_,difficulty_);
    player_index_=player_index;
    error.clear();
    return true;
}

ActivityFrameOutput GolfDriver::advance(const ActivityFrameInput& input) {
    ActivityFrameOutput out;
    if(!tables_)return out;
    FrameHost host(random_stream(),*tables_,input,out);
    gr::Input in;
    in.cursor_x=input.pointer_x;
    in.cursor_y=input.pointer_y;
    const auto& k=input.keyboard_state;
    in.keys=input.directional_input_bits|
        ((k[0xCB]&0x80)?0x01u:0u)|((k[0xCD]&0x80)?0x02u:0u)|
        ((k[0xC8]&0x80)?0x04u:0u)|((k[0xD0]&0x80)?0x08u:0u)|
        ((k[0x39]&0x80)?0x10u:0u);
    in.press=input.click_pulse;
    in.release=input.pointer_release_pulse;
    in.windowed=input.original_windowed_display;
    const auto result=gr::update_activity(state_,*tables_,host,in);
    out.suppress_original_default_cursor=state_.cursor_shown==0;
    if(result==gr::Frame::Continue)return out;
    // 00415830: no shots left and the last voice has drained. Golf's
    // completion 0x0051B5C8 is set on every finished game; then
    // PreparePlayAgainTransition.
    ActivityFrameOutput exit;
    exit.progress_writes.push_back({progress::Slot::Golf,1});
    exit.save_and_unload=true;
    exit.next_saved_state=static_cast<int>(game_flow::State::GolfInit);
    exit.next_replay_class=1;
    exit.next_outer_state=static_cast<int>(game_flow::State::PlayAgainYesNoSetup);
    return exit;
}

bool GolfDriver::unload(std::string& error) {
    tables_.reset();
    player_index_=-1;
    error.clear();
    return true;
}

} // namespace btb::full_game
