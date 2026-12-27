#pragma once
#include "PlayerDeath.h"
#include <optional>

namespace ragdoll {
enum class StuntVehicle { None,Car,Bike,Other };
enum class PlayerStunt { None,HighFall,CarCrash,BikeCrash,NativeBailout };
struct PlayerStuntTuning {
    bool highFalls=true,carCrashes=true,bikeCrashes=true;
    float fallHeight=4.f,carSpeed=90.f/3.6f,bikeSpeed=35.f/3.6f,crashDelta=30.f/3.6f;
    float carCrashDelta=50.f/3.6f,carLossRatio=.55f;
};
struct PlayerStuntFrame {
    std::uint32_t now=0;
    std::uintptr_t player=0,vehicle=0;
    bool valid=false,blocked=false,inVehicle=false,driver=false;
    bool standing=false,falling=false,canFall=false,alreadyActive=false;
    bool floorKnown=false,collision=false;
    float clearance=0,health=0;
    StuntVehicle kind=StuntVehicle::None;
    btVector3 position{0,0,0},velocity{0,0,0},vehicleVelocity{0,0,0};
};
enum class CarCrashDecision { None,TooSlow,InsufficientLoss,Eject };
struct PlayerStuntEvent {
    PlayerStunt kind=PlayerStunt::None;
    btVector3 velocity{0,0,0};
    float strength=0;
    CarCrashDecision carDecision=CarCrashDecision::None;
    float speedBefore=0,speedAfter=0;
};
class PlayerStuntDetector {
public:
    PlayerStuntEvent update(const PlayerStuntFrame& frame,const PlayerStuntTuning& tuning);
    void reset();
private:
    PlayerStuntFrame previous_;
    bool sampled_=false,falling_=false,hasEvent_=false,airborne_=false;
    float highestZ_=0;
    std::uint32_t fallingAt_=0,lastEvent_=0,airborneAt_=0;
};
struct PlayerStuntGuard { std::uint32_t startedAt=0;btVector3 lastNativeRoot{0,0,0}; };
enum class StuntHandover { Continue,Death,Native };
StuntHandover inspectPlayerStunt(PlayerStuntGuard& guard,const PlayerDeathSnapshot& snapshot);
bool playerStuntCanRecover(std::uint32_t now,std::uint32_t startedAt,std::uint32_t groundedAt,bool standing,bool ready,std::uint32_t restedMs=0);
struct PlayerRootMotion {
    btVector3 position{0,0,0},velocity{0,0,0};
    bool floorClamped=false;
};
// The physical body owns travel. The native collision/camera root follows it,
// keeping its normal foot clearance so a prone pose cannot sink the proxy.
std::optional<PlayerRootMotion> playerRootMotion(const Pose& pose,const btVector3& anchor,
    const btVector3& currentRoot,const btVector3& velocity,const std::optional<btVector3>& floor,
    float nativeFootOffset,bool nativeStanding);
const char* playerStuntName(PlayerStunt kind);
}
