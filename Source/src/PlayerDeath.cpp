#include "PlayerDeath.h"
#include <cmath>
namespace ragdoll {
namespace {
bool finite(const btVector3& point){return std::isfinite(point.x()) && std::isfinite(point.y()) && std::isfinite(point.z());}
}
bool mayStartPlayerDeath(const PlayerDeathSnapshot& s) {
    return s.sameIdentity && !s.inVehicle && !s.cutscene && s.phase==PlayerPhase::Dying &&
        std::isfinite(s.health) && s.health<=0 && finite(s.nativeRoot);
}
PlayerHandover inspectPlayerDeath(PlayerDeathGuard& guard,const PlayerDeathSnapshot& s) {
    if(!s.sameIdentity)return PlayerHandover::IdentityChanged;
    if(s.phase!=PlayerPhase::Dying)return PlayerHandover::NativeDeath;
    if(!std::isfinite(s.health))return PlayerHandover::InvalidPose;
    if(s.health>0)return PlayerHandover::HealthRestored;
    if(s.inVehicle)return PlayerHandover::Vehicle;
    if(s.cutscene)return PlayerHandover::Cutscene;
    if(!finite(s.nativeRoot) || !finite(guard.lastNativeRoot))return PlayerHandover::InvalidPose;
    if((s.nativeRoot-guard.lastNativeRoot).length2()>36.f)return PlayerHandover::RootJump;
    if(s.now-guard.startedAt>6000u)return PlayerHandover::Timeout;
    if(s.body) {
        for(const auto& bone:*s.body) {
            if(!finite(bone.getOrigin()))return PlayerHandover::InvalidPose;
            for(unsigned row=0;row<3;++row)if(!finite(bone.getBasis().getRow(row)))return PlayerHandover::InvalidPose;
            if((bone.getOrigin()-(*s.body)[Hips].getOrigin()).length2()>9.f)return PlayerHandover::InvalidPose;
            const float determinant=bone.getBasis().determinant();
            if(!(determinant>.25f && determinant<4.f))return PlayerHandover::InvalidPose;
        }
        const auto centre=(*s.body)[Hips].getOrigin().lerp((*s.body)[Chest].getOrigin(),.4f);
        if((centre-s.nativeRoot).length2()>9.f)return PlayerHandover::BodyDrift;
    }
    guard.lastNativeRoot=s.nativeRoot;
    return PlayerHandover::None;
}
const char* playerHandoverName(PlayerHandover reason) {
    switch(reason) {
    case PlayerHandover::None:return "dying-phase physics";
    case PlayerHandover::IdentityChanged:return "player/model identity changed";
    case PlayerHandover::NativeDeath:return "native death, recovery or respawn state";
    case PlayerHandover::HealthRestored:return "health restored";
    case PlayerHandover::Vehicle:return "vehicle transition";
    case PlayerHandover::Cutscene:return "cutscene transition";
    case PlayerHandover::RootJump:return "native teleport or respawn displacement";
    case PlayerHandover::BodyDrift:return "body left the native camera target";
    case PlayerHandover::InvalidPose:return "invalid player pose";
    case PlayerHandover::Timeout:return "dying phase exceeded six seconds";
    }
    return "unknown transition";
}
}
