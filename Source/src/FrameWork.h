#pragma once
#include <cmath>
#include <cstdint>

namespace ragdoll {
inline bool collisionRefreshDue(bool sampled,std::uint32_t age,float movedSquared) {
    return !sampled || age>=400u || (std::isfinite(movedSquared) && movedSquared>=9.f);
}
// Fast bodies get fresh scenery before stationary background refreshes. Among
// equal movement classes, oldest wins so synchronized refreshes spread fairly.
inline bool collisionRefreshBefore(float moved,std::uint32_t age,float otherMoved,std::uint32_t otherAge) {
    const bool urgent=std::isfinite(moved) && moved>=9.f;
    const bool otherUrgent=std::isfinite(otherMoved) && otherMoved>=9.f;
    if(urgent!=otherUrgent)return urgent;
    if(urgent && moved!=otherMoved)return moved>otherMoved;
    return age>otherAge;
}
// One update plus its following scene draws share these allowances. Denied
// jobs stay pending on their original actor; existing effects keep updating.
class FrameWork {
    bool start_=false, collision_=false, gore_=false, wound_=false;
public:
    void beginFrame(){start_=collision_=gore_=wound_=false;}
    bool startRagdoll(){if(start_)return false;start_=true;return true;}
    bool refreshCollision(){if(collision_)return false;collision_=true;return true;}
    bool buildGore(){if(gore_)return false;gore_=true;return true;}
    bool buildWound(){if(wound_)return false;wound_=true;return true;}
    bool collisionAvailable() const{return !collision_;}
};
}
