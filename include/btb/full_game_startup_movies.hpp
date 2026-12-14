#pragma once

#include "btb/game_flow.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <istream>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace btb::full_game {

// Original loaddata/startupmovie.txt contains exactly eight bitmap-independent
// startup Bink entries. The four pregame states that call 0x408EB0 use fixed
// 256-byte slots in the loaded string table (base 0x493970).
inline constexpr std::size_t kRetailStartupMovieCount = 8;

[[nodiscard]] constexpr std::optional<int>
retail_pregame_global_intro_index(
    game_flow::State setup) noexcept {
    using game_flow::State;
    switch (setup) {
    case State::HerdingPregameSetup: return 0;      // 0x493970
    case State::FireworksPregameSetup: return 4;    // 0x493D70
    case State::SquirrelPregameSetup: return 5;     // 0x493E70
    case State::ParkDesignerPregameSetup: return 7; // 0x494070
    default: return std::nullopt;
    }
}

// The four chooser setups open their activity's startup movie from the same
// catalog (0042A2C0: 0x493A70 Dino, 0x493B70 Spud, 0x493C70 Adventure,
// 0x493F70 Music) unless 0x51C32C is set.
[[nodiscard]] constexpr std::optional<int>
retail_chooser_startup_movie_index(game_flow::State setup) noexcept {
    using game_flow::State;
    switch (setup) {
    case State::DinoChooserSetup: return 1;
    case State::SpudChooserSetup: return 2;
    case State::AdventureChooserSetup: return 3;
    case State::MusicChooserSetup: return 6;
    default: return std::nullopt;
    }
}

inline constexpr std::size_t kRetailVideoSequenceCapacity = 10;

struct OriginalVideoSequenceEntry {
    std::string path{};
    std::int32_t input_mode{};
};

class OriginalVideoSequenceCatalog {
public:
    // LoadVideoSequence uses fscanf("%s %d") into ten fixed 0x104-byte
    // path slots. Preserve that record shape while rejecting host overflows.
    [[nodiscard]] bool read(std::istream& in, std::string& error);
    [[nodiscard]] std::span<const OriginalVideoSequenceEntry>
        entries() const noexcept { return entries_; }
    [[nodiscard]] bool loaded() const noexcept { return initialized_; }
private:
    std::vector<OriginalVideoSequenceEntry> entries_{};
    bool initialized_{};
};

class OriginalStartupMovieCatalog {
public:
    [[nodiscard]] bool read(std::istream& in, std::string& error);

    [[nodiscard]] const std::string* movie(int index) const noexcept {
        return initialized_ && index >= 0 &&
            index < static_cast<int>(files_.size())
            ? &files_[static_cast<std::size_t>(index)] : nullptr;
    }
    [[nodiscard]] bool loaded() const noexcept {
        return initialized_;
    }
private:
    std::array<std::string,kRetailStartupMovieCount> files_{};
    bool initialized_{};
};

} // namespace btb::full_game
