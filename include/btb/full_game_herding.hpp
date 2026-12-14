#pragma once

#include "btb/full_game_runtime.hpp"
#include "btb/herding_retail.hpp"
#include "btb/retail_crt_random.hpp"

#include <filesystem>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace btb::full_game {

// Pets Corner, retail states 0x0E / 0x0F: InitializeHerdingActivity
// (00419600) and UpdateHerdingActivity (004182B0). The gameplay is the
// function-by-function port in herding_retail; this driver supplies its
// host and the exit.
class HerdingDriver final : public ActivityDriver {
public:
    HerdingDriver(std::filesystem::path original_subgame1_directory,int difficulty=0,
                  retail::OriginalRetailRandom* shared_random=nullptr)
        :directory_(std::move(original_subgame1_directory)),difficulty_(difficulty),
         shared_random_(shared_random) {}

    void configure_menu_state(const RetailMenuState& menu) noexcept override {
        if((menu.variant_selection_origin==game_flow::State::HerdingPregameUpdate ||
            menu.variant_selection_origin==game_flow::State::PlayAgainDifficultyUpdate) &&
           menu.source_variant>=0 && menu.source_variant<=2)
            difficulty_=menu.source_variant;
    }
    // 0x0044DE0C: windowed play forces Easy in 00419600.
    void configure_display_mode(bool windowed) noexcept override { windowed_=windowed; }

    [[nodiscard]] bool initialize(int player_index,std::string& error) override;
    [[nodiscard]] ActivityFrameOutput advance(const ActivityFrameInput& input) override;
    [[nodiscard]] bool unload(std::string& error) override;

    [[nodiscard]] bool initialized() const noexcept { return loaded_; }
    [[nodiscard]] int difficulty() const noexcept { return difficulty_; }
    [[nodiscard]] const herding_retail::State& state() const noexcept { return *state_; }

private:
    [[nodiscard]] retail::OriginalRetailRandom& random_stream() noexcept {
        return shared_random_?*shared_random_:standalone_random_;
    }

    std::filesystem::path directory_{};
    int difficulty_{};
    bool windowed_{};
    retail::OriginalRetailRandom* shared_random_{};
    retail::OriginalRetailRandom standalone_random_{};
    int player_index_{-1};
    bool loaded_{};
    std::vector<herding_retail::Point> herd_{};
    // The retail data block outlives a play: 00419600 only rewrites part of it.
    std::unique_ptr<herding_retail::State> state_{std::make_unique<herding_retail::State>()};
};

} // namespace btb::full_game
