#pragma once
#include "PlayerDeath.h"
#include <cmath>

namespace ragdoll {
// Script-owned roots must never follow the simulation. Release the visual
// override when a script moves/reuses the actor, or physics drifts too far.
struct MissionCorpseGuard {
    std::uint32_t startedAt=0;
    btVector3 nativeRoot{0,0,0};
};
inline bool keepMissionCorpsePose(MissionCorpseGuard& guard,const PlayerDeathSnapshot& s) {
    const auto finite=[](const btVector3& p) {
        return std::isfinite(p.x()) && std::isfinite(p.y()) && std::isfinite(p.z());
    };
    if(!s.sameIdentity || (s.phase!=PlayerPhase::Dead && s.phase!=PlayerPhase::Dying) || s.inVehicle || s.cutscene ||
       !std::isfinite(s.health) || s.health>0 || s.now<guard.startedAt ||
       !finite(s.nativeRoot) || !finite(guard.nativeRoot) ||
       (s.nativeRoot-guard.nativeRoot).length2()>.25f)return false;
    if(s.body) {
        for(const auto& bone:*s.body) {
            if(!finite(bone.getOrigin()))return false;
            for(unsigned row=0;row<3;++row)if(!finite(bone.getBasis().getRow(row)))return false;
            const float determinant=bone.getBasis().determinant();
            if(!(determinant>.25f && determinant<4.f) ||
               (bone.getOrigin()-(*s.body)[Hips].getOrigin()).length2()>9.f)return false;
        }
        const auto centre=(*s.body)[Hips].getOrigin().lerp((*s.body)[Chest].getOrigin(),.4f);
        if((centre-s.nativeRoot).length2()>64.f)return false;
    }
    // Native dying motion may advance the root a little every frame. Observe
    // it without writing it; an abrupt script teleport still yields the pose.
    if(s.phase==PlayerPhase::Dying) guard.nativeRoot=s.nativeRoot;
    return true;
}
} // namespace ragdoll
