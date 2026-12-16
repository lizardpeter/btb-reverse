#pragma once
// The enhanced build's renderer: every game rendering operation goes to the
// output's FrameScene (the Vulkan scene), and present() hands the finished
// frame to the output. No DirectDraw object, surface or code path exists.
#if defined(_WIN32)
#include "btb/win32_frame_output.hpp"
#include "btb/win32_game_renderer.hpp"

#include <memory>
#include <optional>

namespace btb::enhanced {

class Win32SceneRenderer final : public full_game::Win32GameRenderer {
public:
    explicit Win32SceneRenderer(full_game::Win32FrameOutput& output) noexcept : output_(output) {}
    Win32SceneRenderer(const Win32SceneRenderer&) = delete;
    Win32SceneRenderer& operator=(const Win32SceneRenderer&) = delete;
    ~Win32SceneRenderer() override { shutdown(); }

    // Ready once the output is initialized (it owns the scene).
    [[nodiscard]] bool initialized() const noexcept override { return output_.scene() != nullptr; }
    [[nodiscard]] HWND window_handle() const noexcept override { return dialog_owner_; }
    void set_dialog_owner(HWND hwnd) noexcept override { dialog_owner_ = hwnd; }
    [[nodiscard]] HRESULT prepare_native_frame(std::string& error) override;

    [[nodiscard]] bool render_ordered(const std::vector<full_game::ResolvedDraw>&, std::string&) override;
    [[nodiscard]] bool render_replay_ordered(const std::vector<full_game::ResolvedDraw>&, std::string&) override;
    [[nodiscard]] bool render_captured_underlay(full_game::CapturedUnderlay,
                                                const std::vector<full_game::ResolvedDraw>&, std::string&) override;
    [[nodiscard]] bool render_additional(const std::vector<full_game::ResolvedDraw>&, std::string&) override;
    [[nodiscard]] bool draw_transient_cursor(const full_game::ResolvedDraw&, std::string&) override;
    [[nodiscard]] bool capture_underlay(full_game::CapturedUnderlay, std::string&) override;
    [[nodiscard]] bool capture_presented_underlay(full_game::CapturedUnderlay, std::string&) override;
    [[nodiscard]] bool capture_replay_underlay(std::string&) override;
    [[nodiscard]] bool restore_last_composed_frame(std::string&) override;
    [[nodiscard]] bool write_native_global_movie(const bink32_recovered::BinkNativeYuVaFrame&, std::string&) override;
    [[nodiscard]] bool capture_current_frame(display::PackedFrameSnapshot&, std::string&) override;
    [[nodiscard]] bool present(std::string&) override;
    [[nodiscard]] std::unique_ptr<MovieSurface> create_movie_surface(int width, int height, std::string&) override;
    void release_activity_bitmaps() noexcept override;
    void shutdown() noexcept override;

private:
    using Slot = full_game::FrameScene::Slot;
    [[nodiscard]] bool render(Slot* underlay, const std::vector<full_game::ResolvedDraw>&, std::string&);

    full_game::Win32FrameOutput& output_;
    HWND dialog_owner_{};
    bool cursor_pending_{};
    // The default arrow, redrawn by the output at present time (late cursor).
    std::optional<full_game::ResolvedDraw> late_default_cursor_{};
};

}  // namespace btb::enhanced
#endif
