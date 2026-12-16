#pragma once
// What the game device, movie providers and host need from a renderer.
// Two implementations:
//  - Win32OriginalDirectDraw: the faithful build's original DirectDraw 7
//    path (surfaces, Flip/Blt, lost-surface recovery);
//  - the enhanced build's scene renderer (enhanced/win32_scene_renderer.hpp),
//    which draws into a FrameScene and presents through Win32FrameOutput.
// Neither contains the other, so the enhanced build never goes through
// DirectDraw code and the faithful build never branches on a scene.
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "btb/bink32_yuva_frame.hpp"
#include "btb/full_game_resources.hpp"
#include "btb/packed_frame_snapshot.hpp"

#include <memory>
#include <string>
#include <vector>

namespace btb::full_game {

class Win32OriginalDirectDraw;

class Win32GameRenderer {
public:
    // A movie's own decoded frame (Spud Skate, fireworks bank), drawn into
    // the frame after the bitmaps.
    class MovieSurface {
    public:
        virtual ~MovieSurface() = default;
        [[nodiscard]] virtual bool write(const bink32_recovered::BinkNativeYuVaFrame&, std::string& error) = 0;
        [[nodiscard]] virtual bool blit(int x, int y, std::string& error) = 0;
        [[nodiscard]] virtual std::unique_ptr<MovieSurface> duplicate(std::string& error) = 0;
    };

    virtual ~Win32GameRenderer() = default;

    [[nodiscard]] virtual bool initialized() const noexcept = 0;
    [[nodiscard]] virtual HWND window_handle() const noexcept = 0;
    virtual void set_dialog_owner(HWND) noexcept = 0;

    // Start of a frame (the original 00402440 preflight in the faithful
    // build: cooperative test and lost-surface recovery).
    [[nodiscard]] virtual HRESULT prepare_native_frame(std::string& error) = 0;

    [[nodiscard]] virtual bool render_ordered(const std::vector<ResolvedDraw>&, std::string& error) = 0;
    [[nodiscard]] virtual bool render_replay_ordered(const std::vector<ResolvedDraw>&, std::string& error) = 0;
    [[nodiscard]] virtual bool render_captured_underlay(CapturedUnderlay, const std::vector<ResolvedDraw>&,
                                                        std::string& error) = 0;
    [[nodiscard]] virtual bool render_additional(const std::vector<ResolvedDraw>&, std::string& error) = 0;
    [[nodiscard]] virtual bool draw_transient_cursor(const ResolvedDraw&, std::string& error) = 0;
    [[nodiscard]] virtual bool capture_underlay(CapturedUnderlay, std::string& error) = 0;
    [[nodiscard]] virtual bool capture_presented_underlay(CapturedUnderlay, std::string& error) = 0;
    [[nodiscard]] virtual bool capture_replay_underlay(std::string& error) = 0;
    [[nodiscard]] virtual bool restore_last_composed_frame(std::string& error) = 0;
    [[nodiscard]] virtual bool write_native_global_movie(const bink32_recovered::BinkNativeYuVaFrame&,
                                                         std::string& error) = 0;
    [[nodiscard]] virtual bool capture_current_frame(display::PackedFrameSnapshot&, std::string& error) = 0;
    [[nodiscard]] virtual bool present(std::string& error) = 0;

    [[nodiscard]] virtual std::unique_ptr<MovieSurface> create_movie_surface(int width, int height,
                                                                             std::string& error) = 0;

    // The activity's bitmaps are no longer needed (the activity ended).
    virtual void release_activity_bitmaps() noexcept = 0;
    virtual void shutdown() noexcept = 0;

    // The DirectDraw 7 device, for the parts that only exist in the
    // faithful build (the retail Bink DLL, the original print path).
    [[nodiscard]] virtual Win32OriginalDirectDraw* directdraw() noexcept { return nullptr; }
};

}  // namespace btb::full_game
#endif
