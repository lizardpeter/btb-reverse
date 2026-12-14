#include "btb/spud_maze_retail.hpp"

#include "btb/retail_maze_math.hpp"

#include <cmath>
#include <cstdlib>

namespace btb::spud_maze_retail {
namespace {

using I32 = std::int32_t;
using U32 = std::uint32_t;

using retail_maze_math::kDegToRad;
using retail_maze_math::ftol;
using retail_maze_math::distance;
using retail_maze_math::angle;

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
    int rnd() { return h.rand(); }
};

// --------------------------------------------------------------- 00423610
void reset_pilchard_spawn_delay(State& g) {
    g.pil_phase = 0;
    g.pil_spawn = 500;
}

// --------------------------------------------------------------- 004211A0
void compute_input_direction(Ctx& c, I32& dx, I32& dy) {
    auto& g = c.g;
    const I32 cx = c.in.cursor_x, cy = c.in.cursor_y;
    if (g.mouse_mode == 1) {
        if (c.in.keys != 0) g.mouse_mode = 0;
        const I32 ty = cy + 0x32;
        const I32 bx = ftol(g.bob_x), by = ftol(g.bob_y);
        if (!(distance(cx, ty, bx, by) > 26.0)) return;
        const double r = static_cast<double>(angle(bx, by, cx, ty)) * double(kDegToRad);
        const float s = static_cast<float>(std::sin(r));
        const float co = static_cast<float>(std::cos(r));
        if (std::fabs(s) > 0.1) dx = s <= 0.0f ? -1 : 1;
        if (std::fabs(co) > 0.4) {
            if (co > 0.0f) {
                dy = 1;
                c.p.capture_radius = 4;
                return;
            }
            dy = -1;
        }
        c.p.capture_radius = 4;
        return;
    }
    if (c.in.keys & 2) dx = 1;
    else if (c.in.keys & 1) dx = -1;
    if (c.in.keys & 8) dy = -1;
    else if (c.in.keys & 4) dy = 1;
    if ((cx != g.mouse_x || cy != g.mouse_y) && dx == 0 && dy == 0) g.mouse_mode = 1;
    g.mouse_y = cy;
    g.mouse_x = cx;
    c.p.capture_radius = 4;
}

// Moves Bob one speed step along the angle to a node (the retail block
// repeated in four places of 00421360).
void step_toward(Ctx& c, I32 tx, I32 ty) {
    auto& g = c.g;
    const I32 a = angle(ftol(g.bob_x), ftol(g.bob_y), tx, ty);
    const double r = static_cast<double>(a) * double(kDegToRad);
    const double speed = c.t.player_speed;
    g.bob_y = static_cast<float>(double(g.bob_y) - std::cos(r) * speed);
    g.bob_x = static_cast<float>(std::sin(r) * speed + double(g.bob_x));
}

// --------------------------------------------------------------- 00421360
void update_bob_movement(Ctx& c) {
    auto& g = c.g;
    const float speed = c.t.player_speed;
    g.bob_prev_x = g.bob_x;
    g.bob_prev_y = g.bob_y;
    I32 target = -1;        // piVar7
    I32 candidate = -1;     // local_10
    I32 dx = 0, dy = 0;     // local_c, local_14
    bool at_same_node = false;  // local_8 != 0
    if (g.bob_locked != 0) return;
    compute_input_direction(c, dx, dy);
    g.moved = (dx != 0 || dy != 0) ? 1u : 0u;
    const I32 bx = ftol(g.bob_x), by = ftol(g.bob_y);
    I32 s = g.screen;
    double d = distance(bx, by, c.here(g.bob_node).x, c.here(g.bob_node).y);
    if (d < 20.0 && double(c.p.capture_radius) < d && g.mouse_mode == 0) {
        candidate = g.bob_node;
        target = g.bob_node;
    }
    if (g.repairing != 0) return;

    bool reached = false;
    if (double(c.p.capture_radius) < d) {
        if (6.0 < d) c.p.last_node = -1;
        for (int i = 0; i < 4; ++i) {
            const I32 next = c.node(s, g.bob_node).links[static_cast<std::size_t>(i)];
            if (next != -1) {
                const double dn = distance(bx, by, c.node(s, next).x, c.node(s, next).y);
                if (dn < double(c.p.capture_radius)) {
                    candidate = -1;
                    target = -1;
                    c.p.last_node = next;
                    g.bob_node = next;
                    reached = true;
                    break;
                }
                if (dn < 20.0 && g.mouse_mode == 0) candidate = next;
            }
            target = candidate;
        }
    } else {
        if (c.p.last_node == g.bob_node) {
            at_same_node = true;
        } else {
            c.p.last_node = g.bob_node;
        }
        reached = true;
    }
    if (reached) {   // LAB_0042155e
        s = g.screen;
        if (g.bob_node != -1) {
            const Node& n = c.node(s, g.bob_node);
            const U32 type = static_cast<U32>(n.type);
            if (type & 0xF80) {
                g.pil_offscreen = c.t.spawn_delay[static_cast<std::size_t>(g.difficulty)];
                if (g.pil_phase == 0) g.pil_spawn = g.pil_offscreen;
                g.previous_screen = g.screen;
                c.p.last_node = -1;
                if ((type & 0x80) == 0 && (type & 0x400) == 0) {
                    if ((type & 0x900) != 0) {
                        g.screen += 1;
                        g.bob_node += 2;
                        g.slide_direction = 2;
                        const Node& m = c.here(g.bob_node);
                        g.bob_x = static_cast<float>(double(m.x) + 15.0);
                        g.bob_y = static_cast<float>(m.y);
                    }
                } else {
                    g.screen -= 1;
                    g.bob_node -= 2;
                    g.slide_direction = 1;
                    const Node& m = c.here(g.bob_node);
                    g.bob_x = static_cast<float>(double(m.x) - 15.0);
                    g.bob_y = static_cast<float>(m.y);
                }
                g.sliding = 1;
                g.allowed = 10;
                g.next_screen = g.screen;
                reset_pilchard_spawn_delay(g);
                return;
            }
            g.allowed = static_cast<U32>(n.direction_bits);
        }
    }

    // Steering toward a link while between nodes.
    if (target != -1) {
        const Node& n = c.node(s, target);
        if (dx == 1) {
            if (dy == 0 && n.links[1] != -1) {
                float off = g.bob_y - static_cast<float>(n.y);
                if (off < 0.0f) off = -off;
                if (1.9 < off) {
                    if (g.bob_y <= static_cast<float>(n.y)) {
                        g.bob_y = speed + g.bob_y;
                        g.moved += 1;
                        g.facing = 2;
                    } else {
                        g.bob_y = g.bob_y - speed;
                        g.facing = 0;
                        g.moved += 1;
                    }
                }
            }
        } else if (dx == -1) {
            if (dy == 0 && n.links[3] != -1) {
                float off = g.bob_y - static_cast<float>(n.y);
                if (off < 0.0f) off = -off;
                if (1.9 < off) {
                    if (g.bob_y <= static_cast<float>(n.y)) {
                        g.bob_y = speed + g.bob_y;
                        g.moved += 1;
                        g.facing = 2;
                    } else {
                        g.bob_y = g.bob_y - speed;
                        g.moved += 1;
                        g.facing = 0;
                    }
                }
            }
        } else if (dx == 0) {
            if (dy == 1) {
                if (n.links[0] != -1) {
                    float off = g.bob_x - static_cast<float>(n.x);
                    if (off < 0.0f) off = -off;
                    if (1.9 < off) {
                        if (g.bob_x <= static_cast<float>(n.x)) {
                            if (g.step_permit != 0) g.bob_x = speed + g.bob_x;
                            g.facing = 1;
                        } else {
                            if (g.step_permit != 0) g.bob_x = g.bob_x - speed;
                            g.facing = 3;
                        }
                    }
                }
            } else if (dy == -1 && n.links[2] != -1) {
                float off = g.bob_x - static_cast<float>(n.x);
                if (off < 0.0f) off = -off;
                if (1.9 < off) {
                    if (static_cast<float>(n.x) < g.bob_x) {
                        if (g.step_permit != 0) g.bob_x = g.bob_x - speed;
                        g.facing = 3;
                    } else {
                        if (g.step_permit != 0) g.bob_x = speed + g.bob_x;
                        g.facing = 1;
                    }
                }
            }
        }
    }

    // Vertical steps toward the linked node in the pressed direction.
    const auto vertical_link_step = [&](I32 link_slot, bool upward) {
        const I32 cur = s * 0 + g.bob_node;
        I32 link = c.node(s, cur).links[static_cast<std::size_t>(link_slot)];
        return link;
    };
    (void)vertical_link_step;

    U32 allowed = g.allowed;
    bool horizontal_pass = false;  // joined_r0x00421f5d
    if (!at_same_node) {
        if ((g.axis & 2) == 0) {
            if (dx == 1) {
                if (g.allowed & 2) {
                    if (g.step_permit != 0) g.bob_x = speed + g.bob_x;
                    g.facing = 1;
                    g.moved += 1;
                    g.axis = 10;
                    g.allowed = 10;
                }
            } else if (dx == -1 && (g.allowed & 8)) {
                g.axis = 10;
                g.allowed = 10;
                if (g.step_permit != 0) g.bob_x = g.bob_x - speed;
                g.facing = 3;
                g.moved += 1;
            }
            if (dy == 1) {
                if (g.allowed & 1) {
                    const I32 here_index = g.bob_node;
                    const Node& cur = c.node(s, here_index);
                    I32 next = cur.links[0];
                    if (next == -1) next = g.bob_node;
                    const Node& to = c.node(s, next);
                    I32 tx = to.x, ty = to.y;
                    if (g.bob_y < static_cast<float>(to.y) || next == -1) {
                        tx = cur.x;
                        ty = cur.y;
                    }
                    if (distance(ftol(g.bob_x), ftol(g.bob_y), tx, ty) <= 2.0) {
                        if (g.step_permit != 0) g.bob_y = g.bob_y - speed;
                    } else if (g.step_permit != 0) {
                        step_toward(c, tx, ty);
                    }
                    g.moved += 1;
                    g.facing = 0;
                    g.allowed = 5;
                    g.axis = 5;
                    s = g.screen;
                }
            } else if (dy == -1 && (g.allowed & 4)) {
                I32 next = c.node(s, g.bob_node).links[2];
                if (next == -1) next = g.bob_node;
                const Node& to = c.node(s, next);
                const I32 tx = to.x, ty = to.y;
                if (distance(ftol(g.bob_x), ftol(g.bob_y), tx, ty) <= 2.0) {
                    if (g.step_permit != 0) g.bob_y = speed + g.bob_y;
                } else if (g.step_permit != 0) {
                    step_toward(c, tx, ty);
                }
                g.moved += 1;
                g.facing = 2;
                g.allowed = 5;
                g.axis = 5;
                s = g.screen;
            }
            goto snap;
        }
        if (dy == 1) {
            if (g.allowed & 1) {
                g.axis = 5;
                g.allowed = 5;
                if (g.step_permit != 0) g.bob_y = g.bob_y - speed;
                g.facing = 0;
                g.moved += 1;
                allowed = g.allowed;
            }
        } else if (dy == -1 && (g.allowed & 4)) {
            g.axis = 5;
            g.allowed = 5;
            if (g.step_permit != 0) g.bob_y = speed + g.bob_y;
            g.facing = 2;
            g.moved += 1;
            allowed = g.allowed;
        }
        horizontal_pass = true;
    } else {
        if ((g.axis & 1) == 0) {
            if (dx == 1) {
                if (g.allowed & 2) {
                    if (g.step_permit != 0) g.bob_x = speed + g.bob_x;
                    g.facing = 1;
                    g.moved += 1;
                    g.axis = 10;
                    g.allowed = 10;
                }
            } else if (dx == -1 && (g.allowed & 8)) {
                g.axis = 10;
                g.allowed = 10;
                if (g.step_permit != 0) g.bob_x = g.bob_x - speed;
                g.facing = 3;
                g.moved += 1;
            }
            if (dy == 1) {
                if (g.allowed & 1) {
                    g.allowed = 5;
                    g.axis = 5;
                    if (g.step_permit != 0) g.bob_y = g.bob_y - speed;
                    g.facing = 0;
                    g.moved += 1;
                }
            } else if (dy == -1 && (g.allowed & 4)) {
                g.allowed = 5;
                g.axis = 5;
                if (g.step_permit != 0) g.bob_y = speed + g.bob_y;
                g.facing = 2;
                g.moved += 1;
            }
            goto snap;
        }
        if (dy == 1) {
            if (g.allowed & 1) {
                const I32 next = c.node(s, g.bob_node).links[0];
                if (next == -1) return;
                const Node& to = c.node(s, next);
                if (distance(ftol(g.bob_x), ftol(g.bob_y), to.x, to.y) <= 2.0) {
                    if (g.step_permit != 0) g.bob_y = g.bob_y - speed;
                } else if (g.step_permit != 0) {
                    step_toward(c, to.x, to.y);
                }
                g.facing = 0;
                g.moved += 1;
                g.axis = 5;
                g.allowed = 5;
                s = g.screen;
                allowed = 0;
            }
        } else if (dy == -1 && (g.allowed & 4)) {
            const I32 next = c.node(s, g.bob_node).links[2];
            if (next == -1) return;
            const Node& to = c.node(s, next);
            if (distance(ftol(g.bob_x), ftol(g.bob_y), to.x, to.y) <= 2.0) {
                if (g.step_permit != 0) g.bob_y = speed + g.bob_y;
            } else if (g.step_permit != 0) {
                step_toward(c, to.x, to.y);
            }
            g.facing = 2;
            g.moved += 1;
            g.axis = 5;
            g.allowed = 5;
            s = g.screen;
            allowed = 0;
        }
        horizontal_pass = true;
    }
    if (horizontal_pass) {   // joined_r0x00421f5d
        if (dx == 1) {
            if (allowed & 2) {
                if (g.step_permit != 0) g.bob_x = speed + g.bob_x;
                g.facing = 1;
                g.moved += 1;
                g.allowed = 10;
                g.axis = 10;
            }
        } else if (dx == -1 && (allowed & 8)) {
            g.allowed = 10;
            g.axis = 10;
            if (g.step_permit != 0) g.bob_x = g.bob_x - speed;
            g.facing = 3;
            g.moved += 1;
        }
    }

snap: {  // LAB_004220d0: ease onto the node's line
        const Node& n = c.node(s, g.bob_node);
        s = g.screen;
        if (distance(ftol(g.bob_x), ftol(g.bob_y), n.x, n.y) < 8.0) {
            const Node& m = c.here(g.bob_node);
            if ((g.axis & 1) == 0) {
                const float line = static_cast<float>(m.y);
                I32 off = ftol(double(line) - double(g.bob_y));
                if (off < 0) off = -off;
                if (1 < off) {
                    if (line <= g.bob_y) {
                        if (line < g.bob_y) g.bob_y = static_cast<float>(double(g.bob_y) - 1.0);
                    } else {
                        g.bob_y = static_cast<float>(double(g.bob_y) + 1.0);
                    }
                }
            } else {
                const float line = static_cast<float>(m.x);
                I32 off = ftol(double(line) - double(g.bob_x));
                if (off < 0) off = -off;
                if (1 < off) {
                    if (line <= g.bob_x) {
                        if (line < g.bob_x) g.bob_x = static_cast<float>(double(g.bob_x) - 1.0);
                    } else {
                        g.bob_x = static_cast<float>(double(g.bob_x) + 1.0);
                    }
                }
            }
        }
    }

    // Repair spots on this screen: click/space next to a damaged one.
    {
        const auto si = static_cast<std::size_t>(s);
        for (int i = 0; i < kRepairCounts[si]; ++i) {
            auto& state = g.spot_state[si][static_cast<std::size_t>(i)];
            if (state <= 0) continue;
            const Spot& sp = c.t.spots[si][static_cast<std::size_t>(i)];
            const I32 sx = sp.width / 2 + sp.x;
            const I32 sy = sp.height + 0x14 + sp.y;
            const I32 bxi = ftol(g.bob_x), byi = ftol(g.bob_y);
            if (distance(sx, sy, bxi, byi) < 40.0 && std::abs(sx - bxi) < 0xF &&
                (c.in.click || (c.in.keys & 0x10))) {
                if (g.hammer_held == 0) {
                    c.h.play((c.rnd() & 1) + 0x2C5, 0x32, 1);
                } else {
                    g.bob_frame = 9;
                    g.repairing = 1;
                    g.repair_passes = 5;
                    state = 0;
                    // 0x0051453C (the repeat guard) is never written: 0.
                    const int id = c.rnd() % 7 + 0x2BE;
                    c.h.play(id, 0x32, 1);
                }
            }
        }
    }
    g.step_permit = 0;
    g.moved = 1u < g.moved ? 1u : 0u;
}

// --------------------------------------------------------------- 00422400
void update_bob_animation(Ctx& c) {
    auto& g = c.g;
    if (g.bentley_started != 0) {
        if (0 < g.bob_frame_wait - 1 && !c.in.windowed) {
            g.bob_frame_wait -= 1;
            return;
        }
        g.bob_frame_wait = 8;
        g.bob_frame += 1;
        g.step_permit = 1;
        if (9 < g.bob_frame) { g.bob_frame = 0; return; }
        if (g.bob_frame < 0) { g.bob_frame = 0; return; }
        g.bob_frame_wait = 8;
        g.step_permit = 1;
        return;
    }
    if (0 < g.bob_frame_wait - 1 && !c.in.windowed) {
        g.bob_frame_wait -= 1;
        return;
    }
    const I32 next = g.bob_frame + 1;
    g.step_permit = 1;
    if (g.repairing == 0) {
        if (g.moved == 0) {
            if (g.facing == 0 || g.facing == 2) {
                g.bob_frame_wait = 4;
                g.step_permit = 1;
                return;
            }
            if (9 < next) {
                g.bob_frame = 0;
                g.bob_frame_wait = 4;
                return;
            }
        } else {
            if (g.facing != 0) {
                if (g.facing == 2) {
                    g.bob_frame -= 1;
                    if (g.bob_frame < 1) { g.bob_frame = 6; g.bob_frame_wait = 4; return; }
                    if (g.bob_frame < 7) { g.bob_frame_wait = 4; g.step_permit = 1; return; }
                    g.bob_frame = 6;
                    g.bob_frame_wait = 4;
                    return;
                }
                if (0x18 < next) { g.bob_frame = 0xD; g.bob_frame_wait = 4; return; }
                if (0xC < next) { g.bob_frame = next; g.bob_frame_wait = 4; g.step_permit = 1; return; }
                g.bob_frame = 0xD;
                g.bob_frame_wait = 4;
                return;
            }
            if (6 < next) { g.bob_frame = 0; g.bob_frame_wait = 4; return; }
        }
        if (next < 0) { g.bob_frame = 0; g.bob_frame_wait = 4; return; }
    } else if (0xE < next) {
        g.repair_passes -= 1;
        if (0 < g.repair_passes) { g.bob_frame = 9; g.bob_frame_wait = 4; return; }
        g.bob_frame = 0;
        g.repairing = 0;
        g.remaining -= 1;
        g.bob_frame_wait = 4;
        return;
    }
    g.step_permit = 1;
    g.bob_frame_wait = 4;
    g.bob_frame = next;
}

// --------------------------------------------------------------- 004225E0
void update_pilchard_animation(Ctx& c) {
    auto& g = c.g;
    g.pil_step_down = -1;
    g.pil_step_up = -1;
    g.pil_walking = 0;
    if (g.remaining < 1 || g.timer < 0) {
        g.pil_dir = 1;
        g.pil_wait -= 1;
        if (g.pil_wait < 1) {
            g.pil_wait = 10;
            g.pil_frame += 1;
            if (8 < g.pil_frame) g.pil_frame = 0;
        }
        return;
    }
    I32 dir;
    if (g.pil_dir == 4) {
        dir = 3;
    } else {
        dir = g.pil_dir;
        if (g.pil_dir == 0) g.pil_step_up = 0;
        else if (g.pil_dir == 2) g.pil_step_down = 0;
    }
    if (0 < g.pil_wait - 1) {
        g.pil_wait -= 1;
        g.pil_walking = 0;
        return;
    }
    g.pil_frame += 1;
    if (dir == 0) {
        if (g.pil_frame < 0x10) g.pil_frame = 0x10;
        g.pil_step_up = g.pil_frame - 0x10;
        if (g.pil_frame >= 0x18) {
            g.pil_frame = 0;
            g.pil_wait = g.pil_anim_delay / 2;
            return;
        }
    } else if (dir == 2) {
        if (g.pil_frame < 0x1B) g.pil_frame = 0x1B;
        g.pil_step_down = g.pil_frame - 0x1B;
        if (g.pil_frame >= 0x24) {
            g.pil_frame = 0;
            g.pil_wait = g.pil_anim_delay / 2;
            return;
        }
    } else if (dir == 1 || dir == 3) {
        g.pil_walking = 1;
        if (0xF < g.pil_frame) {
            g.pil_frame = 9;
            g.pil_wait = g.pil_anim_delay / 2;
            return;
        }
        if (g.pil_frame < 9) g.pil_frame = 9;
    }
    g.pil_wait = g.pil_anim_delay / 2;
}

// --------------------------------------------------------------- 00422760
void maybe_play_random_spud_voice(Ctx& c) {
    if (c.g.bentley_started >= 1) return;
    if (c.rnd() % 3000 != 0) return;
    for (int id = 0x2D2; id <= 0x2D5; ++id)
        if (c.h.id_playing(id)) return;
    // The repeat guard compares with 0x00514540, which nothing writes (0).
    const int id = (c.rnd() & 3) + 0x2D2;
    c.h.play(id, 0x32, 1);
}

// --------------------------------------------------------------- 00422DD0
void draw_screen_transition(Ctx& c) {
    auto& g = c.g;
    auto& spd = c.p.slide_speed;
    I32 remaining_px;
    bool leftward;
    if (g.sliding == 1) {
        g.sliding = 2;
        if (g.slide_direction != 2) {
            g.slide_a = {0x26A, 0x14, 0x26B, 400};
            g.slide_b = {0x14, 0x14, 0x26C, 400};
            g.slide_sense = -1;
            spd = 10;
            leftward = true;
        } else {
            g.slide_sense = 1;
            g.slide_a = {0x14, 0x14, 0x26B, 400};
            g.slide_b = {0x14, 0x14, 0x16, 400};
            leftward = false;
        }
    } else {
        leftward = g.slide_sense < 1;
    }
    I32 second_screen;
    if (leftward) {   // LAB_00422f51
        g.slide_a.left -= spd / 5;
        g.slide_b.right -= spd / 5;
        g.offset_old = g.slide_a.right - g.slide_a.left;
        g.offset_new = 0x14 - g.slide_a.left;
        remaining_px = g.slide_b.right - 0x14;
        if (g.slide_b.right < 0x15) {
            g.slide_sense = 0;
            g.sliding = 0;
        }
        c.h.blt_fast(Surface::Screen, g.next_screen, 0x14, 0x14,
                     Rect{g.slide_a.left, g.slide_a.top, g.slide_a.right, g.slide_a.bottom}, false);
        second_screen = g.previous_screen;
    } else {
        g.slide_a.left += spd / 5;
        g.slide_b.right += spd / 5;
        remaining_px = 0x26B - g.slide_b.right;
        g.offset_old = 0x14 - g.slide_a.left;
        if (0x26A < g.slide_b.right) {
            g.slide_sense = 0;
            g.sliding = 0;
        }
        g.offset_new = remaining_px;
        c.h.blt_fast(Surface::Screen, g.previous_screen, 0x14, 0x14,
                     Rect{g.slide_a.left, g.slide_a.top, g.slide_a.right, g.slide_a.bottom}, false);
        second_screen = g.next_screen;
    }
    c.h.blt_fast(Surface::Screen, second_screen, (g.slide_a.right - g.slide_a.left) + 0x14, 0x14,
                 Rect{g.slide_b.left, g.slide_b.top, g.slide_b.right, g.slide_b.bottom}, false);
    if (spd < 200) spd += 1;
    if (remaining_px < spd) spd = remaining_px;
    if (spd < 10) spd = 10;
}

// ------------------------------------------------- 00423030 / 00423220
void search_path(Ctx& c, I32 depth, I32 target, I32 cost, I32 link) {
    auto& g = c.g;
    g.search_calls += 1;
    if (link >= 4) return;
    I32 ebx = depth;
    for (;;) {   // 00423055
        bool advanced = false;
        float leg{};
        while (!advanced) {   // 00423078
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
        if (g.path[static_cast<std::size_t>(ebx)] == target) {   // 004231e3
            if (cost < g.best_cost) {
                g.best_cost = cost;
                if (ebx >= 0)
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

void build_shortest_path(Ctx& c, I32 start, I32 target) {
    c.g.max_depth = 0;            // 0x00510A0C is cleared; 0x00510A10 is not
    c.g.best_cost = 0x98967F;
    c.g.path[0] = start;
    search_path(c, 0, target, 0, 0);
}

// --------------------------------------------------------------- 00423260
I32 distance_to_node(Ctx& c, I32 node) {
    const I32 x = ftol(c.g.pil_x), y = ftol(c.g.pil_y);
    const Node& n = c.here(node);
    return ftol(distance(x, y, n.x, n.y));
}

// --------------------------------------------------------------- 004232B0
void move_pilchard(Ctx& c, I32 node, I32 speed) {
    auto& g = c.g;
    const Node& n = c.here(node);
    if (g.pil_step_down >= 0) {
        if (g.pil_step_down < 3) return;
        if (g.pil_step_down == 3 || g.pil_step_up == 4) {
            g.pil_y = static_cast<float>(double(g.pil_y) + 25.0);
        } else if (g.pil_step_down == 5) {
            g.pil_y = static_cast<float>(n.y);
        }
        return;
    }
    if (g.pil_step_up >= 0) {
        if (g.pil_step_up < 3) return;
        if (g.pil_dir != 0) return;
        if (g.pil_step_up == 3 || g.pil_step_up == 4) {
            g.pil_y = static_cast<float>(double(g.pil_y) - 25.0);
        } else if (g.pil_step_up == 5) {
            g.pil_y = static_cast<float>(n.y);
        }
        return;
    }
    if (g.pil_walking == 0 || g.pil_frame < 11 || g.pil_frame > 13) return;
    (void)distance(ftol(g.pil_x), ftol(g.pil_y), n.x, n.y);   // result discarded
    const I32 a = angle(ftol(g.pil_x), ftol(g.pil_y), n.x, n.y);
    const double r = double(a) * double(kDegToRad);
    const double sp = static_cast<float>(speed);
    g.pil_y = static_cast<float>(double(g.pil_y) - std::cos(r) * sp * 10.0);
    const float nx = static_cast<float>(std::sin(r) * sp * 10.0 + double(g.pil_x));
    g.pil_x = nx;
    if (g.pil_dir == 1) {
        if (nx > static_cast<float>(n.x)) g.pil_x = static_cast<float>(n.x);
    } else if (g.pil_dir == 3) {
        if (static_cast<float>(n.x) > g.pil_x) g.pil_x = static_cast<float>(n.x);
    }
}

// --------------------------------------------------------------- 00423470
bool pilchard_collision(Ctx& c) {
    auto& g = c.g;
    if (0 < g.hit_cooldown) g.hit_cooldown -= 1;
    const double d = distance(ftol(g.bob_x), ftol(g.bob_y), ftol(g.pil_x), ftol(g.pil_y));
    if (!(d < 60.0) || 0 < g.hit_cooldown) return false;
    if (g.hammer_held != 0 && g.repairing == 0 && g.bob_y < 360.0f) {
        g.hammer_x = ftol(g.facing == 1 ? double(g.bob_x) + 10.0 : double(g.bob_x) - 10.0);
        g.hammer_y = ftol(double(g.bob_y) + 41.0);
        g.hammer_falling = 1;
        g.hammer_held = 0;
        g.hit_cooldown = 500;
        g.hammer_screen = g.screen;
        // 0x00514548 (the repeat guard) is never written: 0.
        const int ouch = c.rnd() % 6 + 0x2B8;
        c.h.play(ouch, 0x32, 1);
        if (!c.h.id_playing(0x2D0) && !c.h.id_playing(0x2D1))
            c.h.play((c.rnd() & 1) + 0x2D0, 0x32, 0);
    }
    return true;
}

// --------------------------------------------------------------- 00423630
void face_toward_next(Ctx& c) {
    auto& g = c.g;
    g.pil_dir = 0;
    const auto& links = c.here(g.best[0]).links;
    while (g.pil_dir < 4 && links[static_cast<std::size_t>(g.pil_dir)] != g.best[1]) g.pil_dir += 1;
}

void follow_path_step(Ctx& c) {
    auto& g = c.g;
    g.pil_target += 1;
    g.pil_dir = 0;
    g.pil_node = g.best[static_cast<std::size_t>(g.pil_target)];
    const auto& links = c.here(g.pil_node).links;
    const I32 next = g.best[static_cast<std::size_t>(g.pil_target + 1)];
    while (g.pil_dir < 4 && links[static_cast<std::size_t>(g.pil_dir)] != next) g.pil_dir += 1;
}

void update_pilchard(Ctx& c) {
    auto& g = c.g;
    const auto d = static_cast<std::size_t>(g.difficulty);
    if (g.pil_screen != g.screen && 1 < g.pil_phase) {
        g.pil_offscreen -= 1;
        if (g.pil_offscreen < 0) g.pil_phase = 1;
        g.pil_bumped = 0;
        return;
    }
    switch (g.pil_phase) {
    case 0:
        g.pil_bumped = 0;
        g.pil_spawn -= 1;
        if (g.pil_spawn < 1) g.pil_phase = 1;
        break;
    case 1: {
        g.pil_screen = g.screen;
        g.hit_cooldown = 0;
        g.pil_bumped = 0;
        if (g.screen == 4) g.pil_node = 2;
        else if (g.screen == 0) g.pil_node = 0;
        else g.pil_node = c.rnd() & 3;
        g.pil_dir = 1;
        g.pil_roaming = 0;
        g.pil_frame = 0;
        const Node& n = c.here(g.pil_node);
        g.pil_x = static_cast<float>(n.x);
        g.pil_y = static_cast<float>(n.y);
        g.pil_wait = c.t.pilchard_speed[d] / 2;
        build_shortest_path(c, g.pil_node, g.bob_node);
        g.pil_target = 0;
        g.pil_phase = 2;
        face_toward_next(c);
        c.h.play((c.rnd() & 1) + 0x2CE, 0x32, 0);
        break;
    }
    case 2:
        if (pilchard_collision(c)) {
            g.pil_bumped = 1;
            return;
        }
        move_pilchard(c, g.best[static_cast<std::size_t>(g.pil_target + 1)], c.t.pilchard_speed[d]);
        if (distance_to_node(c, g.best[static_cast<std::size_t>(g.pil_target + 1)]) < 3) {
            follow_path_step(c);
            if (g.best_last <= g.pil_target) g.pil_phase = 4;
        }
        break;
    case 3:
        g.pil_phase += 1;
        g.pil_bumped = 0;
        break;
    case 4: {
        g.pil_bumped = 0;
        static constexpr std::array<I32, 8> order{{0, 1, 2, 3, 0, 1, 2, 3}};
        const I32 r = c.rnd() & 3;
        I32 back = g.pil_dir + 2;
        if (3 < back) back = g.pil_dir - 2;
        const auto& links = c.here(g.pil_node).links;
        I32 k = 0;
        for (; k < 4; ++k) {
            const I32 dir = order[static_cast<std::size_t>(r + k)];
            if (back != dir && links[static_cast<std::size_t>(dir)] != -1) break;
        }
        if (k == 4) {
            for (k = 0; k < 4; ++k)
                if (links[static_cast<std::size_t>(order[static_cast<std::size_t>(r + k)])] != -1) break;
        }
        g.pil_nearest = 999999;
        g.pil_phase = 5;
        g.pil_dir = order[static_cast<std::size_t>(r + k)];
        g.pil_roaming = 1;
        g.pil_target = links[static_cast<std::size_t>(g.pil_dir)];
        g.pil_wait = c.t.pilchard_roam_speed[d] / 2;
        break;
    }
    case 5: {
        move_pilchard(c, g.pil_target, c.t.pilchard_roam_speed[d]);
        const I32 dist = distance_to_node(c, g.pil_target);
        if (dist < g.pil_nearest) g.pil_nearest = dist;
        if (dist < 3) {
            g.pil_node = g.pil_target;
            g.pil_phase = g.pil_bumped != 0 ? 6 : 4;
        }
        if (pilchard_collision(c)) {
            g.pil_bumped = 1;
            return;
        }
        break;
    }
    case 6:
        g.pil_bumped = 0;
        build_shortest_path(c, g.pil_node, g.screen == 4 ? 2 : 0);
        g.pil_target = 0;
        face_toward_next(c);
        g.pil_phase = 7;
        g.pil_roaming = 0;
        g.pil_wait = c.t.pilchard_speed[d] / 2;
        break;
    case 7:
        move_pilchard(c, g.best[static_cast<std::size_t>(g.pil_target + 1)], c.t.pilchard_speed[d]);
        if (distance_to_node(c, g.best[static_cast<std::size_t>(g.pil_target + 1)]) < 3) {
            follow_path_step(c);
            if (g.best_last <= g.pil_target) {
                g.pil_phase = 0;
                g.pil_spawn = 500;
            }
            (void)pilchard_collision(c);
        }
        break;
    default:
        break;
    }
    g.pil_prev_x = g.pil_x;
    g.pil_prev_y = g.pil_y;
}

// --------------------------------------------------------------- 004227F0
void draw_spots(Ctx& c, I32 screen, I32 offset) {
    auto& g = c.g;
    const auto si = static_cast<std::size_t>(screen);
    for (int i = 0; i < kRepairCounts[si]; ++i) {
        auto& state = g.spot_state[si][static_cast<std::size_t>(i)];
        if (0 < state) {
            if (state < 0x1E) {
                const Spot& sp = c.t.spots[si][static_cast<std::size_t>(i)];
                c.h.blit_keyed_clipped(Surface::Spot, screen * kSpotsPerScreen + i,
                                       sp.x + offset, sp.y, std::nullopt);
            }
            state += 1;
            if (10 < state) state = 1;
        }
    }
}

std::int32_t elapsed_seconds(Ctx& c) {
    // Divide64BitDeltaByTenMillion on two FILETIMEs (ms resolution).
    const std::int64_t delta = (c.h.system_time_ms() - c.g.start_ms) * 10000;
    return static_cast<std::int32_t>(delta / 10000000);
}

void draw_and_update_scene(Ctx& c) {
    auto& g = c.g;
    if (g.sliding == 0) {
        c.h.blt_fast(Surface::Screen, g.screen, 0, 0, std::nullopt, false);
    } else {
        draw_spots(c, g.previous_screen, g.offset_old);
    }
    draw_spots(c, g.screen, g.offset_new);
    g.pil_anim_delay = 10;
    if (1 < g.pil_phase && g.pil_screen == g.screen) {
        Rect r{};
        if (g.pil_dir == 4 || (g.pil_dir != 0 && g.pil_dir != 1)) {
            r.top = 0x80;
            r.bottom = 0x100;
        } else {
            r.top = 0;
            r.bottom = 0x80;
        }
        r.left = g.pil_frame * 0x9C;
        r.right = r.left + 0x9C;
        g.pil_prev_x = g.pil_x;
        g.pil_prev_y = g.pil_y;
        update_pilchard_animation(c);
        const I32 y = ftol(double(g.pil_y) - 113.0);
        const I32 x = ftol(double(g.offset_new) + double(g.pil_x) - 78.0);
        c.h.blit_keyed_clipped(Surface::Pilchard, 0, x, y, r);
    }
    {
        U32 facing = g.facing == 4 ? 3u : g.facing;
        const I32 hammer = g.hammer_held != 0 ? 0x1E : 0;
        if (g.repairing != 0) facing = 0;
        Rect r{};
        I32 col;
        switch (facing) {
        case 1: r.top = 0; r.bottom = 0x53; col = hammer + g.bob_frame; break;
        case 3: r.top = 0x53; r.bottom = 0xA6; col = hammer + g.bob_frame; break;
        default: r.top = 0xA6; r.bottom = 0xF9; col = g.bob_frame; break;
        }
        r.left = col * 0x53;
        r.right = r.left + 0x53;
        const I32 y = ftol(double(g.bob_y) - 94.0);
        const I32 x = ftol(((double(g.bob_x) - 30.0) - 11.0) + double(g.offset_new));
        c.h.blit_keyed_clipped(Surface::Repair, 0, x, y, r);
    }
    update_bob_animation(c);
    if (g.hammer_held == 0 && g.hammer_screen == g.screen) {
        if (g.hammer_falling != 0) {
            if (g.hammer_speed < 100) g.hammer_speed += 2;
            g.hammer_y += g.hammer_speed / 10;
            if (0x171 < g.hammer_y) g.hammer_falling = 0;
        }
        c.h.blit_keyed_clipped(Surface::Hammer, 0, g.hammer_x + g.offset_new, g.hammer_y - 0x1E,
                               std::nullopt);
        if (0x22B < g.hammer_x) g.hammer_x = 0x22B;
        if (0x172 < g.hammer_y) g.hammer_y = 0x172;
        I32 off = ftol((double(g.bob_x) - double(g.hammer_x)) - 20.0);
        if (off < 0) off = -off;
        if (off < 0x14 && 350.0f < g.bob_y) g.hammer_held = 1;
    }
    maybe_play_random_spud_voice(c);
    if (g.bentley_started == 1) {
        const I32 left = g.bentley_frame * 0x4C;
        c.h.blit_keyed_clipped(Surface::Bentley, 0, g.bentley_x, g.bentley_y,
                               Rect{left, 0, left + 0x4C, 0x50});
    }
    c.h.blt_fast(Surface::ScreenBorder, 0, 0, 0, std::nullopt, true);
    I32 elapsed = elapsed_seconds(c);
    g.timer = (g.bonus + g.budget) - elapsed;
    if (1 < g.last_timer - g.timer) {
        g.budget += g.last_timer - g.timer;
        elapsed = elapsed_seconds(c);
        g.timer = (g.budget + g.bonus) - elapsed;
    }
    g.last_timer = g.timer;
    const I32 width = ftol(double(g.timer) / double(g.initial_timer) * 102.0);
    c.h.blt_fast(Surface::Timer, 0, 0x1A6, 0x1AE, Rect{0, 0, width, 0x19}, true);
    I32 col = 0, row = 0;
    for (I32 i = 0; i < g.total; ++i) {
        if (0xE6 < col) {
            col = 0;
            row = 0x14;
        }
        const bool grey = g.total - g.remaining <= i;
        c.h.blt_fast(grey ? Surface::ToolbarHammerGrey : Surface::ToolbarHammer, 0,
                     (g.total / 2) * -0x14 + 0xF4 + col, row + 0x1AD, std::nullopt, true);
        col += 0x14;
    }
}

// --------------------------------------------------------------- 00423BE0
int bentley_sequence(Ctx& c) {
    auto& g = c.g;
    static constexpr std::array<I32, 4> frames{{0x2C, 0x28, 0x38, 0x2C}};
    g.facing = 3;
    g.repairing = 0;
    switch (g.bentley_phase) {
    case 0:
        g.bentley_wait -= 1;
        if (g.bentley_wait < 1) {
            g.bentley_wait = 9;
            g.bentley_frame += 1;
            if (7 < g.bentley_frame) {
                g.bentley_frame = 0;
                if (!c.h.any_playing()) {
                    g.bentley_frame = 0xC;
                    g.bentley_phase += 1;
                    return 0;
                }
            }
        }
        break;
    case 1:
    case 2: {
        I32 wait = g.bentley_wait;
        if (g.bentley_phase == 1) {
            wait = g.bentley_wait - 1;
            if (wait < 1) {
                wait = 9;
                g.bentley_x += 5;
                g.bentley_frame += 1;
                g.bentley_wait = 9;
                if (0x14 < g.bentley_frame) {
                    g.bentley_frame = 0xC;
                    if (299 < g.bentley_x) {
                        g.bentley_frame = 0x19;
                        g.bentley_phase += 1;
                        return 0;
                    }
                }
            }
        }
        g.bentley_wait = wait - 1;   // LAB_00423d82
        if (g.bentley_wait < 1) {
            g.bentley_wait = 9;
            g.bentley_frame += 1;
            if (0x27 < g.bentley_frame) {
                g.bentley_frame = 0x19;
                const bool last = g.bentley_loops < 1;
                g.bentley_loops -= 1;
                if (last) {
                    g.bentley_phase += 1;
                    const bool won = 0 < g.remaining;
                    c.h.play(won ? 0x2CA : 0x2CB, 0x32, 1);
                    g.bentley_won = won ? 1 : 0;
                    g.bentley_frame = frames[static_cast<std::size_t>(g.bentley_won)];
                    return 0;
                }
            }
        }
        break;
    }
    case 3:
    case 4:
        g.bentley_wait -= 1;
        if (g.bentley_wait < 1) {
            g.bentley_frame += 1;
            g.bentley_wait = 9;
            if (frames[static_cast<std::size_t>(g.bentley_won + 2)] <= g.bentley_frame)
                g.bentley_frame = frames[static_cast<std::size_t>(g.bentley_won)];
        }
        if (!c.h.any_playing()) {
            if (g.bentley_phase == 4) return 1;
            const int base = g.remaining < 1 ? 0x2D6 : 0x2CC;
            c.h.play((c.rnd() & 1) + base, 0x32, 1);
            g.bentley_phase += 1;
            return 0;
        }
        break;
    case -1:
        g.bentley_started = 1;
        g.bentley_wait -= 1;
        if (g.bentley_wait < 1) {
            g.bentley_wait = 9;
            g.bentley_x += 5;
            g.bentley_frame += 1;
            if (0x14 < g.bentley_frame) {
                g.bentley_frame = 0xC;
                if (0x95 < g.bentley_x) {
                    g.bentley_phase += 1;
                    g.bentley_frame = 0;
                    c.h.stop_all();
                    c.h.play(0x2C9, 0x32, 1);
                }
            }
        }
        break;
    default:
        break;
    }
    return 0;
}

}  // namespace

void initialize(State& g, const Tables& t, Host& h, int difficulty, int cursor_x, int cursor_y) {
    // 004207E0 writes only the fields below; everything else keeps the
    // value the previous play of either maze left.
    g.difficulty = difficulty;   // 0x0051C284, set by the difficulty menu
    g.offset_new = 0;
    g.offset_old = 0;
    g.bentley_started = 0;
    g.hit_cooldown = 0;
    g.timer = 300;
    g.bentley_x = -100;
    g.bentley_y = 300;
    g.bentley_loops = 2;
    g.bentley_wait = 0;
    g.bentley_frame = 0xC;
    g.hammer_held = 1;
    g.bentley_phase = -1;
    g.repairing = 0;
    g.hammer_falling = 0;
    g.hammer_speed = 0;
    g.exit_count = 0;
    g.mouse_y = cursor_y;
    g.mouse_x = cursor_x;
    g.pil_phase = 0;
    for (auto& screen : g.spot_state) screen.fill(0);
    g.remaining = 0;
    I32 counter = h.rand() & 3;
    static constexpr std::array<I32, 3> divisor{{8, 5, 3}};
    for (std::size_t s = 0; s < kScreens; ++s) {
        for (int i = 0; i < kRepairCounts[s]; ++i) {
            if (counter % divisor[static_cast<std::size_t>(difficulty)] == 0) {
                g.remaining += 1;
                g.spot_state[s][static_cast<std::size_t>(i)] = 1;
            }
            counter += 1;
        }
    }
    const Node& start = t.nodes[0][2];
    g.bob_x = static_cast<float>(start.x);
    g.bob_node = 2;
    g.bob_y = static_cast<float>(start.y);
    g.total = g.remaining;
    g.screen = 0;
    g.facing = 1;
    g.bob_locked = 0;
    g.bob_frame = 0;
    g.bob_frame_wait = 0;
    g.allowed = 3;
    // The Maze activity's route tables (0x00510A18..0x00510AF4): distinct
    // rand()&3 picks per group. Spud Maze never reads them, but each draw
    // advances the shared CRT stream.
    static constexpr std::array<std::array<int, 3>, 3> groups{{{{2, 2, 0}}, {{3, 3, 2}}, {{4, 4, 4}}}};
    for (const int count : groups[static_cast<std::size_t>(difficulty)]) {
        std::array<int, 4> picked{};
        for (int i = 0; i < count; ++i) {
            int value;
            bool repeat;
            do {
                value = h.rand() & 3;
                repeat = false;
                for (int k = 0; k < i; ++k) repeat |= picked[static_cast<std::size_t>(k)] == value;
            } while (repeat);
            picked[static_cast<std::size_t>(i)] = value;
        }
    }
    g.budget = t.timer_seconds[static_cast<std::size_t>(difficulty)];
    g.start_ms = h.system_time_ms();
    g.mouse_mode = 0;
    g.bonus = 0;
    g.pil_screen = 1;
    g.startup_pending = 1;
    g.pil_spawn = t.spawn_delay[static_cast<std::size_t>(difficulty)];
    g.initial_timer = g.budget;
    g.last_timer = g.budget;
}

Frame update_activity(State& g, ProcessStatics& p, const Tables& t, Host& h, const Input& in) {
    Ctx c{g, p, t, h, in};
    if (g.timer == 0xF) {
        h.stop_all();
        h.play(0x3E2, 0x5A, 1);
    }
    bool skip_scene = false;
    if (g.remaining < 1 || g.timer < 0) {
        if (g.sliding == 0) {
            if (g.exit_count < 0x78) {
                if (bentley_sequence(c) == 1) g.exit_count = 0x78;
                draw_and_update_scene(c);
                return Frame::Continue;
            }
            return Frame::Finished;
        }
        draw_screen_transition(c);
    } else if (g.sliding != 0) {
        draw_screen_transition(c);
    } else {
        update_bob_movement(c);
        if (g.sliding != 0) skip_scene = true;
    }
    if (!skip_scene) draw_and_update_scene(c);
    update_pilchard(c);
    if (g.startup_pending == 1) {
        h.start_activity_music();
        g.startup_pending = 0;
        h.play(0x2B6, 0x32, 1, true);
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
    X(bob_x, bob_x) \
    X(bob_y, bob_y) \
    X(bob_prev_x, bob_prev_x) \
    X(bob_prev_y, bob_prev_y) \
    X(bob_node, bob_node) \
    X(bob_locked, bob_locked) \
    X(bob_frame, bob_frame) \
    X(bob_frame_wait, bob_frame_wait) \
    X(npc_x, pil_x) \
    X(npc_y, pil_y) \
    X(npc_prev_x, pil_prev_x) \
    X(npc_prev_y, pil_prev_y) \
    X(npc_node, pil_node) \
    X(npc_dir, pil_dir) \
    X(npc_roaming, pil_roaming) \
    X(npc_frame, pil_frame) \
    X(npc_wait, pil_wait) \
    X(npc_target, pil_target) \
    X(npc_spawn, pil_spawn) \
    X(npc_anim_delay, pil_anim_delay) \
    X(npc_phase, pil_phase) \
    X(npc_offscreen, pil_offscreen) \
    X(exit_stage, exit_count)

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

}  // namespace btb::spud_maze_retail
