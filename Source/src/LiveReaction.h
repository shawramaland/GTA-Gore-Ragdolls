#pragma once

#include "Ragdoll.h"
#include "PredictiveBalance.h"
#include "ShotResponse.h"

namespace ragdoll {

struct ShoulderContact {
    bool armed = true;
    float quietTime = .16f;
};

float shoulderPushStrength(float approachSpeed, bool sprinting);
// Returns eligibility; the caller disarms the contact after accepting the push.
bool updateShoulderContact(ShoulderContact& contact, bool pressing, float seconds);

struct AnimationBlend {
    float amount, delta;
};
static_assert(sizeof(AnimationBlend) == 8);

AnimationBlend controlledHitBlend(const char* name, AnimationBlend blend);

struct RecoveryStep {
    btVector3 from{0, 0, 0}, to{0, 0, 0};
    float elapsed = 0.f;
    float duration = 0.f;
    float lift = 0.f;
    bool left = false;

    bool active() const { return duration > 0.f; }
};

struct BalanceRecovery {
    btVector3 left{0, 0, 0}, right{0, 0, 0};
    btVector3 across{1, 0, 0};
    btVector3 momentum{0, 0, 0}, nativeVelocity{0, 0, 0};
    btVector3 hipOffset{0, 0, 0}, lastRoot{0, 0, 0};
    float ground = 0.f;
    float ankleHeight = .10f;
    float landingAge = 1.f;
    float gaitBlend = 0.f;
    float failureSpeed = 1.45f;
    float strain = 0.f;
    float sincePush = 0.f;
    float blockedAge = 0.f;
    float runLock = 0.f;
    unsigned steps = 0;
    unsigned landedSteps = 0;
    unsigned stepsSincePush = 0;
    bool stopped = false;
    bool returningToGait = false;
    bool fallRequested = false;
    bool catchBlocked = false;
    bool shotCollapse = false;
    RecoveryStep swing;
    PredictiveControl predictive;
    ShotResponse shot;
};

// Safety deadline only; the support controller normally initiates the fall.
constexpr float shotStaggerLimit = 1.60f;
float liveReactionDuration(ImpactKind kind, const BalanceRecovery* recovery = nullptr);
void beginBalance(BalanceRecovery& recovery, const Pose& pose, const PoseTips& tips, const Impact& impact,
                  const btVector3& root, const btVector3& ground, const btVector3& normal);
void beginShotStagger(BalanceRecovery& recovery, const Pose& pose, const PoseTips& tips,
                      const Impact& impact, const btVector3& root, const btVector3& ground,
                      const btVector3& normal);
void addBalancePush(BalanceRecovery& recovery, const Impact& impact);
void blockBalanceCatch(BalanceRecovery& recovery);
btVector3 advanceBalance(BalanceRecovery& recovery, const btVector3& root, float age, float dt,
                        bool nativeGait = false);
void stopBalance(BalanceRecovery& recovery);
Pose blendGetUpPose(const Pose& fallen, const Pose& native, float seconds);
Pose blendJointRecovery(const Pose& fallen, const Pose& native, float seconds);
// Render-only scripted hit response: native AI/root stay untouched.
// Idle legs absorb the hit; active native locomotion keeps its own gait.
Pose missionHitPose(const Pose& native, const PoseTips& tips, const Impact& impact,
                    float seconds, bool rightHandOccupied=false, bool nativeMoving=false);
bool settleGroundedLegs(Pose& pose, PoseTips& tips, const btVector3& ground, const btVector3& normal);
Pose liveReactionPose(const Pose& pose, const PoseTips& tips, const Impact& impact,
                      float seconds, bool rightHandOccupied = false, const BalanceRecovery* recovery = nullptr);

}  // namespace ragdoll
