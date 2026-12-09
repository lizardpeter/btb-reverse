#pragma once

#include "btb/full_game_fireworks.hpp"
#include "btb/full_game_runtime.hpp"
#include "btb/full_game_spud_skate.hpp"
#include "btb/full_game_startup_movies.hpp"
#include "btb/full_game_walkthrough_catalog.hpp"
#include "btb/retail_crt_random.hpp"

#include <filesystem>
#include <functional>
#include <memory>
#include <string>

namespace btb::full_game {

// Platform movie providers the retail activities need. Everything else the
// game root owns is built from the installed data alone, identically for the
// Win32 host and headless differential drivers.
struct RetailMovieProviders {
    std::function<std::unique_ptr<SpudSkateMovieSource>()> make_spud_skate_movies{};
    FireworksDriver::OpenPreShowMovie open_fireworks_pre_show{};
    FireworksDriver::CancelPreShowMovie cancel_fireworks_pre_show{};
    FireworksDriver::OpenMovieBank open_fireworks_bank{};
    FireworksDriver::CloseMovieBank close_fireworks_bank{};
    FireworksDriver::AdvanceShowFrame advance_fireworks_show{};
};

struct RetailGameSetup {
    std::filesystem::path root{};          // folder with loaddata/ and Data/
    std::filesystem::path profile_dir{};   // created if missing
    retail::OriginalRetailRandom* random{};// one process-wide CRT rand stream
    RetailMovieProviders movies{};
    int selected_profile{-1};              // -1: retail startup movies first
    // WinMain's srand(time(NULL)) value (004027E1), which seeds the
    // initial hover-voice indices before srand(GetTickCount()).
    std::uint32_t startup_time{};
};

struct RetailGameConfiguration {
    OriginalStartupMovieCatalog startups{};
    OriginalWalkthroughCatalog walkthroughs{};
    FireworksDriver* fireworks{};          // borrowed; owned by the GameRoot
};

// Loads every loaddata/ table, installs the front end, profile screen and
// all ten activity drivers, and sets the initial outer state. Mirrors the
// retail start-up order; fails without partial fallbacks.
[[nodiscard]] bool configure_retail_game(
    GameRoot& game,
    const RetailGameSetup& setup,
    RetailGameConfiguration& out,
    std::string& error);

} // namespace btb::full_game
