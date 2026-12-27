#include "MotionGuard.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <limits>
#undef NDEBUG
#include <cassert>
using namespace ragdoll;
int main() {
    float payload; const std::uint32_t bits=0x7FFF9B01u; std::memcpy(&payload,&bits,4); // from the v0.73 log
    GuardState good; good.position={-1000,200,11.27f}; good.heading=good.goal=1.2f; good.hasHeading=true; good.speed={.02f,.05f,0};
    assert(!guardFaults(good));
    GuardState bad=good; bad.position.x=payload; bad.position.y=-payload; bad.heading=payload; bad.right.x=payload; bad.speed.x=payload;
    auto f=guardFaults(bad);
    assert(f==(GuardPosition|GuardSpeed|GuardHeading|GuardMatrix));
    GuardState none=bad; assert(!guardRepair(none,f,nullptr));
    assert(guardRepair(bad,f,&good) && !guardFaults(bad));
    assert(bad.position.x==good.position.x && bad.position.z==good.position.z && bad.speed.x==0.f && bad.heading==1.2f);
    // Only the heading is wrong: the character stays where he is.
    GuardState turn=good; turn.position={5,6,7}; turn.heading=std::numeric_limits<float>::infinity(); turn.goal=.5f;
    f=guardFaults(turn); assert(f==GuardHeading && guardRepair(turn,f,nullptr) && turn.heading==.5f && turn.position.x==5.f);
    GuardState car; car.speed.z=-std::numeric_limits<float>::infinity(); f=guardFaults(car);
    assert(f==GuardSpeed && guardRepair(car,f,nullptr) && !guardFaults(car));
    // Fast but legal values pass: a falling car, the far corner of the map.
    GuardState fast; fast.speed={2,2,-3}; fast.position={-2399,1999,900}; assert(!guardFaults(fast));
    std::puts("motion guard: OK");
}
