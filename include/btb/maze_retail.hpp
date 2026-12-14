#pragma once

// The Adventure Playground maze (Bob drives Lofty, Spud steals the boxes),
// ported function by function from the retail executable:
//
//   0041A730 InitializeMazeActivity          (state reset, box placement)
//   0041AEB0 DebounceMazeDirectionalInput
//   0041AF60 ComputeMazePlayerInputDirection
//   0041B140 UpdateMazePlayerMovement
//   0041BF80 DrawMazeTimer
//   0041C110 DrawMazeActivity
//   0041C710 DrawMazeScreenTransition
//   0041C9F0 SearchMazePathRecursive / 0041CBE0 FindMazeShortestPath
//   0041CC20 MoveMazeActorTowardNode
//   0041CCB0 UpdateMazeSpudNPC
//   0041D4D0 UpdateMazeActivity (gameplay part)
//
// The maze shares its graph globals (0x00510E18...) with Spud Maze; the
// fields keep the retail addresses in their comments.

#include "btb/retail_maze_shared_globals.hpp"

#include <array>
#include <cstdint>
#include <optional>

namespace btb::maze_retail {

inline constexpr int kScreens = 3;
inline constexpr int kNodesPerScreen = 30;
inline constexpr int kSlots = 4;
// 0x00444224: boxes per difficulty.
inline constexpr std::array<int, 3> kBoxCounts{{4, 8, 12}};

struct Node {
    std::int32_t x{}, y{};                 // y already has the loader's -11
    std::int32_t direction_bits{};
    std::int32_t type{};                   // 0x80 left exit, 0x100 right, 0x200 middle
    std::array<std::int32_t, 4> links{};   // up, right, down, left
};

struct Spot { std::int32_t x{}, y{}, node{}; };   // 0x00510D20 + (s*4+i)*12

struct Tables {
    std::array<std::array<Node, kNodesPerScreen>, kScreens> nodes{};
    std::array<std::array<bool, kNodesPerScreen>, kScreens> defined{};  // tooling only
    std::array<std::array<Spot, kSlots>, kScreens> spots{};
    // 0x0044421C: LoadMazeData (0041A4E0, called by 0041A730 on every play)
    // reads it from maze_nodes.txt (2.0 on the disc). Only the Spud Maze
    // loader (00420560) overwrites it with 4.0.
    float player_speed{};
    std::array<std::int32_t, 3> spud_speed{};   // 0x00444204
    std::array<std::int32_t, 3> spud_roam{};    // 0x00444210
    std::array<std::int32_t, 3> timer_seconds{};// 0x005109BC
    std::array<std::int32_t, 3> spawn_delay{};  // 0x004441F8
};

// Globals InitializeMazeActivity does not reset (they survive between
// plays, and some are shared with Spud Maze).
struct ProcessStatics {
    std::int32_t capture_radius = 14;   // 0x00443D64
    std::int32_t last_node = -1;        // 0x00444230
    std::int32_t slide_speed = 1;       // 0x00444234
    std::int32_t nearest = 999999;      // 0x00444238
};

struct Rect { std::int32_t left{}, top{}, right{}, bottom{}; };

enum class Surface {
    Screen,      // 0x00512100[index]: LEFT/MID/RIGHT_MAZE.bmp
    Player,      // 0x0051210C
    Spud,        // 0x00512110
    Box,         // 0x00512114
    BoxGhost,    // 0x00512118
    SmallBox,    // 0x0051211C
    Timer,       // 0x005144D0
};

class Host {
public:
    virtual ~Host() = default;
    virtual int rand() = 0;
    virtual void blt_fast(Surface, int index, int x, int y,
                          const std::optional<Rect>& source, bool keyed) = 0;
    virtual void blit_keyed_clipped(Surface, int x, int y, const std::optional<Rect>& source) = 0;
    virtual void play(int id, int priority, int sound_class, bool interruptible = false) = 0;
    virtual void stop_all() = 0;
    virtual bool any_playing() = 0;
    virtual bool id_playing(int id) = 0;
    virtual void ensure_engine_loop() = 0;      // CSound 0x004FC088 looping
    virtual void start_activity_music() = 0;    // Stop 0x51C2B8 + music 5
    virtual std::int64_t system_time_ms() = 0;
};

struct Input {
    int cursor_x{}, cursor_y{};
    std::uint32_t keys{};   // 0x004FBE5C
};

struct Slot {                       // 0x00510A18 + (s*4+i)*0x14
    std::int32_t location = -1;     // spot index 0..3, -1 none
    std::int32_t status = 1;        // 1 waiting, 2 taken by Spud, 3 dropped, 0 collected
    std::int32_t unused{};
    std::int32_t x{}, y{};          // where Spud dropped it
};

struct State {
    float x{}, y{};                         // 0x005109D0/D4
    float prev_x{}, prev_y{};               // 0x005109D8/DC
    std::int32_t node{};                    // 0x005109E0
    std::int32_t frozen{};                  // 0x005109E8 (loading a box)
    std::int32_t frame{};                   // 0x005109EC
    std::int32_t frame_wait{};              // 0x005109F0
    std::int32_t last_drive_frame = 2;      // 0x005109F4
    std::uint32_t allowed{};                // 0x005109F8
    std::uint32_t facing{};                 // 0x00510A00
    std::uint32_t axis{};                   // 0x00512148
    std::int32_t mouse_mode{};              // 0x00512124
    std::int32_t mouse_x{}, mouse_y{};      // 0x0050AFC8/CC
    std::array<std::int32_t, 3> hist_x{}, hist_y{};   // 0x00512130/3C
    std::int32_t screen{};                  // 0x00510D18
    std::int32_t previous_screen{};         // 0x00510CF0
    std::int32_t next_screen{};             // 0x005120F8
    std::int32_t sliding{};                 // 0x00512128
    std::int32_t slide_sense{};             // 0x00512150
    std::int32_t offset_new{}, offset_old{};// 0x005144D8/DC
    Rect slide_a{};                         // 0x005107D8
    Rect slide_b{};                         // 0x005120D8
    std::array<std::array<Slot, kSlots>, kScreens> slots{};
    std::int32_t remaining{};               // 0x00510BA8
    std::int32_t collected_voices{};        // 0x00510CF8
    // Spud
    float spud_x{}, spud_y{};               // 0x00510790/94
    float spud_prev_x{}, spud_prev_y{};     // 0x00510798/9C
    std::int32_t spud_node{};               // 0x005107A0
    std::int32_t spud_dir{};                // 0x005107A4
    std::int32_t spud_roaming{};            // 0x005107A8
    std::int32_t spud_frame{};              // 0x005107AC
    std::int32_t spud_wait{};               // 0x005107B0
    std::int32_t spud_target{};             // 0x005107C4
    std::int32_t spud_phase{};              // 0x005109CC
    std::int32_t spud_spawn{};              // 0x005107E8
    std::int32_t spud_offscreen{};          // 0x005120E8
    std::int32_t spud_screen = 1;           // 0x00444220
    std::int32_t spud_hit{};                // 0x00512154
    std::int32_t spud_slot{};               // 0x00510E10
    std::int32_t anim_delay{};              // 0x005107EC
    // Path search (0x00510954 path, 0x00510988 best)
    std::array<std::int32_t, 32> path{};
    std::array<std::int32_t, 32> best{};
    std::int32_t best_last{};               // 0x00510D0C
    std::int32_t best_cost{};               // 0x005107CC
    std::int32_t max_depth{};               // 0x00510A10
    std::int32_t search_calls{};            // 0x005107C8
    // Countdown and flow
    std::int32_t timer{};                   // 0x005109C8
    std::int32_t budget{};                  // 0x00510D08
    std::int32_t bonus{};                   // 0x00510950
    std::int32_t last_timer{};              // 0x005120FC
    std::int32_t initial_timer{};           // 0x00510A08
    std::int64_t start_ms{};                // 0x00510D10
    std::int32_t intro{};                   // 0x0051212C
    std::int32_t startup_pending{};         // 0x0051C30C
    std::int32_t exit_stage{};              // 0x005107D0
    int difficulty{};                       // 0x0051C284
};

enum class Frame { Continue, Finished };

void initialize(State&, ProcessStatics&, const Tables&, Host&, int difficulty,
                int cursor_x, int cursor_y);
Frame update_activity(State&, ProcessStatics&, const Tables&, Host&, const Input&);


// Copy the globals this activity shares with the other maze in and out of
// the process-wide block (see retail_maze_shared_globals.hpp).
void load_shared(State&, ProcessStatics&, const retail_maze::SharedMazeGlobals&);
void store_shared(const State&, const ProcessStatics&, retail_maze::SharedMazeGlobals&);

}  // namespace btb::maze_retail
