#pragma once

#include "btb/full_game_runtime.hpp"
#include "btb/retail_crt_random.hpp"
#include "btb/spud_maze_retail.hpp"

#include <filesystem>
#include <memory>
#include <string>
#include <utility>

namespace btb::full_game {

// Spud Maze: InitializeSpudMazeActivity (004207E0) and
// UpdateSpudMazeActivity (00423F40). The gameplay is the function-by-function
// port in spud_maze_retail; this driver supplies its host (blits, managed
// sounds, the CRT stream, the wall clock) and the activity's exit.
class SpudMazeDriver final : public ActivityDriver {
public:
    explicit SpudMazeDriver(std::filesystem::path root,int difficulty=0,
                            retail::OriginalRetailRandom* shared_random=nullptr,
        std::shared_ptr<retail_maze::SharedMazeGlobals> shared_globals=nullptr)
        :root_(std::move(root)),difficulty_(difficulty),shared_random_(shared_random),
         shared_globals_(shared_globals?std::move(shared_globals):std::make_shared<retail_maze::SharedMazeGlobals>()) {}

    void configure_menu_state(const RetailMenuState& menu) noexcept override;
    void observe_init_input(const ActivityFrameInput& input) noexcept override;
    [[nodiscard]] bool initialize(int player,std::string& error) override;
    [[nodiscard]] ActivityFrameOutput advance(
        const ActivityFrameInput& input) override;
    [[nodiscard]] bool unload(std::string& error) override;

    [[nodiscard]] bool loaded() const noexcept { return tables_ != nullptr; }
    [[nodiscard]] const spud_maze_retail::State& state() const noexcept { return state_; }
    [[nodiscard]] const spud_maze_retail::Tables* tables() const noexcept { return tables_.get(); }

private:
    [[nodiscard]] retail::OriginalRetailRandom& random_stream() noexcept {
        return shared_random_?*shared_random_:standalone_random_;
    }

    std::filesystem::path root_;
    int difficulty_{};
    retail::OriginalRetailRandom standalone_random_{};
    retail::OriginalRetailRandom* shared_random_{};
    int player_{-1};
    std::unique_ptr<spud_maze_retail::Tables> tables_{};
    spud_maze_retail::State state_{};
    // Retail globals that outlive one play (see ProcessStatics).
    spud_maze_retail::ProcessStatics statics_{};
    // The data block both mazes use (one per process in the original).
    std::shared_ptr<retail_maze::SharedMazeGlobals> shared_globals_;
    ActivityFrameInput init_input_{};
};

} // namespace btb::full_game
