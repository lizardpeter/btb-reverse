#include "btb/herding_source_temporary_target.hpp"
#include "btb/herding_source_far_boundary_recovery.hpp"

#include <cassert>
#include <cmath>
#include <limits>

namespace h=btb::herding;

h::RetailEntityRecord32 original_fixture() {
    h::RetailEntityRecord32 animal{};
    animal.entity_id=4;
    animal.type=static_cast<int>(h::EntityType::Rabbit);
    animal.x=200;animal.y=200;
    animal.previous_x=200;animal.previous_y=200;
    animal.x_float=200.0f;animal.y_float=200.0f;
    animal.source_left=0;animal.source_top=0;
    animal.source_right=40;animal.source_bottom=40;
    animal.temporary_target_timer=200;
    animal.movement_speed=0.1f;
    animal.animation_frame=3;
    animal.animation_frame_countdown=33;
    return animal;
}

int main() {
    auto untouched=original_fixture();
    untouched.temporary_target_timer=0;
    const auto bypass=h::original_herding_temporary_target_update(
        untouched);
    assert(bypass);
    assert(!bypass->branch_taken);
    assert(bypass->continue_normal_update);
    assert(bypass->moved.x==200 && bypass->moved.y==200);

    // Original branch computes actor steering origin as 180,220 for
    // a 40x40 cell at 200,200, then moves 3 units in the direction
    // of the provided temporary target. A nearby target must clear
    // the timer and EARLY RETURN instead of running free roaming.
    auto near=original_fixture();
    near.target_x=240;near.target_y=200;
    auto near_step=h::original_herding_temporary_target_update(near);
    assert(near_step);
    assert(near_step->branch_taken);
    assert(near_step->early_return);
    assert(!near_step->continue_normal_update);
    assert(near_step->moved.temporary_target_timer==0);
    assert(near_step->moved.previous_x==200);
    assert(near_step->moved.previous_y==200);
    assert(near_step->moved.movement_speed==3.0f);
    assert(near_step->moved.x_float>200.0f);
    assert(near_step->moved.animation_frame==3);
    assert(near_step->moved.animation_frame_countdown==33);

    // A distant target retains its timer, but it ALSO terminates
    // this animal update via the shared 0x418101 epilogue.
    auto far=original_fixture();
    far.target_x=600;far.target_y=600;
    const auto far_step=h::original_herding_temporary_target_update(far);
    assert(far_step);
    assert(far_step->branch_taken);
    assert(!far_step->early_return);
    assert(!far_step->continue_normal_update);
    assert(far_step->moved.temporary_target_timer==199);
    // 0x416A9D decrements +0x58 ahead of state-zero dispatch.
    // Timer 1 falls to zero and must NOT steer toward stale target.
    auto last=original_fixture();
    last.temporary_target_timer=1;
    last.target_x=900;last.target_y=900;
    const auto last_step=h::original_herding_temporary_target_update(last);
    assert(last_step);
    assert(!last_step->branch_taken);
    assert(last_step->continue_normal_update);
    assert(!last_step->early_return);
    assert(last_step->moved.temporary_target_timer==0);
    assert(last_step->moved.x==last.x && last_step->moved.y==last.y);
    auto penultimate=last;
    penultimate.temporary_target_timer=2;
    const auto penultimate_step=
        h::original_herding_temporary_target_update(penultimate);
    assert(penultimate_step && penultimate_step->branch_taken);
    assert(!penultimate_step->continue_normal_update);
    assert(penultimate_step->moved.temporary_target_timer==1);
    assert(far_step->moved.movement_speed==3.0f);
    assert(far_step->moved.x_float>200.0f);
    assert(far_step->moved.y_float>200.0f);

    // The arrival comparison is strictly less than 120; this helper
    // does not use the normal follower 30-unit threshold or home 10.
    auto exact=original_fixture();
    exact.movement_speed=0.0f;
    exact.target_x=exact.x;
    exact.target_y=exact.y+120;
    const auto edge=h::original_herding_temporary_target_update(exact);
    assert(edge);
    assert(edge->branch_taken);
    assert(edge->moved.y_float>200.0f);
    assert(edge->moved.temporary_target_timer==0); // now within 120

    // 416F8F uses the signed left-right delta: a target at X=200
    // lies RIGHT of the source anchor 180, not left of 220.
    auto horizontal=original_fixture();
    horizontal.target_x=600;horizontal.target_y=220;
    const auto inner=h::original_herding_temporary_target_update(horizontal);
    assert(inner && inner->heading_degrees==90 && inner->moved.movement_active==0);
    const std::vector<h::Vec2i> nav{{0,0},{1000,0},{1000,1000},{0,1000}};
    const auto outer=h::original_herding_nonfollowing_outer_step(horizontal,inner->moved,nav,h::Vec2i{92,324});
    assert(outer && !outer->boundary_recovered);
    assert(std::fabs(outer->animal.x_float-203.9f)<0.001f);
    assert(outer->animal.temporary_target_timer==199);
    assert(outer->animal.movement_speed==3.f && outer->animal.movement_active==0);
    // Deliberately separate the saved integer pose from the live integer
    // and float poses. Source restores the saved pose only for heading,
    // then accumulates movement from the live floats without changing it.
    auto saved=original_fixture();
    saved.previous_x=100;saved.previous_y=120;
    saved.target_x=600;saved.target_y=140;
    const auto restored=h::original_herding_temporary_target_update(saved);
    assert(restored && restored->heading_degrees==90);
    assert(restored->moved.previous_x==100&&restored->moved.previous_y==120);
    assert(std::fabs(restored->moved.x_float-203.f)<0.001f);
    assert(std::fabs(restored->moved.y_float-200.f)<0.001f);
    auto invalid=original_fixture();
    invalid.type=static_cast<int>(h::EntityType::GateLeft);
    assert(!h::original_herding_temporary_target_update(invalid));
    invalid=original_fixture();
    invalid.x_float=std::numeric_limits<float>::infinity();
    assert(!h::original_herding_temporary_target_update(invalid));
}
