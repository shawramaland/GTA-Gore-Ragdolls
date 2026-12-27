#pragma once
#include "Ragdoll.h"

namespace ragdoll {
using CutMask = std::uint16_t;
constexpr std::array<Part,5> severRoots{Head,LeftUpperArm,RightUpperArm,LeftThigh,RightThigh};
constexpr std::array<Part,PartCount> boneParents{
    Hips,Hips,Chest,Chest,LeftUpperArm,Chest,RightUpperArm,Hips,LeftThigh,Hips,RightThigh};
constexpr CutMask cutBit(Part p) { return static_cast<CutMask>(1u<<p); }
constexpr CutMask allowedCuts = cutBit(Head)|cutBit(LeftUpperArm)|cutBit(RightUpperArm)|cutBit(LeftThigh)|cutBit(RightThigh);
Part severRoot(Part part);
int goreIsland(Part part, CutMask cuts);
CutMask chooseCuts(Part wound, bool fatal, bool heavy, bool explosive, float strength, std::uint32_t seed);
struct GoreWeapon { bool heavy=false,explosive=false; };
GoreWeapon goreWeapon(bool gtaIII,unsigned weapon);
bool validGoreInverse(const std::array<float,12>& matrix);
struct BloodDroplet { float size=0; btVector3 velocity{0,0,0},offset{0,0,0}; unsigned lifetime=0; std::array<unsigned char,4> color{100,8,14,220}; };
BloodDroplet bloodDroplet(std::uint32_t seed,unsigned index,btVector3 direction,bool drip,float scale=1.f);
// -1 marks a vertex influenced by different disconnected components. Such a
// vertex/face is omitted, rather than stretching skin between the fragments.
int vertexIsland(const std::array<std::uint8_t,4>& indices, const std::array<float,4>& weights,
                 const Part* boneParts, int bones, CutMask cuts);
bool keepGoreTriangle(const std::array<std::uint16_t,3>& triangle, const std::vector<int>& islands);

// One time slot per body across cuts and gunshot wounds. Never queue missed
// drops for a later frame. Immediate impacts bypass this limiter entirely.
struct BleedLimiter {
    std::uint32_t last=0;
    bool started=false;
    bool admit(std::uint32_t now,unsigned percent) {
        if(!percent || (started && now-last < 20000u/percent))return false;
        last=now;
        started=true;
        return true;
    }
};

struct GoreBloodClock {
    float age=0.f, accumulator=0.f;
    unsigned advance(float seconds, unsigned wounds, float lifetime, unsigned maximum=8, float rateScale=1.f);
};
} // namespace ragdoll
