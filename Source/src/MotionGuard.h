#pragma once
// v0.74: spot a game character or vehicle whose numbers have stopped being
// numbers, and say what to put back. No game memory is touched in here.
#include <cmath>
#include <cstdint>
namespace ragdoll {
struct GuardVec { float x=0,y=0,z=0; };
inline bool sane(float v,float limit) { return std::isfinite(v) && std::fabs(v)<limit; }
inline bool sane(const GuardVec& v,float limit) { return sane(v.x,limit) && sane(v.y,limit) && sane(v.z,limit); }
struct GuardState {
    GuardVec right{1,0,0},forward{0,1,0},up{0,0,1},position{},speed{};
    float heading=0,goal=0;
    bool hasHeading=false;
};
enum GuardFault : unsigned { GuardPosition=1, GuardSpeed=2, GuardHeading=4, GuardMatrix=8 };
constexpr float guardWorld=20000.f, guardSpeed=100.f, guardAngle=1000.f;
inline unsigned guardFaults(const GuardState& s) {
    unsigned f=0;
    if(!sane(s.position,guardWorld)) f|=GuardPosition;
    if(!sane(s.speed,guardSpeed)) f|=GuardSpeed;
    if(!sane(s.right,50.f) || !sane(s.forward,50.f) || !sane(s.up,50.f)) f|=GuardMatrix;
    if(s.hasHeading && (!sane(s.heading,guardAngle) || !sane(s.goal,guardAngle))) f|=GuardHeading;
    return f;
}
// `last` is the newest state that passed, or null for something never seen
// healthy. Returns false when there is no safe position to go back to.
inline bool guardRepair(GuardState& s,unsigned faults,const GuardState* last) {
    if((faults&GuardPosition) && !last) return false;
    if(faults&GuardPosition) s.position=last->position;
    if(faults&(GuardSpeed|GuardPosition)) s.speed={};
    if(s.hasHeading && (faults&GuardHeading)) {
        float safe=last && last->hasHeading?last->heading:0.f;
        if(sane(s.heading,guardAngle)) safe=s.heading;
        else if(sane(s.goal,guardAngle)) safe=s.goal;
        s.heading=s.goal=safe;
    }
    if(faults&GuardMatrix) {
        const float a=s.hasHeading?s.heading:0.f;
        if(!s.hasHeading && last) { s.right=last->right; s.forward=last->forward; s.up=last->up; }
        else { s.right={std::cos(a),std::sin(a),0}; s.forward={-std::sin(a),std::cos(a),0}; s.up={0,0,1}; }
    }
    return true;
}
}
