#pragma once

#include <array>
#include <cstdint>

namespace btb::retail_maze {

// Globals that the Adventure Playground maze (0041A730 family) and the
// Spud Maze (004207E0 family) both use at the same addresses. The original
// keeps them in one data block for the whole process: neither init writes
// all of them, so whatever one play leaves behind (Bob's facing, previous
// position, slide state, the last captured node, ...) is what the next play
// of either activity starts from. Defaults are the image at process start:
// zero-filled .bss plus the two initialised .data words.
struct SharedMazeGlobals {
    std::int32_t mouse_x{}, mouse_y{};          // 0x0050AFC8/CC
    // Bob
    float bob_x{}, bob_y{};                     // 0x005109D0/D4
    float bob_prev_x{}, bob_prev_y{};           // 0x005109D8/DC
    std::int32_t bob_node{};                    // 0x005109E0
    std::int32_t bob_locked{};                  // 0x005109E8
    std::int32_t bob_frame{};                   // 0x005109EC
    std::int32_t bob_frame_wait{};              // 0x005109F0
    std::uint32_t allowed{};                    // 0x005109F8
    std::uint32_t facing{};                     // 0x00510A00
    std::int32_t mouse_mode{};                  // 0x00512124
    // Screens
    std::int32_t screen{};                      // 0x00510D18
    std::int32_t previous_screen{};             // 0x00510CF0
    std::int32_t next_screen{};                 // 0x005120F8
    std::int32_t sliding{};                     // 0x00512128
    std::int32_t offset_new{}, offset_old{};    // 0x005144D8/DC
    // The roaming character (Spud in the Maze, Pilchard in the Spud Maze)
    float npc_x{}, npc_y{};                     // 0x00510790/94
    float npc_prev_x{}, npc_prev_y{};           // 0x00510798/9C
    std::int32_t npc_node{};                    // 0x005107A0
    std::int32_t npc_dir{};                     // 0x005107A4
    std::int32_t npc_roaming{};                 // 0x005107A8
    std::int32_t npc_frame{};                   // 0x005107AC
    std::int32_t npc_wait{};                    // 0x005107B0
    std::int32_t npc_target{};                  // 0x005107C4
    std::int32_t npc_spawn{};                   // 0x005107E8
    std::int32_t npc_anim_delay{};              // 0x005107EC
    std::int32_t npc_phase{};                   // 0x005109CC
    std::int32_t npc_offscreen{};               // 0x005120E8
    // Path search
    std::array<std::int32_t, 32> path{};        // 0x00510954
    std::array<std::int32_t, 32> best{};        // 0x00510988
    std::int32_t best_last{};                   // 0x00510D0C
    std::int32_t best_cost{};                   // 0x005107CC
    std::int32_t max_depth{};                   // 0x00510A10
    std::int32_t search_calls{};                // 0x005107C8
    // Countdown and flow
    std::int32_t exit_stage{};                  // 0x005107D0
    std::int32_t timer{};                       // 0x005109C8
    std::int32_t budget{};                      // 0x00510D08
    std::int32_t bonus{};                       // 0x00510950
    std::int32_t last_timer{};                  // 0x005120FC
    std::int32_t initial_timer{};               // 0x00510A08
    std::int64_t start_ms{};                    // 0x00510D10
    std::int32_t startup_pending{};             // 0x0051C30C
    // Function statics in .data
    std::int32_t capture_radius = 14;           // 0x00443D64
    std::int32_t last_node = -1;                // 0x00444230
};

}  // namespace btb::retail_maze
