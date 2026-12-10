#include "btb/golf_retail.hpp"

#include <cmath>
#include <cstdlib>
#include <sstream>

namespace btb::golf_retail {
namespace {

using I32 = std::int32_t;

// __ftol: truncation toward zero of the 53-bit intermediate.
I32 ftol(double v) { return static_cast<I32>(v); }

// 00415D30: sqrt of the squared absolute integer differences.
double distance(I32 x0, I32 y0, I32 x1, I32 y1) {
    const double dx = std::abs(x0 - x1), dy = std::abs(y0 - y1);
    return std::sqrt(dx * dx + dy * dy);
}

// 00414A30 VectorFromDegreesAndMagnitude: both results stored as floats.
void vector_from_degrees(float& out_cos, float& out_sin, I32 degrees, I32 magnitude) {
    const double r = double(degrees) * 0.017453529976437735;   // 0x0043B388
    out_cos = static_cast<float>(std::cos(r) * double(magnitude));
    out_sin = static_cast<float>(std::sin(r) * double(magnitude));
}

int odd(int v) {   // rand() & 0x80000001 with the sign fix-up: 0 or 1
    return v & 1;
}

// 0x004437E8: golfnumbers.bmp cells; 0 is the last 15 px column.
Rect digit_rect(int digit) {
    if (digit == 0) return {135, 0, 150, 31};
    return {(digit - 1) * 15, 0, digit * 15, 31};
}

// --------------------------------------------------------------- 00414A60
void draw(State& g, const Tables& t, Host& h) {
    h.blt_fast(Surface::Background, 0, 0, 0, std::nullopt);
    const I32 tens = g.score / 10, ones = g.score % 10;
    if (0 < tens) h.blt_fast(Surface::Numbers, 0, 0x1FE, 0x1AA, digit_rect(tens));
    h.blt_fast(Surface::Numbers, 0, 0x217, 0x1AA, digit_rect(ones));
    for (I32 i = 0, x = 0x175; i < g.shots; ++i, x += 0x14)
        h.blt_fast(Surface::ToolbarBall, 0, x, 0x1B5, std::nullopt);
    float c{}, s{};
    vector_from_degrees(c, s, g.aim - 2, 0x8C);
    if (g.phase == 0 && 0 < g.shots) {
        const I32 y = ftol(double(g.ball_y) - double(s) - 22.0);
        const I32 x = ftol(double(g.ball_x) + double(c) - 22.0);
        h.blt_fast(Surface::Marker, 0, x, y, std::nullopt);
    }
    if (45.0f < g.ball_y && 0 < g.shots) {
        const I32 sy = ftol(double(g.ball_y) + 8.0);
        const I32 sx = ftol(double(g.ball_x) + 4.0);
        h.blt_fast(Surface::Shadow, 0, sx, sy, std::nullopt);
        const I32 by = ftol(double(g.ball_y) - double(g.height));
        const I32 bx = ftol(double(g.ball_x));
        h.blt_fast(Surface::Ball, 0, bx, by, std::nullopt);
    }
    {
        const I32 left = t.bob_w * g.bob_frame;
        const I32 row = ftol(44.0 - double(g.aim) / 2.0);
        const I32 top = row * t.bob_h;
        h.blt_fast(Surface::Bob, 0, g.bob_x, g.bob_y, Rect{left, top, left + t.bob_w, top + t.bob_h});
    }
    static constexpr std::array<I32, 3> loop_end{{20, 20, 0}};   // 0x004437CC
    if (g.hole < 0) {
        for (std::size_t i = 0; i < 2; ++i) {
            if (--g.spectator_wait[i] < 1) {
                g.spectator_wait[i] = 5;
                if (loop_end[i] <= ++g.spectator_frame[i]) g.spectator_frame[i] = 0;
            }
        }
    } else {
        // A hole: each spectator plays one of two cheers once.
        static constexpr std::array<I32, 4> start{{0x15, 0x15, 0x2D, 0x3C}};
        static constexpr std::array<I32, 4> end{{0x2D, 0x29, 0x5A, 0x58}};
        for (std::size_t i = 0; i < 2; ++i) {
            if (0 < --g.spectator_wait[i]) continue;
            g.spectator_wait[i] = 5;
            ++g.spectator_frame[i];
            if (g.spectator_frame[i] == loop_end[i]) {
                if (g.spectator_cheer[i] == -1) {
                    const int r = odd(h.rand());
                    g.spectator_cheer[i] = r;
                    g.spectator_frame[i] = start[i * 2 + std::size_t(r)];
                } else {
                    g.spectator_frame[i] = 0;
                }
            }
            if (0 <= g.spectator_cheer[i] &&
                end[i * 2 + std::size_t(g.spectator_cheer[i])] <= g.spectator_frame[i]) {
                g.spectator_frame[i] = 0;
                g.spectator_cheer[i] = -2;
            }
        }
    }
    for (std::size_t i = 0; i < 2; ++i) {
        const auto& sp = t.spectators[i];
        Rect r{};
        if (i == 0) {   // the first spectator's cell starts one pixel in
            r.left = g.spectator_frame[i] * sp.w + 1;
            r.right = sp.w + r.left - 1;
        } else {
            r.left = g.spectator_frame[i] * sp.w;
            r.right = sp.w + r.left;
        }
        r.bottom = sp.h;
        h.blt_fast(Surface::Spectator, int(i), sp.x, sp.y, r);
    }
    for (std::size_t i = 0; i < 3; ++i) {
        const auto& o = t.objects[i];
        if (I32(i) == g.hole) {
            if (i == 0) {
                const Rect r{g.hit_frame[0] * 0xC6, 0, g.hit_frame[0] * 0xC6 + 0xC6, 0xA5};
                if (3 < ++g.hit_tick[0]) {
                    g.hit_tick[0] = 0;
                    if (0x12 < ++g.hit_frame[0]) g.hit_frame[0] = 0;
                }
                h.blt_fast(Surface::ObjectHit, 0, o.x - 0x23, o.y + 2, r);
            } else {
                const Rect r{o.w * g.hit_frame[i], 0, o.w + o.w * g.hit_frame[i], o.h};
                if (3 < ++g.hit_tick[i]) {
                    g.hit_tick[i] = 0;
                    if (o.frames <= ++g.hit_frame[i]) g.hit_frame[i] = 0;
                }
                h.blt_fast(Surface::Object, int(i), o.x, o.y, r);
            }
        } else {
            if (i == 0 && 3 < ++g.idle_tick[0]) {
                g.idle_tick[0] = 0;
                if (o.frames <= ++g.idle_frame[0]) g.idle_frame[0] = 0;
            }
            const Rect r{g.idle_frame[i] * o.w, 0, o.w + g.idle_frame[i] * o.w, o.h};
            h.blt_fast(Surface::Object, int(i), o.x, o.y, r);
        }
    }
    if (g.phase != 0)
        h.blt_fast(Surface::PowerBar, 0, 0x53, 0x1A0, Rect{0, 0, (g.power * 0x101) / 1000, 0x35});
}

I32 hole_distance(const State& g, const Object& o) {
    return ftol(distance(ftol(g.ball_x), ftol(g.ball_y), o.hole_x(), o.hole_y()));
}

// --------------------------------------------------------------- 00415080
void gameplay(State& g, const Tables& t, Host& h, const Input& in) {
    switch (g.phase) {
    case 0:   // aiming
        if (in.release) {
            g.phase = 1;
            g.hole = -1;
            g.spectator_cheer = {-1, -1};
        }
        g.aim = 0x58 - in.cursor_x / 7;
        if (g.aim < 0) g.aim = 0;
        else if (0x57 < g.aim) g.aim = 0x58;
        if (in.keys & 0xA) {
            if (--g.aim < 0) g.aim = 0;
        } else if (in.keys & 0x5) {
            if (0x57 < ++g.aim) g.aim = 0x58;
        }
        return;
    case 1:   // the power bar swings until the next press
        g.power += t.power_speed[std::size_t(g.difficulty)] * g.power_dir;
        if (1000 < g.power) {
            g.power = 1000;
            g.power_dir = -g.power_dir;
        } else if (g.power < 0) {
            g.power = 0;
            g.power_dir = -g.power_dir;
        }
        if (in.press) {
            g.bounces = 0;
            g.phase = 2;
        }
        return;
    case 2:
        g.height = 0;
        g.rising = 1;
        g.speed = g.power / 3 + 500;
        g.bounce = ((g.power / 2 + 500) * 16) / 1000;
        g.lift = g.bounce;
        g.angle = ftol(double(g.aim) / 2.0) << 1;
        g.swing_tick = 0;
        g.phase = 99;
        return;
    case 99:  // Bob's swing: 8 frames of 9 ticks
        if (++g.swing_tick <= 8) return;
        g.swing_tick = 0;
        if (8 <= ++g.bob_frame) g.phase = 3;
        return;
    case 3: {  // flight
        if (8 < ++g.swing_tick) {
            g.swing_tick = 0;
            if (t.bob_frames <= ++g.bob_frame) g.bob_frame = t.bob_frames - 1;
        }
        // Fullscreen moves on every other frame, windowed on 9 of 10.
        const I32 counter = g.flight_counter++;
        if (in.windowed ? counter % 10 == 0 : (counter & 1) == 0) return;
        float c{}, s{};
        vector_from_degrees(c, s, g.angle, g.speed / 0x50);
        g.ball_x = static_cast<float>(double(g.ball_x) + double(c));
        g.ball_y = static_cast<float>(double(g.ball_y) - double(s));
        I32 drag = ftol(double(g.speed) * 0.012);   // 0x0043B3B0
        if (drag < 10) drag = 10;
        g.speed -= drag;
        if (g.speed < 0x14) {
            g.speed = 0;
            g.phase += 1;
        }
        bool landed = false;
        if (0 < g.height || 0 < g.lift) {
            const I32 step = g.lift < 8 ? g.lift : 8;
            if (g.rising == 1) {
                g.height += step;
                if (--g.lift == 0) {
                    g.rising = -1;
                    g.lift = g.bounce;
                }
            } else {
                g.height -= step;
                if (0 < g.height) return;
                if (g.bounces < I32(g.bounce_points.size()))
                    g.bounce_points[std::size_t(g.bounces)] = {ftol(g.ball_x), ftol(g.ball_y)};
                g.bounces += 1;
                g.bounce -= g.bounce / 3;
                g.height = 0;
                g.rising = 1;
                g.lift = g.bounce < 3 ? 0 : g.bounce;
                landed = true;
            }
        }
        if (!landed && g.height != 0) return;
        for (const auto& o : t.objects) {
            if (hole_distance(g, o) < 0xF) {
                g.phase += 1;
                g.holes_in += 1;
                g.speed = 0;
            }
        }
        return;
    }
    case 4:
        g.bob_frame = 0;
        g.hole = -1;
        for (I32 i = 0; i < 3; ++i) {
            const auto& o = t.objects[std::size_t(i)];
            if (distance(ftol(g.ball_x), ftol(g.ball_y), o.hole_x(), o.hole_y()) < 15.0) {
                g.ball_x = static_cast<float>(o.hole_x());
                g.ball_y = static_cast<float>(o.hole_y());
                g.hole = i;
            }
        }
        g.phase += 1;
        return;
    case 5: {  // Bob's comment on the shot
        if (g.hole != -1) g.score += 1 + g.hole * 2;
        int id;
        if (g.shots == 1) {
            id = g.score < 5 ? 0x87 : odd(h.rand()) + 0x85;
        } else if (g.hole != -1) {
            id = h.rand() % 0xC + 0x66;
        } else {
            (void)distance(ftol(g.ball_x), ftol(g.ball_y), t.tee_x(), t.tee_y());   // discarded
            const I32 target = g.aim < 24 ? 0 : (g.aim < 50) + 1;          // 0x004437D8/DC
            const auto& o = t.objects[std::size_t(target)];
            const double miss = distance(ftol(g.ball_x), ftol(g.ball_y), o.hole_x(), o.hole_y());
            // 004156D6: ecx holds 1 when the ball is past the hole, else the
            // hole's x, and the voice choice tests ecx == 1.
            const bool beyond = float(o.hole_x()) < g.ball_x || o.hole_x() == 1;
            static constexpr std::array<I32, 3> centre{{0, 0x3C, 0x22}};
            const I32 off = std::abs(centre[std::size_t(target)] - g.aim);
            if ((target == 2 && 6 < off) || (target != 2 && 10 < off)) {
                id = odd(h.rand()) == 0 ? 0x75 : 0x72;   // wrong direction
            } else if (miss < 50.0) {
                id = (h.rand() & 3) + 0x77;               // close
            } else if (beyond) {
                id = odd(h.rand()) + 0x83;                // too far
            } else {
                id = odd(h.rand()) + 0x81;                // too short
            }
        }
        h.play(id, 0x32, 1);
        g.bounces = 0;
        g.phase += 1;
        return;
    }
    case 6:
        g.shots -= 1;
        g.power = 0;
        g.ball_x = static_cast<float>(t.tee_x());
        g.ball_y = static_cast<float>(t.tee_y());
        g.phase = 0;
        g.power_dir = 1;
        return;
    default:
        return;
    }
}

}  // namespace

Tables load_tables(const std::string& text) {
    Tables t;
    std::istringstream in(text);
    const auto d = [&](I32& v) { I32 x; if (in >> x) v = x; };
    const auto s = [&](std::string& v) { std::string x; if (in >> x) v = x; };
    d(t.bob_x); d(t.bob_y);
    s(t.bob_path);
    d(t.rotations);
    d(t.bob_w); d(t.bob_h);
    d(t.bob_frames);
    d(t.ball_dx); d(t.ball_dy);
    t.ball_dx -= 2;
    t.ball_dy -= 5;
    t.bob_w = 0x85;   // 133
    t.bob_h = 0xAE;   // 174
    for (auto& o : t.objects) {
        d(o.x); d(o.y);
        s(o.path);
        d(o.w); d(o.h);
        d(o.hole_dx); d(o.hole_dy);
        d(o.frames);
        d(o.repeats);
    }
    for (auto& sp : t.spectators) {
        s(sp.path);
        d(sp.x); d(sp.y);
        d(sp.w); d(sp.h);
        d(sp.frames);
    }
    for (auto& v : t.attempts) d(v);
    for (auto& v : t.power_speed) d(v);
    d(t.ball_w); d(t.ball_h);
    d(t.ball_frames);
    d(t.trail_x); d(t.trail_y);
    d(t.final_x); d(t.final_y);
    return t;
}

void initialize(State& g, const Tables& t, int difficulty) {
    g.difficulty = difficulty;   // 0x0051C284, set by the difficulty menu
    g.hole = -1;
    g.spectator_frame = {0, 0, 0};
    g.bob_frame = 0;
    g.holes_in = 0;
    g.score = 0;
    g.spectator_wait = {5, 7, 9};
    g.spectator_cheer = {-1, -1};
    g.ball_x = static_cast<float>(t.tee_x());
    g.ball_y = static_cast<float>(t.tee_y());
    g.hit_tick = {0, 0, 0};
    g.hit_frame = {0, 0, 0};
    g.idle_tick = {0, 0, 0};
    g.idle_frame = {0, 0, 0};
    g.shots = 5;
    g.height = 0;
    g.phase = 0;
    g.power = 0;
    g.power_dir = 1;
    g.bob_x = t.bob_x;
    g.bob_y = t.bob_y;
    g.aim = 0x3C;
    g.startup_pending = 1;
    g.intro_stage = 1;
}

Frame update_activity(State& g, const Tables& t, Host& h, const Input& in) {
    if (0 < g.shots) {
        g.cursor_shown = 400 < in.cursor_y;
        draw(g, t, h);
        gameplay(g, t, h, in);
        if (g.intro_stage == 1) {
            if (g.startup_pending == 1) {
                g.startup_pending = 0;
                h.start_activity_music();
                h.play(0x7B, 0x32, 1, true);
                return Frame::Continue;
            }
            if (!h.any_playing()) {
                g.intro_stage = 2;
                h.play(0x65, 0x32, 1, true);
            }
        }
        return Frame::Continue;
    }
    g.cursor_shown = 1;
    if (h.any_playing()) {
        draw(g, t, h);
        return Frame::Continue;
    }
    return Frame::Finished;
}

}  // namespace btb::golf_retail
