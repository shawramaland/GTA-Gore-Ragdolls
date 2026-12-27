#pragma once
#include <cmath>
#include <cstdint>
namespace ragdoll {
enum class RiderAction {Discard,Wait,EjectBike,LivingFall,Death};
struct RiderSnapshot {
    std::uint32_t age=0;
    bool sameIdentity=false,blocked=false,player=false,inVehicle=false;
    bool bike=false,sameSeat=false,scriptProtected=false,nativeFalling=false,nativeDead=false,capacity=false;
    float health=0,speedSquared=0;
};
inline RiderAction riderAction(const RiderSnapshot& f) {
    if(f.age>750u || !f.sameIdentity || f.blocked || f.player ||
       !std::isfinite(f.health) || !std::isfinite(f.speedSquared) || f.speedSquared>160.f*160.f)
        return RiderAction::Discard;
    const bool fatal=f.nativeDead || f.health<=0;
    if(!f.capacity)return RiderAction::Wait;
    if(f.inVehicle)return fatal && f.bike && f.sameSeat && !f.scriptProtected ?
        RiderAction::EjectBike : RiderAction::Discard;
    return fatal ? (f.nativeDead ? RiderAction::Death : RiderAction::Wait) :
        f.nativeFalling ? RiderAction::LivingFall : RiderAction::Discard;
}
}
