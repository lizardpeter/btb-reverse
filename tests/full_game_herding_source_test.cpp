// Pets Corner port (herding_retail) and its runtime adapter (HerdingDriver).
// The herd.txt used here is a small synthetic layout written by the test,
// not original data; the retail run is checked by tools/retail_emu.
#include "btb/full_game_herding.hpp"
#include "btb/herding_retail.hpp"

#include <cassert>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <vector>

namespace {
namespace fs = std::filesystem;
namespace hr = btb::herding_retail;
using namespace btb::full_game;

struct Play { int id, priority, sound_class; bool interruptible; };

class RecordingHost final : public hr::Host {
public:
    unsigned seed = 1;
    std::vector<Play> plays;
    int music_starts = 0;
    bool playing = false;
    int rand() override { seed = seed * 214013u + 2531011u; return int((seed >> 16) & 0x7FFF); }
    void blt_fast(hr::Surface, int, int, const std::optional<std::array<int, 4>>&, bool) override {}
    void blit_clipped(hr::Surface, int, int, const std::optional<std::array<int, 4>>&) override {}
    void play(int id, int priority, int sound_class, bool interruptible) override {
        plays.push_back({id, priority, sound_class, interruptible});
    }
    bool any_playing() override { return playing; }
    bool id_playing(int) override { return false; }
    void start_activity_music() override { ++music_starts; }
};

// Pairs 0..5 (pair 3 is Pickles), then fence, patrol and the region animals
// are held inside (a step outside is undone until it is back in), each
// ended by -1 -1, then the flee point.
const char* kHerd =
    "10 10 20 20 30 30 478 471 40 40 50 50\n"
    "100 200 900 200 900 700 100 700 -1 -1\n"
    "300 600 320 640 -1 -1\n"
    "0 0 1400 0 1400 1000 0 1000 -1 -1\n"
    "1200 90\n";

void test_points_and_initialize() {
    const auto points = hr::load_points("1 2 3 4");
    assert(points.size() == 3);
    assert(points[2].x == -1 && points[2].y == -1);

    const auto herd = hr::load_points(kHerd);
    hr::State g;
    g.mouse_mode = 0;        // 00419600 leaves this (and most of the block) alone
    g.follower_index = 7;
    RecordingHost host;
    hr::initialize(g, herd, host, 1, false);

    assert(g.mouse_mode == 0 && g.follower_index == 7);
    assert(g.left == 12);                     // (Medium + 3) of each animal
    assert(g.count == 1 + 12 + 5 + 1);        // Pickles, animals, cab/trailers/gates, Scruffty
    assert(g.e[0].type == hr::Pickles && g.e[0].x == 478 && g.e[0].y == 471);
    assert(g.e[1].type == hr::SheepType && g.e[1].x == 600 && g.e[1].y == 0x226);
    assert(g.e[2].x == 750);
    assert(g.e[5].type == hr::RabbitType && g.e[9].type == hr::DuckType);
    const auto& dog = g.e[std::size_t(g.count - 1)];
    assert(dog.type == hr::Dog && dog.x == 300 && dog.y == 600);
    assert(g.fence.size() == 4 && g.fence[0].x == 100 - 0x40 && g.fence[0].y == 200 - 100);
    assert(g.patrol_count == 2 && g.keep_out.size() == 4);
    assert(g.flee_point.x == 1200 && g.flee_point.y == 90);
    assert(g.startup_pending == 1 && g.bag == -1);

    // 0x0044DE0C: windowed play forces Easy, which has no Scruffty.
    hr::State w;
    hr::initialize(w, herd, host, 2, true);
    assert(w.difficulty == 0 && w.left == 9 && w.count == 1 + 9 + 5);
}

void test_update() {
    const auto herd = hr::load_points(kHerd);
    hr::State g;
    RecordingHost host;
    hr::initialize(g, herd, host, 0, false);

    // First frame: music 6 and the interruptible intro voice 0x245, once.
    g.mouse_mode = 0;
    hr::Input in{};
    assert(hr::update_activity(g, host, in) == hr::Frame::Continue);
    assert(host.music_starts == 1);
    assert(host.plays.size() == 1);
    assert(host.plays[0].id == 0x245 && host.plays[0].priority == 0x5A &&
           host.plays[0].sound_class == 1 && host.plays[0].interruptible);
    assert(hr::update_activity(g, host, in) == hr::Frame::Continue);
    int intros = 0;
    for (const auto& p : host.plays) intros += p.id == 0x245;
    assert(host.music_starts == 1 && intros == 1);

    // Keyboard steering (0x004FBE5C bit 2 is right): 1.5 px per frame.
    in.keys = 2;
    const float start = g.e[0].fx;
    hr::update_activity(g, host, in);
    assert(g.e[0].input == 2);
    assert(g.e[0].fx == start + 1.5f);

    // Every animal penned: one of the two closing voices once the mixer is
    // quiet, then the activity ends when that voice drains.
    in.keys = 0;
    g.left = 0;
    host.playing = true;
    assert(hr::update_activity(g, host, in) == hr::Frame::Continue);
    assert(g.end_stage == 0);
    host.playing = false;
    const auto before = host.plays.size();
    assert(hr::update_activity(g, host, in) == hr::Frame::Continue);
    assert(host.plays.size() == before + 1);
    assert(host.plays.back().id == 0x257 || host.plays.back().id == 0x258);
    assert(g.end_stage == 1);
    assert(hr::update_activity(g, host, in) == hr::Frame::Finished);
}

void test_driver() {
    HerdingDriver missing(fs::path{}, 0);
    std::string error;
    assert(!missing.initialize(0, error));
    assert(error.find("herd.txt") != std::string::npos);

    const auto dir = fs::temp_directory_path() / "btb_herding_source_test";
    fs::create_directories(dir);
    std::ofstream(dir / "herd.txt", std::ios::binary) << kHerd;

    HerdingDriver driver(dir, 1);
    assert(driver.initialize(0, error));
    assert(driver.initialized() && driver.state().left == 12);
    std::string again;
    assert(!driver.initialize(0, again));

    ActivityFrameInput input{};
    input.pointer_x = 320;
    input.pointer_y = 240;
    const auto out = driver.advance(input);
    bool intro = false;
    for (const auto& a : out.audio)
        if (a.operation == AudioOperation::ManagedSoundId && a.sound_id == 0x245) intro = true;
    assert(intro);
    assert(!out.next_outer_state);
    assert(driver.unload(error) && !driver.initialized());
    fs::remove_all(dir);
}

}  // namespace

int main() {
    test_points_and_initialize();
    test_update();
    test_driver();
}
