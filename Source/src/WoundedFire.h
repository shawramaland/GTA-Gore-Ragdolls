#pragma once
#include "Ragdoll.h"
#include <cstdint>

namespace ragdoll {
// Only ordinary, non-scoped firearms with a normal NPC firing path.
inline bool returnFireWeapon(bool iii, unsigned kind) {
    return iii ? kind >= 2 && kind <= 6 : kind >= 17 && kind <= 27;
}

struct EquippedGun {
    unsigned slot=0, kind=0, state=0, clip=0, total=0;
    std::uint32_t readyAt=0;
};

struct WoundedFire {
    int playerHandle=-1;
    EquippedGun initial{};
    std::uint32_t trackingSince=0, lastSeen=0, lastProbe=0;
    bool tracking=false;

    bool active() const { return playerHandle >= 0; }
    void cancel() { playerHandle=-1; tracking=false; }
    // Never queue a second shot after a weapon change, reload or shot by
    // the native AI. Weapon readiness and ammunition remain game-owned.
    bool unchanged(const EquippedGun& now) const {
        return now.slot==initial.slot && now.kind==initial.kind && now.total==initial.total &&
            now.clip==initial.clip && now.readyAt==initial.readyAt && now.total && now.clip && now.state<=1;
    }
    bool align(std::uint32_t now, std::uint32_t age, const EquippedGun& gun, bool aimed) {
        if (!active()) return false;
        if (!unchanged(gun) || age>2700u) { cancel(); return false; }
        if (!aimed || age<310u || gun.state!=0 || (gun.readyAt && static_cast<std::int32_t>(now-gun.readyAt)<0)) {
            tracking=false; return false;
        }
        if (!tracking || now-lastSeen>110u) { tracking=true; trackingSince=now; }
        lastSeen=now;
        if (now-trackingSince<75u || (lastProbe && now-lastProbe<120u)) return false;
        lastProbe=now;
        return true;
    }
};

inline bool returnFireAligned(const FallFeedback& f, Grip grip, const btVector3& shoulder,
                              const btVector3& hand, const btVector3& destination,
                              const btVector3& originalAim) {
    if (grip==Grip::None || f.standing || f.overVoid || f.wentOver ||
        f.control[1].action!=ArmAction::Aim || f.control[1].effort<.20f ||
        (grip==Grip::LongGun && f.control[0].action!=ArmAction::SupportGrip)) return false;
    if (f.behaviour==Behaviour::Stagger) {
        if (f.balance<.23f || !(f.velocity.length2()<2.5f*2.5f)) return false;
    } else if (f.behaviour!=Behaviour::OnGround || !(f.velocity.length2()<.8f*.8f)) return false;
    const auto extension=hand-shoulder, line=destination-hand;
    const float dist2=line.length2(), reach2=extension.length2();
    if (!(dist2>1.6f*1.6f && dist2<25.f*25.f && reach2>.17f*.17f && reach2<.86f*.86f &&
          originalAim.length2()>.01f && originalAim.length2()<4.f)) return false;
    const auto direction=line.normalized();
    return originalAim.normalized().dot(direction)>.86f && extension.normalized().dot(direction)>.79f;
}
}
