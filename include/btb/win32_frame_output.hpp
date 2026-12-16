#pragma once
#if defined(_WIN32)
#include <windows.h>
#include "btb/frame_scene.hpp"
#include "btb/win32_game_renderer.hpp"
#include <memory>
#include <string>
namespace btb::full_game {
// Enhanced presentation sink. The faithful host passes nullptr and keeps the
// original DirectDraw 7 path. An output owns a FrameScene and makes the
// renderer that draws the game into it (create_renderer); that renderer
// calls present() with each finished frame.
class Win32FrameOutput {
public:
    virtual ~Win32FrameOutput()=default;
    virtual bool initialize(HWND,std::string&)=0;
    [[nodiscard]] virtual FrameScene* scene() noexcept=0;
    // The game renderer for this output (the host owns it).
    [[nodiscard]] virtual std::unique_ptr<Win32GameRenderer> create_renderer()=0;
    // The frame in scene() is complete. cursor is the default arrow drawn
    // last this frame (its FrameScene::Slot::PresentedCursorless holds the
    // frame without it), or nullptr.
    virtual bool present(const ResolvedDraw* cursor,std::string&)=0;
    virtual unsigned idle_wait_us() const noexcept{return 1000;}
    virtual void request_redraw() noexcept {}
    virtual bool apply_client_cursor() noexcept{return false;}
    virtual void state_changed(int) noexcept {}
    virtual bool wants_idle_present() const noexcept {return false;}
    virtual bool idle_present(std::string&) {return true;}
    virtual unsigned long long presented_frames() const noexcept {return 0;}
    virtual void map_pointer(int&,int&,int,int) const noexcept=0;
    virtual void toggle_borderless() noexcept=0;
    virtual void shutdown() noexcept=0;
};
}
#endif
