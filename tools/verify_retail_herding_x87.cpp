// GNU/Clang x86-64 diagnostic: replay the recovered arithmetic of
// PE32 00415D70 (heading), 00416C45 and 00416DCE (steering).
// Original image SHA256 c6e35972af53e972382f095ac3eaf13e00efbe1573a0fbfeccd39c2eff388b05.
// This tests arithmetic only, not execution of the retail PE or its ABI.
#include "btb/herding_source_heading.hpp"
#include "btb/herding_source_steering.hpp"

#include <array>
#include <bit>
#include <cstdint>
#include <iostream>

#if !defined(__x86_64__) || (!defined(__GNUC__) && !defined(__clang__))
#error This diagnostic requires GNU-style x87 assembly on x86-64
#endif

namespace {
namespace h=btb::herding;
constexpr float degrees=std::bit_cast<float>(0x42652E14u);
constexpr float radians=std::bit_cast<float>(0x3C8EFAB5u);
constexpr float zero_ratio=std::bit_cast<float>(0x461C3C00u);

int original_heading(int dx,int dy) {
    const int ax=dx<0?-dx:dx,ay=dy<0?-dy:dy;
    long double ratio{};
    if(ax==0)ratio=zero_ratio;
    else {
        asm volatile("fildl %[ay]\n\t"
                     "fidivl %[ax]\n\t"
                     "fstpt %[ratio]"
                     : [ratio]"=m"(ratio) : [ay]"m"(ay),[ax]"m"(ax) : "st");
    }
    long double base{};
    asm volatile("fldt %[ratio]\n\t"
                 "fld1\n\t"
                 "fpatan\n\t"
                 "fmuls %[degrees]\n\t"
                 "fstpt %[base]"
                 : [base]"=m"(base) : [ratio]"m"(ratio),[degrees]"m"(degrees)
                 : "st","st(1)");
    // Same signed quadrant operations and toward-zero conversion as
    // the recovered 00415D70/004304D0, on bounded retail coordinates.
    const long double result=dx<0?(dy<0?base+90.L:90.L-base):
                                   (dy<0?270.L-base:270.L+base);
    return static_cast<int>(result);
}

struct Position {float x,y;};
Position original_steering(float x,float y,int heading,float speed) {
    Position out{};
    asm volatile("fildl %[angle]\n\t"
                 "fmuls %[radians]\n\t"
                 "fld %%st(0)\n\t"
                 "fsin\n\t"
                 "fmuls %[speed]\n\t"
                 "fadds %[x]\n\t"
                 "fstps %[out_x]\n\t"
                 "fcos\n\t"
                 "fmuls %[speed]\n\t"
                 "fchs\n\t"
                 "fadds %[y]\n\t"
                 "fstps %[out_y]"
                 : [out_x]"=m"(out.x),[out_y]"=m"(out.y)
                 : [angle]"m"(heading),[radians]"m"(radians),
                   [speed]"m"(speed),[x]"m"(x),[y]"m"(y)
                 : "st","st(1)");
    return out;
}
bool same(float a,float b) {
    return std::bit_cast<std::uint32_t>(a)==std::bit_cast<std::uint32_t>(b);
}
}

int main() {
    // Full integer delta rectangle covering the retail 1280x880 world.
    std::uint64_t headings=0,heading_failures=0;
    for(int dx=-1280;dx<=1280;++dx)for(int dy=-880;dy<=880;++dy) {
        const auto expected=original_heading(dx,dy);
        const auto actual=h::original_herding_integer_heading(dx,dy,0,0);
        ++headings;
        if(!actual||*actual!=expected) {
            if(heading_failures++<8)
                std::cerr<<"heading dx="<<dx<<" dy="<<dy<<" expected="<<expected
                         <<" actual="<<actual.value_or(-1)<<'\n';
        }
    }
    // All source headings, representative float accumulators and
    // original speed boundaries including follower escape at 3 units.
    constexpr std::array<float,13> coordinates{
        -10.f,-0.5f,0.f,0.125f,0.999f,1.f,40.25f,100.f,
        200.75f,500.f,766.5f,879.999f,1279.75f};
    constexpr std::array<float,9> speeds{0.f,0.01f,0.1f,0.15f,0.3f,0.4f,0.79f,0.8f,3.f};
    std::uint64_t steering=0,steering_failures=0;
    for(int angle=0;angle<360;++angle)
        for(float x:coordinates)for(float y:coordinates)for(float speed:speeds) {
            const auto expected=original_steering(x,y,angle,speed);
            const auto actual=h::original_herding_steering_step(x,y,angle,speed,true);
            ++steering;
            const auto face=((angle+22)/45)%8;
            const auto next=speed<0.8f?speed+0.01f:speed;
            if(!actual||!same(expected.x,actual->x)||!same(expected.y,actual->y)||
               actual->rounded_x!=static_cast<int>(expected.x)||
               actual->rounded_y!=static_cast<int>(expected.y)||
               actual->facing_index!=face||!same(actual->next_speed,next)) {
                if(steering_failures++<8)
                    std::cerr<<"steering angle="<<angle<<" x="<<x<<" y="<<y
                             <<" speed="<<speed<<" expected bits="
                             <<std::bit_cast<std::uint32_t>(expected.x)<<','
                             <<std::bit_cast<std::uint32_t>(expected.y)
                             <<" actual bits="<<(actual?std::bit_cast<std::uint32_t>(actual->x):0)
                             <<','<<(actual?std::bit_cast<std::uint32_t>(actual->y):0)<<'\n';
            }
        }
    std::cout<<"Herding headings "<<headings<<", mismatches "<<heading_failures
             <<"; steering "<<steering<<", mismatches "<<steering_failures<<'\n';
    return heading_failures||steering_failures?1:0;
}
