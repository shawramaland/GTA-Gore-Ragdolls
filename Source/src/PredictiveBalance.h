#pragma once

#include "Ragdoll.h"

namespace ragdoll {

struct BalanceRecovery;

struct SupportRegion {
    btVector3 closest{0, 0, 0}, error{0, 0, 0};
    float margin = 0.f; // Positive inside the support polygon.
    bool valid = false;
};

struct PredictiveControl {
    bool enabled = false, observed = false;
    btVector3 centerOffset{0, 0, 0}, shapeVelocity{0, 0, 0};
    btVector3 lastCenter{0, 0, 0}, lastRoot{0, 0, 0};
    btVector3 capturePoint{0, 0, 0}, captureError{0, 0, 0}, weightShift{0, 0, 0};
    btVector3 floorPoint{0, 0, 0}, floorNormal{0, 0, 1};
    float height = 1.f, leftCapacity = 1.f, rightCapacity = 1.f;
    float stanceCapacity = 1.f;
    float unstableTime = 0.f, stableTime = 0.f, urgency = 0.f, observationAge = 0.f;
    bool preferredLeft = false, havePreferredFoot = false, singleSupport = false;
};

btVector3 poseCenterOfMass(const Pose& pose, const PoseTips& tips);
btVector3 capturePoint(const btVector3& center, const btVector3& velocity, float height);
SupportRegion supportRegion(const btVector3& point, const btVector3& left, const btVector3& right,
                            const btVector3& across, bool leftContact, bool rightContact,
                            float leftCapacity = 1.f, float rightCapacity = 1.f);
void enablePredictiveBalance(BalanceRecovery& recovery, const Pose& pose, const PoseTips& tips,
                             const Impact& impact, const btVector3& root,
                             const btVector3& ground, const btVector3& normal);
void observePredictiveBalance(BalanceRecovery& recovery, const Pose& pose, const PoseTips& tips,
                              const btVector3& root, float seconds);
void injureBalanceSupport(BalanceRecovery& recovery, const Impact& impact);
btVector3 advancePredictiveBalance(BalanceRecovery& recovery, const btVector3& root, float age,
                                   float dt, bool nativeGait, bool drivingCatch);

}  // namespace ragdoll
