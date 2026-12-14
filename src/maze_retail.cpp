#include "btb/maze_retail.hpp"

#include "btb/retail_maze_math.hpp"

#include <cmath>
#include <cstdlib>

namespace btb::maze_retail {
namespace {

using I32 = std::int32_t;
using U32 = std::uint32_t;
using retail_maze_math::angle;
using retail_maze_math::distance;
using retail_maze_math::ftol;
using retail_maze_math::kDegToRad;

struct Ctx {
    State& g;
    ProcessStatics& p;
    const Tables& t;
    Host& h;
    const Input& in;

    const Node& node(I32 screen, I32 index) const {
        return t.nodes[static_cast<std::size_t>(screen)][static_cast<std::size_t>(index)];
    }
    const Node& here(I32 index) const { return node(g.screen, index); }
    Slot& slot(I32 screen, I32 i) {
        return g.slots[static_cast<std::size_t>(screen)][static_cast<std::size_t>(i)];
    }
    const Spot& spot(I32 screen, I32 i) const {
        return t.spots[static_cast<std::size_t>(screen)][static_cast<std::size_t>(i)];
    }
};

// --------------------------------------------------------------- 0041AEB0
void debounce(State& g, I32& dx, I32& dy) {
    g.hist_x[0] = g.hist_x[1];
    g.hist_x[1] = g.hist_x[2];
    g.hist_x[2] = dx;
    g.hist_y[0] = g.hist_y[1];
    g.hist_y[1] = g.hist_y[2];
    g.hist_y[2] = dy;
    bool stable_x = true, stable_y = true;
    for (int i = 0; i < 3; ++i) {
        if (g.hist_x[static_cast<std::size_t>(i)] != g.hist_x[0]) stable_x = false;
        if (g.hist_y[static_cast<std::size_t>(i)] != g.hist_y[0]) stable_y = false;
    }
    if (!stable_x || !stable_y) {
        dx = 0;
        dy = 0;
    }
}

// --------------------------------------------------------------- 0041AF60
void compute_input_direction(Ctx& c, I32& dx, I32& dy) {
    auto& g = c.g;
    const I32 cx = c.in.cursor_x, cy = c.in.cursor_y;
    if (g.mouse_mode == 1) {
        if (c.in.keys != 0) g.mouse_mode = 0;
        const I32 bx = ftol(g.x), by = ftol(g.y);
        if (!(distance(cx, cy, bx, by) > 6.0)) return;
        const double r = double(angle(bx, by, cx, cy)) * double(kDegToRad);
        const float s = static_cast<float>(std::sin(r));
        const float co = static_cast<float>(std::cos(r));
        if (std::fabs(s) > 0.25) dx = s <= 0.0f ? -1 : 1;
        if (std::fabs(co) > 0.25) {
            if (co > 0.0f) {
                dy = 1;
                debounce(g, dx, dy);
                c.p.capture_radius = 4;
                return;
            }
            dy = -1;
        }
        debounce(g, dx, dy);
        c.p.capture_radius = 4;
        return;
    }
    if (cx != g.mouse_x || cy != g.mouse_y) g.mouse_mode = 1;
    g.mouse_x = cx;
    g.mouse_y = cy;
    if (c.in.keys & 2) dx = 1;
    else if (c.in.keys & 1) dx = -1;
    if (c.in.keys & 8) dy = -1;
    else if (c.in.keys & 4) dy = 1;
    c.p.capture_radius = 4;
}

void step_toward(Ctx& c, I32 tx, I32 ty) {
    auto& g = c.g;
    const double r = double(angle(ftol(g.x), ftol(g.y), tx, ty)) * double(kDegToRad);
    const double speed = c.t.player_speed;
    g.y = static_cast<float>(double(g.y) - std::cos(r) * speed);
    g.x = static_cast<float>(std::sin(r) * speed + double(g.x));
}

// --------------------------------------------------------------- 0041B140
void update_player_movement(Ctx& c) {
    auto& g = c.g;
    const float speed = c.t.player_speed;
    g.prev_x = g.x;
    g.prev_y = g.y;
    I32 dx = 0, dy = 0;
    bool at_same_node = false;
    I32 candidate = -1;
    if (g.frozen != 0) return;
    compute_input_direction(c, dx, dy);
    const I32 bx = ftol(g.x), by = ftol(g.y);
    I32 s = g.screen;
    double d = distance(bx, by, c.here(g.node).x, c.here(g.node).y);
    if (d < 30.0 && double(c.p.capture_radius) < d && g.mouse_mode == 0) candidate = g.node;

    bool reached = false;
    if (double(c.p.capture_radius) < d) {
        if (30.0 < d) c.p.last_node = -1;
        for (int i = 0; i < 4; ++i) {
            const I32 next = c.node(s, g.node).links[static_cast<std::size_t>(i)];
            if (next != -1) {
                const double dn = distance(bx, by, c.node(s, next).x, c.node(s, next).y);
                if (dn < double(c.p.capture_radius)) {
                    candidate = -1;
                    c.p.last_node = next;
                    g.node = next;
                    reached = true;
                    break;
                }
                if (dn < 30.0 && g.mouse_mode == 0) candidate = next;
            }
        }
    } else {
        if (c.p.last_node == g.node) {
            at_same_node = true;
        } else {
            c.p.last_node = g.node;
        }
        reached = true;
    }
    if (reached) {   // LAB_0041b304
        s = g.screen;
        if (g.node != -1) {
            const U32 type = static_cast<U32>(c.here(g.node).type);
            if ((type & 0xF80) == 0) {
                g.allowed = static_cast<U32>(c.here(g.node).direction_bits);
            } else {
                g.spud_offscreen = c.t.spawn_delay[static_cast<std::size_t>(g.difficulty)];
                if (g.spud_phase == 0) g.spud_spawn = g.spud_offscreen;
                g.previous_screen = g.screen;
                c.p.last_node = -1;
                if (type & 0x80) {
                    g.node = 0;
                    g.screen = 0;
                    g.x = static_cast<float>(double(c.node(0, 0).x) - 25.0);
                    g.y = static_cast<float>(c.node(0, 0).y);
                } else if (type & 0x100) {
                    g.node = 0;
                    g.screen = 2;
                    g.x = static_cast<float>(double(c.node(2, 0).x) + 25.0);
                    g.y = static_cast<float>(c.node(2, 0).y);
                } else if (type & 0x200) {
                    const bool from_left = g.screen == 0;
                    g.screen = 1;
                    if (from_left) {
                        g.node = 0;
                        g.x = static_cast<float>(double(c.node(1, 0).x) + 25.0);
                        g.y = static_cast<float>(c.node(1, 0).y);
                    } else {
                        g.node = 0xF;
                        g.x = static_cast<float>(double(c.node(1, 0xF).x) - 25.0);
                        g.y = static_cast<float>(c.node(1, 0xF).y);
                    }
                }
                g.allowed = 10;
                g.sliding = 1;
                s = g.screen;
                g.next_screen = g.screen;
            }
        }
    }

    // Steering onto a link while between nodes.
    if (candidate != -1) {
        const Node& n = c.node(s, candidate);
        const auto vertical = [&] {
            float off = g.y - static_cast<float>(n.y);
            if (off < 0.0f) off = -off;
            if (1.9 < off) {
                if (g.y <= static_cast<float>(n.y)) {
                    g.y = speed + g.y;
                    g.facing = 2;
                } else {
                    g.y = g.y - speed;
                    g.facing = 0;
                }
            }
        };
        const auto horizontal = [&] {
            float off = g.x - static_cast<float>(n.x);
            if (off < 0.0f) off = -off;
            if (1.9 < off) {
                if (g.x <= static_cast<float>(n.x)) {
                    g.x = speed + g.x;
                    g.facing = 1;
                } else {
                    g.x = g.x - speed;
                    g.facing = 3;
                }
            }
        };
        if (dx == 1) {
            if (dy == 0 && n.links[1] != -1) vertical();
        } else if (dx == -1) {
            if (dy == 0 && n.links[3] != -1) vertical();
        } else if (dx == 0) {
            if (dy == 1) {
                if (n.links[0] != -1) horizontal();
            } else if (dy == -1 && (n.links[2] != -1 || g.y < static_cast<float>(n.y))) {
                horizontal();
            }
        }
    }

    const auto right_left = [&](U32 bits) {
        if (dx == 1) {
            if (bits & 2) {
                g.x = speed + g.x;
                g.facing = 1;
                g.allowed = 10;
                g.axis = 10;
            }
        } else if (dx == -1 && (bits & 8)) {
            g.x = g.x - speed;
            g.facing = 3;
            g.allowed = 10;
            g.axis = 10;
        }
    };

    U32 bits = g.allowed;
    if (!at_same_node) {
        if ((g.axis & 2) == 0) {
            right_left(g.allowed);
            if (dy == 1) {
                if (g.allowed & 1) {
                    const Node& cur = c.node(s, g.node);
                    I32 next = cur.links[0];
                    if (next == -1) {
                        if (g.y <= static_cast<float>(cur.y)) return;
                        next = g.node;
                    }
                    const Node& to = c.node(s, next);
                    I32 tx = to.x, ty = to.y;
                    if (g.y < static_cast<float>(to.y)) {
                        tx = cur.x;
                        ty = cur.y;
                    }
                    if (distance(ftol(g.x), ftol(g.y), tx, ty) <= 2.0) g.y = g.y - speed;
                    else step_toward(c, tx, ty);
                    g.allowed = 5;
                    g.axis = 5;
                    g.facing = 0;
                    s = g.screen;
                }
            } else if (dy == -1 && (g.allowed & 4)) {
                const Node& cur = c.node(s, g.node);
                I32 next = cur.links[2];
                if (next == -1) {
                    if (static_cast<float>(cur.y) <= g.y) return;
                    next = g.node;
                }
                const Node& to = c.node(s, next);
                if (distance(ftol(g.x), ftol(g.y), to.x, to.y) <= 2.0) g.y = speed + g.y;
                else step_toward(c, to.x, to.y);
                g.allowed = 5;
                g.axis = 5;
                g.facing = 2;
                s = g.screen;
            }
            goto snap;
        }
        if (dy == 1) {
            if (g.allowed & 1) {
                g.y = g.y - speed;
                g.facing = 0;
                g.axis = 5;
                g.allowed = 5;
                bits = g.allowed;
            }
        } else if (dy == -1 && (g.allowed & 4)) {
            g.y = speed + g.y;
            g.facing = 2;
            g.axis = 5;
            g.allowed = 5;
            bits = g.allowed;
        }
    } else {
        if ((g.axis & 1) == 0) {
            right_left(g.allowed);
            if (dy == 1) {
                if (g.allowed & 1) {
                    g.y = g.y - speed;
                    g.facing = 0;
                    g.allowed = 5;
                    g.axis = 5;
                }
            } else if (dy == -1 && (g.allowed & 4)) {
                g.y = speed + g.y;
                g.facing = 2;
                g.allowed = 5;
                g.axis = 5;
            }
            goto snap;
        }
        if (dy == 1) {
            if (g.allowed & 1) {
                I32 next = c.node(s, g.node).links[0];
                if (next == -1) next = g.node;
                const Node& to = c.node(s, next);
                if (distance(ftol(g.x), ftol(g.y), to.x, to.y) <= 2.0) g.y = g.y - speed;
                else step_toward(c, to.x, to.y);
                g.facing = 0;
                g.axis = 5;
                g.allowed = 5;
                s = g.screen;
                bits = 0;
            }
        } else if (dy == -1 && (g.allowed & 4)) {
            I32 next = c.node(s, g.node).links[2];
            if (next == -1) next = g.node;
            const Node& to = c.node(s, next);
            if (distance(ftol(g.x), ftol(g.y), to.x, to.y) <= 2.0) g.y = speed + g.y;
            else step_toward(c, to.x, to.y);
            g.facing = 2;
            g.axis = 5;
            g.allowed = 5;
            s = g.screen;
            bits = 0;
        }
    }
    right_left(bits);   // joined_r0x0041bbf2

snap: {  // LAB_0041bd09
        const Node& n = c.node(s, g.node);
        s = g.screen;
        if (distance(ftol(g.x), ftol(g.y), n.x, n.y) < 8.0) {
            const Node& m = c.here(g.node);
            if ((g.axis & 1) == 0) {
                const float line = static_cast<float>(m.y);
                I32 off = ftol(double(g.y) - double(line));
                if (off < 0) off = -off;
                if (1 < off) {
                    if (line <= g.y) {
                        if (line < g.y) g.y = static_cast<float>(double(g.y) - 1.0);
                    } else {
                        g.y = static_cast<float>(double(g.y) + 1.0);
                    }
                }
            } else {
                const float line = static_cast<float>(m.x);
                I32 off = ftol(double(g.x) - double(line));
                if (off < 0) off = -off;
                if (1 < off) {
                    if (line <= g.x) {
                        if (line < g.x) g.x = static_cast<float>(double(g.x) - 1.0);
                    } else {
                        g.x = static_cast<float>(double(g.x) + 1.0);
                    }
                }
            }
        }
    }

    // Loading a box: drive over a waiting or a dropped one.
    for (int i = 0; i < kSlots; ++i) {
        Slot& sl = c.slot(s, i);
        if (sl.location == -1) continue;
        I32 tx, ty;
        if (sl.status == 1) {
            tx = c.spot(s, sl.location).x;
            ty = c.spot(s, sl.location).y;
        } else if (sl.status == 3) {
            tx = sl.x;
            ty = sl.y;
        } else {
            continue;
        }
        if (distance(tx, ty, ftol(g.x), ftol(g.y)) < 46.0) {
            sl.status = 0;
            g.remaining -= 1;
            g.frozen = 1;
            g.frame = 3;
        }
    }
}

// --------------------------------------------------------------- 0041BF80
void draw_timer(Ctx& c, I32 collected) {
    auto& g = c.g;
    const std::int64_t delta = (c.h.system_time_ms() - g.start_ms) * 10000;
    I32 elapsed = static_cast<I32>(delta / 10000000);
    g.timer = (g.bonus + g.budget) - elapsed;
    if (1 < g.last_timer - g.timer) {
        g.budget += g.last_timer - g.timer;
        g.timer = (g.budget + g.bonus) - elapsed;
    }
    g.last_timer = g.timer;
    const I32 width = ftol(double(g.timer) / double(g.initial_timer) * 102.0);
    c.h.blt_fast(Surface::Timer, 0, 0x1A6, 0x1AE, Rect{0, 0, width, 0x19}, true);
    const I32 count = kBoxCounts[static_cast<std::size_t>(g.difficulty)];
    const I32 x0 = 0xF4 - (count / 2) * 0x14;
    I32 col = 0, row = 0;
    for (I32 i = 0; i < count; ++i) {
        if (0xFA < col) {
            col = 0;
            row = 0x14;
        }
        c.h.blt_fast(i < collected ? Surface::SmallBox : Surface::BoxGhost, 0, x0 + col, row + 0x1AE,
                     std::nullopt, true);
        col += 0x14;
    }
}

void draw_boxes(Ctx& c, I32 screen) {
    for (int i = 0; i < kSlots; ++i) {
        const Slot& sl = c.slot(screen, i);
        I32 x, y;
        if (sl.location != -1 && sl.status == 1) {
            x = c.spot(screen, sl.location).x;
            y = c.spot(screen, sl.location).y;
        } else if (sl.status == 3) {
            x = sl.x;
            y = sl.y;
        } else {
            continue;
        }
        c.h.blt_fast(Surface::Box, 0, x - 8 + c.g.offset_new, y - 8, std::nullopt, true);
    }
}

void play_load_voice(Ctx& c) {
    auto& g = c.g;
    int id;
    if (g.collected_voices < 6) id = g.collected_voices + 0x4D;
    else id = (c.h.rand() & 1) + 0x51;
    c.h.play(id, 10, 1);
}

void draw_spud(Ctx& c, I32 offset) {
    auto& g = c.g;
    const I32 dir = g.spud_dir == 4 ? 3 : g.spud_dir;
    Rect r{g.spud_frame << 7, dir << 7, (g.spud_frame + 1) * 0x80, (dir + 1) * 0x80};
    const I32 next = g.spud_frame + 1;
    g.spud_prev_x = g.spud_x;
    g.spud_prev_y = g.spud_y;
    if (0 < g.remaining && -1 < g.timer) {
        g.spud_wait -= 1;
        if (g.spud_wait < 1) {
            g.spud_frame = next;
            if (g.spud_roaming == 1) {
                if (0xD < next) g.spud_frame = 7;
            } else if (6 < next) {
                g.spud_frame = 0;
            }
            g.spud_wait = g.anim_delay;
        }
    }
    const I32 y = ftol(double(g.spud_y) - 64.0);
    const I32 x = ftol(double(offset) + double(g.spud_x) - 64.0);
    c.h.blit_keyed_clipped(Surface::Spud, x, y, r);
}

// --------------------------------------------------------------- 0041C110
void draw_activity(Ctx& c) {
    auto& g = c.g;
    if (g.sliding == 0) c.h.blt_fast(Surface::Screen, g.screen, 0, 0, std::nullopt, false);
    draw_boxes(c, g.screen);
    if (g.sliding != 0) {
        g.offset_new = g.offset_old;
        if (1 < g.spud_phase && g.spud_screen == g.previous_screen) draw_spud(c, g.offset_old);
        draw_boxes(c, g.previous_screen);
        return;
    }
    g.anim_delay = 10;
    if (g.prev_x == g.x && g.prev_y == g.y) {
        if (g.frozen != 0) {
            g.frame_wait -= 1;
            if (g.frame_wait < 1) {
                g.frame += 1;
                if (7 < g.frame) {
                    g.frozen = 0;
                    g.frame = 0;
                    play_load_voice(c);
                    g.collected_voices += 1;
                }
                g.frame_wait = 0x14;
            }
        }
    } else if (g.frozen == 0) {
        g.frame_wait -= 1;
        if (g.frame_wait < 1) {
            g.frame += 1;
            if (g.last_drive_frame < g.frame) g.frame = 0;
            g.frame_wait = 10;
        }
    } else {
        g.frame_wait -= 1;
        if (g.frame_wait < 1) {
            g.frame += 1;
            if (7 < g.frame) {
                g.frozen = 0;
                g.frame = 0;
                play_load_voice(c);
            }
            g.collected_voices += 1;
            g.frame_wait = g.anim_delay;
        }
    }
    const I32 facing = g.facing == 4 ? 3 : static_cast<I32>(g.facing);
    Rect r{g.frame << 7, facing << 7, (g.frame + 1) * 0x80, (facing + 1) * 0x80};
    const I32 py = ftol(double(g.y) - 64.0);
    const I32 px = ftol(double(g.x) - 65.0);
    c.h.blit_keyed_clipped(Surface::Player, px, py, r);
    if (1 < g.spud_phase && g.spud_screen == g.screen) draw_spud(c, g.offset_new);
    draw_timer(c, kBoxCounts[static_cast<std::size_t>(g.difficulty)] - g.remaining);
}

// --------------------------------------------------------------- 0041C710
void draw_screen_transition(Ctx& c) {
    auto& g = c.g;
    auto& spd = c.p.slide_speed;
    c.h.blt_fast(Surface::Screen, g.previous_screen, 0, 0, Rect{0, 0, 0x280, 0x1E0}, false);
    draw_timer(c, kBoxCounts[static_cast<std::size_t>(g.difficulty)] - g.remaining);
    bool rightward;
    if (g.sliding == 1) {
        g.sliding = 2;
        if (g.previous_screen == 0 || (g.previous_screen == 1 && g.next_screen == 2)) {
            g.slide_a = {0x15, 0x14, 0x26C, 400};
            g.slide_sense = 1;
            g.slide_b = {0x14, 0x14, 0x15, 400};
            rightward = true;
        } else {
            g.slide_a = {0x26B, 0x14, 0x26C, 400};
            g.slide_b = {0x14, 0x14, 0x26C, 400};
            g.slide_sense = -1;
            spd = 10;
            rightward = false;
        }
    } else {
        rightward = 0 < g.slide_sense;
    }
    I32 remaining_px;
    if (rightward) {   // LAB_0041c850
        g.slide_a.left += spd / 5;
        g.slide_b.right += spd / 5;
        remaining_px = 0x26C - g.slide_b.right;
        g.offset_old = 0x14 - g.slide_a.left;
        if (0x26B < g.slide_b.right) {
            g.slide_sense = 0;
            g.sliding = 0;
        }
        g.offset_new = remaining_px;
        c.h.blt_fast(Surface::Screen, g.previous_screen, 0x14, 0x14,
                     Rect{g.slide_a.left, g.slide_a.top, g.slide_a.right, g.slide_a.bottom}, false);
        c.h.blt_fast(Surface::Screen, g.next_screen, (g.slide_a.right - g.slide_a.left) + 0x14, 0x14,
                     Rect{g.slide_b.left, g.slide_b.top, g.slide_b.right, g.slide_b.bottom}, false);
    } else {
        g.slide_a.left -= spd / 5;
        g.slide_b.right -= spd / 5;
        g.offset_new = 0x14 - g.slide_a.left;
        g.offset_old = g.slide_a.right - g.slide_a.left;
        remaining_px = g.slide_b.right - 0x14;
        if (g.slide_b.right < 0x15) {
            g.slide_sense = 0;
            g.sliding = 0;
        }
        c.h.blt_fast(Surface::Screen, g.next_screen, 0x14, 0x14,
                     Rect{g.slide_a.left, g.slide_a.top, g.slide_a.right, g.slide_a.bottom}, false);
        c.h.blt_fast(Surface::Screen, g.previous_screen, (g.slide_a.right - g.slide_a.left) + 0x14, 0x14,
                     Rect{g.slide_b.left, g.slide_b.top, g.slide_b.right, g.slide_b.bottom}, false);
    }
    if (spd < 200) spd += 1;
    if (remaining_px < spd) spd = remaining_px;
    if (spd < 10) spd = 10;
}

// ------------------------------------------------- 0041C9F0 / 0041CBE0
void search_path(Ctx& c, I32 depth, I32 target, I32 cost, I32 link) {
    auto& g = c.g;
    g.search_calls += 1;
    if (link >= 4) return;
    I32 ebx = depth;
    for (;;) {
        bool advanced = false;
        float leg{};
        while (!advanced) {
            if (link >= 4) return;
            const I32 next = c.here(g.path[static_cast<std::size_t>(ebx)])
                                 .links[static_cast<std::size_t>(link)];
            if (next != -1) {
                if (ebx >= 0x14) return;
                g.path[static_cast<std::size_t>(ebx + 1)] = next;
                ebx += 1;
                if (ebx > g.max_depth) g.max_depth = ebx;
                bool cycle = false;
                for (I32 k = ebx - 1; k >= 0; --k)
                    if (g.path[static_cast<std::size_t>(ebx)] == g.path[static_cast<std::size_t>(k)])
                        cycle = true;
                if (cycle) {
                    ebx -= 1;
                } else {
                    const Node& from = c.here(g.path[static_cast<std::size_t>(ebx - 1)]);
                    const Node& to = c.here(g.path[static_cast<std::size_t>(ebx)]);
                    const double d = distance(to.x, to.y, from.x, from.y);
                    leg = static_cast<float>(d);
                    advanced = true;
                    cost += ftol(d);
                    if (g.best_cost < cost) return;
                }
            }
            link += 1;
        }
        if (g.path[static_cast<std::size_t>(ebx)] == target) {
            if (cost < g.best_cost) {
                g.best_cost = cost;
                for (I32 k = 0; k <= ebx; ++k)
                    g.best[static_cast<std::size_t>(k)] = g.path[static_cast<std::size_t>(k)];
                g.best_last = ebx;
            }
            return;
        }
        search_path(c, ebx, target, cost, 0);
        ebx -= 1;
        cost -= ftol(double(leg));
        if (link >= 4) return;
    }
}

void find_shortest_path(Ctx& c, I32 start, I32 target) {
    c.g.best_cost = 0x98967F;
    c.g.path[0] = start;
    search_path(c, 0, target, 0, 0);
}

// --------------------------------------------------------------- 00423260
I32 distance_to_node(Ctx& c, I32 node) {
    const Node& n = c.here(node);
    return ftol(distance(ftol(c.g.spud_x), ftol(c.g.spud_y), n.x, n.y));
}

// --------------------------------------------------------------- 0041CC20
void move_spud(Ctx& c, I32 node, I32 speed) {
    auto& g = c.g;
    const Node& n = c.here(node);
    (void)distance(ftol(g.spud_x), ftol(g.spud_y), n.x, n.y);   // result discarded
    const double r = double(angle(ftol(g.spud_x), ftol(g.spud_y), n.x, n.y)) * double(kDegToRad);
    g.spud_y = static_cast<float>(double(g.spud_y) - std::cos(r) * double(speed));
    g.spud_x = static_cast<float>(std::sin(r) * double(speed) + double(g.spud_x));
}

void face_next(Ctx& c) {
    auto& g = c.g;
    g.spud_dir = 0;
    const auto& links = c.here(g.best[0]).links;
    while (g.spud_dir < 4 && links[static_cast<std::size_t>(g.spud_dir)] != g.best[1]) g.spud_dir += 1;
}

void follow_path_step(Ctx& c) {
    auto& g = c.g;
    g.spud_target += 1;
    g.spud_dir = 0;
    g.spud_node = g.best[static_cast<std::size_t>(g.spud_target)];
    const auto& links = c.here(g.spud_node).links;
    const I32 next = g.best[static_cast<std::size_t>(g.spud_target + 1)];
    while (g.spud_dir < 4 && links[static_cast<std::size_t>(g.spud_dir)] != next) g.spud_dir += 1;
}

I32 exit_node(Ctx& c) {
    if (c.g.screen != 1) return 0;
    return (c.h.rand() & 1) == 1 ? 0 : 0xF;
}

// A neighbour Spud may wander to: not Bob's node or any of its links.
bool clear_of_bob(Ctx& c, I32 n) {
    if (n == c.g.node) return false;
    const auto& bob = c.here(c.g.node).links;
    return n != bob[0] && n != bob[1] && n != bob[2] && n != bob[3] && n != -1;
}

// --------------------------------------------------------------- 0041CCB0
void update_spud(Ctx& c) {
    auto& g = c.g;
    const auto d = static_cast<std::size_t>(g.difficulty);
    if (!(g.spud_screen == g.screen || g.spud_phase < 2)) {
        g.spud_offscreen -= 1;
        if (g.spud_offscreen < 0) {
            g.spud_phase = 1;
            c.slot(g.spud_screen, g.spud_slot).status = 1;
        }
        return;
    }
    switch (g.spud_phase) {
    case 0:
        if (c.t.spawn_delay[d] == -1) return;
        g.spud_spawn -= 1;
        if (g.spud_spawn < 1) g.spud_phase = 1;
        break;
    case 1: {
        g.spud_screen = g.screen;
        g.spud_hit = 0;
        g.spud_node = g.screen == 1 ? ((c.h.rand() & 1) == 1 ? 0 : 0xF) : 0;
        g.spud_dir = 1;
        g.spud_roaming = 0;
        g.spud_frame = 0;
        const Node& n = c.here(g.spud_node);
        g.spud_x = static_cast<float>(n.x);
        g.spud_y = static_cast<float>(n.y);
        g.spud_wait = c.t.spud_speed[d] / 2;
        I32 waiting = 0;
        for (int i = 0; i < kSlots; ++i) {
            const Slot& sl = c.slot(g.screen, i);
            if (-1 < sl.location && sl.status == 1) ++waiting;
        }
        if (waiting == 0) {
            g.spud_spawn = c.t.spawn_delay[d];
            g.spud_phase = 0;
            break;
        }
        c.h.play(0x58, 10, 1);
        const I32 pick = c.h.rand() % waiting;
        g.spud_slot = pick;
        for (I32 i = 0, k = 0; i < kSlots; ++i) {
            const Slot& sl = c.slot(g.screen, i);
            if (-1 < sl.location && sl.status == 1) {
                if (k == pick) {
                    g.spud_slot = i;
                    break;
                }
                ++k;
            }
        }
        const I32 target = c.spot(g.screen, c.slot(g.screen, g.spud_slot).location).node;
        find_shortest_path(c, g.spud_node, target);
        g.spud_target = 0;
        g.spud_phase = 2;
        face_next(c);
        break;
    }
    case 2:
        move_spud(c, g.best[static_cast<std::size_t>(g.spud_target + 1)], c.t.spud_speed[d]);
        if (distance_to_node(c, g.best[static_cast<std::size_t>(g.spud_target + 1)]) < 3) {
            follow_path_step(c);
            if (g.best_last <= g.spud_target) {
                Slot& sl = c.slot(g.screen, g.spud_slot);
                if (sl.status == 1) {
                    g.spud_phase = 4;
                    sl.status = 2;
                    c.h.play(0x59, 10, 1);
                    g.spud_frame += 7;
                } else {
                    g.spud_phase = 6;
                }
            }
        }
        break;
    case 3:
        g.spud_phase += 1;
        g.spud_hit = 0;
        break;
    case 4: {
        g.spud_hit = 0;
        static constexpr std::array<I32, 8> order{{0, 1, 2, 3, 0, 1, 2, 3}};
        const I32 r = c.h.rand() & 3;
        g.spud_dir = g.spud_dir + 2 > 3 ? g.spud_dir - 2 : g.spud_dir + 2;
        const auto& links = c.here(g.spud_node).links;
        const auto dir_at = [&](I32 k) { return order[static_cast<std::size_t>(r + k)]; };
        I32 k = 0;
        for (; k < 4; ++k)
            if (g.spud_dir != dir_at(k) && clear_of_bob(c, links[static_cast<std::size_t>(dir_at(k))])) break;
        if (k == 4) {
            for (k = 0; k < 4; ++k)
                if (clear_of_bob(c, links[static_cast<std::size_t>(dir_at(k))])) break;
            if (k == 4)
                for (k = 0; k < 4; ++k)
                    if (links[static_cast<std::size_t>(dir_at(k))] != -1) break;
        }
        c.p.nearest = 999999;
        g.spud_phase = 5;
        g.spud_dir = dir_at(k);
        g.spud_roaming = 1;
        g.spud_target = links[static_cast<std::size_t>(g.spud_dir)];
        g.spud_wait = c.t.spud_roam[d] / 2;
        break;
    }
    case 5: {
        move_spud(c, g.spud_target, (g.difficulty == 2) + 1);
        const I32 dist = distance_to_node(c, g.spud_target);
        if (dist < c.p.nearest) c.p.nearest = dist;
        if (dist < 3) {
            g.spud_node = g.spud_target;
            g.spud_phase = g.spud_hit != 0 ? 6 : 4;
            if (c.h.rand() % 0x1E == 0) c.h.play((c.h.rand() & 3) + 0x5A, 10, 1);
        }
        if (distance(ftol(g.x), ftol(g.y), ftol(g.spud_x), ftol(g.spud_y)) < 60.0 && g.spud_hit == 0) {
            g.spud_hit = 1;
            g.spud_roaming = 0;
            c.h.play((c.h.rand() & 1) + 0x5E, 10, 1);
            Slot& sl = c.slot(g.screen, g.spud_slot);
            sl.status = 3;
            sl.x = ftol(g.spud_x);
            sl.y = ftol(g.spud_y);
        }
        break;
    }
    case 6:
        g.spud_hit = 0;
        find_shortest_path(c, g.spud_node, exit_node(c));
        g.spud_target = 0;
        face_next(c);
        g.spud_phase = 7;
        g.spud_roaming = 0;
        g.spud_wait = c.t.spud_speed[d] / 2;
        break;
    case 7:
        move_spud(c, g.best[static_cast<std::size_t>(g.spud_target + 1)], c.t.spud_speed[d]);
        if (distance_to_node(c, g.best[static_cast<std::size_t>(g.spud_target + 1)]) < 3) {
            follow_path_step(c);
            if (g.best_last <= g.spud_target) {
                g.spud_phase = 0;
                g.spud_spawn = 500;
            }
        }
        break;
    default:
        break;
    }
    g.spud_prev_x = g.spud_x;
    g.spud_prev_y = g.spud_y;
}

int pick_distinct(Host& h, std::array<int, 4>& picked, int count) {
    int value;
    bool repeat;
    do {
        value = h.rand() & 3;
        repeat = false;
        for (int k = 0; k < count; ++k) repeat |= picked[static_cast<std::size_t>(k)] == value;
    } while (repeat);
    picked[static_cast<std::size_t>(count)] = value;
    return value;
}

}  // namespace

void initialize(State& g, ProcessStatics&, const Tables& t, Host& h, int difficulty,
                int cursor_x, int cursor_y) {
    // 0041A730 writes only the fields below; everything else keeps the
    // value the previous play of either maze left (Bob's facing, previous
    // position, movement axis, slide state, the Spud and path fields).
    g.difficulty = difficulty;   // 0x0051C284, set by the difficulty menu
    g.offset_new = 0;
    g.exit_stage = 0;
    g.mouse_x = cursor_x;
    g.mouse_y = cursor_y;
    g.spud_phase = 0;
    for (auto& screen : g.slots)
        for (auto& sl : screen) {
            sl.location = -1;
            sl.status = 1;
        }
    g.screen = 1;
    g.x = 247.0f;           // 0x43770000
    g.y = 267.0f;           // 0x43858000
    g.node = 8;
    g.frozen = 0;
    g.frame = 0;
    g.frame_wait = 0;
    g.last_drive_frame = 2;
    g.allowed = 10;
    g.timer = 300;
    // Box placement: per screen, distinct rand()&3 spots.
    static constexpr std::array<std::array<int, 3>, 3> per_screen{{{{1, 2, 1}}, {{3, 3, 2}}, {{4, 4, 4}}}};
    const auto d = static_cast<std::size_t>(difficulty);
    g.budget = t.timer_seconds[d];
    for (int s = 0; s < kScreens; ++s) {
        std::array<int, 4> picked{};
        for (int i = 0; i < per_screen[d][static_cast<std::size_t>(s)]; ++i)
            g.slots[static_cast<std::size_t>(s)][static_cast<std::size_t>(i)].location =
                pick_distinct(h, picked, i);
    }
    g.remaining = kBoxCounts[d];
    g.collected_voices = 0;
    g.spud_spawn = t.spawn_delay[d];
    g.spud_screen = 1;
    g.mouse_mode = 0;
    g.start_ms = h.system_time_ms();
    g.bonus = 0;
    g.startup_pending = 1;
    g.intro = 1;
    g.timer = 300;
    g.initial_timer = g.budget;
    g.last_timer = g.budget;
}

Frame update_activity(State& g, ProcessStatics& p, const Tables& t, Host& h, const Input& in) {
    Ctx c{g, p, t, h, in};
    if (g.timer == 0xF) {
        h.stop_all();
        h.play(0x53, 0x5A, 1);
    }
    if ((g.remaining < 1 || g.timer < 0) && g.sliding == 0) {
        if (g.exit_stage == 0) {
            g.exit_stage = 1;
            h.stop_all();
            const int id = g.remaining < 1 ? (g.timer < 0x10 ? 0x55 : 0x54) : 0x56;
            h.play(id, 0x5A, 1);
            draw_activity(c);
            return Frame::Continue;
        }
        if (g.exit_stage == 1) {
            draw_activity(c);
            if (h.any_playing()) return Frame::Continue;
            g.exit_stage += 1;
            return Frame::Continue;
        }
        g.timer = 999;
        return Frame::Finished;
    }
    h.ensure_engine_loop();
    bool skip_draw = false;
    if (g.sliding == 0) {
        if (g.intro == 0) {
            update_player_movement(c);
            if (g.sliding != 0) skip_draw = true;
        }
    } else {
        draw_screen_transition(c);
    }
    if (!skip_draw) draw_activity(c);
    if (g.intro == 0) update_spud(c);
    if (g.intro == 1) {
        if (g.startup_pending == 1) {
            h.start_activity_music();
            g.startup_pending = 0;
            h.stop_all();
            h.play(g.difficulty + 0x49, 0x5A, 1, true);
            return Frame::Continue;
        }
        g.start_ms = h.system_time_ms();
        if (!h.id_playing(g.difficulty + 0x49)) g.intro = 0;
    }
    return Frame::Continue;
}


#define BTB_SHARED_MAZE_FIELDS(X) \
    X(mouse_x, mouse_x) \
    X(mouse_y, mouse_y) \
    X(allowed, allowed) \
    X(facing, facing) \
    X(mouse_mode, mouse_mode) \
    X(screen, screen) \
    X(previous_screen, previous_screen) \
    X(next_screen, next_screen) \
    X(sliding, sliding) \
    X(offset_new, offset_new) \
    X(offset_old, offset_old) \
    X(path, path) \
    X(best, best) \
    X(best_last, best_last) \
    X(best_cost, best_cost) \
    X(max_depth, max_depth) \
    X(search_calls, search_calls) \
    X(timer, timer) \
    X(budget, budget) \
    X(bonus, bonus) \
    X(last_timer, last_timer) \
    X(initial_timer, initial_timer) \
    X(start_ms, start_ms) \
    X(startup_pending, startup_pending) \
    X(bob_x, x) \
    X(bob_y, y) \
    X(bob_prev_x, prev_x) \
    X(bob_prev_y, prev_y) \
    X(bob_node, node) \
    X(bob_locked, frozen) \
    X(bob_frame, frame) \
    X(bob_frame_wait, frame_wait) \
    X(npc_x, spud_x) \
    X(npc_y, spud_y) \
    X(npc_prev_x, spud_prev_x) \
    X(npc_prev_y, spud_prev_y) \
    X(npc_node, spud_node) \
    X(npc_dir, spud_dir) \
    X(npc_roaming, spud_roaming) \
    X(npc_frame, spud_frame) \
    X(npc_wait, spud_wait) \
    X(npc_target, spud_target) \
    X(npc_spawn, spud_spawn) \
    X(npc_anim_delay, anim_delay) \
    X(npc_phase, spud_phase) \
    X(npc_offscreen, spud_offscreen) \
    X(exit_stage, exit_stage)

void load_shared(State& g, ProcessStatics& p, const retail_maze::SharedMazeGlobals& s) {
#define BTB_LOAD(shared, local) g.local = s.shared;
    BTB_SHARED_MAZE_FIELDS(BTB_LOAD)
#undef BTB_LOAD
    p.capture_radius = s.capture_radius;
    p.last_node = s.last_node;
}

void store_shared(const State& g, const ProcessStatics& p, retail_maze::SharedMazeGlobals& s) {
#define BTB_STORE(shared, local) s.shared = g.local;
    BTB_SHARED_MAZE_FIELDS(BTB_STORE)
#undef BTB_STORE
    s.capture_radius = p.capture_radius;
    s.last_node = p.last_node;
}

#undef BTB_SHARED_MAZE_FIELDS

}  // namespace btb::maze_retail
