#pragma once

// x87 helpers shared by the Maze and Spud Maze ports. The MSVC runtime
// runs the FPU at 53-bit precision, so intermediates are doubles.

#include "btb/maze_input.hpp"

#include <cmath>
#include <cstdint>
#include <cstdlib>

namespace btb::retail_maze_math {

inline constexpr float kDegToRad = 0.017453530803322792f;   // 0x0043B384

// __ftol (004304D0): truncation toward zero.
[[nodiscard]] inline std::int32_t ftol(double v) noexcept { return static_cast<std::int32_t>(v); }

// DistanceBetweenIntegerPoints (00415D30).
[[nodiscard]] inline double distance(std::int32_t x1, std::int32_t y1,
                                     std::int32_t x2, std::int32_t y2) noexcept {
    const double dx = std::abs(x1 - x2), dy = std::abs(y1 - y2);
    return std::sqrt(dx * dx + dy * dy);
}

// AngleBetweenIntegerPointsDegrees (00415D70).
[[nodiscard]] inline std::int32_t angle(std::int32_t x1, std::int32_t y1,
                                        std::int32_t x2, std::int32_t y2) noexcept {
    return maze::angle_between_integer_points_degrees({x1, y1}, {x2, y2});
}

}  // namespace btb::retail_maze_math
