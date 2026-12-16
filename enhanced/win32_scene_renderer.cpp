#include "win32_scene_renderer.hpp"
#if defined(_WIN32)
namespace btb::enhanced {
namespace {
using full_game::CapturedUnderlay;
using full_game::FrameScene;
FrameScene::Slot slot_for(CapturedUnderlay kind) noexcept {
    return kind == CapturedUnderlay::Help    ? FrameScene::Slot::Help
           : kind == CapturedUnderlay::Modal ? FrameScene::Slot::Modal
                                             : FrameScene::Slot::GlobalMovie;
}

// A movie's frame kept in a GPU scene surface between Bink frames.
class SceneMovieSurface final : public full_game::Win32GameRenderer::MovieSurface {
public:
    SceneMovieSurface(FrameScene& scene, FrameScene::Surface surface) noexcept : scene_(scene), surface_(surface) {}
    ~SceneMovieSurface() override { scene_.release_surface(surface_); }
    bool write(const bink32_recovered::BinkNativeYuVaFrame& frame, std::string& error) override {
        return scene_.write_surface(surface_, frame, error);
    }
    bool blit(int x, int y, std::string& error) override { return scene_.draw_surface(surface_, x, y, error); }
    std::unique_ptr<MovieSurface> duplicate(std::string& error) override {
        const auto copy = scene_.duplicate_surface(surface_, error);
        if (!copy) return nullptr;
        return std::make_unique<SceneMovieSurface>(scene_, copy);
    }

private:
    FrameScene& scene_;
    FrameScene::Surface surface_;
};
}  // namespace

HRESULT Win32SceneRenderer::prepare_native_frame(std::string& error) {
    cursor_pending_ = false;
    late_default_cursor_.reset();
    if (!output_.scene()) { error = "enhanced renderer is not initialized"; return E_POINTER; }
    error.clear();
    return S_OK;
}

bool Win32SceneRenderer::render(Slot* underlay, const std::vector<full_game::ResolvedDraw>& stream,
                                std::string& error) {
    auto* const scene = output_.scene();
    if (!scene) { error = "enhanced renderer is not initialized"; return false; }
    // The original order: the captured underlay or the 00403540 black fill,
    // then the frame's blits.
    if (underlay) {
        if (!scene->restore(*underlay)) { error = "original captured pixels unavailable"; return false; }
    } else if (!scene->clear(0, error)) {
        return false;
    }
    for (const auto& draw : stream)
        if (!scene->draw(draw, error)) return false;
    error.clear();
    return true;
}

bool Win32SceneRenderer::render_ordered(const std::vector<full_game::ResolvedDraw>& stream, std::string& error) {
    return render(nullptr, stream, error);
}
bool Win32SceneRenderer::render_replay_ordered(const std::vector<full_game::ResolvedDraw>& stream,
                                               std::string& error) {
    auto slot = Slot::Replay;
    return render(&slot, stream, error);
}
bool Win32SceneRenderer::render_captured_underlay(CapturedUnderlay kind,
                                                  const std::vector<full_game::ResolvedDraw>& stream,
                                                  std::string& error) {
    auto slot = slot_for(kind);
    return render(&slot, stream, error);
}
bool Win32SceneRenderer::render_additional(const std::vector<full_game::ResolvedDraw>& stream, std::string& error) {
    auto* const scene = output_.scene();
    if (!scene) { error = "post-movie overlay requires the scene"; return false; }
    for (const auto& draw : stream)
        if (!scene->draw(draw, error)) return false;
    error.clear();
    return true;
}

bool Win32SceneRenderer::draw_transient_cursor(const full_game::ResolvedDraw& cursor, std::string& error) {
    auto* const scene = output_.scene();
    if (!scene) { error = "enhanced renderer is not initialized"; return false; }
    late_default_cursor_.reset();
    scene->save(Slot::PendingCursorless);
    if (!scene->draw(cursor, error)) return false;
    // The default arrow can be redrawn at present time (late cursor).
    const auto& d = cursor.original;
    if (d.bitmap == full_game::bitmap<"Data/ui/cursor.bmp">() && d.color_keyed && !d.destination_clip &&
        d.source_rectangle && d.source_rectangle->left == 0 && d.source_rectangle->top == 0 &&
        d.source_rectangle->right == 19 && d.source_rectangle->bottom == 19)
        late_default_cursor_ = cursor;
    cursor_pending_ = true;
    error.clear();
    return true;
}

bool Win32SceneRenderer::capture_underlay(CapturedUnderlay kind, std::string& error) {
    auto* const scene = output_.scene();
    if (!scene) { error = "snapshot requires the scene"; return false; }
    scene->save(slot_for(kind));
    error.clear();
    return true;
}
bool Win32SceneRenderer::capture_presented_underlay(CapturedUnderlay kind, std::string& error) {
    auto* const scene = output_.scene();
    if (!scene) { error = "snapshot requires the scene"; return false; }
    // The last presented frame without its cursor, as the faithful path keeps.
    const auto slot = slot_for(kind);
    if (scene->has(Slot::PresentedCursorless)) scene->copy(Slot::PresentedCursorless, slot);
    else if (scene->has(Slot::Composed)) scene->copy(Slot::Composed, slot);
    else scene->save(slot);
    error.clear();
    return true;
}
bool Win32SceneRenderer::capture_replay_underlay(std::string& error) {
    auto* const scene = output_.scene();
    if (!scene) { error = "snapshot requires the scene"; return false; }
    scene->save(Slot::Replay);
    error.clear();
    return true;
}
bool Win32SceneRenderer::restore_last_composed_frame(std::string& error) {
    auto* const scene = output_.scene();
    if (scene && scene->has(Slot::Composed)) (void)scene->restore(Slot::Composed);
    error.clear();
    return true;
}
bool Win32SceneRenderer::write_native_global_movie(const bink32_recovered::BinkNativeYuVaFrame& frame,
                                                   std::string& error) {
    auto* const scene = output_.scene();
    if (!scene) { error = "enhanced renderer is not initialized"; return false; }
    return scene->write_yuva(frame, error);
}
bool Win32SceneRenderer::capture_current_frame(display::PackedFrameSnapshot& out, std::string& error) {
    auto* const scene = output_.scene();
    if (!scene) { error = "snapshot requires the scene"; return false; }
    return scene->read(out, error);
}

bool Win32SceneRenderer::present(std::string& error) {
    auto* const scene = output_.scene();
    if (!scene) { error = "cannot present before the renderer is initialized"; return false; }
    // Keep the presented frame (and, with a cursor, the frame without it)
    // for underlays and redraws.
    scene->save(Slot::Composed);
    if (cursor_pending_) scene->copy(Slot::PendingCursorless, Slot::PresentedCursorless);
    else scene->forget(Slot::PresentedCursorless);
    const bool late = cursor_pending_ && late_default_cursor_;
    cursor_pending_ = false;
    return output_.present(late ? &*late_default_cursor_ : nullptr, error);
}

std::unique_ptr<full_game::Win32GameRenderer::MovieSurface> Win32SceneRenderer::create_movie_surface(
    int width, int height, std::string& error) {
    auto* const scene = output_.scene();
    if (!scene) { error = "movie surface requires the scene"; return nullptr; }
    const auto surface = scene->create_surface(width, height, error);
    if (!surface) return nullptr;
    error.clear();
    return std::make_unique<SceneMovieSurface>(*scene, surface);
}

void Win32SceneRenderer::release_activity_bitmaps() noexcept {
    if (auto* const scene = output_.scene()) scene->release_bitmaps();
}

void Win32SceneRenderer::shutdown() noexcept {
    cursor_pending_ = false;
    late_default_cursor_.reset();
    dialog_owner_ = nullptr;
}

}  // namespace btb::enhanced
#endif
