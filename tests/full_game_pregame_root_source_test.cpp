#include "btb/full_game_generic_ui.hpp"
#include "btb/full_game_pregame.hpp"

#include <array>
#include <cassert>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace {
using namespace btb;
using namespace btb::full_game;

GenericUiCatalog source_shaped_catalog() {
    GenericUiCatalog catalog;
    for (std::size_t screen=0; screen<front_end::kScreenCount; ++screen) {
        const int count = front_end::kRetailHotAreaCounts[screen];
        catalog.counts.push_back(count);
        front_end::HotAreaScreen areas;
        front_end::ReplacementScreen rows;
        for (int i=0; i<count; ++i) {
            const int x=10+i*70;
            areas.areas.push_back({
                {{{x,50},{x+40,50},{x+40,90},{x,90}}},{}
            });
            front_end::ReplacementRecord row{};
            row.target_state_or_action = -6;
            row.click_sound_id = -1;
            row.hover_sound_ids = {-1,-1,-1};
            rows.records.push_back(std::move(row));
        }
        // The original instruction table records, in their actual row
        // order: Back, Easy, Medium, Hard, Start, Help.
        if (screen == 2) {
            for (int i=0; i<count; ++i) {
                rows.records[static_cast<std::size_t>(i)]
                    .target_state_or_action =
                    std::array<int,6>{-1,-2,-3,-4,-5,-6}
                        [static_cast<std::size_t>(i)];
            }
        }
        // Fireworks and no-difficulty instruction tables both contain
        // three areas: Back, Start(-2), Help(-6). These are original
        // source values, not a fabricated universal -5 Start shortcut.
        if (screen == 7 || screen == 8) {
            rows.records[0].target_state_or_action = -1;
            rows.records[1].target_state_or_action = -2;
            rows.records[2].target_state_or_action = -6;
        }
        catalog.hot_areas.push_back(std::move(areas));
        catalog.replacements.push_back(std::move(rows));
    }
    return catalog;
}

btb::full_game::GameFrame click_area(
    btb::full_game::GameRoot& game,int index) {
    btb::full_game::ActivityFrameInput input{};
    input.pointer_x = 20 + index*70;
    input.pointer_y = 65;
    input.click_pulse = true;
    auto pending=game.advance(input);
    assert(pending.kind ==
           btb::full_game::FrameKind::FrontEndUpdated);
    assert(!pending.effects.next_outer_state);
    input.click_pulse = false;
    return game.advance(input);
}
}

int main() {
    using namespace btb::full_game;
    using btb::game_flow::State;
    auto catalog=source_shaped_catalog();
    std::string error;
    assert(catalog.validate(error));

    for (const auto& pregame : kRetailPregamePairs) {
        auto root_storage=std::make_unique<GameRoot>();
    auto& root=*root_storage;
        assert(root.select_profile(0));
        assert(!root.install_pregame_front_end_pair(
            pregame.update,std::make_unique<GenericUiScreenDriver>(
                catalog,pregame.screen,
                std::vector<int>(front_end::kRetailHotAreaCounts[
                    static_cast<std::size_t>(pregame.screen)],0))));
        assert(root.install_pregame_front_end_pair(
            pregame.setup,std::make_unique<GenericUiScreenDriver>(
                catalog,pregame.screen,
                std::vector<int>(front_end::kRetailHotAreaCounts[
                    static_cast<std::size_t>(pregame.screen)],0))));

        root.set_outer_state(pregame.setup);
        const auto initialized=root.advance({});
        assert(initialized.kind == FrameKind::FrontEndInitialized);
        assert(initialized.requires_original_walkthrough_host);
        assert(initialized.original_walkthrough_index ==
               retail_walkthrough_index(
                   pregame.setup,root.globals().menu.selected_subgame));
        assert(initialized.original_pregame_backdrop_slot ==
               retail_pregame_backdrop_index(
                   pregame.setup,root.globals().menu.selected_subgame));
        if (pregame.starts_global_movie_mode14) {
            assert(initialized.original_global_intro_movie_index ==
                   retail_pregame_global_intro_index(pregame.setup));
            assert(root.globals().dispatcher.current_state ==
                   static_cast<int>(pregame.setup));
            assert(root.globals().dispatcher.generic_screen_mode == 14);
            // A global intro movie must not be skipped. Native mode-14
            // returns without dispatch while Bink is still playing.
            assert(root.advance({}).kind == FrameKind::Intercept);
            root.globals().dispatcher.global_movie_finished = true;
            // Movie completion consumes the same-frame input pulse,
            // otherwise clicking to dismiss Bink would click Easy.
            const auto resumed=root.advance({
                .pointer_x=90,.pointer_y=65,.click_pulse=true
            });
            assert(resumed.kind == FrameKind::FrontEndUpdated);
            assert(resumed.clear_input_pulse);
            assert(!resumed.effects.negative_ui_action);
            const auto no_phantom_click=root.advance({});
            assert(!no_phantom_click.effects.negative_ui_action);
            assert(root.globals().dispatcher.generic_screen_mode ==
                   (pregame.update == State::FireworksPregameUpdate
                        ? 7 : 2));
        }
        assert(root.globals().dispatcher.current_state ==
               static_cast<int>(pregame.update));
        if (!pregame.starts_global_movie_mode14) {
            assert(!initialized.original_global_intro_movie_index);
        }

        const int easy_index = 1;
        auto easy=click_area(root,easy_index);
        assert(easy.kind == FrameKind::FrontEndUpdated);
        assert(easy.requires_original_walkthrough_host);
        assert(easy.pregame_action && easy.pregame_action->recognized);
        assert(easy.effects.negative_ui_action == -2);
        assert(root.globals().menu.source_variant == 0);

        if (!pregame.selected_difficulty) {
            assert(easy.pregame_action->start_activity);
            assert(easy.pregame_action->next_state == pregame.activity_init);
            assert(easy.pregame_action->skate_immediate_start ==
                (pregame.update == State::SpudSkatePregameUpdate));
            assert(root.globals().chooser_movie_skip_latch ==
                (pregame.update == State::SpudSkatePregameUpdate));
            assert(root.globals().dispatcher.current_state ==
                   static_cast<int>(pregame.activity_init));
            assert(root.advance({}).kind == FrameKind::ActivityRequiresAdapter);
        } else {
            assert(root.globals().dispatcher.current_state ==
                   static_cast<int>(pregame.update));
        }

        if (pregame.selected_difficulty) {
            // The retail Start button -5 is a different source-data area
            // from Easy/Medium/Hard -2/-3/-4.
            auto start=click_area(root,4);
            assert(start.pregame_action);
            assert(start.pregame_action->start_activity);
            assert(start.pregame_action->next_state ==
                   pregame.activity_init);
            assert(root.globals().dispatcher.current_state ==
                   static_cast<int>(pregame.activity_init));
            assert(root.advance({}).kind ==
                   FrameKind::ActivityRequiresAdapter);
        }

        // Returning to the original pregame setup resets its active
        // hover/click state. Back must return to its actual parent chooser.
        root.set_outer_state(pregame.setup);
        assert(root.advance({}).kind == FrameKind::FrontEndInitialized);
        if (pregame.starts_global_movie_mode14) {
            assert(root.advance({}).kind == FrameKind::Intercept);
            root.globals().dispatcher.global_movie_finished = true;
            assert(root.advance({}).kind == FrameKind::FrontEndUpdated);
        }
        auto back=click_area(root,0);
        assert(back.pregame_action);
        assert(back.pregame_action->leaves_to_parent);
        assert(back.pregame_action->next_state == pregame.back);
        assert(root.globals().dispatcher.current_state ==
               static_cast<int>(pregame.back));
    }

    // All six difficulty-based instruction pairs retain their own
    // selection even when another game changes the common variant.
    for(const auto& pregame:kRetailPregamePairs) {
        if(!pregame.selected_difficulty)continue;
        auto storage=std::make_unique<GameRoot>();auto& game=*storage;
        assert(game.select_profile(0));
        assert(game.install_pregame_front_end_pair(pregame.setup,
            std::make_unique<GenericUiScreenDriver>(catalog,pregame.screen,
                std::vector<int>(6,0))));
        if(pregame.setup==State::DinoPregameSetup)
            game.globals().menu.selected_subgame=1;
        game.set_outer_state(pregame.setup);
        assert(game.advance({}).kind==FrameKind::FrontEndInitialized);
        if(pregame.starts_global_movie_mode14) {
            game.globals().dispatcher.global_movie_finished=true;
            assert(game.advance({}).kind==FrameKind::FrontEndUpdated);
        }
        const auto hard=click_area(game,3);
        assert(hard.pregame_action&&hard.pregame_action->difficulty==2);
        game.globals().menu.source_variant=1;
        game.set_outer_state(pregame.setup);
        assert(game.advance({}).kind==FrameKind::FrontEndInitialized);
        assert(game.globals().menu.source_variant==2);
        assert(game.globals().menu.variant_selection_origin==pregame.update);
        if(pregame.setup==State::DinoPregameSetup) {
            game.globals().menu.selected_subgame=2;
            game.set_outer_state(pregame.setup);
            assert(game.advance({}).kind==FrameKind::FrontEndInitialized);
            assert(game.globals().menu.source_variant==0);
            assert(game.globals().menu.dino_source_variants[1]==2);
        }
    }

    // Herding retains 0x51C340 separately from the current source
    // variant when the user changes Easy/Medium/Hard.
    auto herding_storage=std::make_unique<GameRoot>();
    auto& herding=*herding_storage;
    assert(herding.select_profile(0));
    assert(herding.install_pregame_front_end_pair(
        State::HerdingPregameSetup,
        std::make_unique<GenericUiScreenDriver>(
            catalog,front_end::Screen::InstructionWithDifficulty,
            std::vector<int>(6,0))));
    herding.set_outer_state(State::HerdingPregameSetup);
    assert(herding.advance({}).kind == FrameKind::FrontEndInitialized);
    assert(herding.advance({}).kind == FrameKind::Intercept);
    herding.globals().dispatcher.global_movie_finished = true;
    assert(herding.advance({}).kind == FrameKind::FrontEndUpdated);
    const auto hard=click_area(herding,3);
    assert(hard.pregame_action->difficulty == 2);
    assert(herding.globals().retained_herding_difficulty == 2);
    assert(herding.globals().menu.source_variant == 2);
    herding.set_outer_state(State::HerdingPregameSetup);
    assert(herding.advance({}).kind == FrameKind::FrontEndInitialized);
    assert(herding.globals().menu.source_variant == 2);
}
