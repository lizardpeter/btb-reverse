#pragma once

#include "btb/full_game_runtime.hpp"
#include "btb/golf_retail.hpp"
#include "btb/retail_crt_random.hpp"

#include <filesystem>
#include <memory>
#include <string>
#include <utility>

namespace btb::full_game {

// Golf, retail states 0x36 / 0x37: InitializeGolfActivity (004145F0) and
// UpdateGolfActivity (00415830). The gameplay is the function-by-function
// port in golf_retail; this driver supplies its host and the exit.
class GolfDriver final : public ActivityDriver {
public:
    GolfDriver(std::filesystem::path golf_data_dir, int difficulty,
               retail::OriginalRetailRandom* shared_random=nullptr)
        : golf_data_dir_(std::move(golf_data_dir)),
          difficulty_(difficulty),shared_random_(shared_random) {}

    void configure_menu_state(const RetailMenuState& menu) noexcept override {
        // Native pregame 0x35 and replay 0x3F both write original
        // difficulty 0x51C284. The Adventure chooser instead writes the
        // unrelated 0x51C2E4 subgame index; do not confuse the two.
        if ((menu.variant_selection_origin ==
                 game_flow::State::PlayAgainDifficultyUpdate ||
             menu.variant_selection_origin ==
                 game_flow::State::GolfPregameUpdate) &&
            menu.source_variant >= 0 && menu.source_variant <= 2) {
            difficulty_ = menu.source_variant;
        }
    }

    [[nodiscard]] bool initialize(int player_index, std::string& error) override;
    [[nodiscard]] ActivityFrameOutput advance(const ActivityFrameInput& input) override;
    [[nodiscard]] bool unload(std::string& error) override;

    [[nodiscard]] bool loaded() const noexcept { return tables_ != nullptr; }
    [[nodiscard]] const golf_retail::State& state() const noexcept { return state_; }
    [[nodiscard]] const golf_retail::Tables* tables() const noexcept { return tables_.get(); }

private:
    [[nodiscard]] retail::OriginalRetailRandom& random_stream() noexcept {
        return shared_random_?*shared_random_:standalone_random_;
    }

    std::filesystem::path golf_data_dir_{};
    int difficulty_{};
    retail::OriginalRetailRandom* shared_random_{};
    retail::OriginalRetailRandom standalone_random_{};
    int player_index_{-1};
    std::unique_ptr<golf_retail::Tables> tables_{};
    // The retail globals outlive a play (the flight counter 0x0050AF08
    // in particular is never reset).
    golf_retail::State state_{};
};

} // namespace btb::full_game
