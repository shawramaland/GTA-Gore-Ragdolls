#pragma once
#include <LinearMath/btVector3.h>
#include <cmath>
namespace ragdoll {
enum class Grip { None, Sidearm, LongGun };

// English 1.0 CPed and CWeapon layout. Only inspect an equipped slot on
// a ped which was already aiming or attacking before the native hit.
inline bool combatState(unsigned state) { return state==16 || state==22; }
inline Grip weaponGrip(bool iii, unsigned type, unsigned ammo) {
    if (!ammo) return Grip::None;
    if (iii) {
        if (type==2 || type==3) return Grip::Sidearm;
        if (type>=4 && type<=7) return Grip::LongGun;
    } else {
        if (type==17 || type==18 || (type>=22 && type<=24)) return Grip::Sidearm;
        if ((type>=19 && type<=21) || (type>=25 && type<=29)) return Grip::LongGun;
    }
    return Grip::None;
}

inline btVector3 shotApproach(const btVector3& before, const btVector3& after, bool preShot) {
    if (!preShot) return after;
    const auto speed2=before.length2();
    if (!(speed2<144.f)) return btVector3(0,0,0);
    // A standing/running seed already has its foot on the floor.
    return btVector3(before.x(),before.y(),0);
}
}
