#pragma once
// CPU FrameScene: the pixel reference the Vulkan renderer is tested against.
#include "btb/bink32_surface_convert.hpp"
#include "btb/bmp_decoder.hpp"
#include "btb/frame_scene.hpp"
#include "btb/native_movie_pixels.hpp"
#include "btb/packed_scene.hpp"

#include <array>
#include <optional>
#include <vector>
#include <filesystem>
#include <unordered_map>

namespace btb::full_game {

class CpuFrameScene final : public FrameScene {
    struct Bitmap { unsigned width{}, height{}; std::vector<std::uint8_t> bgra; };
    PackedScene scene_{};
    std::array<display::PackedFrameSnapshot, kSlots> slots_{};
    std::vector<std::optional<Bitmap>> bitmaps_{};  // by BitmapRef id
    std::unordered_map<Surface, NativeMoviePixels> surfaces_{};
    Surface next_surface_{1};

    display::PackedFrameSnapshot& slot(Slot s) { return slots_[static_cast<std::size_t>(s)]; }
    const display::PackedFrameSnapshot& slot(Slot s) const { return slots_[static_cast<std::size_t>(s)]; }

public:
    CpuFrameScene() { scene_.initialize(); }
    [[nodiscard]] const display::PackedFrameSnapshot& frame() const noexcept { return scene_.frame(); }

    bool clear(std::uint32_t color, std::string& error) override {
        scene_.clear(color); error.clear(); return true;
    }
    bool draw(const ResolvedDraw& draw, std::string& error) override {
        if (!draw.source.found()) { error = "unresolved bitmap " + draw.original.bitmap.name(); return false; }
        const auto id = draw.original.bitmap.id();
        if (!id) { error = "draw has no bitmap"; return false; }
        if (bitmaps_.size() < id) bitmaps_.resize(id);
        auto& slot = bitmaps_[id - 1];
        if (!slot) {
            display::DecodedBitmap decoded;
            if (!display::decode_bmp_file(draw.source.absolute_path, decoded, error)) return false;
            slot = Bitmap{decoded.width, decoded.height, std::move(decoded.bgra)};
        }
        const auto& b = *slot;
        if (!scene_.blit(b.bgra, b.width, b.height, draw.original)) {
            error = "sprite rectangle invalid: " + draw.original.bitmap.name(); return false;
        }
        error.clear(); return true;
    }
    bool write_pixels(const display::PackedFrameSnapshot& pixels, int x, int y, std::string& error) override {
        if (!scene_.restore(pixels, x, y)) { error = "movie pixels outside the frame"; return false; }
        error.clear(); return true;
    }
    bool write_yuva(const bink32_recovered::BinkNativeYuVaFrame& frame, std::string& error) override {
        if (!frame.width || !frame.height || frame.width > 640 || frame.height > 480) {
            error = "invalid native movie geometry"; return false;
        }
        auto& p = scene_.frame();
        bink32_recovered::BinkPackedSurface target{p.pixels, 640 * 4, frame.width, frame.height, 4,
                                                   kFormat.red, kFormat.green, kFormat.blue};
        if (bink32_recovered::blit_bink_yuva_to_surface(frame, target) != bink32_recovered::BinkSurfaceResult::ok) {
            error = "native movie conversion failed"; return false;
        }
        error.clear(); return true;
    }
    Surface create_surface(int width, int height, std::string& error) override {
        NativeMoviePixels p;
        if (!p.allocate(width, height)) { error = "invalid movie surface size"; return 0; }
        surfaces_.emplace(next_surface_, std::move(p));
        error.clear();
        return next_surface_++;
    }
    Surface duplicate_surface(Surface source, std::string& error) override {
        const auto it = surfaces_.find(source);
        if (it == surfaces_.end()) { error = "unknown movie surface"; return 0; }
        surfaces_.emplace(next_surface_, it->second);
        error.clear();
        return next_surface_++;
    }
    bool write_surface(Surface surface, const bink32_recovered::BinkNativeYuVaFrame& frame, std::string& error) override {
        const auto it = surfaces_.find(surface);
        if (it == surfaces_.end() || !it->second.write(frame)) { error = "movie surface write failed"; return false; }
        error.clear(); return true;
    }
    bool draw_surface(Surface surface, int x, int y, std::string& error) override {
        const auto it = surfaces_.find(surface);
        if (it == surfaces_.end()) { error = "unknown movie surface"; return false; }
        return write_pixels(it->second.snapshot(), x, y, error);
    }
    void release_surface(Surface surface) noexcept override { surfaces_.erase(surface); }

    void save(Slot s) override { slot(s) = scene_.frame(); }
    bool restore(Slot s) override { return has(s) && scene_.restore(slot(s)); }
    void copy(Slot from, Slot to) override { slot(to) = slot(from); }
    void forget(Slot s) override { slot(s).clear(); }
    [[nodiscard]] bool has(Slot s) const override { return slot(s).valid(); }
    bool read(display::PackedFrameSnapshot& out, std::string& error) override {
        out = scene_.frame(); error.clear(); return true;
    }
    void release_bitmaps() noexcept override { bitmaps_.clear(); }
};

}  // namespace btb::full_game
