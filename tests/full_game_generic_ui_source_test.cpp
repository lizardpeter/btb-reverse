#include "btb/full_game_generic_ui.hpp"

#include <array>
#include <cassert>
#include <memory>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace {
using namespace btb;
using namespace btb::full_game;

GenericUiCatalog catalog_fixture() {
    GenericUiCatalog catalog;
    for (std::size_t index=0; index<front_end::kScreenCount; ++index) {
        front_end::HotAreaScreen area;
        front_end::ReplacementScreen replacement;
        const auto size = front_end::kRetailHotAreaCounts[index];
        catalog.counts.push_back(size);
        for (int i=0; i<size; ++i) {
            const int x = 10+i*12;
            area.areas.push_back({
                {{{x,50},{x+10,50},{x+10,90},{x,90}}},
                {}
            });
            front_end::ReplacementRecord record{};
            record.target_state_or_action = 0x2c;
            record.hover_sound_ids = {80,-1,-1};
            record.click_sound_id = 120;
            replacement.records.push_back(std::move(record));
        }
        catalog.hot_areas.push_back(std::move(area));
        catalog.replacements.push_back(std::move(replacement));
    }
    catalog.replacements[9].records[0].target_state_or_action = -20;
    catalog.replacements[9].records[1].target_state_or_action = -21;
    return catalog;
}
}

int main() {
    using namespace btb;
    using namespace btb::full_game;
    using btb::game_flow::State;

    front_end::HotArea polygon;
    polygon.polygon = {
        {10,10},{60,10},{60,20},{20,20},{20,60},{10,60}
    };
    assert(point_in_original_polygon(polygon,15,40));
    assert(point_in_original_polygon(polygon,50,15));
    assert(!point_in_original_polygon(polygon,50,50));
    assert(!point_in_original_polygon(polygon,10,30));
    assert(!point_in_original_polygon(polygon,20,20));
    assert(!point_in_original_polygon(polygon,60,15));
    front_end::HotAreaScreen screen;
    screen.areas.push_back(polygon);
    assert(generic_ui_hit(screen,15,40) == 0);
    assert(!generic_ui_hit(screen,50,50));

    const auto catalog = catalog_fixture();
    std::string err;
    assert(catalog.validate(err));
    assert(kGenericFrontEndPairs.size() == 7);
    assert(generic_front_end_pair_for_state(State::MusicChooserSetup));
    assert(generic_front_end_pair_for_state(State::PlayAgainYesNoUpdate));
    assert(!generic_front_end_pair_for_state(State::GolfPregameUpdate));

    auto root_storage=std::make_unique<GameRoot>();
    auto& root=*root_storage;
    assert(root.select_profile(0));
    assert(!root.install_generic_front_end_pair(
        State::GolfPregameSetup,
        std::make_unique<GenericUiScreenDriver>(
            catalog,front_end::Screen::MusicChooser,std::vector<int>(5,0))));
    std::ostringstream source_bitmaps;
    for (int i=0; i<22; ++i) {
        source_bitmaps << "Data/ui/backdrop" << i << ".bmp\n";
    }
    source_bitmaps << "Data/ui/subact/music.bmp\nEND.bmp\n";
    std::istringstream names(source_bitmaps.str());
    OriginalUiBitmapCatalog backdrop_table;
    assert(backdrop_table.read(names,err));
    auto menu = std::make_unique<GenericUiScreenDriver>(
        catalog,front_end::Screen::MusicChooser,std::vector<int>(5,0));
    assert(menu->configure_backdrop(backdrop_table,22));
    menu->configure_chooser_intro_voice(0x17);
    assert(root.install_generic_front_end_pair(
        State::MusicChooserSetup,std::move(menu)));

    root.set_outer_state(State::MusicChooserSetup);
    auto setup = root.advance({});
    assert(setup.kind == FrameKind::FrontEndInitialized);
    // 0042C384 with 0x51C32C clear: musicstartup.bik (catalog slot 6) in
    // global movie mode 14, the state held at setup until it finishes.
    assert(setup.original_global_intro_movie_index == 6);
    assert(root.globals().dispatcher.current_state ==
           static_cast<int>(State::MusicChooserSetup));
    assert(root.globals().dispatcher.generic_screen_mode == 14);
    root.globals().dispatcher.global_movie_finished=true;  // host-observed Bink end
    auto intro = root.advance({});
    assert(root.globals().dispatcher.current_state ==
           static_cast<int>(State::MusicChooserUpdate));
    // 0042C46E: 0x51C314 set, so the first update frame plays voice 0x17.
    assert(intro.effects.audio.size() == 2);
    assert(intro.effects.audio[0].operation == AudioOperation::StopManagedSounds);
    assert(intro.effects.audio[1].sound_id == 0x17);
    assert(!root.globals().chooser_movie_skip_latch);

    ActivityFrameInput click{};
    click.pointer_x=15;
    click.pointer_y=65;
    click.click_pulse=true;
    auto hover_click = root.advance(click);
    assert(hover_click.kind == FrameKind::FrontEndUpdated);
    assert(hover_click.effects.draws.size() == 1);
    assert(hover_click.effects.draws[0].bitmap.name() ==
           "Data/ui/subact/music.bmp");
    assert(hover_click.effects.audio.size() == 3);
    assert(hover_click.effects.audio[0].sound_id == 80);
    assert(hover_click.effects.audio[1].operation ==
           AudioOperation::StopManagedSounds);
    assert(hover_click.effects.audio[2].sound_id == 120);
    assert(!hover_click.effects.next_outer_state);

    click.click_pulse=false;
    click.managed_sound_playing=true;
    auto delayed=root.advance(click);
    assert(!delayed.effects.next_outer_state);
    click.managed_sound_playing=false;
    auto routed=root.advance(click);
    assert(routed.effects.next_outer_state == 0x2c);
    assert(root.globals().dispatcher.current_state == 0x2c);

    // Returning with 0x51C32C set (e.g. Back from the pregame screen):
    // no startup movie, no intro voice, latch cleared.
    root.globals().chooser_movie_skip_latch=true;
    root.set_outer_state(State::MusicChooserSetup);
    const auto again=root.advance({});
    assert(!again.original_global_intro_movie_index);
    assert(root.globals().dispatcher.current_state ==
           static_cast<int>(State::MusicChooserUpdate));
    assert(!root.globals().chooser_movie_skip_latch);
    const auto quiet=root.advance({});
    for(const auto& a:quiet.effects.audio)assert(a.sound_id!=0x17);

    // The literal paths in original state 3c/3e/42 must win over
    // the unrelated obsolete catalog entries 19/20/21.
    struct ReplayCase {State state; const char* path;};
    for(const auto& example:std::array<ReplayCase,3>{{
        {State::PlayAgainYesNoSetup,"Data/ui/playagain/playagainnodiff.bmp"},
        {State::PlayAgainDifficultySetup,"Data/ui/playagain/playagain3.bmp"},
        {State::FireworksReplayChoiceSetup,"Data/ui/editplay/Fireworkplayagain.bmp"},
    }}) {
        const auto* pair=generic_front_end_pair_for_state(example.state);
        assert(pair);
        GenericUiScreenDriver replay(catalog,pair->screen,
            std::vector<int>(catalog.counts[static_cast<std::size_t>(pair->screen)],0));
        assert(!replay.configure_retail_replay_backdrop(State::MusicChooserSetup));
        assert(replay.configure_retail_replay_backdrop(example.state));
        progress::Record record{};
        progress::FinaleGate gate{};
        assert(replay.initialize(record,gate,err));
        const auto frame=replay.advance({});
        assert(!frame.draws.empty());
        assert(frame.draws.front().bitmap.name()==example.path);
        assert(frame.draws.front().color_keyed);
    }

    // The Yes/No replay screen emits negative action codes. These are NOT
    // negative indices into the 68-state table, and the original enclosing
    // replay state must eventually interpret them.
    assert(root.install_generic_front_end_pair(
        State::PlayAgainYesNoSetup,
        std::make_unique<GenericUiScreenDriver>(
            catalog,front_end::Screen::PlayAgainYesNo,
            std::vector<int>(2,0))));
    root.globals().menu.replay_class = 1; // Original Golf exit
    root.globals().dispatcher.saved_state = 0x36; // Golf initializer
    root.set_outer_state(State::PlayAgainYesNoSetup);
    setup=root.advance({});
    assert(setup.kind == FrameKind::FrontEndInitialized);
    click.click_pulse=true;
    hover_click=root.advance(click);
    assert(!hover_click.effects.next_outer_state);
    click.click_pulse=false;
    auto selected=root.advance(click);
    assert(selected.effects.negative_ui_action == -20);
    assert(selected.menu_action && selected.menu_action->recognized);
    assert(selected.menu_action->next_state ==
           State::PlayAgainDifficultySetup);
    assert(selected.state_changed);
    assert(root.globals().dispatcher.current_state ==
           static_cast<int>(State::PlayAgainDifficultySetup));
}
