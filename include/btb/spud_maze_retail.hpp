#pragma once

// Spud Maze (Bob Builds a Park, Spud's maze activity), ported function by
// function from the retail executable. Every field is named after the retail
// global it models, and every function after the retail function it ports:
//
//   004207E0 InitializeSpudMazeActivity     (state reset, damage roll)
//   004211A0 ComputeSpudMazeBobInputDirection
//   00421360 UpdateSpudMazeBobMovement
//   00422400 UpdateSpudMazeBobAnimation
//   004225E0 UpdatePilchardAnimation
//   00422760 MaybePlayRandomSpudVoice
//   004227F0 DrawAndUpdateSpudMazeScene
//   00422DD0 DrawSpudMazeScreenTransition
//   00423030 SearchShortestSpudMazeGraphPath / 00423220 Build...
//   00423260 DistanceFromActorToCurrentScreenNode
//   004232B0 MovePilchardTowardGraphNode
//   00423470 HandlePilchardCollisionAndHammerDrop
//   00423610 ResetPilchardSpawnDelay
//   00423630 UpdateSpudMazePilchard
//   00423BE0 UpdateSpudMazeMrBentleyNarrationSequence
//   00423F40 UpdateSpudMazeActivity (gameplay part)
//
// x87 arithmetic runs at the MSVC runtime's 53-bit precision, so
// intermediates are doubles, stores to float globals round to float, and
// __ftol truncates toward zero.

#include "btb/retail_maze_shared_globals.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string>

namespace btb::spud_maze_retail {

inline constexpr int kScreens = 5;
inline constexpr int kNodesPerScreen = 30;     // 0x1E node slots per screen
inline constexpr int kSpotsPerScreen = 11;     // 0x2C bytes per screen
// 0x004459CC: repair spots per screen (static .data).
inline constexpr std::array<int, kScreens> kRepairCounts{{8, 5, 4, 6, 9}};

struct Node {                                  // 0x00510E18, 0x20 bytes
    std::int32_t x{}, y{};                     // y already has the loader's -11
    std::int32_t direction_bits{};             // +0x08
    std::int32_t type{};                       // +0x0C (screen exits 0xF80)
    std::array<std::int32_t, 4> links{};       // +0x10 up,right,down,left
};

struct Spot {
    std::int32_t x{}, y{};                     // 0x00513F40 + s*0x58 + i*8
    std::int32_t width{}, height{};            // 0x005142D8/DC (surface desc)
};

// Everything LoadSpudMazeData (00420560) reads plus the static tables.
struct Tables {
    std::array<std::array<Node, kNodesPerScreen>, kScreens> nodes{};
    std::array<std::array<Spot, kSpotsPerScreen>, kScreens> spots{};
    // Which slots the file defined (tooling only; the game reads none).
    std::array<std::array<bool, kNodesPerScreen>, kScreens> defined{};
    float player_speed = 4.0f;                 // 0x0044421C (forced to 4.0)
    std::array<std::int32_t, 3> pilchard_speed{};      // 0x00444204
    std::array<std::int32_t, 3> pilchard_roam_speed{}; // 0x00444210
    std::array<std::int32_t, 3> timer_seconds{};       // 0x005109BC
    std::array<std::int32_t, 3> spawn_delay{};         // 0x004441F8
};

// Retail .data/.bss that InitializeSpudMazeActivity does not reset; they
// keep their values from one play (or from the Maze activity) to the next.
struct ProcessStatics {
    std::int32_t capture_radius = 14;          // 0x00443D64
    std::int32_t last_node = -1;               // 0x00444230
    std::int32_t slide_speed = 1;              // 0x00445F18
};

struct Rect { std::int32_t left{}, top{}, right{}, bottom{}; };

enum class Surface {
    Screen,          // 0x005144E4[index] screen<index+1>.bmp
    Spot,            // 0x005141EC: "<screen+1>-<spot+1>.bmp"
    Repair,          // 0x005144F8 repair.bmp (Bob)
    Pilchard,        // 0x005144FC
    Hammer,          // 0x00514494
    Bentley,         // 0x005144B8
    ScreenBorder,    // 0x005144C4
    Timer,           // 0x005144D0
    ToolbarHammer,   // 0x00514508
    ToolbarHammerGrey, // 0x00514504
};

class Host {
public:
    virtual ~Host() = default;
    virtual int rand() = 0;                                  // 0042FFC4
    // IDirectDrawSurface7::BltFast (vtable+0x1C) on the back buffer.
    virtual void blt_fast(Surface, int index, int x, int y,
                          const std::optional<Rect>& source, bool keyed) = 0;
    // BlitColorKeyedSurfaceClipped (00415E50).
    virtual void blit_keyed_clipped(Surface, int index, int x, int y,
                                    const std::optional<Rect>& source) = 0;
    virtual void play(int id, int priority, int sound_class,
                      bool interruptible = false) = 0;      // PlayManagedSoundById
    virtual void stop_all() = 0;                             // StopAllManagedSounds
    virtual bool any_playing() = 0;                          // AnyManagedSoundPlaying
    virtual bool id_playing(int id) = 0;                     // IsSoundIdPlaying
    virtual void start_activity_music() = 0;                 // Stop 0x51C2B8 + music 7
    virtual std::int64_t system_time_ms() = 0;               // GetSystemTime
};

struct Input {
    int cursor_x{};            // 0x004FBD24
    int cursor_y{};            // 0x004FBD30
    std::uint32_t keys{};      // 0x004FBE5C: 1 left, 2 right, 4 up, 8 down, 0x10 space
    bool click{};              // 0x004FBE54
    bool windowed{};           // 0x0044DE0C
};

struct State {
    // Bob
    float bob_x{}, bob_y{};                    // 0x005109D0/D4
    float bob_prev_x{}, bob_prev_y{};          // 0x005109D8/DC
    std::int32_t bob_node{};                   // 0x005109E0
    std::int32_t bob_locked{};                 // 0x005109E8
    std::int32_t bob_frame{};                  // 0x005109EC
    std::int32_t bob_frame_wait{};             // 0x005109F0
    std::uint32_t allowed{};                   // 0x005109F8
    std::uint32_t facing{};                    // 0x00510A00
    std::uint32_t moved{};                     // 0x00514518
    std::int32_t step_permit{};                // 0x0051451C
    std::uint32_t axis{};                      // 0x00514538
    std::int32_t repairing{};                  // 0x00514510
    std::int32_t repair_passes{};              // 0x00514514
    std::int32_t remaining{};                  // 0x005144C8
    std::int32_t total{};                      // 0x00513F38
    std::array<std::array<std::int32_t, kSpotsPerScreen>, kScreens> spot_state{}; // 0x00514110
    std::int32_t mouse_mode{};                 // 0x00512124
    std::int32_t mouse_x{}, mouse_y{};         // 0x0050AFC8/CC
    // Screens and the slide between them
    std::int32_t screen{};                     // 0x00510D18
    std::int32_t previous_screen{};            // 0x00510CF0
    std::int32_t next_screen{};                // 0x005120F8
    std::int32_t sliding{};                    // 0x00512128
    std::int32_t slide_direction{};            // 0x005144B4 (1 left, 2 right)
    std::int32_t slide_sense{};                // 0x00514534
    std::int32_t offset_new{}, offset_old{};   // 0x005144D8/DC
    Rect slide_a{};                            // 0x00514100
    Rect slide_b{};                            // 0x005142C8
    // Hammer
    std::int32_t hammer_held{};                // 0x00445EF4
    std::int32_t hammer_screen{};              // 0x00514490
    std::int32_t hammer_x{}, hammer_y{};       // 0x005144BC/C0
    std::int32_t hammer_falling{};             // 0x00514520
    std::int32_t hammer_speed{};               // 0x00514524
    std::int32_t hit_cooldown{};               // 0x00514530
    // Pilchard
    float pil_x{}, pil_y{};                    // 0x00510790/94
    float pil_prev_x{}, pil_prev_y{};          // 0x00510798/9C
    std::int32_t pil_node{};                   // 0x005107A0
    std::int32_t pil_dir{};                    // 0x005107A4
    std::int32_t pil_roaming{};                // 0x005107A8
    std::int32_t pil_frame{};                  // 0x005107AC
    std::int32_t pil_wait{};                   // 0x005107B0
    std::int32_t pil_target{};                 // 0x005107C4 (path index / roam node)
    std::int32_t pil_phase{};                  // 0x005109CC
    std::int32_t pil_spawn{};                  // 0x005107E8
    std::int32_t pil_offscreen{};              // 0x005120E8
    std::int32_t pil_screen{};                 // 0x00513F3C
    std::int32_t pil_bumped{};                 // 0x0051454C
    std::int32_t pil_anim_delay{};             // 0x005107EC
    std::int32_t pil_step_down = -1;           // 0x00445EF8
    std::int32_t pil_step_up = -1;             // 0x00445EFC
    std::int32_t pil_walking{};                // 0x005144D4
    std::int32_t pil_nearest = 999999;         // 0x00445F1C
    // Path search (0x00510954 path, 0x00510988 best)
    std::array<std::int32_t, 32> path{};
    std::array<std::int32_t, 32> best{};
    std::int32_t best_last{};                  // 0x00510D0C
    std::int32_t best_cost{};                  // 0x005107CC
    std::int32_t max_depth{};                  // 0x00510A10
    std::int32_t search_calls{};               // 0x005107C8
    // Mr Bentley's closing sequence
    std::int32_t bentley_phase = -1;           // 0x00445F00
    std::int32_t bentley_x = -100;             // 0x00445F04
    std::int32_t bentley_y = 300;              // 0x00445F08
    std::int32_t bentley_loops = 2;            // 0x00445F0C
    std::int32_t bentley_frame = 12;           // 0x00445F10
    std::int32_t bentley_wait{};               // 0x0051452C
    std::int32_t bentley_won{};                // 0x005140F8
    std::int32_t bentley_started{};            // 0x00514528
    std::int32_t exit_count{};                 // 0x005107D0
    // Countdown
    std::int32_t timer{};                      // 0x005109C8
    std::int32_t budget{};                     // 0x00510D08
    std::int32_t bonus{};                      // 0x00510950
    std::int32_t last_timer{};                 // 0x005120FC
    std::int32_t initial_timer{};              // 0x00510A08
    std::int64_t start_ms{};                   // 0x00510D10 (FILETIME)
    std::int32_t startup_pending{};            // 0x0051C30C
    int difficulty{};                          // 0x0051C284
};

enum class Frame { Continue, Finished };

// 004207E0 from "DAT_005144D8 = 0" through the end (resources are the
// host's). `cursor` seeds 0x0050AFC8/CC.
void initialize(State&, const Tables&, Host&, int difficulty, int cursor_x, int cursor_y);
// 00423F40 after its quit/back checks. Finished means the play-again
// transition: Bentley's sequence has ended (won = remaining < 1).
Frame update_activity(State&, ProcessStatics&, const Tables&, Host&, const Input&);

// Copy the globals this activity shares with the other maze in and out of
// the process-wide block (see retail_maze_shared_globals.hpp).
void load_shared(State&, ProcessStatics&, const retail_maze::SharedMazeGlobals&);
void store_shared(const State&, const ProcessStatics&, retail_maze::SharedMazeGlobals&);

} // namespace btb::spud_maze_retail
