#pragma once

// Function-by-function port of the original Golf activity:
//   004159F0 LoadGolfData        -> load_tables
//   004145F0 InitializeGolfActivity -> initialize
//   00414A60 DrawGolfActivity    -> (inside update_activity)
//   00415080 UpdateGolfGameplay  -> (inside update_activity)
//   00415830 UpdateGolfActivity  -> update_activity
// Field comments name the original globals. Arithmetic follows the
// disassembly: the CRT runs the FPU at 53-bit precision, __ftol truncates,
// and float globals round on every store.

#include <array>
#include <cstdint>
#include <optional>
#include <string>

namespace btb::golf_retail {

struct Object {                      // three course objects (flag, windmill, clown)
    std::int32_t x{}, y{};           // 0x0050ABB4/B8 + 8i
    std::string path;                // 0x00443620 + 0x46i (read over the defaults)
    std::int32_t w{}, h{};           // 0x0050ABDC[i] / 0x0050ABE8[i]
    std::int32_t hole_dx{}, hole_dy{};// 0x0050AC34 / 0x0050ADB8 + 8i
    std::int32_t frames{};           // 0x0050AC24[i]
    std::int32_t repeats{};          // 0x0050AE58[i] (read, never used)
    [[nodiscard]] std::int32_t hole_x() const noexcept { return hole_dx + x; }
    [[nodiscard]] std::int32_t hole_y() const noexcept { return hole_dy + y; }
};

struct Spectator {
    std::string path;                // 0x0050AC4C + 0x46i
    std::int32_t x{}, y{};           // 0x0050AB98[i] / 0x0050ABA4[i]
    std::int32_t w{}, h{};           // 0x0050AD70[i] / 0x0050AE08[i]
    std::int32_t frames{};           // 0x0050AEB8[i] (read, never used)
};

struct Tables {
    std::int32_t bob_x{}, bob_y{};   // 0x0050AE44 / 0x0050AE40
    std::string bob_path;            // 0x0050AE64
    std::int32_t rotations{};        // 0x0050AD94
    std::int32_t bob_w = 133, bob_h = 174;   // 0x00443618/1C, forced after the read
    std::int32_t bob_frames{};       // 0x0050ADCC
    std::int32_t ball_dx{}, ball_dy{};       // 0x0050AEB0/B4, minus 2 and 5 at load
    std::array<Object, 3> objects{};
    std::array<Spectator, 3> spectators{};
    std::array<std::int32_t, 3> attempts{};      // 0x0050ADD0 (read, never used:
                                                 // InitializeGolfActivity gives 5 shots)
    std::array<std::int32_t, 3> power_speed{};   // 0x0050ADF0
    std::int32_t ball_w{}, ball_h{}; // 0x0050AD98 / 0x0050AE3C
    std::int32_t ball_frames{};      // 0x0050AEC4
    std::int32_t trail_x{}, trail_y{};   // 0x0050AEC8/CC
    std::int32_t final_x{}, final_y{};   // 0x0050AE48/4C
    [[nodiscard]] std::int32_t tee_x() const noexcept { return ball_dx + bob_x; }   // 0x0050AD80
    [[nodiscard]] std::int32_t tee_y() const noexcept { return ball_dy + bob_y; }   // 0x0050AD7C
};

// 004159F0: fscanf over golfdata.txt (%d skips white space, %s reads one
// white-space-delimited word). A field the file lacks keeps its value.
Tables load_tables(const std::string& text);

struct Rect { std::int32_t left{}, top{}, right{}, bottom{}; };

enum class Surface {
    Background,   // 0x0050AEDC golfbg.bmp
    Numbers,      // 0x0050ADEC golfnumbers.bmp
    ToolbarBall,  // 0x0050AEE8 toolbar ball.bmp
    Marker,       // 0x0050AEF8 marker.bmp
    Shadow,       // 0x0050AEF0 shadow.bmp
    Ball,         // 0x0050AEE4 golfballstop.bmp
    Bob,          // 0x0050AEE0 (file path)
    Spectator,    // 0x0050ADFC[i] (file paths)
    Object,       // 0x0050AB88[i] (file paths)
    ObjectHit,    // 0x0050ADDC[i] flag01.bmp / windmill.bmp / clown.bmp
    PowerBar,     // 0x0050AEF4 powerbar.bmp
};

class Host {
public:
    virtual ~Host() = default;
    virtual int rand() = 0;
    // Every Golf blit is BltFast with DDBLTFAST_SRCCOLORKEY.
    virtual void blt_fast(Surface, int index, int x, int y, const std::optional<Rect>& source) = 0;
    virtual void play(int id, int priority, int sound_class, bool interruptible = false) = 0;
    virtual bool any_playing() = 0;
    virtual void start_activity_music() = 0;   // CSound_Stop(0x0051C2B8) + music 3
};

struct Input {
    int cursor_x{}, cursor_y{};      // 0x004FBD24 / 0x004FBD30
    std::uint32_t keys{};            // 0x004FBE5C
    bool press{};                    // 0x004FBE54, the button-down edge
    bool release{};                  // 0x004FBFB4, the button-up edge
    bool windowed{};                 // 0x0044DE0C
};

struct State {
    float ball_x{}, ball_y{};        // 0x0050AC08 / 0x0050AC0C
    std::int32_t phase{};            // 0x0050AD9C
    std::int32_t shots{};            // 0x0050ABB0
    std::int32_t aim{};              // 0x0050ADA8 (0..88)
    std::int32_t power{};            // 0x0050ABF4 (0..1000)
    std::int32_t power_dir = 1;      // 0x0050AE54
    std::int32_t hole = -1;          // 0x004437C8
    std::int32_t score{};            // 0x0050AF04
    std::int32_t holes_in{};         // 0x0050AF00
    std::int32_t bob_frame{};        // 0x0050AD90
    std::int32_t swing_tick{};       // 0x0050ADE8
    std::int32_t angle{};            // 0x0050AB94
    std::int32_t speed{};            // 0x0050AE14
    std::int32_t height{};           // 0x0050AE50
    std::int32_t bounce{};           // 0x0050ABCC
    std::int32_t lift{};             // 0x0050AC04
    std::int32_t rising{};           // 0x0050AE38
    std::int32_t bounces{};          // 0x0050AEFC
    std::array<std::array<std::int32_t, 2>, 10> bounce_points{};  // 0x0050AD20
    std::int32_t flight_counter{};   // 0x0050AF08, never reset
    std::int32_t bob_x{}, bob_y{};   // 0x0050ADA0 / 0x0050ADA4
    std::array<std::int32_t, 3> spectator_wait{};   // 0x0050ABD0
    std::array<std::int32_t, 3> spectator_frame{};  // 0x0050AD84
    std::array<std::int32_t, 2> spectator_cheer{};  // 0x0050AC1C (-1 none yet, -2 done)
    std::array<std::int32_t, 3> hit_frame{};        // 0x0050AE18
    std::array<std::int32_t, 3> hit_tick{};         // 0x0050AED0
    std::array<std::int32_t, 3> idle_frame{};       // 0x0050AE24
    std::array<std::int32_t, 3> idle_tick{};        // 0x0050ABF8 (only [0] counts)
    std::int32_t intro_stage{};      // 0x004437E0
    std::int32_t startup_pending{};  // 0x0051C30C
    std::int32_t cursor_shown{};     // 0x0043ED18
    int difficulty{};                // 0x0051C284
};

enum class Frame { Continue, Finished };

// 004145F0. Writes only what the original init writes; the flight counter
// and the per-shot scratch values keep whatever the last play left.
void initialize(State&, const Tables&, int difficulty);

// 00415830: draw, then the gameplay step, then the intro voices. Finished
// once no shots remain and the last voice has drained.
Frame update_activity(State&, const Tables&, Host&, const Input&);

}  // namespace btb::golf_retail
