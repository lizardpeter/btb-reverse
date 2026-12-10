#pragma once

// Function-by-function port of the original Pets Corner (herding) activity:
//   00415CB0 LoadHerdingCoordinateData  -> load_points
//   00419600 InitializeHerdingActivity  -> initialize
//   004182B0 UpdateHerdingActivity      -> update_activity
//   00416A30 UpdateHerdingAnimal        -> (inside update_activity)
//   00416370 DrawHerdingActivity        -> (inside update_activity)
//   00416310 CompareHerdingEntitiesByDepth, sorted with the CRT qsort
// Read from the disassembly; field comments name the original globals.
// The CRT runs the FPU at 53-bit precision, __ftol truncates and float
// globals round on every store, so the arithmetic below keeps those steps.

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace btb::herding_retail {

inline constexpr int kRecords = 200;   // 0x0050B3A8 .. 0x005101CC, 100 bytes each

enum class Surface {
    Background,   // 0x00510724 bk)1_revised_01.bmp
    Pickles,      // 0x00510728
    Duck,         // 0x0051072C DUCK_01.bmp
    Rabbit,       // 0x00510730 bunny.bmp
    Sheep,        // 0x00510734 sheep_shadow.bmp
    Scruffty,     // 0x00510738 scrufty_sprite_8bit.bmp
    DuckBag,      // 0x0051073C
    RabbitBag,    // 0x00510740
    SheepBag,     // 0x00510744
    Surround,     // 0x00510748 uisurround.bmp
    Cab,          // 0x0051074C traviscab.bmp
    Trailer1,     // 0x00510750
    Trailer2,     // 0x00510754
    GateLeft,     // 0x00510758
    GateRight,    // 0x0051075C
    DuckToolbar,  // 0x005105A0
    RabbitToolbar,// 0x005105A4
    SheepToolbar, // 0x005105A8
    None,
};

enum Type : std::int32_t {
    Pickles = 0, SheepType = 1, RabbitType = 2, DuckType = 3, Dog = 7,
    Trailer1Type = 0xC, CabType = 0xD, Trailer2Type = 0xE,
    GateLeftType = 0xF, GateRightType = 0x10, Unused = 0x11,
};

// One 100-byte record at 0x0050B3A8 + 100*i.
struct Entity {
    std::int32_t index{};        // +00
    std::int32_t frame{};        // +04
    std::int32_t dir{};          // +08 (0..7, sometimes 8..)
    std::int32_t x{}, y{};       // +0C +10
    std::int32_t prev_x{}, prev_y{};   // +14 +18
    float facing{};              // +1C dir * 45
    float fx{}, fy{};            // +20 +24
    std::int32_t input{};        // +28 (Pickles: steering bits)
    std::int32_t timer{};        // +2C
    std::int32_t type{};         // +30
    std::int32_t left{}, top{}, right{}, bottom{};   // +34..+40 sprite cell
    Surface surface{Surface::None};                  // +44
    std::int32_t moved{};        // +48
    float speed{};               // +4C
    std::int32_t pen{};          // +50 (0, 1, 10..15, 20..25, 99)
    std::int32_t ticked{};       // +54
    std::int32_t flee{};         // +58
    std::int32_t flee_x{}, flee_y{};   // +5C +60
};

struct Point { std::int32_t x{}, y{}; };

// 00415CB0: every "%d %d" pair of Data\SubGame1\herd.txt, then (-1, -1).
std::vector<Point> load_points(const std::string& text);

class Host {
public:
    virtual ~Host() = default;
    virtual int rand() = 0;
    virtual void blt_fast(Surface, int x, int y, const std::optional<std::array<int, 4>>& source,
                          bool keyed) = 0;
    // 00415E50 BlitColorKeyedSurfaceClipped: x, y already camera-relative;
    // clipped to the 640x480 back buffer.
    virtual void blit_clipped(Surface, int x, int y, const std::optional<std::array<int, 4>>& source) = 0;
    virtual void play(int id, int priority, int sound_class, bool interruptible = false) = 0;
    virtual bool any_playing() = 0;
    virtual bool id_playing(int id) = 0;
    virtual void start_activity_music() = 0;   // CSound_Stop(0x0051C2B8) + music 6
};

struct Input {
    int cursor_x{}, cursor_y{};   // 0x004FBD24 / 0x004FBD30
    std::uint32_t keys{};         // 0x004FBE5C
};

// The whole data block. InitializeHerdingActivity writes only part of it;
// the rest keeps what the previous play left, so a State lives as long as
// the process does.
struct State {
    std::array<Entity, kRecords> e{};
    std::int32_t count{};          // 0x00510760
    std::int32_t left{};           // 0x00510764 animals not yet penned
    std::int32_t cam_x{}, cam_y{}; // 0x0051071C / 0x00510720
    std::int32_t bag{-1};          // 0x00510718 food carried (0 duck, 1 rabbit, 2 sheep)
    std::array<std::int32_t, 3> bag_state{{1, 1, 1}};   // 0x00443AA4 (1 on the ground, -1 carried)
    std::array<std::int32_t, 20> followers{};           // 0x0050AF14
    std::array<std::int32_t, 20> entering{};            // 0x0050AF78
    std::int32_t follower_count{}; // 0x0050B31C (only ever decremented)
    std::array<std::int32_t, 4> delivered{};            // 0x0050AFD0
    std::int32_t follower_index{}; // 0x00510770
    std::int32_t end_stage{};      // 0x00510774
    std::int32_t pickles_moved{};  // 0x0051078C
    std::int32_t mouse_mode{1};    // 0x00443A9C
    std::int32_t last_mx{}, last_my{};   // 0x0050AFC8 / 0x0050AFCC
    std::int32_t patrol_index{}, patrol_count{};        // 0x0051076C / 0x00510768
    std::array<Point, 64> patrol{};                     // 0x00510628
    std::vector<Point> keep_out;   // 0x005104E8 (count 0x0050B398)
    std::vector<Point> fence;      // 0x004439F8 (count 0x00443A98)
    Point flee_point{};            // 0x0050AF74 / 0x0050AF70
    std::int32_t dog_step{1};      // 0x00443B20
    std::array<std::int32_t, 4> wrong_pen{};            // 0x00510778
    std::array<Point, 5> pen_centre{};                  // 0x0050B2F4 + 8*type
    std::array<Point, 3> pen_entry{};                   // 0x00510600
    std::array<Point, 15> pen_path{};                   // 0x0050B320
    std::int32_t gate_left{}, gate_right{};             // 0x0050B39C / 0x0050B3A0
    std::int32_t startup_pending{};// 0x0051C30C
    int difficulty{};              // 0x0051C284
};

enum class Frame { Continue, Finished };

// 00419600. `windowed` is 0x0044DE0C: windowed play forces Easy.
void initialize(State&, const std::vector<Point>& herd, Host&, int difficulty, bool windowed);

// 004182B0 (without the quit check, which the runtime owns).
Frame update_activity(State&, Host&, const Input&);

}  // namespace btb::herding_retail
