#include "LiveReaction.h"
#include "RecoveryTiming.h"

#include <algorithm>
#include <cmath>
#include <cctype>
#include <cstring>

namespace ragdoll {
namespace {

const btVector3 up(0, 0, 1);

float shotInterruption(const Impact& impact) {
    if (impact.kind != ImpactKind::Gunshot) return 0.f;
    const bool leg = impact.wound == LeftThigh || impact.wound == RightThigh ||
                     impact.wound == LeftCalf || impact.wound == RightCalf;
    return impact.buckshot ? .90f + .20f * impact.strength :
           leg ? .85f + .25f * impact.strength : .50f + .30f * impact.strength;
}

float recoverySpeed(const Impact& impact) {
    const float power = std::clamp(impact.strength, 0.f, 1.f);
    return impact.buckshot ? .95f + 2.f * power :
           impact.kind == ImpactKind::Shove ? .45f + 1.95f * power : .65f + 1.70f * power;
}

btVector3 unit(const btVector3& value, const btVector3& fallback) {
    const auto length = value.length2();
    return length > 1e-5f && length < 1e5f ? value / btSqrt(length) : fallback;
}

float ease(float x) {
    x = std::clamp(x, 0.f, 1.f);
    return x * x * (3.f - 2.f * x);
}

btVector3 planar(btVector3 vector) {
    vector.setZ(0.f);
    return vector;
}

btVector3 limited(const btVector3& vector, float maximum) {
    return vector.length2() > maximum * maximum ? vector.normalized() * maximum : vector;
}

btVector3 swingAnkle(const RecoveryStep& step) {
    const float phase = ease(step.elapsed / step.duration);
    return step.from.lerp(step.to, phase) + up * (4.f * phase * (1.f - phase) * step.lift);
}

void aimLimb(Pose& pose, Part upper, Part lower, const btVector3& tip,
             const btVector3& start, const btVector3& goal, const btVector3& preferredBend,
             float effort, bool stableBend = false) {
    const auto shoulder = pose[upper].getOrigin();
    const auto elbow = pose[lower].getOrigin();
    const auto upperAxis = elbow - shoulder;
    const auto lowerAxis = tip - elbow;
    const float first = upperAxis.length();
    const float second = lowerAxis.length();
    if (!(first > .08f && first < .8f && second > .08f && second < .8f)) return;

    const auto target = goal - start;
    const auto line = unit(target, unit(tip - shoulder, -up));
    const float reach = std::clamp(target.length(), std::abs(first - second) + .015f, first + second - .008f);
    const float along = (first * first - second * second + reach * reach) / (2.f * reach);
    const float height = btSqrt(std::max(0.f, first * first - along * along));
    const auto bend = preferredBend - line * preferredBend.dot(line);
    const auto oldBend = upperAxis - line * upperAxis.dot(line);
    btVector3 side, other;
    btPlaneSpace1(line, side, other);
    const auto naturalBend = unit(oldBend, side);
    const auto preferred = unit(bend, naturalBend);
    const auto controlledBend = stableBend ? preferred :
        unit(naturalBend.lerp(preferred, effort), naturalBend);
    const auto newElbow = start + line * along + controlledBend * height;
    const auto newTip = start + line * reach;
    auto upperTurn = shortestArcQuat(upperAxis / first, (newElbow - start).normalized());
    auto lowerTurn = shortestArcQuat(lowerAxis / second, (newTip - newElbow).normalized());
    if (stableBend) {
        const auto neutral = btQuaternion::getIdentity();
        upperTurn = neutral.slerp(upperTurn, effort);
        lowerTurn = neutral.slerp(lowerTurn, effort);
    }
    pose[upper] = btTransform(upperTurn * pose[upper].getRotation(), start);
    pose[lower] = btTransform(lowerTurn * pose[lower].getRotation(), start + quatRotate(upperTurn, upperAxis));
}

void aimGroundLeg(Pose& pose, Part thigh, const btVector3& foot, const btVector3& hip,
                  const btVector3& goal, const btVector3& knee, const btVector3& normal, float effort = 1.f) {
    const auto calf = static_cast<Part>(thigh + 1);
    const auto kneeOrigin = pose[calf].getOrigin();
    const float length = (kneeOrigin - pose[thigh].getOrigin()).length() + (foot - kneeOrigin).length() - .009f;
    const auto reach = goal - hip;
    const float height = reach.dot(normal);
    auto sideways = reach - normal * height;
    const float limit = std::max(0.f, length * length - height * height);
    if (sideways.length2() > limit) sideways = sideways.normalized() * btSqrt(limit);
    // Slide the foot toward the hips if the step is too long to reach the floor.
    aimLimb(pose, thigh, calf, foot, hip, hip + sideways + normal * height, knee, effort, true);
}

}  // namespace

AnimationBlend controlledHitBlend(const char* name, AnimationBlend blend) {
    char lower[25]{};
    for (unsigned i = 0; i < 24 && name[i]; ++i) {
        lower[i] = static_cast<char>(std::tolower(static_cast<unsigned char>(name[i])));
    }
    constexpr const char* reactions[]{
        "shot_partial", "shot_leftp", "shot_rightp", "hit_front", "hit_l", "hit_back", "hit_r",
        "hit_bodyblow", "hit_chest", "hit_head", "hit_walk", "hit_wall", "hit_behind"
    };
    const bool reaction = std::any_of(std::begin(reactions), std::end(reactions),
                                     [&](const char* expected) { return std::strcmp(lower, expected) == 0; });
    if (!reaction) return blend;
    return {std::min(blend.amount, .035f), std::min(blend.delta, 0.f)};
}

float shoulderPushStrength(float approachSpeed, bool sprinting) {
    return std::clamp(approachSpeed * 7.5f - .05f, .18f, sprinting ? 1.f : .70f);
}

bool updateShoulderContact(ShoulderContact& contact, bool pressing, float seconds) {
    contact.quietTime = pressing ? 0.f : contact.quietTime + std::max(0.f, seconds);
    if (contact.quietTime >= .16f) contact.armed = true;
    return pressing && contact.armed;
}

float liveReactionDuration(ImpactKind kind, const BalanceRecovery* recovery) {
    if (recovery && recovery->predictive.enabled && (kind == ImpactKind::Shove || kind == ImpactKind::Gunshot))
        return 2.05f;
    switch (kind) {
        case ImpactKind::Gunshot: return 1.35f;
        case ImpactKind::Shove: return .91f;
        case ImpactKind::Vehicle: return .64f;
        case ImpactKind::Explosion: return .67f;
        default: return .78f;
    }
}

void beginBalance(BalanceRecovery& recovery, const Pose& pose, const PoseTips& tips, const Impact& impact,
                  const btVector3& root, const btVector3& ground, const btVector3& normal) {
    recovery = {};
    recovery.ground = ground.z();
    const auto floorAt = [&](const btVector3& point) {
        return ground.z() - normal.dot(planar(point - ground)) / normal.z();
    };
    recovery.ankleHeight = std::clamp(std::min(tips.leftFoot.z() - floorAt(tips.leftFoot),
                                               tips.rightFoot.z() - floorAt(tips.rightFoot)), .085f, .13f);
    const auto plant = [&](Part thigh, const btVector3& foot) {
        const auto hip = pose[thigh].getOrigin();
        const float raised = foot.z() - floorAt(foot) - recovery.ankleHeight;
        const float trust = 1.f - ease((raised - .045f) / .14f);
        auto anchor = hip + limited(planar(foot - hip), .12f) * trust;
        anchor.setZ(floorAt(anchor) + recovery.ankleHeight);
        return anchor;
    };
    recovery.left = plant(LeftThigh, tips.leftFoot);
    recovery.right = plant(RightThigh, tips.rightFoot);
    recovery.across = unit(planar(pose[RightThigh].getOrigin() - pose[LeftThigh].getOrigin()), btVector3(1, 0, 0));
    recovery.lastRoot = root;
    recovery.hipOffset = limited(planar(pose[Hips].getOrigin() - root), .18f);

    const float power = std::clamp(impact.strength, 0.f, 1.f);
    const float speed = recoverySpeed(impact);
    recovery.momentum = unit(planar(impact.direction), up.cross(recovery.across)) * speed;
    recovery.strain = impact.buckshot ? std::max(.8f, power) : power;
    recovery.runLock = shotInterruption(impact);
    const bool legHit = impact.wound == LeftThigh || impact.wound == RightThigh ||
                        impact.wound == LeftCalf || impact.wound == RightCalf;
    recovery.failureSpeed = impact.kind == ImpactKind::Gunshot ? (legHit ? .85f : 1.18f) : 1.45f;
    beginShotResponse(recovery, impact);
}

void addBalancePush(BalanceRecovery& recovery, const Impact& impact) {
    if (recovery.fallRequested || recovery.returningToGait) return;
    const float power = std::clamp(impact.strength, 0.f, 1.f);
    const float speed = recoverySpeed(impact);
    recovery.momentum = limited(recovery.momentum +
        unit(planar(impact.direction), up.cross(recovery.across)) * (speed * .80f), 3.5f);
    recovery.strain = std::min(2.f, recovery.strain + .16f + power * .75f);
    recovery.sincePush = 0.f;
    recovery.runLock = std::max(recovery.runLock, shotInterruption(impact));
    recovery.blockedAge = 0.f;
    recovery.stepsSincePush = recovery.swing.active() ? 1u : 0u;
    recovery.stopped = false;
    const bool legHit = impact.wound == LeftThigh || impact.wound == RightThigh ||
                        impact.wound == LeftCalf || impact.wound == RightCalf;
    if (impact.kind == ImpactKind::Gunshot && legHit) recovery.failureSpeed = .85f;
    if (recovery.predictive.enabled) injureBalanceSupport(recovery, impact);
    addShotResponse(recovery, impact);
}

void beginShotStagger(BalanceRecovery& recovery, const Pose& pose, const PoseTips& tips,
                      const Impact& impact, const btVector3& root, const btVector3& ground,
                      const btVector3& normal) {
    beginBalance(recovery, pose, tips, impact, root, ground, normal);
    enablePredictiveBalance(recovery, pose, tips, impact, root, ground, normal);
    recovery.shotCollapse = true;
    recovery.runLock = shotStaggerLimit;
    const auto direction = unit(recovery.momentum, up.cross(recovery.across));
    const auto followThrough = limited(planar(impact.velocity), 3.f) * .18f;
    recovery.momentum = limited(direction * (impact.buckshot ? 1.55f : .90f + .45f * impact.strength) +
                                followThrough, 2.15f);
}

void blockBalanceCatch(BalanceRecovery& recovery) {
    if (recovery.catchBlocked || recovery.returningToGait || recovery.fallRequested) return;
    recovery.catchBlocked = true;
    recovery.blockedAge = 0.f;
    auto& swing = recovery.swing;
    if (swing.active()) {
        const auto current = swingAnkle(swing);
        auto landing = current;
        landing.setZ(swing.from.z());
        swing = {current, landing, 0.f, .13f, 0.f, swing.left};
    }
}

static btVector3 advanceBalanceStep(BalanceRecovery& recovery, const btVector3& root, float age, float dt,
                                   bool nativeGait, bool drivingCatch) {
    advanceShotResponse(recovery, dt);
    if (recovery.predictive.enabled) return advancePredictiveBalance(recovery, root, age, dt, nativeGait, drivingCatch);
    auto& swing = recovery.swing;
    recovery.nativeVelocity = recovery.nativeVelocity.lerp(
        limited(planar(root - recovery.lastRoot) / dt, 3.5f), std::min(1.f, dt * 12.f));
    recovery.lastRoot = root;
    recovery.landingAge += dt;
    recovery.sincePush += dt;
    recovery.runLock = std::max(0.f, recovery.runLock - dt);
    if (recovery.fallRequested) return btVector3(0, 0, 0);
    bool landedNow = false;
    if (swing.active()) {
        swing.elapsed += dt;
        if (swing.elapsed >= swing.duration) {
            (swing.left ? recovery.left : recovery.right) = swing.to;
            swing.duration = 0.f;
            recovery.landingAge = 0.f;
            if (!recovery.catchBlocked) {
                ++recovery.landedSteps;
                landedNow = true;
            }
        }
    }
    const auto hip = planar(root) + recovery.hipOffset;
    const auto predicted = hip + (recovery.momentum + recovery.nativeVelocity * .30f) * .235f;
    const auto span = planar(recovery.right - recovery.left);
    const auto left = planar(recovery.left);
    const float along = std::clamp((predicted - left).dot(span) / std::max(span.length2(), .001f), 0.f, 1.f);
    const auto beyond = predicted - (left + span * along);
    const float fatigue = std::clamp(recovery.strain - .65f, 0.f, 1.f);
    const float tolerance = .15f * (recovery.failureSpeed / 1.45f) * (1.f - .30f * fatigue);
    const bool atRisk = beyond.length2() > tolerance * tolerance &&
        recovery.momentum.length2() > btPow(recovery.failureSpeed * (1.f - .15f * fatigue), 2.f);
    // An ordinary shove must get as far as trying to plant a foot. Only a
    // running impact (or accumulated pushes) can outrun that first catch.
    const bool overwhelmed = swing.active() && swing.elapsed >= .14f && recovery.strain >= .95f &&
        recovery.momentum.length2() > btPow(recovery.failureSpeed * 1.32f, 2.f) &&
        beyond.length2() > .29f * .29f;
    if (!recovery.returningToGait && (overwhelmed || (landedNow && atRisk))) {
        recovery.fallRequested = true;
        return btVector3(0, 0, 0);
    }
    if (landedNow) {
        // A reachable, planted step absorbs the hit instead of forcing the
        // character to keep drifting until a second, automatic fall check.
        recovery.momentum *= .48f;
        recovery.strain *= .85f;
    }
    if (recovery.catchBlocked) {
        recovery.blockedAge += dt;
        if (recovery.blockedAge >= .16f && recovery.strain > .68f &&
            recovery.momentum.length2() > btPow(recovery.failureSpeed * .65f, 2.f)) {
            recovery.fallRequested = true;
        }
        recovery.momentum *= std::exp(-dt * (recovery.strain > .68f ? .8f : 12.f));
        if (recovery.blockedAge > .20f && !recovery.fallRequested) stopBalance(recovery);
        return btVector3(0, 0, 0);
    }
    const bool landedCatch = recovery.landedSteps > 0 && !swing.active() && recovery.landingAge >= .055f;
    const bool fastNative = recovery.nativeVelocity.length2() > 1.10f * 1.10f && recovery.strain < .35f;
    const bool freeToWalk = recovery.steps == 0 && age >= .18f;
    if (nativeGait && recovery.runLock <= 0.f && !atRisk && recovery.strain < .72f && age >= .065f &&
        (landedCatch || fastNative || freeToWalk || recovery.stopped) && !recovery.returningToGait) {
        if (swing.active()) (swing.left ? recovery.left : recovery.right) = swingAnkle(swing);
        swing.duration = 0.f;
        recovery.returningToGait = true;
        recovery.stopped = true;
        recovery.momentum.setZero();
    }
    if (recovery.returningToGait) {
        recovery.gaitBlend = std::min(1.f, recovery.gaitBlend + dt / .12f);
        return btVector3(0, 0, 0);
    }
    if (recovery.stopped || age < .038f) return btVector3(0, 0, 0);

    if (!landedNow && !swing.active() && recovery.stepsSincePush < 2 && recovery.sincePush < .78f) {
        if (beyond.length2() > .085f * .085f && recovery.momentum.length2() > .30f * .30f) {
            const auto direction = beyond.normalized();
            const float side = direction.dot(recovery.across);
            const bool stepLeft = recovery.steps > 0 ? !swing.left :
                (btFabs(side) > .18f ? side < 0.f : direction.dot(span) < 0.f);
            const auto start = stepLeft ? recovery.left : recovery.right;
            const auto support = stepLeft ? recovery.right : recovery.left;
            const auto outward = recovery.across * (stepLeft ? -1.f : 1.f);
            auto landing = predicted + direction * .04f + outward * .035f;
            landing += outward * std::max(0.f, .11f - planar(landing - support).dot(outward));
            const auto stride = limited(planar(landing - start), recovery.stepsSincePush == 0 ? .39f : .46f);
            const float length = stride.length();
            if (length > .10f) {
                swing = {start, start + stride, 0.f, .205f + .18f * length,
                         std::clamp(.043f + .18f * length, .066f, .113f), stepLeft};
                ++recovery.steps;
                ++recovery.stepsSincePush;
            }
        }
    }
    if (!swing.active()) {
        recovery.momentum *= std::exp(-dt * 12.f);
        if (recovery.sincePush > .18f) recovery.strain = std::max(0.f, recovery.strain - dt * 1.4f);
        return btVector3(0, 0, 0);
    }

    const auto movement = recovery.momentum * dt;
    const auto direction = unit(recovery.momentum, btVector3(0, 0, 0));
    const auto support = swing.left ? recovery.right : recovery.left;
    const float room = std::max(0.f, .38f - (hip - planar(support)).dot(direction));
    recovery.momentum *= std::exp(-dt * .95f);
    return nativeGait && !drivingCatch ? btVector3(0, 0, 0) : limited(movement, std::min(.10f, room));
}

btVector3 advanceBalance(BalanceRecovery& recovery, const btVector3& root, float age, float dt, bool nativeGait) {
    const int count = std::max(1, static_cast<int>(std::ceil(dt * 120.f)));
    const float step = dt / count;
    const auto previousRoot = recovery.lastRoot;
    const auto nativeMovement = root - previousRoot;
    const bool drivingCatch = !recovery.returningToGait && !recovery.stopped &&
        (recovery.runLock > 0.f || (nativeGait && (recovery.strain >= .35f || recovery.predictive.enabled))) &&
        planar(nativeMovement).length2() < .30f * .30f;
    const auto gaitMovement = drivingCatch ? planar(nativeMovement) : btVector3(0, 0, 0);
    btVector3 applied(0, 0, 0);
    for (int i = 1; i <= count; ++i) {
        const auto position = previousRoot + (nativeMovement - gaitMovement) * (static_cast<float>(i) / count) + applied;
        const auto movement = advanceBalanceStep(recovery, position, age - dt + i * step, step, nativeGait, drivingCatch);
        applied += movement;
        recovery.lastRoot = position + movement;
    }
    return applied - gaitMovement;
}

Pose blendGetUpPose(const Pose& fallen, const Pose& native, float seconds) {
    const float blend = ease(seconds / recoveryBlendSeconds);
    Pose pose;
    for (unsigned i = 0; i < PartCount; ++i) {
        pose[i] = btTransform(fallen[i].getRotation().slerp(native[i].getRotation(), blend),
                             fallen[i].getOrigin().lerp(native[i].getOrigin(), blend));
    }
    return pose;
}

// Interpolating the elbow and shoulder in world space can collapse their
// separation during a turn. Blend in the parent's frame and interpolate the
// length separately. The two endpoints stay exactly as supplied by the game.
Pose blendJointRecovery(const Pose& fallen, const Pose& native, float seconds) {
    const float t=ease(seconds/recoveryBlendSeconds);
    if (t<=0.f) return fallen;
    if (t>=1.f) return native;
    constexpr Part parent[PartCount]={Hips,Hips,Chest,Chest,LeftUpperArm,Chest,RightUpperArm,
                                      Hips,LeftThigh,Hips,RightThigh};
    Pose result;
    result[Hips]=btTransform(fallen[Hips].getRotation().slerp(native[Hips].getRotation(),t),
                            fallen[Hips].getOrigin().lerp(native[Hips].getOrigin(),t));
    for (unsigned i=1; i<PartCount; ++i) {
        const auto p=parent[i];
        const auto a=fallen[p].inverseTimes(fallen[i]), b=native[p].inverseTimes(native[i]);
        const float la=a.getOrigin().length(), lb=b.getOrigin().length();
        if (!(la>.005f && lb>.005f && la<1.5f && lb<1.5f))
            return blendGetUpPose(fallen,native,seconds);
        const auto axis=a.getOrigin()/la, end=b.getOrigin()/lb;
        const auto arc=shortestArcQuat(axis,end);
        const auto dir=quatRotate(btQuaternion::getIdentity().slerp(arc,t),axis);
        const auto q=a.getRotation().slerp(b.getRotation(),t).normalized();
        result[i]=result[p]*btTransform(q,dir*(la+(lb-la)*t));
    }
    return result;
}

Pose missionHitPose(const Pose& native, const PoseTips& tips, const Impact& impact,
                    float seconds, bool occupied, bool nativeMoving) {
    if(seconds<0.f || seconds>=.65f ||
       (impact.kind!=ImpactKind::Gunshot && impact.kind!=ImpactKind::Shove))return native;
    auto pose=liveReactionPose(native,tips,impact,seconds,occupied,nullptr);
    const auto displacement=pose[Chest].getOrigin()-native[Chest].getOrigin();
    for(unsigned i=0;i<PartCount;++i) {
        const bool upper=i==Chest || i==Head || (i>=LeftUpperArm && i<=RightForearm);
        if(!upper || (occupied && (i==RightUpperArm || i==RightForearm))) pose[i]=native[i];
        else pose[i].getOrigin()-=displacement;
    }
    pose=blendGetUpPose(pose,native,std::max(0.f,seconds-.22f)*(recoveryBlendSeconds/.28f));
    for(auto part:{Hips,LeftThigh,LeftCalf,RightThigh,RightCalf})pose[part]=native[part];
    if(occupied)for(auto part:{RightUpperArm,RightForearm})pose[part]=native[part];
    const float standingHeight=native[Hips].getOrigin().z()-(tips.leftFoot.z()+tips.rightFoot.z())*.5f;
    const bool upright=standingHeight>.50f && standingHeight<1.45f && native[Chest].getOrigin().z()-native[Hips].getOrigin().z()>.13f;
    if(!nativeMoving && upright) {
        const float envelope=ease(seconds/.075f)*(1.f-ease((seconds-.16f)/.49f));
        if(envelope>.00001f) {
            const bool leftHit=impact.wound==LeftThigh || impact.wound==LeftCalf;
            const bool rightHit=impact.wound==RightThigh || impact.wound==RightCalf;
            const bool leg=leftHit || rightHit;
            const auto across=unit(native[RightThigh].getOrigin()-native[LeftThigh].getOrigin(),btVector3(1,0,0));
            const auto forward=unit(up.cross(across),btVector3(0,1,0));
            const auto direction=unit(planar(impact.direction),forward);
            const float load=(.018f+.016f*std::clamp(impact.strength,0.f,1.f))*(leg ? 1.35f : 1.f)*envelope;
            const auto shift=-up*load+direction*(.008f*envelope)+across*((leftHit ? .008f : rightHit ? -.008f : 0.f)*envelope);
            for(auto part:{Hips,Chest,Head,LeftUpperArm,LeftForearm,RightUpperArm,RightForearm}) {
                if(occupied && (part==RightUpperArm || part==RightForearm))continue;
                pose[part].getOrigin()+=shift;
            }
            for(auto thigh:{LeftThigh,RightThigh}) {
                const bool left=thigh==LeftThigh;const auto foot=left ? tips.leftFoot : tips.rightFoot;
                auto goal=foot;
                if((left && leftHit) || (!left && rightHit))goal+=up*(.025f*envelope)-direction*(.012f*envelope);
                aimGroundLeg(pose,thigh,foot,native[thigh].getOrigin()+shift,goal,
                    forward+across*(left ? -.14f : .14f),up,envelope);
            }
        }
    }
    return pose;
}

void stopBalance(BalanceRecovery& recovery) {
    if (recovery.stopped) return;
    recovery.stopped = true;
    recovery.momentum.setZero();
    auto& swing = recovery.swing;
    if (!swing.active() || swing.elapsed <= 0.f) {
        swing.duration = 0.f;
        return;
    }
    const auto current = swingAnkle(swing);
    const auto ground = swing.from.lerp(swing.to, ease(swing.elapsed / swing.duration));
    swing = {current, ground, 0.f, .11f, 0.f, swing.left};
}

bool settleGroundedLegs(Pose& pose, PoseTips& tips, const btVector3& ground, const btVector3& normal) {
    const auto hips = pose[Hips].getOrigin();
    const float height = normal.dot(hips - ground);
    if (!(height > .59f && height < 1.27f) ||
        normal.dot(pose[Chest].getOrigin() - hips) < .13f) return false;

    const auto across = pose[RightThigh].getOrigin() - pose[LeftThigh].getOrigin();
    const auto forward = unit(normal.cross(across), btVector3(0, 1, 0));
    for (const auto thigh : {LeftThigh, RightThigh}) {
        const auto calf = static_cast<Part>(thigh + 1);
        const bool left = thigh == LeftThigh;
        auto& foot = left ? tips.leftFoot : tips.rightFoot;
        const float clearance = normal.dot(foot - ground);
        if (clearance < .19f) continue;
        const auto hip = pose[thigh].getOrigin();
        auto offset = foot - hip;
        offset -= normal * offset.dot(normal);
        if (offset.length2() > .15f * .15f) offset = offset.normalized() * .15f;
        auto goal = hip + offset;
        goal += normal * (.105f - normal.dot(goal - ground));
        const auto footLocal = pose[calf].inverse() * foot;
        aimGroundLeg(pose, thigh, foot, hip, goal, forward, normal);
        foot = pose[calf] * footLocal;
    }
    return true;
}

Pose liveReactionPose(const Pose& input, const PoseTips& tips, const Impact& impact,
                      float seconds, bool rightHandOccupied, const BalanceRecovery* recovery) {
    const auto duration = liveReactionDuration(impact.kind, recovery);
    if (seconds < 0.f || seconds >= duration) return input;
    Pose pose = input;
    const auto hips = input[Hips].getOrigin();
    const auto right = unit(input[RightUpperArm].getOrigin() - input[LeftUpperArm].getOrigin(),
                            unit(input[RightThigh].getOrigin() - input[LeftThigh].getOrigin(), btVector3(1, 0, 0)));
    const auto forward = unit(up.cross(right), btVector3(0, 1, 0));
    const auto direction = unit(impact.direction - up * impact.direction.dot(up), forward);
    const auto tiltAxis = unit(up.cross(direction), right);
    const bool shot = impact.kind == ImpactKind::Gunshot;
    const bool shove = impact.kind == ImpactKind::Shove;
    const auto envelope = ease(seconds / .09f) * (1.f - ease((seconds - .19f) / (duration - .19f)));
    const auto power = std::clamp(impact.strength, 0.f, 1.f);
    const float stanceWeight = recovery ? 1.f - ease(recovery->gaitBlend) : 1.f;
    const bool swinging = recovery && recovery->swing.active();
    const float landingLoad = recovery ? 1.f - ease(recovery->landingAge / .19f) : 0.f;
    const float swingLoad = swinging ? ease(recovery->swing.elapsed / .11f) : 0.f;
    const float catching = .16f * landingLoad;
    const bool dynamicShot = shot && recovery && recovery->shot.enabled;
    const float buckle = dynamicShot ? recovery->shot.collapse : 0.f;
    const float lean = (envelope * (shot ? .18f + .14f * power : .22f + .20f * power) -
                        catching + .65f * buckle) *
                       (rightHandOccupied ? .82f : 1.f) * stanceWeight;
    const btQuaternion turn = dynamicShot ? responseRotation(recovery->shot.pelvis * stanceWeight) : btQuaternion(tiltAxis, lean);
    const btQuaternion chestTurn = dynamicShot ? responseRotation(recovery->shot.chest * stanceWeight) : turn;
    const btQuaternion headTurn = dynamicShot ? responseRotation(recovery->shot.head * stanceWeight) : turn;
    const auto leanShift = recovery ? .046f : .035f;
    const float bend = .055f * std::max(landingLoad, swingLoad) + .016f * landingLoad + .09f * buckle;
    btVector3 shift = ((direction * leanShift - up * (shove ? .036f : .026f)) * envelope +
                       direction * (.085f * buckle) - up * bend) * stanceWeight;
    if (dynamicShot) shift = (direction * (.018f * recovery->shot.pain + .055f * buckle) -
                              up * recovery->shot.dip) * stanceWeight;
    if (recovery && recovery->predictive.enabled) shift += recovery->predictive.weightShift * stanceWeight;
    if (recovery && stanceWeight > 0.f) {
        const float compression = .94f - .035f * std::max(landingLoad, swingLoad);
        float extraDip = 0.f;
        for (const auto thigh : {LeftThigh, RightThigh}) {
            const auto calf = static_cast<Part>(thigh + 1);
            const bool left = thigh == LeftThigh;
            const auto foot = left ? tips.leftFoot : tips.rightFoot;
            const auto hip = input[thigh].getOrigin();
            const float length = (input[calf].getOrigin() - hip).length() +
                                 (foot - input[calf].getOrigin()).length();
            const auto target = swinging && left == recovery->swing.left ? swingAnkle(recovery->swing) :
                                left ? recovery->left : recovery->right;
            const float sideways = planar(target - hip - shift).length2();
            const float height = btSqrt(std::max(.25f, length * length * compression * compression - sideways));
            extraDip = std::max(extraDip, hip.z() + shift.z() - target.z() - height);
        }
        shift.setZ(shift.z() - std::clamp(extraDip, 0.f, .13f) * stanceWeight * ease(seconds / .08f));
    }
    const auto body = [&](const btVector3& point) { return hips + shift + quatRotate(turn, point - hips); };
    const auto chestOrigin = body(input[Chest].getOrigin());
    const auto upperBody = [&](const btVector3& point) {
        return chestOrigin + quatRotate(chestTurn, point - input[Chest].getOrigin());
    };

    for (auto part : {Hips, Chest, Head, LeftUpperArm, LeftForearm, RightUpperArm, RightForearm}) {
        if (rightHandOccupied && !dynamicShot && (part == RightUpperArm || part == RightForearm)) continue;
        const auto rotation = part == Hips ? turn : part == Head ? headTurn : chestTurn;
        pose[part] = btTransform(rotation * input[part].getRotation(),
                                 part == Hips ? body(input[part].getOrigin()) : upperBody(input[part].getOrigin()));
    }

    const float releaseStart = recovery && recovery->steps > 0 ? .59f : .30f;
    const float release = swinging || (dynamicShot && recovery->shotCollapse) ? 0.f : ease((seconds - releaseStart) / (duration - releaseStart)) *
        (recovery ? ease(recovery->landingAge / .16f) : 1.f);
    for (auto thigh : {LeftThigh, RightThigh}) {
        const auto calf = static_cast<Part>(thigh + 1);
        const auto thighOrigin = input[thigh].getOrigin();
        const auto start = dynamicShot ? body(thighOrigin) : thighOrigin + shift;
        if (stanceWeight <= .00001f) continue;
        if (!recovery) {
            pose[thigh].setOrigin(start);
            pose[calf].setOrigin(input[calf].getOrigin() + shift);
            continue;
        }
        const bool left = thigh == LeftThigh;
        const auto foot = left ? tips.leftFoot : tips.rightFoot;
        auto goal = swinging && left == recovery->swing.left ? swingAnkle(recovery->swing) :
                    left ? recovery->left : recovery->right;
        const float ankle = goal.z();
        // Blend the target, rather than the joint angles, so a high native
        // foot cannot swing through another high arc on its way to the floor.
        auto native = foot + shift;
        auto offset = native - goal;
        offset.setZ(0.f);
        if (offset.length2() > .19f * .19f) offset = offset.normalized() * .19f;
        goal += offset * release;
        goal.setZ(ankle + (std::clamp(native.z(), ankle - .025f, ankle + .08f) - ankle) * release);
        const auto knee = forward + right * (left ? -.18f : .18f);
        aimGroundLeg(pose, thigh, foot, start, goal, knee,
                     recovery->predictive.enabled ? recovery->predictive.floorNormal : up,
                     dynamicShot ? ease(seconds / .075f) : 1.f);
        if (stanceWeight < 1.f) {
            // Preserve the thigh length during the handover to locomotion.
            const auto delta = pose[thigh].getRotation() * input[thigh].getRotation().inverse();
            const auto blended = btQuaternion::getIdentity().slerp(delta, stanceWeight);
            pose[thigh].setRotation(blended * input[thigh].getRotation());
            pose[calf].setOrigin(start + quatRotate(blended, input[calf].getOrigin() - thighOrigin));
            pose[calf].setRotation(input[calf].getRotation().slerp(pose[calf].getRotation(), stanceWeight));
        }
    }

    const auto front = quatRotate(chestTurn, forward);
    const auto vertical = quatRotate(chestTurn, up);

    for (auto upper : {LeftUpperArm, RightUpperArm}) {
        const bool left = upper == LeftUpperArm;
        if (!left && rightHandOccupied) continue;
        const auto hand = upperBody(left ? tips.leftHand : tips.rightHand);
        const auto outward = right * (left ? -1.f : 1.f);
        const auto balance = recovery && recovery->predictive.enabled ? recovery->predictive.urgency : 0.f;
        if (!shot) {
            const float armEffort = recovery && recovery->predictive.enabled ? envelope * stanceWeight : envelope;
            if (armEffort <= .0001f) continue;
            const auto brace = hand + (outward * (.28f + .12f * balance) - direction * (.10f + .10f * balance) +
                                      up * (.14f + .08f * balance)) * armEffort;
            aimLimb(pose, upper, static_cast<Part>(upper + 1), hand, pose[upper].getOrigin(),
                    brace, outward * .8f - vertical + front * .22f, armEffort);
            continue;
        }
        const float reach = dynamicShot ? ease(seconds / .10f) *
            std::clamp(recovery->shot.pain * .48f + balance * .28f + buckle * .28f, 0.f, .85f) : envelope * .55f;
        const float usable = dynamicShot ? recovery->shot.armStrength[left ? 0 : 1] : 1.f;
        const float armEffort = reach * stanceWeight * usable;
        if (armEffort <= .0001f) continue;
        const auto shoulder = pose[upper].getOrigin();
        auto brace = hand + (outward * (.15f + .15f * balance) -
                            direction * (.12f + .10f * balance) + up * (.025f + .035f * balance)) * reach;
        const float aboveRest = (brace - shoulder).dot(vertical) + .22f;
        brace -= vertical * std::max(0.f, aboveRest);
        if (dynamicShot) {
            // Asymmetric, low counterbalance and protective elbow flexion.
            // A hit arm recoils inward; the opposite arm counters the turn.
            const float side = left ? -1.f : 1.f;
            const float injured = recovery->shot.woundSide == side ? 1.f : 0.f;
            brace += (front * (.035f + .08f * buckle) - outward * (.06f * injured) -
                      up * (.05f * buckle)) * reach;
            const bool torsoHit = recovery->shot.wound == Chest || recovery->shot.wound == Hips;
            const auto& strength=recovery->shot.armStrength;
            const bool guardLeft = (rightHandOccupied || strength[0]>strength[1]+.1f) ? true :
                strength[1]>strength[0]+.1f ? false : recovery->shot.direction.dot(right)>=0.f;
            const bool guarding = left==guardLeft;
            if (torsoHit && guarding) {
                // One hand draws toward the lower ribs while the opposite
                // hand remains available to balance. Fade the guard as the
                // body loses support so it does not persist into the landing.
                const auto guard = pose[Chest].getOrigin() - vertical * .12f + front * .15f + outward * .07f;
                const float weight = std::clamp(recovery->shot.pain * .85f, 0.f, .85f) * (1.f - .75f * buckle);
                brace = brace.lerp(guard, weight);
            }
        }
        aimLimb(pose, upper, static_cast<Part>(upper + 1), hand, pose[upper].getOrigin(),
                brace, outward * .6f - vertical + front * .16f, armEffort, true);
    }
    return pose;
}

}  // namespace ragdoll
