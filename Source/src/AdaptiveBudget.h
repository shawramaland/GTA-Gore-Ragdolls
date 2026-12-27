#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace ragdoll {
// A soft budget for plugin work. Hysteresis avoids bouncing quality on a
// single expensive texture upload. Do not change the 120 Hz time step.
struct AdaptiveBudget {
    bool enabled=true, lowProfile=false;
    unsigned targetMs=8;
    bool busy=false;
    unsigned hot=0, cool=0;

    void reset(){ busy=false; hot=cool=0; }
    bool reduced() const {return lowProfile || (enabled && busy);}
    void sample(double ms) {
        if(!enabled || lowProfile) { reset(); return; }
        if(!std::isfinite(ms) || ms<0.)return;
        if(!busy) {
            hot=ms>targetMs ? hot+1 : 0;
            if(hot>=2) {busy=true;cool=hot=0;}
        } else {
            cool=ms<targetMs*.70 ? cool+1 : 0;
            if(cool>=30) reset();
        }
    }
    bool distant(unsigned rank,float distance2,bool protectedBody,std::uint32_t age,
                 float speed2,bool supported) const {
        return reduced() && rank>=2 && distance2>36.f && std::isfinite(distance2) &&
            !protectedBody && age>=1050 && speed2<2.25f && supported;
    }
    unsigned probeLimit() const {return reduced()? 3u : 8u;}
};

// Keep the oldest outstanding vehicle lookups first, regardless of actor
// order. Fresh damage bypasses the queue at the game bridge.
template<class T, unsigned N>
struct OldestProbes {
    struct Entry { T* actor=nullptr; std::uint32_t age=0; };
    std::array<Entry,N> entries{};
    void offer(T& actor,std::uint32_t age) {
        if(age<200u)return;
        Entry next{&actor,age};
        for(auto& entry:entries) if(next.age>entry.age) std::swap(entry,next);
    }
};
}
