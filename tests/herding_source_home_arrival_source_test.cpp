#include "btb/herding_source_home_arrival.hpp"
#include "btb/herding_source_delivered_animation.hpp"

#include <cassert>
#include <cstdint>
#include <limits>

namespace h=btb::herding;

static_assert(h::original_herding_within_home_radius(
    {0,0},{0,0}));
static_assert(h::original_herding_within_home_radius(
    {6,7},{0,0})); // sqrt(85)<10
static_assert(!h::original_herding_within_home_radius(
    {6,8},{0,0})); // sqrt(100)==10 is NOT arrival
static_assert(!h::original_herding_within_home_radius(
    {10,0},{0,0}));
static_assert(h::original_herding_within_home_radius(
    {-9,0},{0,0}));
static_assert(!h::original_herding_within_home_radius(
    {-10,0},{0,0}));

// Recovered 00416A30 state 99 checks only the incremented upper limit.
// Exhaustively check incoming approach and home frames for all species.
constexpr bool delivered_animation_matches_retail() {
    constexpr h::EntityType types[]{h::EntityType::Sheep,h::EntityType::Rabbit,h::EntityType::Duck};
    constexpr int upper[]{6,10,12},wrap[]{3,7,9};
    for(int species=0;species<3;++species) {
        for(int frame=0;frame<=upper[species]+1;++frame) {
            for(int timer=0;timer<=10;++timer) {
                h::RetailEntityRecord32 animal{};
                animal.type=static_cast<int>(types[species]);
                animal.behavior_state=99;
                animal.animation_frame=frame;
                animal.animation_frame_countdown=timer;
                animal.direction=1;
                auto next=h::original_herding_delivered_animal_animation(animal);
                const int expected=timer>5?frame:(frame+1>=upper[species]?wrap[species]:frame+1);
                if(!next||next->updated.animation_frame!=expected||
                   next->updated.animation_frame_countdown!=(timer>5?timer-5:150)||
                   next->updated.direction!=4||next->advanced_frame!=(timer<=5))return false;
            }
        }
    }
    return true;
}
static_assert(delivered_animation_matches_retail());

int main() {
    for (const auto type : {
        h::EntityType::Sheep,h::EntityType::Rabbit,
        h::EntityType::Duck}) {
        h::RetailEntityRecord32 animal{};
        animal.type=static_cast<int>(type);
        animal.behavior_state=10;
        const auto entrance=h::home_entrance_target(type);
        assert(entrance.x>=0);
        const auto entrance_origin=
            h::original_herding_home_entity_origin_for_target(
                type,entrance);
        assert(entrance_origin);
        animal.x=entrance_origin->x;animal.y=entrance_origin->y;
        assert(h::original_herding_home_arrival(animal));

        animal.x=entrance_origin->x+6;
        animal.y=entrance_origin->y+8;
        assert(!h::original_herding_home_arrival(animal));
        animal.x=entrance_origin->x+6;
        animal.y=entrance_origin->y+7;
        assert(h::original_herding_home_arrival(animal));

        for (int i=0;i<5;++i) {
            animal.behavior_state=20+i;
            const auto final_target=h::home_entry_target(
                type,animal.behavior_state);
            assert(final_target);
            const auto final_origin=
                h::original_herding_home_entity_origin_for_target(
                    type,*final_target);
            assert(final_origin);
            animal.x=final_origin->x;
            animal.y=final_origin->y;
            assert(h::original_herding_home_arrival(animal));
            // The raw target values are actor-space, not the sprite
            // origin. They must NOT accidentally count as delivery.
            animal.x=final_target->x;
            animal.y=final_target->y;
            assert(!h::original_herding_home_arrival(animal));
        }
        animal.behavior_state=99;
        assert(!h::original_herding_home_arrival(animal));
    }
    assert(!h::original_herding_within_home_radius(
        {std::numeric_limits<std::int32_t>::max(),
         std::numeric_limits<std::int32_t>::max()},
        {std::numeric_limits<std::int32_t>::min(),
         std::numeric_limits<std::int32_t>::min()}));
}
