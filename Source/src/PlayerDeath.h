#pragma once
#include "Ragdoll.h"

namespace ragdoll {
enum class PlayerPhase { Alive,Dying,Dead,Other };
enum class PlayerHandover { None,IdentityChanged,NativeDeath,HealthRestored,Vehicle,Cutscene,RootJump,BodyDrift,InvalidPose,Timeout };
struct PlayerDeathGuard {
    std::uint32_t startedAt=0;
    btVector3 lastNativeRoot{0,0,0};
};
struct PlayerDeathSnapshot {
    bool sameIdentity=true,inVehicle=false,cutscene=false;
    PlayerPhase phase=PlayerPhase::Dying;
    float health=0;
    btVector3 nativeRoot{0,0,0};
    const Pose* body=nullptr;
    std::uint32_t now=0;
};
bool mayStartPlayerDeath(const PlayerDeathSnapshot& snapshot);
PlayerHandover inspectPlayerDeath(PlayerDeathGuard& guard,const PlayerDeathSnapshot& snapshot);
const char* playerHandoverName(PlayerHandover reason);
}
