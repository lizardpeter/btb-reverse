#include "btb/herding_retail.hpp"

#include "btb/herding_retail_rect_contact.hpp"
#include "btb/original_memory4.hpp"
#include "btb/retail_maze_math.hpp"
#include "btb/retail_point_in_polygon.hpp"

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <sstream>

namespace btb::herding_retail {
namespace {

using I32 = std::int32_t;

constexpr double kRad = 0.017453530803322792;   // float at 0x0043B384

I32 ftol(double v) { return static_cast<I32>(v); }

// 00415D30: sqrt of the squared absolute integer differences.
double distance(I32 x0, I32 y0, I32 x1, I32 y1) {
    const double dx = std::abs(x0 - x1), dy = std::abs(y0 - y1);
    return std::sqrt(dx * dx + dy * dy);
}

// 00415D70: the same helper the mazes use.
I32 angle(I32 x0, I32 y0, I32 x1, I32 y1) { return retail_maze_math::angle(x0, y0, x1, y1); }

I32 dir8(I32 a) { return (a + 0x16) / 0x2D; }
I32 wrap8(I32 d) { return d >= 8 ? d - 8 : d; }

// fx += sin(a) * m; fy -= cos(a) * m, each rounded to float.
void step(Entity& e, I32 a, double m) {
    const double r = double(a) * kRad;
    e.fx = static_cast<float>(std::sin(r) * m + double(e.fx));
    e.fy = static_cast<float>(double(e.fy) - std::cos(r) * m);
    e.x = ftol(e.fx);
    e.y = ftol(e.fy);
}

// The original's sprite "centre": its x plus half of (left - right).
I32 centre_x(const Entity& e) { return (e.left - e.right) / 2 + e.x; }
I32 centre_y(const Entity& e) { return (e.bottom - e.top) / 2 + e.y; }

bool contact(const std::array<I32, 4>& a, const std::array<I32, 4>& b) {
    return herding::original_herding_rect_contact({a[0], a[1], a[2], a[3]}, {b[0], b[1], b[2], b[3]});
}

// 00428520: 0 inside, 1 outside.
I32 outside(const std::vector<Point>& poly, I32 x, I32 y) {
    std::vector<herding::Vec2i> pts;
    pts.reserve(poly.size());
    for (const auto& p : poly) pts.push_back({p.x, p.y});
    return retail_geometry::original_point_in_polygon_status(pts, x, y).value_or(1);
}

bool contains(const std::array<I32, 20>& list, I32 v) {
    for (const auto x : list)
        if (x == v) return true;
    return false;
}

int odd(int v) { return v & 1; }

constexpr std::array<I32, 3> kAnimStart{{6, 0, 3}};    // 0x00443AF0
constexpr std::array<I32, 3> kAnimEnd{{10, 6, 7}};     // 0x00443AFC
constexpr std::array<Point, 3> kPenOffset{{{40, 0}, {48, 0}, {50, 0}}};   // 0x00443B08
constexpr std::array<Point, 3> kBagPoint{{{272, 332}, {365, 354}, {269, 394}}};   // 0x00443AB0
constexpr std::array<Point, 4> kCorner{{{100, 766}, {400, 400}, {891, 616}, {1128, 659}}};   // 0x00443AC8
constexpr std::array<float, 8> kRoamDx{{0.0f, 0.15f, 0.3f, 0.15f, 0.0f, -0.15f, -0.3f, -0.15f}};  // 0x004439B4
constexpr std::array<float, 8> kRoamDy{{-0.3f, -0.15f, 0.0f, 0.15f, 0.3f, 0.15f, 0.0f, -0.15f}};  // 0x004439D4

struct Ctx {
    State& g;
    Host& h;
};

// ------------------------------------------------------------- 00416A30
int update_animal(Ctx& c, I32 i) {
    auto& g = c.g;
    Entity& a = g.e[std::size_t(i)];
    const Entity& p = g.e[0];
    const I32 type = a.type, t1 = type - 1;
    const I32 my_bag = t1 == 0 ? 2 : t1 == 2 ? 0 : t1;
    static constexpr std::array<I32, 3> end99{{6, 10, 12}};
    static constexpr std::array<I32, 3> reset99{{3, 7, 9}};
    I32 cx = centre_x(a), cy = centre_y(a);
    const I32 feet_y = (p.bottom - p.top) - 0x14 + p.y;
    float d0 = static_cast<float>(distance(cx, cy, p.x, feet_y));
    bool follower = false;
    if (0 < a.flee) a.flee -= 1;
    if (a.pen != 0) {
        cx = a.x - kPenOffset[std::size_t(t1)].x;
        cy = a.y + 0x28;
    }
    switch (a.pen) {
    case 1: {
        const I32 n = g.delivered[std::size_t(t1)];
        a.pen = n + 10;
        g.delivered[std::size_t(t1)] = n + 1;
        if (n + 1 == g.difficulty + 3) {
            c.h.play(type + 0x253, 0x5A, 1);
            if (t1 == 0) g.e[std::size_t(g.gate_left)].timer = 0x32;
            else if (t1 == 1) g.e[std::size_t(g.gate_right)].timer = 0x32;
        }
        break;
    }
    case 10: case 11: case 12: case 13: case 14: case 15: {
        const I32 tx = g.pen_entry[std::size_t(t1)].x - 0x28, ty = g.pen_entry[std::size_t(t1)].y;
        const I32 ang = angle(cx, cy, tx, ty);
        a.dir = wrap8(dir8(ang));
        step(a, ang, a.speed);
        a.moved = 1;
        if (a.speed < 0.8f) a.speed = static_cast<float>(double(a.speed) + double(0.01f));
        if (t1 == 2) {
            a.timer -= 10;
            if (a.timer < 1) {
                if (++a.frame < 9) a.frame = 9;
                if (0xB < a.frame) a.frame = 9;
            }
        } else {
            a.timer -= 10;
            if (a.timer < 1) {
                a.timer = 100;
                if (kAnimEnd[std::size_t(t1)] <= ++a.frame) a.frame = kAnimStart[std::size_t(t1)];
            }
        }
        if (distance(cx, cy, tx, ty) < 10.0) a.pen += 10;
        break;
    }
    case 20: case 21: case 22: case 23: case 24: case 25: {
        const auto& tp = g.pen_path[std::size_t(a.pen + (type - 5) * 5)];
        const I32 ang = angle(cx, cy, tp.x, tp.y);
        a.dir = wrap8(dir8(ang));
        step(a, ang, a.speed);
        a.moved = 1;
        if (a.speed < 0.8f) a.speed = static_cast<float>(double(a.speed) + double(0.01f));
        a.timer -= 5;
        if (a.timer < 1) {
            a.timer = 100;
            if (t1 == 2) {
                if (++a.frame < 9) a.frame = 9;
                if (0xB < a.frame) a.frame = 9;
            } else if (kAnimEnd[std::size_t(t1)] <= ++a.frame) {
                a.frame = kAnimStart[std::size_t(t1)];
            }
        }
        if (distance(cx, cy, tp.x, tp.y) < 10.0) {
            a.pen = 99;
            g.left -= 1;
        }
        break;
    }
    case 99:
        a.dir = 4;
        a.timer -= 5;
        if (a.timer < 1) {
            a.timer = 0x96;
            if (end99[std::size_t(t1)] <= ++a.frame) a.frame = reset99[std::size_t(t1)];
        }
        break;
    default:
        break;
    }
    if (a.pen != 0) return 0;

    // Knocked out of line by Scruffty: run to the flee point.
    if (0 < a.flee) {
        a.x = a.prev_x;
        a.y = a.prev_y;
        const I32 ang = angle(centre_x(a), centre_y(a), a.flee_x, a.flee_y);
        a.dir = wrap8(dir8(ang));
        step(a, ang, double(3.0f));
        a.speed = 3.0f;
        if (distance(a.x, a.y, a.flee_x, a.flee_y) < 120.0) a.flee = 0;
        return 0;
    }

    // 00417095: (type >= 1 || type <= 3) is always true.
    if (!contains(g.followers, i)) {
        while (outside(g.keep_out, ftol(a.fx), ftol(a.fy)) != 0) {
            a.x = a.prev_x;
            a.y = a.prev_y;
            const I32 ang = angle(centre_x(a), centre_y(a), 0x1E6, 0x28A);
            a.dir = wrap8(dir8(ang));
            step(a, ang, double(3.0f));
            a.speed = 0.0f;
        }
    }

    // Walking into its pen.
    if (contains(g.entering, i)) {
        const Point pc = g.pen_centre[std::size_t(type)];
        if (distance(cx, cy, pc.x, pc.y) < 30.0) {
            for (auto& v : g.entering)
                if (v == i) {
                    v = -1;
                    break;
                }
            (void)c.h.rand();   // drawn and discarded
            a.pen = 1;
            return 1;
        }
        const I32 ang = angle(cx, cy, pc.x, pc.y);
        a.dir = wrap8(ftol((double(ang) + double(22.0f)) * double(0.0222222227f)));
        step(a, ang, a.speed);
        a.moved = 1;
        if (a.speed < 0.8f) a.speed = static_cast<float>(double(a.speed) + double(0.01f));
        a.timer -= 5;
        if (a.timer < 1) {
            a.timer = 100;
            if (3 <= ++a.frame) a.frame = 0;
        }
        return 0;
    }

    // Following Pickles: near its own pen it joins the walk-in list.
    for (std::size_t k = 0; k < g.followers.size(); ++k) {
        if (g.followers[k] != i) continue;
        follower = true;
        const Point pc = g.pen_centre[std::size_t(type)];
        if (distance(cx, cy, pc.x, pc.y) < 150.0) {
            for (auto& v : g.entering) {
                if (v != -1) continue;
                v = i;
                g.follower_count -= 1;
                if (g.follower_count == 0) g.bag = -1;
                return 0;
            }
            continue;
        }
        I32 pen = 0, hits = 0;
        if (a.pen == 0) {
            for (int it = 0; it < 2; ++it) {
                ++pen;
                if (pen == type - 1) ++pen;
                const Point other = g.pen_centre[std::size_t(pen + 1)];
                if (distance(cx, cy, other.x, other.y) < 200.0) {
                    const int id = pen == 3 ? 0x3A9 : pen + 0x3A9;
                    if (g.wrong_pen[std::size_t(pen)] == 0) c.h.play(id, 10, 1);
                    ++hits;
                    g.wrong_pen[std::size_t(pen)] = 1;
                }
            }
            if (hits != 0) continue;
        }
        g.wrong_pen[std::size_t(pen)] = 0;
    }

    bool skip = !(d0 < 80.0f) && !follower;
    if (!skip) {
        if (g.bag == my_bag && !follower) {
            follower = true;
            for (auto& v : g.followers) {
                if (v != -1) continue;
                v = i;
                c.h.play(odd(c.h.rand()) + 0x249 + g.bag * 2, 10, 1);
                break;
            }
        }
        bool arrived = false;
        I32 angle_var;
        float d = d0;
        if (follower) {
            const I32 tx0 = p.x - 0x28, ty0 = (p.bottom - p.top) + p.y - 0x28;
            d = static_cast<float>(distance(cx, cy, tx0, ty0));
            const I32 idx = g.follower_index;
            const I32 slot = idx * 30 + 15;
            I32 k = ftol(double(d) - double(slot));
            if (k < 0) k = -k;
            if (k <= 2) {
                a.dir = p.dir;
                g.follower_index = idx + 1;
                arrived = true;
                if (double(a.speed) < 0.1) a.speed = 0.0f;
                else a.speed = static_cast<float>(double(a.speed) - 0.1);
                angle_var = slot;   // the stack slot still holds this
            } else {
                I32 av = (p.dir * 5 + 0x14) * 9;
                if (0x167 < av) av -= 0x168;
                const double r = double(av) * kRad;
                const float radius = static_cast<float>(idx * 50 + 15);
                const I32 tx = ftol(std::sin(r) * double(radius) + double(tx0));
                const I32 ty = ftol(double(ty0) - std::cos(r) * double(radius));
                const I32 ang = angle(cx, cy, tx, ty);
                const I32 nd = wrap8(dir8(ang));
                g.follower_index = idx + 1;
                if (a.dir != nd && 0.6 < double(a.speed))
                    a.speed = static_cast<float>(double(a.speed) * 0.7142857142857143);
                a.dir = nd;
                angle_var = ang;
            }
        } else {
            const I32 ang = angle(p.x, feet_y, cx, cy);
            a.dir = dir8(ang);
            angle_var = ang;
        }
        a.dir = wrap8(a.dir);
        const double r = double(angle_var) * kRad;
        const float s = static_cast<float>(std::sin(r));
        const float co = static_cast<float>(std::cos(r));
        if (follower) {
            if (!arrived) {
                const double v = double(d) - double(g.follower_index * 50 + 15);
                if (v < 0.0 || v <= 1.0) {
                    if (double(a.speed) < 0.1) a.speed = 0.0f;
                    else a.speed = static_cast<float>(double(a.speed) - 0.1);
                } else if (v < 15.0) {
                    if (!(double(a.speed) < 0.15)) a.speed = static_cast<float>(double(a.speed) - 0.01);
                } else if (a.speed < 1.9f) {
                    a.speed = static_cast<float>(double(a.speed) + double(0.835f));
                }
                a.fx = static_cast<float>(double(a.speed) * double(s) + double(a.fx));
                a.fy = static_cast<float>(double(a.fy) - double(a.speed) * double(co));
                a.x = ftol(a.fx);
                a.y = ftol(a.fy);
                a.timer = ftol(double(a.timer) - double(a.speed) * double(10.0f));
                if (double(a.speed) == 0.0) {
                    a.frame = type == 1 ? kAnimStart[std::size_t(t1)] - 1 : kAnimStart[std::size_t(t1)];
                    a.timer = 0x65;
                }
            }
            a.moved = 1;
            // Scruffty knocks a follower out of line.
            for (I32 j = 1; j < g.count; ++j) {
                const Entity& dog = g.e[std::size_t(j)];
                if (dog.type != Dog) continue;
                const std::array<I32, 4> first{a.x, a.y, a.x - a.left + a.right, a.y - a.top + a.bottom};
                const std::array<I32, 4> second{dog.x, dog.y, dog.x + dog.right - dog.left,
                                                dog.y + dog.bottom - dog.top};
                if (!contact(first, second)) continue;
                for (auto& v : g.followers) {
                    if (v != i) continue;
                    a.flee = 200;
                    const int r1 = c.h.rand();
                    v = -1;
                    a.flee_x = r1 % 400 + 0x11E;
                    a.flee_y = 0x28A;
                    int id;
                    if (odd(c.h.rand()) == 0) {
                        if (odd(c.h.rand()) == 0) id = odd(c.h.rand()) + 0x250;
                        else id = 0x264;
                    } else {
                        id = odd(c.h.rand()) + 0x266;
                    }
                    c.h.play(id, 0x5A, 1);
                }
            }
        } else {
            // Running from Pickles, grumbling.
            const int base = t1 * 3 + 0x331;
            if ((c.h.rand() & 7) == 0) {
                c.h.play(c.h.rand() % 3 + base, 10, 0);
            } else {
                bool quiet = true;
                for (int k = 0; k < 3; ++k)
                    if (c.h.id_playing(base + k)) quiet = false;
                if (quiet) c.h.play(c.h.rand() % 3 + base, 10, 0);
            }
            const double m = double(d) * double(0.0333333351f);
            a.fx = static_cast<float>(double(s) * m + double(a.fx));
            a.fy = static_cast<float>(double(a.fy) - double(co) * m);
            a.x = ftol(a.fx);
            a.y = ftol(a.fy);
            a.moved = 1;
            if (0.4f < a.speed) a.speed = static_cast<float>(double(a.speed) - double(0.4f));
            else a.speed = 0.1f;
            a.timer -= 0x14;
        }
        if (a.timer < 1) {
            a.timer = 100;
            if (kAnimEnd[std::size_t(t1)] <= ++a.frame) a.frame = kAnimStart[std::size_t(t1)];
        }
    }

    // 00417C85: shoves, then the keep-out region.
    const bool not_follower = !contains(g.followers, i);
    if (a.moved != 0) return 0;
    const std::array<I32, 4> mine{a.x, a.y, a.x - a.left + a.right, a.y - a.top + a.bottom};
    for (I32 j = i + 1; j < g.count; ++j) {
        Entity& o = g.e[std::size_t(j)];
        if (4 <= o.type && o.type <= 6) {
            const std::array<I32, 4> other{o.x, o.y, o.x + o.right - o.left, o.y + o.bottom - o.top};
            if (!contact(mine, other)) continue;
            const I32 ang = angle((o.left - o.right) / 2 + o.x, (o.bottom - o.top) + o.y,
                                  (a.left - a.right) / 2 + a.x, (a.bottom - a.top) + a.y);
            a.dir = wrap8(dir8(ang));
            step(a, ang, double(0.9f));
            a.moved = 1;
            a.speed = 0.0f;
            return 0;
        }
        if (o.type < 1 || 3 < o.type || !not_follower) continue;
        const I32 ocx = (o.left - o.right) / 2 + o.x, ocy = (o.bottom - o.top) / 2 + o.y;
        const I32 mcx = centre_x(a), mcy = centre_y(a);
        const float dd = static_cast<float>(distance(mcx, mcy, ocx, ocy));
        const I32 ang = angle(ocx, ocy, mcx, mcy);
        if (!(dd < 23.0f)) continue;
        const double r = double(ang) * kRad;
        a.dir = dir8(ang);
        const float s = static_cast<float>(std::sin(r));
        const double co = std::cos(r);   // stays on the FPU stack
        a.fx = static_cast<float>(double(s) * double(0.9f) + double(a.fx));
        a.fy = static_cast<float>(double(a.fy) - co * double(0.9f));
        a.x = ftol(a.fx);
        a.y = ftol(a.fy);
        a.moved = 1;
        a.speed = 0.0f;
        o.fx = static_cast<float>(-double(s) * double(0.9f) + double(o.fx));
        o.fy = static_cast<float>(double(o.fy) - (-co) * double(0.9f));
        o.x = ftol(o.fx);
        o.y = ftol(o.fy);
        o.dir = wrap8(a.dir + 4);
        o.moved = 1;
        o.speed = 0.0f;
    }
    while (outside(g.keep_out, ftol(a.fx), ftol(a.fy)) != 0) {
        a.x = a.prev_x;
        a.y = a.prev_y;
        const I32 mcx = centre_x(a), mcy = centre_y(a);
        const I32 tx = kCorner[std::size_t(c.h.rand() & 3)].x;
        const I32 ty = kCorner[std::size_t(c.h.rand() & 3)].y;
        const I32 ang = angle(mcx, mcy, tx, ty);
        a.dir = wrap8(dir8(ang));
        step(a, ang, double(3.0f));
        a.speed = 0.0f;
    }
    return 0;
}

// ------------------------------------------------------------- 00416310
I32 compare_depth(const Entity& a, const Entity& b) {
    if (a.type == GateLeftType || a.type == GateRightType) return -1;
    if (b.type == GateLeftType || b.type == GateRightType) return 1;
    return (b.bottom - b.top) + b.y < (a.bottom - a.top) + a.y ? 1 : -1;
}

// ------------------------------------------------------------- 00416370
void draw(Ctx& c) {
    auto& g = c.g;
    Entity& p = g.e[0];
    if (p.x < 300) g.cam_x = 0;
    else g.cam_x = p.x < 0x3CD ? p.x - 300 : 0x2A0;
    if (p.y + 0x50 < 0xBE) g.cam_y = 0;
    else g.cam_y = p.y + 0x50 < 0x2B5 ? p.y - 0x6E : 0x1F6;
    c.h.blt_fast(Surface::Background, 0x14, 0x14,
                 std::array<int, 4>{g.cam_x, g.cam_y, g.cam_x + 600, g.cam_y + 0x17C}, false);

    // 0x0050AFDC: pointers sorted with the CRT qsort (0x00430B5C).
    std::vector<std::int32_t> order(std::size_t(g.count));
    for (I32 k = 0; k < g.count; ++k) order[std::size_t(k)] = k;
    if (1 < g.count) {
        std::span<std::byte> bytes(reinterpret_cast<std::byte*>(order.data()), order.size() * 4);
        original_memory4::sort_bytes(
            bytes, std::uint32_t(order.size()), 4,
            [](const std::byte* l, const std::byte* r, void* ctx) -> std::int32_t {
                const auto& st = *static_cast<const State*>(ctx);
                std::int32_t a, b;
                std::memcpy(&a, l, 4);
                std::memcpy(&b, r, 4);
                return compare_depth(st.e[std::size_t(a)], st.e[std::size_t(b)]);
            },
            &g);
    }
    for (const auto index : order) {
        Entity& e = g.e[std::size_t(index)];
        if (e.type == Unused || e.dir == -1) continue;
        switch (e.type) {
        case Pickles: {
            static constexpr std::array<I32, 8> column{{0, 1, 0, 1, 0, 1, 0, 1}};
            static constexpr std::array<I32, 8> row{{0, 0, 1, 1, 2, 2, 3, 3}};
            e.left = (column[std::size_t(p.dir)] * 0x27 + p.frame) * 0x80;
            e.right = e.left + 0x80;
            e.top = p.dir < 2 ? 0 : row[std::size_t(p.dir)] * 0x80;
            e.bottom = e.top + 0x80;
            e.surface = Surface::Pickles;
            break;
        }
        case DuckType:
            if (e.pen == 0) {
                e.timer += ftol(double(e.speed) * -10.0);
                if (e.timer < 1) {
                    e.timer = 100;
                    e.frame += 1;
                    e.ticked = 1;
                    if (6 <= e.frame) e.frame = 0;
                }
            }
            e.left = (e.frame + e.dir * 12) * 0x35;
            e.right = e.left + 0x35;
            e.top = 0;
            e.bottom = 0x32;
            break;
        case RabbitType:
            if (e.pen == 0) {
                e.timer += ftol(double(e.speed) * -10.0);
                if (e.timer < 1) {
                    e.timer = 100;
                    e.ticked = 1;
                    if (6 < ++e.frame) e.frame = 3;
                }
            }
            e.left = (e.frame + e.dir * 10) * 0x49;
            e.right = e.left + 0x49;
            e.top = 0;
            e.bottom = 0x45;
            break;
        case SheepType:
            if (e.pen == 0) {
                e.timer += ftol(double(e.speed) * -10.0);
                if (e.timer < 1) {
                    e.timer = 100;
                    e.ticked = 1;
                    if (9 < ++e.frame) e.frame = 6;
                }
            }
            e.left = (e.frame + e.dir * 10) * 0x62;
            e.right = e.left + 0x62;
            e.top = 0;
            e.bottom = 0x67;
            break;
        case Dog:
            e.left = (e.dir * 7 + e.frame) * 0x56;
            e.right = e.left + 0x56;
            e.top = 0;
            e.bottom = 0x57;
            break;
        case CabType:
            if (--e.timer < 1) {
                e.timer = 10;
                if (0xB < ++e.frame) e.frame = 0;
            }
            e.left = e.frame * 0xE6;
            e.top = 0;
            e.right = e.left + 0xE6;
            e.bottom = 0xF0;
            break;
        case Trailer1Type:
            e.left = 0;
            e.top = 0;
            e.right = 0x97;
            e.bottom = 0xF0;
            break;
        case Trailer2Type:
            e.left = 0;
            e.top = 0;
            e.right = 0x2B;
            e.bottom = 0x4C;
            e.x = 0x17C;
            e.y = 0x16C;
            break;
        case GateLeftType:
        case GateRightType:
            if (e.timer != -1) {
                if (--e.timer == 0 && ++e.frame < 3) e.timer = 0x32;
            }
            e.x = e.type == GateLeftType ? 0x2CD : 0x35B;
            e.y = e.type == GateLeftType ? 0xA2 : 0x65;
            e.left = e.frame * 0x78;
            e.top = 0;
            e.right = e.left + 0x78;
            e.bottom = 0x46;
            break;
        default:
            break;
        }
        c.h.blit_clipped(e.surface, e.x - g.cam_x, e.y - g.cam_y,
                         std::array<int, 4>{e.left, e.top, e.right, e.bottom});
    }
    static constexpr std::array<Surface, 3> bag_surface{{Surface::DuckBag, Surface::RabbitBag, Surface::SheepBag}};
    for (std::size_t k = 0; k < 3; ++k)
        if (g.bag_state[k] == 1)
            c.h.blit_clipped(bag_surface[k], kBagPoint[k].x - g.cam_x, kBagPoint[k].y - g.cam_y, std::nullopt);
    c.h.blt_fast(Surface::Surround, 0, 0, std::nullopt, true);
    if (g.bag != -1) {
        static constexpr std::array<Surface, 3> toolbar{{Surface::DuckToolbar, Surface::RabbitToolbar,
                                                         Surface::SheepToolbar}};
        c.h.blt_fast(toolbar[std::size_t(g.bag)], 0x11C, 0x1A1, std::nullopt, true);
    }
}

// Pickles' feet, for the obstacle tests in 004182B0.
std::array<I32, 4> feet(const Entity& p) {
    const I32 bottom = ftol(double(p.fy) + double(p.bottom - p.top));
    const I32 left = ftol(double(p.fx)) + 0x12;
    const I32 right = ftol(double(p.fx) + double(p.right - p.left)) - 0x12;
    return {left, bottom - 0x14, right, bottom};
}

}  // namespace

std::vector<Point> load_points(const std::string& text) {
    std::vector<Point> out;
    std::istringstream in(text);
    Point p;
    while (in >> p.x >> p.y) out.push_back(p);
    out.push_back({-1, -1});
    return out;
}

void initialize(State& g, const std::vector<Point>& herd, Host& h, int difficulty, bool windowed) {
    g.cam_x = 0;
    g.cam_y = 0;
    g.bag_state = {1, 1, 1};
    if (windowed) difficulty = 0;
    g.difficulty = difficulty;
    g.follower_count = 0;
    g.bag = -1;
    g.entering.fill(-1);
    g.followers.fill(-1);
    g.count = 0;
    g.left = 0;
    for (I32 k = 0; k < kRecords; ++k) {
        Entity& e = g.e[std::size_t(k)];
        e.index = k;
        e.frame = 0;
        e.dir = 0;
        e.x = 0;
        e.y = 0;
        e.input = 0;
        e.timer = 0;
        e.type = Unused;
        e.surface = Surface::None;
    }
    const auto pair = [&](std::size_t k) { return k < herd.size() ? herd[k] : Point{-1, -1}; };
    // Pickles at pair 3.
    Entity& p = g.e[0];
    p.fx = static_cast<float>(pair(3).x);
    p.fy = static_cast<float>(pair(3).y);
    p.x = ftol(p.fx);
    p.y = ftol(p.fy);
    p.timer = 0x32;
    p.type = Pickles;
    g.count = 1;
    // (d + 3) sheep, rabbits and ducks in rows of 150 px.
    I32 x = 600, y = 0x226;
    for (I32 kind = 0; kind < 3; ++kind) {
        for (I32 n = 0; n < difficulty + 3; ++n) {
            Entity& e = g.e[std::size_t(g.count)];
            e.x = x;
            e.y = y;
            e.dir = h.rand() & 7;
            e.type = kind + 1;
            e.flee = 0;
            e.top = 0;
            e.right = 0x66;
            e.bottom = 0x5F;
            e.fx = static_cast<float>(e.x);
            e.fy = static_cast<float>(e.y);
            e.facing = static_cast<float>(double(e.dir) * double(45.0f));
            e.moved = 0;
            e.speed = 0.0f;
            e.surface = e.type == 1 ? Surface::Sheep : e.type == 3 ? Surface::Duck : Surface::Rabbit;
            e.pen = 0;
            x += 0x96;
            g.count += 1;
            g.left += 1;
            if (0x44C < x) {
                x = 100;
                y += 100;
            }
        }
    }
    g.pen_centre = {{{0, 0}, {0x2E0, 0xB7}, {0x35D, 0x8E}, {0x3FF, 0x151}, {0x2E0, 0xB7}}};
    g.pen_entry = {{{0x2A7, 0x87}, {0x357, 0x5B}, {0x438, 0x108}}};
    g.pen_path = {{{0x21F, 0x8E}, {600, 0x80}, {0x2EB, 99}, {0x292, 0x76}, {0x2B8, 0x6E},
                   {0x335, 0x60}, {0x39B, 0x43}, {0x34A, 0x54}, {0x362, 0x58}, {0x37A, 0x61},
                   {0x3F2, 0xDB}, {0x47E, 0x127}, {0x440, 0x12D}, {0x411, 0xF2}, {1099, 0xFA}}};
    for (std::size_t kind = 0; kind < 3; ++kind) {
        for (std::size_t k = 0; k < 5; ++k) {
            auto& pt = g.pen_path[kind * 5 + k];
            pt.x -= kPenOffset[kind].x;
            pt.y -= kPenOffset[kind].y;
            if (kind == 1) {
                g.pen_path[5 + k].x -= 0x23;
                g.pen_path[5 + k].y += 10;
            } else if (kind == 2) {
                g.pen_path[10 + k].x -= 0x1B;
                g.pen_path[10 + k].y += 0x24;
            }
        }
    }
    const I32 base = g.count;
    const auto fixed = [&](I32 k, I32 ex, I32 ey, I32 type, I32 r, I32 b, Surface s, I32 timer) {
        Entity& e = g.e[std::size_t(k)];
        if (timer != 0) e.timer = timer;
        e.x = ex;
        e.y = ey;
        e.dir = 0;
        e.type = type;
        e.left = 0;
        e.top = 0;
        e.right = r;
        e.bottom = b;
        e.fx = static_cast<float>(ex);
        e.fy = static_cast<float>(ey);
        e.facing = 0.0f;
        e.moved = 0;
        e.speed = 0.0f;
        e.surface = s;
    };
    fixed(base, 0, 300, CabType, 0xE6, 0x7A, Surface::Cab, 0);
    fixed(base + 1, 0xE6, 300, Trailer1Type, 200, 100, Surface::Trailer1, 0);
    fixed(base + 2, 400, 0x145, Trailer2Type, 0x2D, 0x3C, Surface::Trailer2, 0);
    fixed(base + 3, 0x2B9, 0x8E, GateLeftType, 0x78, 0x46, Surface::GateLeft, -1);
    fixed(base + 4, 0x347, 0x51, GateRightType, 0x78, 0x46, Surface::GateRight, -1);
    g.gate_left = base + 3;
    g.gate_right = base + 4;
    g.count = base + 5;
    // The fence from pair 6, shifted (-64, -100); then Scruffty's patrol,
    // the keep-out region and the flee point.
    std::size_t k = 6;
    g.fence.clear();
    while (pair(k).x != -1) {
        g.fence.push_back({pair(k).x - 0x40, pair(k).y - 100});
        ++k;
    }
    ++k;
    g.patrol_count = 0;
    while (pair(k).x != -1) {
        if (std::size_t(g.patrol_count) < g.patrol.size()) g.patrol[std::size_t(g.patrol_count)] = pair(k);
        g.patrol_count += 1;
        ++k;
    }
    g.patrol_index = 0;
    ++k;
    g.keep_out.clear();
    while (pair(k).x != -1) {
        g.keep_out.push_back(pair(k));
        ++k;
    }
    g.flee_point = pair(k + 1);
    if (0 < difficulty) {
        Entity& d = g.e[std::size_t(base + 5)];
        g.count = base + 6;
        d.left = 0;
        d.top = 0;
        d.right = 0x65;
        d.bottom = 0x74;
        d.x = g.patrol[0].x;
        d.y = g.patrol[0].y;
        d.fx = static_cast<float>(g.patrol[0].x);
        d.fy = static_cast<float>(g.patrol[0].y);
        d.type = Dog;
        d.surface = Surface::Scruffty;
    }
    g.delivered = {0, 0, 0, 0};
    g.end_stage = 0;
    g.startup_pending = 1;
}

Frame update_activity(State& g, Host& h, const Input& in) {
    Ctx c{g, h};
    Entity& p = g.e[0];
    p.prev_y = p.y;
    p.prev_x = p.x;
    const I32 px = (p.x - (p.left - p.right) / 2) - g.cam_x;
    const I32 py = ((p.bottom - p.top) / 2 - g.cam_y) + p.y;
    p.input = 0;
    int keys_down = 0;
    if (g.mouse_mode == 1) {
        if (in.keys != 0) g.mouse_mode = 0;
        if (distance(in.cursor_x, in.cursor_y, px, py) <= 30.0) {
            p.input = 0;
        } else {
            p.speed = 15.0f;
            const I32 ang = angle(px, py, in.cursor_x, in.cursor_y);
            p.dir = wrap8(dir8(ang));
            if (g.pickles_moved != 0) step(p, ang, double(1.5f));
            p.input |= 2;
            g.pickles_moved = 1;
        }
    } else {
        if (in.cursor_x != g.last_mx || in.cursor_y != g.last_my) g.mouse_mode = 1;
        g.last_mx = in.cursor_x;
        g.last_my = in.cursor_y;
        const bool moved = g.pickles_moved != 0;
        if (in.keys & 2) {
            p.input = 2;
            if (moved) p.fx = static_cast<float>(double(p.fx) + double(1.5f));
            keys_down = 1;
        } else if (in.keys & 1) {
            p.input = 8;
            if (moved) p.fx = static_cast<float>(double(p.fx) - double(1.5f));
            keys_down = 1;
        }
        if (in.keys & 8) {
            p.input |= 4;
            if (moved) p.fy = static_cast<float>(double(p.fy) + double(1.5f));
            ++keys_down;
        } else if (in.keys & 4) {
            p.input |= 1;
            if (moved) p.fy = static_cast<float>(double(p.fy) - double(1.5f));
            ++keys_down;
        }
        g.pickles_moved = 1;
    }
    std::array<I32, 4> f = feet(p);

    // Picking up a bag of food (bag 2's point is moved for the test).
    static constexpr std::array<Point, 3> reach{{{0x1E, 100}, {0, 0}, {0, 0}}};
    for (I32 b = 0; b < 3; ++b) {
        if (g.bag_state[std::size_t(b)] == 2) continue;
        Point at = kBagPoint[std::size_t(b)];
        I32 radius = 0x28;
        if (b == 2) {
            radius = 0x32;
            at = {0xF0, 0x19E};
        }
        const double d = distance(reach[std::size_t(b)].x + p.x, reach[std::size_t(b)].y + p.y, at.x, at.y);
        if (!(d < double(radius)) || g.bag == b) continue;
        const int id = odd(h.rand()) == 0 ? b + 0x261 : b + 0x246;
        h.play(id, 0x5A, 1);
        if (g.bag != -1) {
            g.bag_state[std::size_t(g.bag)] = 1;
            for (auto& v : g.followers) {
                if (v == -1) continue;
                Entity& a = g.e[std::size_t(v)];
                a.flee = 200;
                const int r1 = h.rand();
                const int r2 = h.rand();
                a.flee_x = r1 % 400 + 0x11E;
                v = -1;
                a.flee_y = r2 % 400 + 0x1C2;
            }
        }
        g.bag = b;
        g.bag_state[std::size_t(b)] = -1;
    }

    // Trailers, the cab and any 4..6 obstacle push Pickles back.
    for (I32 j = 1; j < g.count; ++j) {
        const Entity& o = g.e[std::size_t(j)];
        if (4 <= o.type && o.type <= 6) {
            if (contact(f, {o.x, o.y, o.x + o.right - o.left, o.y + o.bottom - o.top})) {
                p.fx = static_cast<float>(p.prev_x);
                p.fy = static_cast<float>(p.prev_y);
            }
        }
        std::optional<std::array<I32, 4>> box;
        if (o.type == CabType)
            box = std::array<I32, 4>{o.x, o.y + 0x4B, (o.right - o.left) + o.x - 0x46, (o.bottom - o.top) + o.y};
        else if (o.type == Trailer1Type)
            box = std::array<I32, 4>{o.x - 0x28, o.y + 0x4B, (o.right - o.left) + o.x - 0x14,
                                     (o.bottom - o.top) + o.y - 0x14};
        else if (o.type == Trailer2Type)
            box = std::array<I32, 4>{o.x - 0x1E, o.y + 0x1E, (o.right - o.left) + 10 + o.x - 0x1E,
                                     (o.bottom - o.top) + o.y + 0x1E};
        if (!box || !contact(f, *box)) continue;
        const float saved = p.fx;
        p.fx = static_cast<float>(p.prev_x);
        f = feet(p);
        if (!contact(f, *box)) continue;
        p.fy = static_cast<float>(p.prev_y);
        p.fx = saved;
        f = feet(p);
        if (contact(f, *box)) p.fx = static_cast<float>(p.prev_x);
    }

    // The field fence.
    {
        const I32 fx = ftol(p.fx), fy = ftol(p.fy);
        if (outside(g.fence, fx, fy) != 0) {
            if (keys_down < 2 && g.mouse_mode == 0) {
                p.fx = static_cast<float>(p.prev_x);
                p.fy = static_cast<float>(p.prev_y);
            } else if (outside(g.fence, p.prev_x, fy) == 0) {
                p.fx = static_cast<float>(p.prev_x);
            } else if (outside(g.fence, ftol(p.fx), p.prev_y) != 0) {
                p.fx = static_cast<float>(p.prev_x);
                p.fy = static_cast<float>(p.prev_y);
            } else {
                p.fy = static_cast<float>(p.prev_y);
            }
        }
    }

    // Pickles' animation: walking 0..9 (20..29 carrying), idle 12..15 (33..38).
    if (p.input != 0) {
        I32 frame = p.frame, t = p.timer;
        if (g.bag < 0) {
            if (9 < frame || frame < 0) {
                frame = 0;
                t = 0x32;
                p.frame = 0;
            }
        } else if (0x1D < frame || frame < 0x14) {
            frame = 0x14;
            t = 0x32;
            p.frame = 0x14;
        }
        t -= g.mouse_mode != 0 ? ftol(double(p.speed)) : 10;
        p.timer = t;
        if (t < 1) {
            p.frame = frame + 1;
            p.timer = 0x32;
            g.pickles_moved = 1;
            if (g.bag < 0) {
                if (9 < p.frame) p.frame = 0;
            } else if (0x1D < p.frame) {
                p.frame = 0x14;
            }
        }
        if (g.mouse_mode == 0) {
            const I32 bits = p.input;
            if (bits & 2) p.dir = (bits & 1) ? 1 : (((bits & 4) | 8) >> 2);
            else if (bits & 8) p.dir = (bits & 1) ? 7 : 6 - ((bits & 4) != 0);
            else if (bits & 1) p.dir = 0;
            else if (bits & 4) p.dir = 4;
        }
    } else if (g.bag == -1) {
        if (0xB < p.frame && p.frame < 0x10) {
            p.timer -= 10;
            if (p.timer < 1) {
                p.frame += 1;
                p.timer = 100;
                g.pickles_moved = 1;
                if (0xF < p.frame) p.frame = 0xC;
            }
        } else {
            p.frame = 0xC;
        }
    } else if (0x20 < p.frame && p.frame < 0x27) {
        p.timer -= 10;
        if (p.timer < 1) {
            p.frame += 1;
            p.timer = 100;
            g.pickles_moved = 1;
            if (0x26 < p.frame) p.frame = 0x21;
        }
    } else {
        p.frame = 0x21;
    }
    p.x = ftol(p.fx);
    p.y = ftol(p.fy);

    for (I32 k = 0; k < g.count; ++k) g.e[std::size_t(k)].moved = 0;
    g.follower_index = 0;
    for (I32 i = 0; i < g.count; ++i) {
        Entity& e = g.e[std::size_t(i)];
        if (e.type == Dog) {
            // Scruffty's patrol; he lunges on frames 3 and 4.
            if (distance(g.patrol[std::size_t(g.patrol_index)].x, g.patrol[std::size_t(g.patrol_index)].y,
                         e.x, e.y) < 10.0) {
                e.speed = static_cast<float>(double(e.speed) * 0.5);
                if (g.patrol_count <= ++g.patrol_index) g.patrol_index = 0;
            }
            const Point to = g.patrol[std::size_t(g.patrol_index)];
            const I32 ang = angle(e.x, e.y, to.x, to.y);
            e.dir = wrap8(dir8(ang));
            const double r = double(ang) * kRad;
            const float s = static_cast<float>(std::sin(r));
            const float co = static_cast<float>(std::cos(r));
            if (g.dog_step != 0 && (e.frame == 3 || e.frame == 4)) {
                e.fx = static_cast<float>(double(e.speed) * double(10.0f) * double(s) + double(e.fx));
                e.fy = static_cast<float>(double(e.fy) - double(e.speed) * double(10.0f) * double(co));
                e.x = ftol(e.fx);
                e.y = ftol(e.fy);
                e.moved = 1;
                g.dog_step = 0;
            }
            if (e.speed < 1.6f) e.speed = static_cast<float>(double(e.speed) + double(0.01f));
            e.timer -= 5;
            if (e.timer < 1) {
                e.timer = 0x19;
                g.dog_step = 1;
                if (7 <= ++e.frame) e.frame = 0;
            }
        }
        if (e.type < 1 || 3 < e.type) continue;
        const bool not_follower = !contains(g.followers, i);
        if (e.pen != 0 || !not_follower) {
            (void)update_animal(c, i);
            continue;
        }
        e.prev_x = e.x;
        e.prev_y = e.y;
        if (update_animal(c, i) != 0) continue;
        if (8 <= e.dir) e.dir -= 8;
        if (e.moved == 0) {
            // Grazing: a slow drift in its facing direction.
            if (e.speed < 1.4f) e.speed = static_cast<float>(double(e.speed) + double(0.01f));
            e.fx = static_cast<float>(double(kRoamDx[std::size_t(e.dir)]) * double(e.speed) + double(e.fx));
            e.fy = static_cast<float>(double(kRoamDy[std::size_t(e.dir)]) * double(e.speed) + double(e.fy));
            e.x = ftol(e.fx);
            e.y = ftol(e.fy);
        }
        if (outside(g.fence, e.x, e.y) != 0) {
            e.x = e.prev_x;
            e.y = e.prev_y;
            const I32 ang = angle(centre_x(e), centre_y(e), g.flee_point.x, g.flee_point.y);
            e.dir = dir8(ang);   // not wrapped here
            step(e, ang, double(3.0f));
            e.speed = 0.0f;
        }
    }
    draw(c);
    if (g.left < 1) {
        if (g.end_stage == 0) {
            if (!h.any_playing()) {
                h.play(odd(h.rand()) + 0x257, 0x5A, 1);
                g.end_stage = 1;
            }
        } else if (g.end_stage == 1 && !h.any_playing()) {
            return Frame::Finished;
        }
    }
    if (g.startup_pending == 1) {
        h.start_activity_music();
        g.startup_pending = 0;
        h.play(0x245, 0x5A, 1, true);
    }
    return Frame::Continue;
}

}  // namespace btb::herding_retail
