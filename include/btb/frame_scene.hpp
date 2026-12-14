#pragma once
// The enhanced renderer's drawing surface: the 640x480 game frame plus the
// few saved frames the game re-uses (replay/help/movie/modal underlays, the
// last composed frame, and the frame before the cursor was drawn).
//
// Every call is a game rendering operation, not a DirectDraw emulation:
// the CPU reference (CpuFrameScene) and the Vulkan renderer implement the
// same operations and must produce identical pixels.
#include "btb/bink32_yuva_frame.hpp"
#include "btb/full_game_resources.hpp"
#include "btb/packed_frame_snapshot.hpp"

#include <cstdint>
#include <filesystem>
#include <vector>
#include <string>

namespace btb::full_game {

class FrameScene {
public:
    enum class Slot : unsigned {
        Replay, Help, GlobalMovie, Modal,
        Composed,             // last presented frame (cursor included)
        PendingCursorless,    // this frame, before the cursor was drawn
        PresentedCursorless,  // last presented frame, before its cursor
        Count
    };
    static constexpr std::size_t kSlots = static_cast<std::size_t>(Slot::Count);
    // Byte order of read() and of 32-bit clear colors: B,G,R,X.
    static constexpr display::PackedRgbFormat kFormat{4, 0xff0000U, 0xff00U, 0xffU};

    virtual ~FrameScene() = default;
    // Fill the whole frame with one 0x00RRGGBB color.
    virtual bool clear(std::uint32_t color, std::string& error) = 0;
    // One original bitmap blit: source rectangle, clip, magenta color key.
    // The scene loads and keeps the decoded bitmap itself.
    virtual bool draw(const ResolvedDraw& draw, std::string& error) = 0;
    // Pixels produced on the CPU (decoded movie surfaces) at (x, y).
    virtual bool write_pixels(const display::PackedFrameSnapshot& pixels, int x, int y,
                              std::string& error) = 0;
    // A native Bink frame at (0, 0), alpha-blended exactly like
    // blit_bink_yuva_to_surface.
    virtual bool write_yuva(const bink32_recovered::BinkNativeYuVaFrame& frame,
                            std::string& error) = 0;
    // Movie surfaces: an activity movie (Spud Skate, Fireworks, walkthrough)
    // decodes into its own surface, which keeps its pixels between frames
    // (each Bink frame alpha-blends over the previous one), and is then
    // copied into the frame. 0 is never a valid surface.
    using Surface = std::uint32_t;
    virtual Surface create_surface(int width, int height, std::string& error) = 0;  // black
    virtual Surface duplicate_surface(Surface source, std::string& error) = 0;
    virtual bool write_surface(Surface surface, const bink32_recovered::BinkNativeYuVaFrame& frame,
                               std::string& error) = 0;  // at (0, 0), blended like write_yuva
    virtual bool draw_surface(Surface surface, int x, int y, std::string& error) = 0;  // opaque copy
    virtual void release_surface(Surface surface) noexcept = 0;

    virtual void save(Slot slot) = 0;                 // frame -> slot
    virtual bool restore(Slot slot) = 0;              // slot -> frame; false if empty
    virtual void copy(Slot from, Slot to) = 0;        // slot -> slot (empty copies empty)
    virtual void forget(Slot slot) = 0;
    [[nodiscard]] virtual bool has(Slot slot) const = 0;
    // CPU copy of the frame (printing). Not used on the per-frame path.
    virtual bool read(display::PackedFrameSnapshot& out, std::string& error) = 0;
    virtual void release_bitmaps() noexcept = 0;
    // Hint: these bitmap files will be drawn. A renderer may decode and
    // upload them ahead of time so first use never waits.
    virtual void preload(std::vector<std::filesystem::path> files) { (void)files; }
};

}  // namespace btb::full_game
