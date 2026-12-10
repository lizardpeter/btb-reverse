#pragma once

#include "btb/full_game_runtime.hpp"
#include "btb/maze_retail.hpp"
#include "btb/retail_crt_random.hpp"

#include <filesystem>
#include <memory>
#include <string>
#include <utility>

namespace btb::full_game {

// The Adventure Playground maze: InitializeMazeActivity (0041A730) and
// UpdateMazeActivity (0041D4D0). The gameplay is the function-by-function
// port in maze_retail; this driver supplies its host and the exit.
class MazeDriver final : public ActivityDriver {
public:
    MazeDriver(std::filesystem::path install_root,int difficulty=0,
               retail::OriginalRetailRandom* shared_random=nullptr,
        std::shared_ptr<retail_maze::SharedMazeGlobals> shared_globals=nullptr)
        :install_root_(std::move(install_root)),difficulty_(difficulty),shared_random_(shared_random),
         shared_globals_(shared_globals?std::move(shared_globals):std::make_shared<retail_maze::SharedMazeGlobals>()) {}

    void configure_menu_state(const RetailMenuState& menu) noexcept override;
    void observe_init_input(const ActivityFrameInput& input) noexcept override;
    [[nodiscard]] bool initialize(int player_index,std::string& error) override;
    [[nodiscard]] ActivityFrameOutput advance(
        const ActivityFrameInput& input) override;
    [[nodiscard]] bool unload(std::string& error) override;

    [[nodiscard]] bool loaded() const noexcept { return tables_ != nullptr; }
    [[nodiscard]] const maze_retail::State& state() const noexcept { return state_; }
    [[nodiscard]] const maze_retail::Tables* tables() const noexcept { return tables_.get(); }

private:
    [[nodiscard]] retail::OriginalRetailRandom& random_stream() noexcept {
        return shared_random_?*shared_random_:standalone_random_;
    }

    std::filesystem::path install_root_{};
    int difficulty_{};
    retail::OriginalRetailRandom standalone_random_{};
    retail::OriginalRetailRandom* shared_random_{};
    int player_index_{-1};
    std::unique_ptr<maze_retail::Tables> tables_{};
    maze_retail::State state_{};
    maze_retail::ProcessStatics statics_{};
    // The data block both mazes use (one per process in the original).
    std::shared_ptr<retail_maze::SharedMazeGlobals> shared_globals_;
    ActivityFrameInput init_input_{};
};

} // namespace btb::full_game
