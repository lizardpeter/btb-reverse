// Optional installed-data diagnostic for the Pets Corner port. It reads the
// original Data/SubGame1/herd.txt (never writing to the install), feeds the
// same pointer/keyboard route as tools/retail_emu/scripts/herding_full.txt
// and prints the voices, food pickups and pen deliveries the game produces.
// Input is all it supplies; it never edits entity state.
//
//   btb_retail_herding_playthrough <installed game root> [difficulty 0..2]
#include "btb/herding_retail.hpp"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>

namespace {
namespace hr = btb::herding_retail;

class TraceHost final : public hr::Host {
public:
    unsigned seed = 1;      // CRT rand() state after srand(1)
    int frame = 0;
    int rand() override { seed = seed * 214013u + 2531011u; return int((seed >> 16) & 0x7FFF); }
    void blt_fast(hr::Surface, int, int, const std::optional<std::array<int, 4>>&, bool) override {}
    void blit_clipped(hr::Surface, int, int, const std::optional<std::array<int, 4>>&) override {}
    void play(int id, int priority, int, bool) override {
        if (id >= 0x331 && id <= 0x339) return;   // animal grumbles, every few frames
        std::printf("frame %5d  voice 0x%03X (priority %d)\n", frame, id, priority);
    }
    bool any_playing() override { return false; }
    bool id_playing(int) override { return false; }
    void start_activity_music() override { std::printf("frame %5d  music 6\n", frame); }
};

struct Leg { int frames; int cursor_x, cursor_y; unsigned keys; };

// Mirrors the route after "mark start" in herding_full.txt. Mouse legs keep
// the cursor still; keyboard legs hold one arrow (0x004FBE5C bits).
constexpr Leg kRoute[] = {
    {330, 250, 60, 0},
    {80, 250, 60, 8}, {420, 250, 60, 2}, {260, 250, 60, 4}, {120, 250, 60, 1},
    {300, 250, 60, 0}, {600, 560, 400, 0},
};

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: %s <installed game root> [difficulty]\n", argv[0]);
        return 2;
    }
    const std::filesystem::path root = argv[1];
    const int difficulty = argc > 2 ? std::atoi(argv[2]) : 1;
    // Installs differ in case ("SubGame1" / "subgame1"); Windows ignores it.
    std::filesystem::path dir = root / "Data" / "SubGame1";
    if (!std::filesystem::exists(dir)) dir = root / "Data" / "subgame1";
    std::ifstream file(dir / "herd.txt", std::ios::binary);
    if (!file) {
        std::fprintf(stderr, "original Data/SubGame1/herd.txt is missing\n");
        return 1;
    }
    const auto herd = hr::load_points(
        std::string{std::istreambuf_iterator<char>{file}, std::istreambuf_iterator<char>{}});
    hr::State g;
    TraceHost host;
    hr::initialize(g, herd, host, difficulty, false);
    std::printf("difficulty %d: %d animals, %d records\n", g.difficulty, g.left, g.count);

    int bag = g.bag, left = g.left;
    for (const auto& leg : kRoute) {
        for (int n = 0; n < leg.frames; ++n, ++host.frame) {
            hr::Input in{leg.cursor_x, leg.cursor_y, leg.keys};
            if (hr::update_activity(g, host, in) == hr::Frame::Finished) {
                std::printf("frame %5d  finished\n", host.frame);
                return 0;
            }
            if (g.bag != bag) std::printf("frame %5d  carrying food %d\n", host.frame, bag = g.bag);
            if (g.left != left) std::printf("frame %5d  %d animals left\n", host.frame, left = g.left);
        }
        std::printf("frame %5d  Pickles at (%d, %d)\n", host.frame, g.e[0].x, g.e[0].y);
    }
    std::printf("route ended with %d animals left\n", g.left);
    return 0;
}
