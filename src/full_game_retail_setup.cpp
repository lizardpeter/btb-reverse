#include "btb/full_game_retail_setup.hpp"

#include "btb/full_game_bobs_band.hpp"
#include "btb/full_game_dino.hpp"
#include "btb/full_game_front_end.hpp"
#include "btb/full_game_generic_ui.hpp"
#include "btb/full_game_golf.hpp"
#include "btb/full_game_herding.hpp"
#include "btb/full_game_herding_event_simulation.hpp"
#include "btb/full_game_maze.hpp"
#include "btb/full_game_park_designer.hpp"
#include "btb/full_game_park_designer_native.hpp"
#include "btb/full_game_pregame.hpp"
#include "btb/full_game_pregame_resources.hpp"
#include "btb/full_game_profile_screen_native.hpp"
#include "btb/full_game_spud_maze.hpp"
#include "btb/full_game_squirrel.hpp"
#include "btb/full_game_ui_bitmaps.hpp"
#include "btb/herding_native_pickles_motion.hpp"

#include <array>
#include <cctype>
#include <initializer_list>
#include <fstream>
#include <optional>
#include <span>
#include <vector>

namespace btb::full_game {
namespace fs = std::filesystem;

namespace {

bool parse_bitmap_names(const fs::path& loaddata, OriginalUiBitmapCatalog& bitmaps, std::string& error) {
    std::ifstream input(loaddata / "uiBitmapName.txt");
    if (!input) {
        error = "original loaddata/uiBitmapName.txt missing";
        return false;
    }
    return bitmaps.read(input, error);
}

bool parse_movies(const fs::path& loaddata, OriginalStartupMovieCatalog& starts,
                  OriginalWalkthroughCatalog& walk, std::string& error) {
    std::ifstream startup(loaddata / "startupmovie.txt");
    std::ifstream walkthrough(loaddata / "binkwalk.txt");
    if (!startup || !walkthrough) {
        error = "original startupmovie.txt or binkwalk.txt missing";
        return false;
    }
    return starts.read(startup, error) && walk.read(walkthrough, error);
}

bool parse_video_sequence(const fs::path& loaddata, OriginalVideoSequenceCatalog& sequence, std::string& error) {
    std::ifstream source(loaddata / "videoseq.txt");
    if (!source) {
        error = "original loaddata/videoseq.txt missing";
        return false;
    }
    return sequence.read(source, error);
}

bool profile_glyphs(const GameRoot& game, const NativeProfileScreenAdapter& font, std::optional<int> player,
                    profiles::ProfileInfo& info, std::span<const Rect>& glyphs, std::string& error,
                    const char* context) {
    if (!player || *player < 0 ||
        static_cast<std::size_t>(*player) >= game.globals().profile_metadata.size()) {
        error = std::string(context) + " selected profile is invalid";
        return false;
    }
    info = game.globals().profile_metadata[static_cast<std::size_t>(*player)];
    glyphs = font.brown_font_rectangles();
    if (glyphs.empty()) {
        error = "original fontdatabrown.txt not loaded";
        return false;
    }
    error.clear();
    return true;
}

// The retail CD spells several activity folders in lower case
// (subgamegolf, subgameopen, subgame1). Windows matches them regardless;
// resolve each component case-insensitively so the same setup works on
// case-sensitive filesystems too.
fs::path activity_dir(const fs::path& root, std::initializer_list<const char*> parts) {
    fs::path at = root;
    for (const char* part : parts) {
        fs::path next = at / part;
        std::error_code ec;
        if (!fs::exists(next, ec) && fs::is_directory(at, ec)) {
            std::string want(part);
            for (auto& c : want) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            for (const auto& entry : fs::directory_iterator(at, ec)) {
                auto name = entry.path().filename().string();
                for (auto& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                if (name == want) {
                    next = entry.path();
                    break;
                }
            }
        }
        at = next;
    }
    return at;
}

} // namespace

bool configure_retail_game(GameRoot& game, const RetailGameSetup& setup, RetailGameConfiguration& out,
                           std::string& error) {
    std::error_code ec;
    if (!fs::is_directory(setup.root, ec) || ec) {
        error = "original game installation directory does not exist";
        return false;
    }
    if (!setup.random) {
        error = "retail setup requires the shared CRT rand stream";
        return false;
    }
    const auto& root = setup.root;
    const auto loaddata = root / "loaddata";
    GenericUiCatalog catalog;
    try {
        catalog = GenericUiCatalog::load(loaddata);
    } catch (const std::exception& e) {
        error = e.what();
        return false;
    }
    OriginalUiBitmapCatalog bitmaps;
    if (!parse_bitmap_names(loaddata, bitmaps, error)) return false;
    if (!parse_movies(loaddata, out.startups, out.walkthroughs, error)) return false;
    OriginalVideoSequenceCatalog video_sequence;
    if (!parse_video_sequence(loaddata, video_sequence, error) ||
        !game.configure_startup_video_sequence(video_sequence.entries(), error))
        return false;

    std::ifstream completion_movies(loaddata / "completedmovie.txt");
    if (!completion_movies) {
        error = "original loaddata/completedmovie.txt missing";
        return false;
    }
    if (!game.configure_completion_movies(completion_movies, error)) return false;
    std::ifstream options(loaddata / "options.txt");
    if (!game.configure_options(options, error)) return false;
    std::ifstream credits(loaddata / "credits.txt");
    if (!game.configure_credits(credits, error)) return false;
    std::ifstream help_info(loaddata / "helpinfo.txt");
    if (!help_info) {
        error = "original loaddata/helpinfo.txt missing";
        return false;
    }
    if (!game.configure_contextual_help(help_info, error)) return false;

    // Original address 0042A2C0 state 04: screen 1 is the activity
    // selection hit-area table, and bitmap source slot 2 is the authored
    // activity-select background (separate 23-entry bitmap namespace).
    const auto shared_runtime = seed_generic_ui_runtime(catalog, setup.startup_time);
    auto chooser = std::make_unique<ActivitySelectDriver>(catalog, std::vector<int>(10, 0));
    chooser->use_shared_runtime(shared_runtime);
    if (!chooser->configure_backdrop(bitmaps, 2)) {
        error = "original activity-select bitmap source slot 2 absent";
        return false;
    }
    game.install_activity_select(std::move(chooser));

    // All ten original pregame states have independently recovered bitmap
    // names, walkthrough indexes, and back/start action maps.
    for (const auto& entry : kRetailPregamePairs) {
        const auto index = static_cast<std::size_t>(entry.screen);
        auto driver = make_original_pregame_screen_driver(catalog, bitmaps, entry.setup, 0,
                                                          std::vector<int>(catalog.counts[index], 0));
        if (driver) driver->use_shared_runtime(shared_runtime);
        if (!driver || !game.install_pregame_front_end_pair(entry.setup, std::move(driver))) {
            error = "retail pregame screen could not be bound";
            return false;
        }
    }

    // Four subgame chooser states load bitmap-table offsets; three replay
    // setup states instead load literal, keyed art at 0042A2C0. The
    // obsolete table entries 19/20/21 do not exist on the disc.
    struct MenuBackdrop {
        game_flow::State setup;
        std::optional<std::size_t> background;
        std::optional<int> intro_voice;  // RunMainGameFlow chooser update cases
    };
    constexpr std::array<MenuBackdrop, 7> menu_backdrops{{
        {game_flow::State::DinoChooserSetup, 8, 0x12},        // 0042ADA8
        {game_flow::State::MusicChooserSetup, 22, 0x17},      // 0042C46E
        {game_flow::State::SpudChooserSetup, 9, 0x1C},        // 0042B259
        {game_flow::State::AdventureChooserSetup, 12, 0x0C},  // 0042B8A9
        {game_flow::State::PlayAgainYesNoSetup, std::nullopt, std::nullopt},
        {game_flow::State::PlayAgainDifficultySetup, std::nullopt, std::nullopt},
        {game_flow::State::FireworksReplayChoiceSetup, std::nullopt, std::nullopt},
    }};
    for (const auto& mapping : menu_backdrops) {
        const auto* spec = generic_front_end_pair_for_state(mapping.setup);
        if (!spec) {
            error = "original chooser state not in recovered registry";
            return false;
        }
        const auto index = static_cast<std::size_t>(spec->screen);
        auto driver = std::make_unique<GenericUiScreenDriver>(catalog, spec->screen,
                                                              std::vector<int>(catalog.counts[index], 0));
        driver->use_shared_runtime(shared_runtime);
        if (mapping.intro_voice) driver->configure_chooser_intro_voice(*mapping.intro_voice);
        const bool backdrop_ok = mapping.background ? driver->configure_backdrop(bitmaps, *mapping.background)
                                                    : driver->configure_retail_replay_backdrop(mapping.setup);
        if (!backdrop_ok || !game.install_generic_front_end_pair(mapping.setup, std::move(driver))) {
            error = "original chooser bitmap mapping failed";
            return false;
        }
    }

    const auto& profile_dir = setup.profile_dir;
    fs::create_directories(profile_dir, ec);
    if (ec) {
        error = "cannot create native profile directory: " + ec.message();
        return false;
    }
    if (!game.load_profile_files(profile_dir, error)) return false;
    auto native_profiles = std::make_unique<NativeProfileScreenAdapter>(root, profile_dir);
    if (!native_profiles->initialize(error)) return false;
    const NativeProfileScreenAdapter* font = native_profiles.get();
    game.install_profile_screen(std::move(native_profiles));

    auto* rng = setup.random;
    game.install(ActivityId::Dinosaur, std::make_unique<DinoDriver>(root, rng));
    game.install(ActivityId::Golf, std::make_unique<GolfDriver>(activity_dir(root, {"Data", "SubGameGolf"}), 0, rng));
    // One data block for both mazes, as in the original process.
    auto maze_globals = std::make_shared<retail_maze::SharedMazeGlobals>();
    game.install(ActivityId::Maze, std::make_unique<MazeDriver>(root, 0, rng, maze_globals));
    game.install(ActivityId::SpudMaze, std::make_unique<SpudMazeDriver>(root, 0, rng, maze_globals));
    game.install(ActivityId::Squirrel, std::make_unique<SquirrelDriver>(root, 0, rng));

    if (!setup.movies.make_spud_skate_movies) {
        error = "Spud Skate movie provider missing";
        return false;
    }
    GameRoot* game_ptr = &game;
    game.install(ActivityId::SpudSkate,
                 std::make_unique<SpudSkateDriver>(
                     root, setup.movies.make_spud_skate_movies(), rng, [game_ptr](int profile) -> bool {
                         const auto& records = game_ptr->globals().player_progress;
                         return profile >= 0 && static_cast<std::size_t>(profile) < records.size() &&
                                records[static_cast<std::size_t>(profile)].get(progress::Slot::SpudMaze) == 1;
                     }));
    game.install(ActivityId::Herding,
                 std::make_unique<HerdingDriver>(
                     activity_dir(root, {"Data", "SubGame1"}),
                     std::make_unique<HerdingEventSimulation>(std::make_unique<NativePicklesMotionSource>(*rng)), 0,
                     rng));

    auto fireworks = std::make_unique<FireworksDriver>(
        activity_dir(root, {"Data", "SubGameFirework"}), profile_dir, setup.movies.open_fireworks_pre_show,
        setup.movies.cancel_fireworks_pre_show, setup.movies.open_fireworks_bank,
        setup.movies.close_fireworks_bank, setup.movies.advance_fireworks_show, rng,
        [game_ptr, font](int player, profiles::ProfileInfo& info, std::span<const Rect>& glyphs,
                         std::string& err) {
            return profile_glyphs(*game_ptr, *font, player, info, glyphs, err, "retail certificate");
        });
    out.fireworks = fireworks.get();
    game.install(ActivityId::Fireworks, std::move(fireworks));
    game.install(ActivityId::BobsBand, std::make_unique<BobsBandDriver>(activity_dir(root, {"Data", "SubGameOpen"}), profile_dir,
                                                                        bobs_band::Conductor::Bob, rng));
    game.install(ActivityId::ParkDesigner,
                 std::make_unique<ParkDesignerDriver>(
                     activity_dir(root, {"Data", "SubGameDYP"}), profile_dir,
                     std::make_shared<RetailParkDesignerNativeService>(
                         *rng,
                         [game_ptr, font](profiles::ProfileInfo& info, std::span<const Rect>& glyphs,
                                          std::string& err) -> bool {
                             return profile_glyphs(*game_ptr, *font, game_ptr->globals().active_profile, info,
                                                   glyphs, err, "retail Park Designer print");
                         }),
                     rng));

    // An explicitly selected profile is a diagnostic shortcut. Normal
    // launches use retail state 0: the real videoseq.txt movies, followed by
    // enter-name music and the five original profile signs.
    if (setup.selected_profile >= 0) {
        if (!game.select_profile(setup.selected_profile)) {
            error = "requested original profile slot outside 1..5";
            return false;
        }
        game.set_outer_state(game_flow::State::ActivitySelectSetup);
    } else {
        game.set_outer_state(game_flow::State::StartupMoviesThenProfileSetup);
    }
    error.clear();
    return true;
}

} // namespace btb::full_game
