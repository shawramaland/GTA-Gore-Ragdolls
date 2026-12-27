#pragma once
#include "WorldBlood.h"

namespace ragdoll {

// Keep the solver independent of the graphics API. Drips add volume to a
// target. A short relaxation spreads each new deposit over several frames.
struct BloodFeed {
    float target=0.f, previous=0.f;
    float volume(std::uint32_t elapsed) const;
    void add(float amount,std::uint32_t elapsed);
};

struct BloodUV {float u,v;};
struct BloodFilm {
    std::uint32_t argb=0;
    float left=1, right=1, below=1, above=1;
    float anchor=.5f, bend=0, shear=0, runBias=0;
    bool mirrorU=false, mirrorV=false;
    // Only the UVs change. Keep the projection on the sampled world triangles.
    BloodUV vertex(unsigned i) const {return sample((i%5)*.25f-.5f,(i/5)*.25f-.5f);}
    BloodUV sample(float x,float y) const {
        float u=.5f+x*(x<0?left:right);
        float v=anchor+y*(y<0?below*(1+runBias*x):above);
        u+=bend*y;
        v+=shear*x;
        return {mirrorU?1-u:u,mirrorV?1-v:v};
    }
};
// A second wet front shares the projected triangles. Its centre is fixed
// in local metres, so later drops add volume without sliding the stain.
struct WetFront {
    BloodFeed feed{};
    float x=0,y=0,cosine=1,sine=0;
    std::uint32_t born=0,touched=0;
    bool active() const {return feed.target>0;}
    void deposit(BloodFeed& main,float dx,float dy,float normalZ,float amount,
                 std::uint32_t now,std::uint32_t last,std::uint32_t seed);
    BloodUV vertex(const BloodFilm& film,unsigned index,float w,float h) const;
};
float poolHeading(const btVector3& normal,float randomAngle);
BloodFilm bloodFilm(BloodDecal kind,const BloodFeed& feed,float halfWidth,float normalZ,
    std::uint32_t seed,bool mirror,std::uint32_t ageMs,std::uint32_t idleMs,
    float opacity,float drySeconds,bool liquid);
} // namespace ragdoll
