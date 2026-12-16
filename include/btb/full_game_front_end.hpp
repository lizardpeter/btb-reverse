#pragma once

#include "btb/front_end_ui.hpp"
#include "btb/front_end_ui_runtime.hpp"
#include "btb/full_game_runtime.hpp"
#include "btb/full_game_ui_bitmaps.hpp"

#include <array>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace btb::full_game {

// The real original UI source consists of three independent 12-screen tables:
// NumUiHotArea.txt, uiHotArea.txt and uiHotAreaReplace.txt. We do not invent
// a hard-coded ten-button main menu; the installed retail records own routes.
// One replacement row's bitmaps, registered when its screen is first used
// (00429150 LoadGenericUIScreenResources loads base.bmp, baseN.bmp...).
struct ReplacementArt {
    std::vector<BitmapRef> hover{};      // one per hover frame
    std::vector<BitmapRef> secondary{};  // one per idle frame
    BitmapRef optional{};
    BitmapRef pressed{};
};

// Register every bitmap a screen's replacement rows draw, row for row.
[[nodiscard]] std::vector<ReplacementArt> register_replacement_art(
    const std::vector<front_end::ReplacementRecord>& records);

struct GenericUiCatalog {
    std::vector<front_end::HotAreaScreen> hot_areas{};
    std::vector<front_end::ReplacementScreen> replacements{};
    std::vector<std::int32_t> counts{};

    [[nodiscard]] static GenericUiCatalog load(
        const std::filesystem::path& loaddata_directory);
    [[nodiscard]] bool validate(std::string& error) const;
    // The registered bitmaps of one replacement screen, row for row.
    [[nodiscard]] const std::vector<ReplacementArt>& art(std::size_t screen) const;

private:
    mutable std::vector<std::optional<std::vector<ReplacementArt>>> art_{};
};

// The retail replacement-record runtime fields live in one global table
// (0x00494570...) for the whole session. LoadUiHotAreaReplacements (00407100)
// seeds each multi-voice row's hover index with rand()%count once, in file
// order, from the stream WinMain seeds with time(NULL) just before
// (004027E1) and reseeds with GetTickCount() right after (004027FB).
// LoadGenericUIScreenResources (00429150) only resets the hover delay to 8
// and the secondary frame to 0 on each screen visit; the hover index and
// hover frame persist across visits.
struct GenericUiRuntimeTable {
    std::vector<std::vector<front_end::ReplacementRuntimeState>> screens{};
};
[[nodiscard]] std::shared_ptr<GenericUiRuntimeTable> seed_generic_ui_runtime(
    const GenericUiCatalog& catalog, std::uint32_t startup_time);

[[nodiscard]] std::optional<std::size_t> activity_select_hit(
    const front_end::HotAreaScreen& screen,
    int mouse_x, int mouse_y) noexcept;

// 00429150 names frame zero base.bmp, later frames baseN.bmp.
// 00428600 draws hover/pressed at x,y, idle at secondary_x/y;
// optional hover adornments alone use the magenta transparency key.
void append_generic_ui_art(
    std::vector<Draw>& draws,
    const std::vector<front_end::ReplacementRecord>& records,
    const std::vector<ReplacementArt>& art,
    std::vector<front_end::ReplacementRuntimeState>& runtime,
    std::optional<std::size_t> hovered,bool held,int& secondary_delay,
    bool draw_hover = true);

// Source 00428600's captured area 00446CEC. Down latches an area,
// held motion may not activate another area, and up must match.
struct MenuPointerStep {
    std::optional<std::size_t> hover{};
    bool activate{};
    bool depressed{};
};
[[nodiscard]] MenuPointerStep resolve_menu_pointer(
    std::optional<std::size_t>& captured,
    std::optional<std::size_t> hit,
    std::optional<std::size_t> press_hit,
    const ActivityFrameInput& input) noexcept;

// Draw the selected difficulty's hover artwork at its secondary
// coordinates before the normal hover/pressed/idle pass (51C2F8).
void append_generic_ui_difficulty_art(
    std::vector<Draw>& draws,
    const std::vector<front_end::ReplacementRecord>& records,
    const std::vector<ReplacementArt>& art,
    const std::vector<front_end::ReplacementRuntimeState>& runtime,
    int difficulty);

// The native 0x04/0x05 Activity Select pair, with deferred audio click
// resolution and the progress-gated Firework Finale action 0x22.
// Rendering/hover surface loads are still handled by the common UI compositor;
// this driver returns the real sounds and outer-state changes only.
class ActivitySelectDriver final : public FrontEndDriver {
public:
    explicit ActivitySelectDriver(
        GenericUiCatalog catalog,
        std::vector<int> per_record_initial_random_draws)
        : catalog_(std::move(catalog)),
          initial_random_draws_(
              std::move(per_record_initial_random_draws)) {}

    [[nodiscard]] bool initialize(
        const progress::Record& record,
        progress::FinaleGate& finale_gate,
        std::string& error) override;

    void synchronize_finale_gate(
        progress::FinaleGate gate) noexcept override;

    [[nodiscard]] ActivityFrameOutput advance(
        const ActivityFrameInput& input) override {
        auto out=advance_frame(input);
        if(shared_runtime_&&initialized_)shared_runtime_->screens.at(1)=replacement_runtime_;
        return out;
    }

    // The original bitmap name table is independent of UI hit-area indices.
    // This is the activity-select background source index chosen by retail
    // outer state 0x04. Loading and blitting happen in native DirectDraw7.
    [[nodiscard]] bool configure_backdrop(
        const OriginalUiBitmapCatalog& bitmaps,std::size_t source_slot) {
        backdrop_=bitmaps.backdrop(source_slot);
        return backdrop_.has_value();
    }

    [[nodiscard]] const front_end::GenericUiRuntimeState& ui_state()
        const noexcept { return ui_state_; }
    [[nodiscard]] const std::vector<front_end::ReplacementRuntimeState>&
    replacement_state() const noexcept { return replacement_runtime_; }

private:
    [[nodiscard]] const front_end::ReplacementScreen& screen() const {
        return catalog_.replacements[1];
    }

    GenericUiCatalog catalog_{};
    std::vector<int> initial_random_draws_{};
    std::vector<front_end::ReplacementRuntimeState> replacement_runtime_{};
    std::shared_ptr<GenericUiRuntimeTable> shared_runtime_{};
    [[nodiscard]] ActivityFrameOutput advance_frame(const ActivityFrameInput& input);
public:
    // Use the session-wide retail record table instead of per-visit state.
    void use_shared_runtime(std::shared_ptr<GenericUiRuntimeTable> table) noexcept {
        shared_runtime_=std::move(table);
    }
private:
    front_end::GenericUiRuntimeState ui_state_{};
    bool initialized_{};
    int secondary_delay_{};
    std::optional<std::size_t> captured_area_{};
    std::optional<Draw> backdrop_{};
};

} // namespace btb::full_game
