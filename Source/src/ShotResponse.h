#pragma once
#include "Ragdoll.h"

namespace ragdoll {
struct BalanceRecovery;

// Damped, persistent response state. Angles are world-space rotation vectors;
// rendering reads them without advancing time (a ped may render twice/frame).
struct ShotResponse {
    bool enabled = false;
    btVector3 direction{0,1,0}, forward{0,1,0}, across{1,0,0};
    btVector3 pelvis{0,0,0}, pelvisRate{0,0,0};
    btVector3 chest{0,0,0}, chestRate{0,0,0};
    btVector3 head{0,0,0}, headRate{0,0,0};
    float pain = 0.f, fatigue = 0.f, support = 1.f, reserve = 1.f;
    float dip = 0.f, dipRate = 0.f, collapse = 0.f, sinceHit = 0.f;
    float woundSide = 0.f;
    std::array<float,2> armStrength{{1.f,1.f}};
    Part wound = Chest;
};

void beginShotResponse(BalanceRecovery&, const Impact&);
void addShotResponse(BalanceRecovery&, const Impact&);
void advanceShotResponse(BalanceRecovery&, float dt);
void carryReactionControl(Impact&, const BalanceRecovery&);
btQuaternion responseRotation(const btVector3& rotation);
}
