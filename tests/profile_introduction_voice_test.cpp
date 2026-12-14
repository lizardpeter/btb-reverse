// RunMainGameFlow case 1 (0042A572..0042A673): the profile-screen welcome
// voice plays once per session, then exactly one follow-up chosen by the
// number of named profiles. Behaviour confirmed against the unmodified retail
// executable under tools/retail_emu (welcome 0x12E, then 0x12F with no
// profiles, in the same frame order).
#include "retail_sound_catalog_rows.hpp"
#include "btb/full_game_audio.hpp"

#include <cstdlib>
#include <iostream>
#include <sstream>

using namespace btb::full_game;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    if (!ok) {
        std::cerr << "FAIL: " << what << "\n";
        ++failures;
    }
}

AudioEffectPlanner planner_with_catalog() {
    AudioEffectPlanner planner;
    std::istringstream catalog(btb::test::positional_catalog(
        "EN_BOB_01.wav 302\nEN_BOB_02.wav 303\nEN_BOB_03.wav 304\nEN_BOB_07.wav 308\n"));
    check(planner.load_catalog(catalog).success, "catalog loads");
    return planner;
}

std::vector<int> played_ids(const AudioFramePlan& plan) {
    std::vector<int> ids;
    for (const auto& op : plan.operations)
        if (op.kind == SoundEffectKind::LoadManagedWav) ids.push_back(op.sound_id);
    return ids;
}

Audio intro(int named) {
    Audio a{AudioOperation::RetailProfileIntroduction};
    a.named_profiles = named;
    return a;
}

void run(int named, int expected_follow_up) {
    auto planner = planner_with_catalog();
    ManagedSoundObservation idle{};
    // Frame 1: welcome starts; follow-up waits for it to finish.
    auto first = planner.plan({intro(named)}, idle);
    check(played_ids(first) == std::vector<int>{0x12E}, "welcome 0x12E plays first");
    check(planner.manager().sound_enabled[0x12E] == 0, "welcome disabled after its request");
    check(planner.manager().sound_enabled[0x12F] == 1, "follow-up still pending");
    const auto slot = planner.manager().mapped_slot(0x12E);
    check(slot >= 0 && planner.manager().input_interruptible[slot] == 1, "welcome is input-interruptible");

    // While the welcome is still audible nothing more is queued.
    ManagedSoundObservation busy{};
    busy.playing[slot] = true;
    check(played_ids(planner.plan({intro(named)}, busy)).empty(), "no follow-up while welcome plays");

    // Welcome finished: exactly one follow-up, then all follow-ups disabled.
    auto follow = planner.plan({intro(named)}, idle);
    check(played_ids(follow) == std::vector<int>{expected_follow_up}, "follow-up chosen by named profiles");
    for (int id : {0x12F, 0x130, 0x134})
        check(planner.manager().sound_enabled[id] == 0, "follow-ups disabled after one plays");
    check(played_ids(planner.plan({intro(named)}, idle)).empty(), "nothing replays later in the session");
}
} // namespace

int main() {
    run(0, 0x12F);  // no named profiles
    run(3, 0x130);  // some
    run(5, 0x134);  // all five
    if (failures) return 1;
    std::cout << "profile introduction voice: retail sequence reproduced\n";
    return 0;
}
