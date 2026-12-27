// Behaviour layer for the physical body (v0.42).
//
// The v0.41 body had about a second of arm and knee reflex and was a passive
// ragdoll after that. This file gives every joint a muscle and runs a small
// set of behaviours on those muscles for as long as the character would
// plausibly still be acting: a shot performance, a physical stagger, a catch
// fall, a thrown/airborne flail, a roll-up and an injured-on-ground phase.
//
// The structure follows what is publicly documented about NaturalMotion's
// behaviour library as used by GTA IV (see EUPHORIA_RESEARCH.md, v0.42
// section): joint "effectors" with a stiffness/damping pair, behaviours that
// only set targets and strengths, and a few declared cheat forces for
// balance. It is an independent implementation on Bullet. No NaturalMotion
// or Rockstar code is used, and the result is an approximation.

#include "RagdollInternal.h"
#include "EuphoriaTuning.h"
#include "PredictiveBalance.h"
#include "Gore.h"

#include <cstring>

namespace ragdoll {
using namespace detail;

EuphoriaTuning& euphoriaTuning() {
    static EuphoriaTuning tuning;
    return tuning;
}

namespace {

template <class Bodies>
btVector3 spineUpOf(const Bodies& bodies) {
    return unitOr(bodies[Chest]->getCenterOfMassPosition() - bodies[Hips]->getCenterOfMassPosition(), up);
}

// Peak joint torques in N*m. They bound every muscle, so an impossible target
// produces a strained pose rather than a launch.
constexpr float maxTorque[PartCount]{0.f, 260.f, 35.f, 80.f, 50.f, 80.f, 50.f, 230.f, 170.f, 230.f, 170.f};

float clamp01(float value) { return std::isfinite(value) ? std::clamp(value, 0.f, 1.f) : 0.f; }
float smooth(float value) {
    value = clamp01(value);
    return value * value * (3.f - 2.f * value);
}
float mix(float a, float b, float t) { return a + (b - a) * t; }
bool finite(const btVector3& v) {
    return std::isfinite(v.x()) && std::isfinite(v.y()) && std::isfinite(v.z());
}
btVector3 planar(const btVector3& v, const btVector3& normal) { return v - normal * v.dot(normal); }

bool inSubtree(Part part, Part root) {
    for (unsigned guard = 0; guard < PartCount; ++guard) {
        if (part == root) return true;
        if (part == Hips) return false;
        part = specs[part].parent;
    }
    return false;
}
float worldGravity() { return gravity * std::clamp(euphoriaTuning().gravityScale, .5f, 2.5f); }
bool isLeg(Part part) { return part >= LeftThigh; }
bool isArm(Part part) { return part >= LeftUpperArm && part <= RightForearm; }
float partSide(Part part) {
    switch (part) {
        case LeftUpperArm: case LeftForearm: case LeftThigh: case LeftCalf: return -1.f;
        case RightUpperArm: case RightForearm: case RightThigh: case RightCalf: return 1.f;
        default: return 0.f;
    }
}

}  // namespace

btVector3 Ragdoll::jointOrigin(Part part) const {
    return (bodies_[part]->getWorldTransform() * bodyToBone_[part]).getOrigin();
}

btVector3 Ragdoll::ankle(unsigned index) const {
    return bodies_[index == 0 ? LeftCalf : RightCalf]->getWorldTransform() * footLocal_[index];
}

btVector3 Ragdoll::hand(unsigned index) const {
    const auto fore = index == 0 ? LeftForearm : RightForearm;
    return jointOrigin(fore) + bodies_[fore]->getWorldTransform().getBasis().getColumn(1) * calibration_.lengths[fore];
}

float Ragdoll::nextRandom() {
    nm_.seed = nm_.seed * 1664525u + 1013904223u;
    return static_cast<float>(nm_.seed >> 8) * (1.f / 16777216.f);
}

void Ragdoll::setReflexStrength(float strength) {
    if (std::isfinite(strength)) nm_.livingStrength = std::clamp(strength, 0.f, 1.f);
}

// Called only on confirmation from the game. Give the wrist a short
// kick and relax its aim target back into place without moving the root.
void Ragdoll::weaponDischarged() {
    if (nm_.weaponLost || nm_.vitality<=.5f || impact_.grip==Grip::None ||
        feedback_.control[1].action!=ArmAction::Aim || detached(RightForearm) ||
        detached(RightUpperArm) || nm_.recoilTime>0.f) return;
    const auto kick=(groundNormal_*.42f-unitOr(impact_.aimDirection,forward_)) *
        (impact_.grip==Grip::Sidearm ? 1.65f : 2.05f);
    auto& fore=*bodies_[RightForearm];
    fore.applyImpulse(kick,capped(hand(1)-fore.getCenterOfMassPosition(),.21f));
    bodies_[Chest]->applyCentralImpulse(-kick);
    nm_.recoilTime=.19f;
}

void Ragdoll::releaseGrip() {
    nm_.recoilTime=0.f;
    nm_.weaponLost=true;
    // Even frames shorter than a fixed step must report the release.
    for(auto& arm:feedback_.control)
        if(arm.action==ArmAction::Aim || arm.action==ArmAction::SupportGrip) arm={};
}

void Ragdoll::setVitality(float vitality) {
    vitality = clamp01(vitality);
    if (nm_.vitality > .5f && vitality <= .5f) {
        releaseGrip();
        feedback_.standing=false;
        // Died during a living fall: keep only the short fatal relax.
        nm_.relaxFrom = elapsed_;
        nm_.relaxTone = std::clamp(nm_.tone, .3f, 1.f);
        nm_.stagger.used = true;
        if (nm_.stagger.active) nm_.stagger.duration = std::min(nm_.stagger.duration, nm_.stagger.age + .45f);
        // v0.58.1: v0.58 went back to the strength the stagger began with
        // when a stumbling NPC was killed, which for one already hurt and
        // sagging meant its legs got stronger in the instant it died.
        nm_.stagger.deathCap = nm_.stagger.strength;
    }
    nm_.vitality = vitality;
}

bool Ragdoll::performing() const {
    if (!nm_.ready || !euphoriaTuning().enabled || nm_.vitality <= .5f || (elapsed_ > 4.5f && !impact_.playerFlight)) return false;
    return nm_.behaviour != Behaviour::Calm && nm_.behaviour != Behaviour::Passive &&
           nm_.behaviour != Behaviour::Legacy;
}

void Ragdoll::initBehaviour() {
    auto& s = nm_;
    const auto& tune = euphoriaTuning();
    const auto& n = groundNormal_;
    s.mass = 0.f;
    for (const auto& spec : specs) s.mass += spec.mass;

    std::uint32_t seed = 2166136261u;
    const auto fold = [&](float value) {
        std::uint32_t bits;
        std::memcpy(&bits, &value, sizeof(bits));
        seed = (seed ^ bits) * 16777619u;
    };
    for (const auto part : {Hips, Chest, LeftCalf, RightForearm})
        for (int axis = 0; axis < 3; ++axis) fold(bodies_[part]->getCenterOfMassPosition()[axis]);
    for (int axis = 0; axis < 3; ++axis) fold(impact_.direction[axis]);
    fold(impact_.strength);
    s.seed = seed | 1u;
    s.last.seed = (s.seed ^ 0x5bd1e995u) | 1u;

    for (unsigned i = 1; i < PartCount; ++i) {
        const auto part = static_cast<Part>(i);
        const auto pivot = jointOrigin(part);
        float inertia = 0.f;
        for (unsigned j = 0; j < PartCount; ++j) {
            if (!inSubtree(static_cast<Part>(j), part)) continue;
            const float length = calibration_.lengths[j], radius = specs[j].radius;
            inertia += specs[j].mass * ((bodies_[j]->getCenterOfMassPosition() - pivot).length2() +
                                        length * length / 12.f + radius * radius / 4.f);
        }
        s.inertia[i] = std::clamp(inertia, .02f, 6.f);
        if (specs[i].swing == 0.f && joints_[i - 1]) {
            s.hingeAxis[i] = static_cast<btHingeConstraint&>(*joints_[i - 1]).getAFrame().getBasis().getColumn(2);
        }
    }
    s.headForward = bodies_[Head]->getWorldTransform().getBasis().transpose() * forward_;
    for (unsigned i = 0; i < 2; ++i) {
        const auto thigh = i == 0 ? LeftThigh : RightThigh;
        const auto calf = static_cast<Part>(thigh + 1);
        s.thighLength[i] = std::clamp((jointOrigin(calf) - jointOrigin(thigh)).length(), .20f, .70f);
        s.shinLength[i] = std::clamp((ankle(i) - jointOrigin(calf)).length(), .20f, .70f);
        s.ankleHeight[i] = std::clamp(n.dot(ankle(i)) - groundHeight_, .04f, .20f);
    }
    s.vitality = impact_.vitality;
    s.immediate = impact_.kind == ImpactKind::Gunshot && impact_.wound == Head && s.vitality <= .5f;
    s.groundLength = std::clamp(tune.groundSeconds, .4f, 3.f) * (.8f + .4f * nextRandom());
    s.stagger.leanTime = mix(tune.shotLeanTimeMin, tune.shotLeanTimeMax, nextRandom());
    s.ready = true;

    const bool corpse = impact_.continuingFall && impact_.kind == ImpactKind::Collapse && !impact_.playerFlight;
    if (impact_.kind == ImpactKind::Gunshot && !corpse) {
        registerBullet(impact_.wound, impact_.hasPoint ? &impact_.point : nullptr, impact_.direction, impact_.strength);
        // A kinematic stagger already displayed the first part of this shot.
        if (impact_.continuingFall) { s.shotAge = .45f; s.spin = 0.f; }
    }

    // The physical stagger needs a body that is actually standing.
    const auto hips = jointOrigin(Hips);
    const float hipHeight = n.dot(hips) - groundHeight_;
    const auto torso = unitOr(bodies_[Chest]->getCenterOfMassPosition() - bodies_[Hips]->getCenterOfMassPosition(), n);
    // v0.60: one foot down is enough. A walking or running NPC is hit with a
    // foot in the air about half the time; through v0.59 those went straight
    // to the fall ("a foot off the ground", 14 of 38 refusals in the v0.59 log).
    // The lifted foot finishes the step it was taking.
    const float ankleUp[2]{n.dot(ankle(0)) - groundHeight_, n.dot(ankle(1)) - groundHeight_};
    const float lowAnkle = std::min(ankleUp[0], ankleUp[1]), highAnkle = std::max(ankleUp[0], ankleUp[1]);
    // A grounded runner can be between contacts when the game captures its pose.
    // Only grant a short wait for an actual plant. Never lift an airborne pelvis.
    const bool stride = tune.adaptiveReactions && impact_.kind == ImpactKind::Gunshot &&
        s.vitality > .5f && !impact_.continuingFall && !impact_.playerFlight &&
        planar(impact_.velocity, n).length2() > 2.5f * 2.5f && impact_.velocity.dot(n) <= .15f &&
        lowAnkle >= .30f && lowAnkle < .40f && highAnkle < .62f && hipHeight < 1.16f;
    const bool feetDown = (lowAnkle < .30f && highAnkle < .62f) || stride;
    const bool kind = impact_.kind == ImpactKind::Gunshot || impact_.kind == ImpactKind::Shove ||
                      (impact_.kind == ImpactKind::Collapse && !impact_.continuingFall);
    feedback_.startSpeed = planar(impact_.velocity, n).length();
    feedback_.startAnkle = std::min(n.dot(ankle(0)), n.dot(ankle(1))) - groundHeight_;
    feedback_.staggerStart = !impact_.stagger ? 0 : !(tune.enabled && tune.physicalStagger) ? 7 : !kind ? 8 :
        s.immediate ? 2 : impact_.severingCuts ? 3 : !(hipHeight > .70f && hipHeight < 1.30f) ? 4 :
        !(torso.dot(n) > .80f) ? 5 : !feetDown ? 6 : 1;
    if (feedback_.staggerStart == 1) {
        auto& g = s.stagger;
        g.active = true;
        feedback_.strideStart = stride;
        if (stride) s.ankleHeight.fill(.12f);
        g.startedAlive = s.vitality > .5f;
        g.heading = unitOr(planar(forward_, n), forward_);
        g.hipHeight = hipHeight;
        g.strength = impact_.reflexStrength;
        const float scale = std::clamp(tune.staggerScale, .4f, 2.f);
        const float power = clamp01(impact_.strength);
        // A light hit leaves more time on the feet; a heavy one drops the body sooner.
        // v0.49: a dying body has well under a second and a half on its feet.
        // About 0.5 to 0.9 s for a pistol (v0.42: 1.0 to 1.7 s). GTA IV gives a
        // fatally injured ped half a second to relax; StaggerPercent stretches it.
        g.duration = (.56f + .45f * nextRandom() - .22f * power) * scale * (.55f + .45f * impact_.reflexStrength);
        if (impact_.buckshot) g.duration *= .75f;
        g.maxSteps = std::clamp(impact_.kind == ImpactKind::Gunshot ? tune.shotMaxSteps : 4, 1, 8);
        if (tune.staggerVariety && impact_.kind == ImpactKind::Gunshot && !impact_.buckshot && lastRandom() < .35f) {
            // v0.72: the ones that take a while to realise. Only the clock and
            // the cost of a step change; a lost balance still ends it.
            g.tough = true;
            g.duration *= 1.8f + .9f * lastRandom();
            g.maxSteps += 4;
        }
        if (g.startedAlive && tune.livingFall > 0.f && impact_.kind == ImpactKind::Gunshot) {
            // v0.79: it stumbles and tries, and often that is not enough. The
            // more it is hurt the likelier; a leg or a shotgun more so.
            const float chance = clamp01(tune.livingFall) * (.80f + .55f * (1.f - clamp01(impact_.reflexStrength))) *
                                 (isLeg(impact_.wound) ? 1.25f : 1.f) * (impact_.buckshot ? 1.4f : 1.f);
            g.failing = lastRandom() < chance;
            g.failAge = .55f + .95f * lastRandom();
        }
        for (unsigned i = 0; i < 2; ++i) {
            const auto point = ankle(i);
            g.plant[i] = point - n * (n.dot(point) - groundHeight_);
        }
        const int raised = highAnkle - lowAnkle > .07f ? (ankleUp[0] > ankleUp[1] ? 0 : 1) : -1;
        if (raised >= 0 && !stride) {
            const unsigned up = static_cast<unsigned>(raised), down = 1u - up;
            // Its resting height is the planted foot's, not where it is now.
            s.ankleHeight[up] = s.ankleHeight[down];
            const auto flat = [&](const btVector3& point) { return point - n * (n.dot(point) - groundHeight_); };
            const auto travel = planar(impact_.velocity, n);
            const auto across = unitOr(planar(right_, n), btVector3(1, 0, 0));
            auto target = flat(hips) + across * (up == 0 ? -.11f : .11f) + travel * .16f;
            auto stride = target - g.plant[down];
            const float longest = .40f + .25f * std::min(travel.length() / 3.f, 1.f);
            if (stride.length() > longest) stride = stride.normalized() * longest;
            target = g.plant[down] + stride;
            g.swing = raised;
            g.from = ankle(up);
            g.to = target + n * s.ankleHeight[up];
            g.swingAge = 0.f;
            const float distance = planar(g.to - g.from, n).length();
            g.swingTime = std::clamp(.10f + .18f * distance, .12f, .24f);
            g.sinceStep = 0.f;
        }
    }
    // Report the real state before the first fixed step has run.
    if (tune.enabled) { senseBody(); s.shotAge -= fixedStep; s.phase = 0.f; }
    s.everSensed = true;
}

void Ragdoll::registerBullet(Part part, const btVector3* worldPoint, const btVector3& direction, float power) {
    auto& s = nm_;
    const auto& tune = euphoriaTuning();
    if (!s.ready || part >= PartCount || !finite(direction)) return;
    if (s.kneel.active) s.kneel.length = std::min(s.kneel.length, s.kneel.age + (part == Head ? .02f : .22f));
    if (s.last.active) {
        // v0.72: shot again while dying. The head ends it; the torso nearly.
        if (part == Head) endLastMoments();
        else if (part == Chest || part == Hips)
            s.last.length = std::min(s.last.length, s.last.age + std::max(.35f, .35f * (s.last.length - s.last.age)));
    }
    auto& body = *bodies_[part];
    s.wound = part;
    // Do not put the gun back up after an arm injury or a later head hit.
    if (part==RightUpperArm || part==RightForearm || part==Head ||
        (impact_.grip==Grip::LongGun && (part==LeftUpperArm || part==LeftForearm)))
        releaseGrip();
    const auto previousDirection = s.shotDirection;
    s.shotDirection = unitOr(direction, forward_);
    s.power = clamp01(power);
    auto point = worldPoint && finite(*worldPoint) ? *worldPoint :
        body.getCenterOfMassPosition() - s.shotDirection * specs[part].radius;
    if (!(worldPoint && finite(*worldPoint)) && (part == Chest || part == Hips)) {
        // The caller did not say where on the torso the bullet landed. Bullets
        // rarely find the exact centre line; pick the side the initial impulse
        // already turns the body toward, so the two agree.
        const auto hipsFrame = (bodies_[Hips]->getWorldTransform() * bodyToBone_[Hips]).getRotation();
        const auto across = unitOr(quatRotate(hipsFrame, calibration_.rightInHips), right_);
        point += across * ((nearArm_ == LeftUpperArm ? -1.f : 1.f) * mix(.03f, .11f, nextRandom()));
    }
    auto local = body.getWorldTransform().inverse() * point;
    const float reach = calibration_.lengths[part] * .6f + specs[part].radius;
    if (local.length2() > reach * reach) local = local.normalized() * reach;
    s.woundLocal = local;
    point = body.getWorldTransform() * local;
    const bool wasReaching = s.reachArm >= 0 && s.shotAge > s.reachDelay && s.shotAge < 100.f;
    s.sinceBullet = s.shotAge;
    if (s.stagger.active && s.vitality > .5f) {
        // v0.58: a living body that is hit again while it stumbles is driven
        // again, and whatever balance it had found is gone.
        s.stagger.leanAge = 0.f;
        s.stagger.settled = 0.f;
        s.stagger.recovered = false;
        feedback_.standing = false;
        if (tune.livingFall > 0.f && s.stagger.age > .12f) {
            // v0.79: another bullet on top of the first. Half of those still
            // on their feet lose the fight here, and sooner.
            if (!s.stagger.failing && lastRandom() < .55f * clamp01(tune.livingFall)) { s.stagger.failing = true; s.stagger.failAge = 1e6f; }
            if (s.stagger.failing) s.stagger.failAge = std::min(s.stagger.failAge, s.stagger.age + .12f + .30f * lastRandom());
        }
    }
    // A new impulse can invalidate a step in progress. Use the next fixed
    // step's measured velocity, after the impulse has reached the body.
    auto& gait = s.stagger;
    if (tune.adaptiveReactions && gait.active && gait.swing >= 0 && !gait.redirected &&
        (previousDirection.dot(s.shotDirection) < .94f || isLeg(part)))
        gait.redirect = true;
    const int previousArm = s.reachArm;
    s.shotAge = 0.f;
    s.reachDelay = mix(tune.reachDelayMin, tune.reachDelayMax, nextRandom());
    s.painTime = mix(tune.spinePainTimeMin, tune.spinePainTimeMax, nextRandom());
    s.painGain = mix(tune.spinePainMin, tune.spinePainMax, nextRandom());
    s.reachHeld = 0.f;

    const auto hipsRotation = (bodies_[Hips]->getWorldTransform() * bodyToBone_[Hips]).getRotation();
    const auto right = unitOr(quatRotate(hipsRotation, calibration_.rightInHips), right_);
    const auto spine = bodies_[Chest]->getCenterOfMassPosition();
    const float lateral = (point - spine).dot(right);
    s.woundSide = partSide(part) != 0.f ? partSide(part) : std::clamp(lateral / .10f, -1.f, 1.f);

    // GTA IV reaches with the left hand by default so a pistol stays in the
    // right. This shoulder cannot roll far enough to cross the chest, so a
    // wound clearly on the right side goes to the right hand instead, and an
    // injured arm hands the job to the other side.
    s.reachArm = -1;
    if (tune.reachForWound && part != Head) {
        int arm = part == LeftUpperArm || part == LeftForearm ? 1 :
                  part == RightUpperArm || part == RightForearm ? 0 :
                  isLeg(part) ? (partSide(part) < 0.f ? 0 : 1) : (s.woundSide > .35f ? 1 : 0);
        const auto usable = [&](int index) {
            const auto upper = index == 0 ? LeftUpperArm : RightUpperArm;
            return !detached(upper) && impact_.armStrength[index] > .30f;
        };
        if (!usable(arm) && !isArm(part)) arm = 1 - arm;
        if (usable(arm)) s.reachArm = arm;
    }
    // Under rapid fire a hand that is already on its way to a wound keeps
    // going to the new one; it does not drop and start the delay again.
    if (wasReaching && s.reachArm == previousArm) s.reachDelay = 0.f;

    if (isLeg(part)) {
        const unsigned leg = partSide(part) < 0.f ? 0u : 1u;
        s.legStrength[leg] = std::min(s.legStrength[leg], .60f);
        // Preserve the original onset, including through a later torso hit.
        if (gait.injuryAge[leg] < 0.f) gait.injuryAge[leg] = 0.f;
        gait.severity[leg] = clamp01(gait.severity[leg] + .38f + .62f * s.power);
    }

    // shockSpin: a brief torque about the spine, scaled by how far off the
    // centre line the bullet landed. IV applies it for spine/clavicle hits.
    if (tune.shockSpin && (part == Chest || part == Hips || isArm(part))) {
        const auto axis = unitOr(spine - bodies_[Hips]->getCenterOfMassPosition(), groundNormal_);
        float lever = (point - spine).cross(s.shotDirection).dot(axis);
        if (impact_.buckshot && std::abs(lever) < .04f) lever = nextRandom() < .5f ? -.06f : .06f;
        const float scale = std::clamp(std::abs(lever) / .14f, 0.f, 1.f);
        const float torque = mix(tune.shockSpinMin, tune.shockSpinMax, s.power) * (impact_.buckshot ? 1.5f : 1.f);
        // v0.57: bullets do not stack their spin. Under automatic fire v0.56
        // added a full spin for every round, which turned a staggering body
        // like a top. A new hit on the same side only tops the spin up to its
        // own size; a hit on the other side works against what is there.
        const float fresh = (lever < 0.f ? -1.f : 1.f) * torque * scale;
        s.spin = fresh * s.spin > 0.f ? (fresh > 0.f ? std::max(s.spin, fresh) : std::min(s.spin, fresh)) : s.spin + fresh;
        s.spin = std::clamp(s.spin, -1.5f * tune.shockSpinMax, 1.5f * tune.shockSpinMax);
    }

    // shotSnap: the jolt. The struck region is knocked the way the bullet goes
    // while the head, which is heavy and on a loose neck for the next tenth of
    // a second, is left behind. This is the sharp first frame of a hit; the
    // muscles bring both back. Only a body that still has tone reacts.
    const bool reacting = !s.immediate && (s.everSensed ? (s.tone > .05f || s.stagger.active) : !impact_.continuingFall);
    if (tune.enabled && tune.snap > 0.f && reacting && part != Head) {
        const auto axis = unitOr(spineUpOf(bodies_).cross(s.shotDirection), btVector3(0, 0, 0));
        // A reduced jolt when the body is going straight down anyway: there the
        // jolt must not interfere with the legs giving way.
        const bool collapsing = s.vitality <= .5f && !s.stagger.active && !s.stagger.used && !impact_.stagger;
        // A body that was hit a moment ago is already moving with the last
        // round; the next one adds less (v0.57).
        const float kick = std::clamp(tune.snap, 0.f, 2.f) * (1.5f + 2.6f * s.power) * (impact_.buckshot ? 1.4f : 1.f) *
                           (collapsing ? .3f : 1.f) * (.30f + .70f * smooth(s.sinceBullet / .30f));
        const float torso = part == Chest ? 1.f : part == Hips ? .6f : isArm(part) ? .55f : .30f;
        auto& chest = *bodies_[Chest];
        auto& head = *bodies_[Head];
        chest.activate(true);
        chest.setAngularVelocity(capped(chest.getAngularVelocity() + axis * (kick * torso), 9.f));
        if (!detached(Head)) head.setAngularVelocity(capped(head.getAngularVelocity() - axis * (kick * torso * 1.3f), 12.f));
        if (isLeg(part) || part == Hips) {
            auto& hips = *bodies_[Hips];
            hips.setAngularVelocity(capped(hips.getAngularVelocity() - axis * (kick * .5f), 8.f));
        }
        if (isArm(part)) {
            // A struck arm is thrown back about the shoulder.
            auto& arm = *bodies_[part];
            arm.setLinearVelocity(capped(arm.getLinearVelocity() + s.shotDirection * (1.6f + 2.4f * s.power), 9.f));
        }
    }
}

// ---------------------------------------------------------------------------
// Muscles
//
// Each joint is an implicit (backward Euler) spring-damper on the relative
// rotation of the two bodies. "stiffness" is a natural frequency in rad/s and
// "damping" a damping ratio, both referred to the rigid inertia of the limb
// below the joint. Integrating the spring implicitly means a large stiffness
// degrades into a torque-limited servo instead of going unstable at 120 Hz.
// ---------------------------------------------------------------------------

void Ragdoll::holdAgainstGravity(Part part, float amount) {
    if (part == Hips || !joints_[part - 1] || amount <= 0.f) return;
    const auto pivot = jointOrigin(part);
    btVector3 torque(0, 0, 0);
    for (unsigned j = 0; j < PartCount; ++j) {
        const auto other = static_cast<Part>(j);
        if (!inSubtree(other, part) || (other != part && detached(other) != detached(part))) continue;
        torque += (bodies_[j]->getCenterOfMassPosition() - pivot).cross(up * (specs[j].mass * worldGravity()));
    }
    torque = capped(torque * std::min(amount, 1.f), maxTorque[part] * .8f);
    bodies_[part]->applyTorque(torque);
    bodies_[specs[part].parent]->applyTorque(-torque);
}

void Ragdoll::muscleSwing(Part part, const btVector3& desiredAxis, float stiffness, float damping, float strength) {
    if (part == Hips || !joints_[part - 1] || !(strength > .001f) || !(stiffness > 0.f)) return;
    auto& body = *bodies_[part];
    auto& base = *bodies_[specs[part].parent];
    const auto current = body.getWorldTransform().getBasis().getColumn(1);
    const auto desired = unitOr(desiredAxis, current);
    auto axis = current.cross(desired);
    const float sine = axis.length();
    float angle = btAtan2(sine, current.dot(desired));
    if (sine > 1e-5f) axis /= sine; else { axis.setZero(); angle = 0.f; }
    angle = std::min(angle, 1.1f);

    strength = std::min(strength, 1.5f);
    const float reference = nm_.inertia[part] * strength;
    const float kappa = reference * stiffness * stiffness, c = reference * 2.f * damping * stiffness;
    const float g = fixedStep * fixedStep * kappa + fixedStep * c;
    // Constrained inertia of each side about the pivot; the parent side is
    // deliberately underestimated, which only softens the muscle.
    const auto pivot = jointOrigin(part);
    const float parentInertia = specs[specs[part].parent].mass *
        ((base.getCenterOfMassPosition() - pivot).length2() + .02f);
    const float inverse = 1.f / nm_.inertia[part] + 1.f / std::max(parentInertia, .05f);

    const auto relative = body.getAngularVelocity() - base.getAngularVelocity();
    const auto twist = current * relative.dot(current);
    auto impulse = (axis * (fixedStep * kappa * angle) - (relative - twist) * g) / (1.f + g * inverse);
    // The twist axis sees a far smaller inertia. Damp it on its own terms.
    const float twistInertia = std::max(.012f, specs[part].mass * specs[part].radius * specs[part].radius * .5f);
    const float twistGain = fixedStep * twistInertia * strength * 2.f * damping * stiffness;
    impulse -= twist * (twistGain / (1.f + twistGain * (1.f / twistInertia + 1.f / std::max(parentInertia, .05f))));
    impulse = capped(impulse, maxTorque[part] * strength * fixedStep);
    if (!finite(impulse)) return;
    body.activate(true);
    body.applyTorqueImpulse(impulse);
    base.applyTorqueImpulse(-impulse);
}

void Ragdoll::muscleHinge(Part part, float flex, float stiffness, float damping, float strength) {
    if (part == Hips || !joints_[part - 1] || specs[part].swing != 0.f || !(strength > .001f) || !(stiffness > 0.f)) return;
    auto& body = *bodies_[part];
    auto& base = *bodies_[specs[part].parent];
    const auto axis = unitOr(base.getWorldTransform().getBasis() * nm_.hingeAxis[part], right_);
    const auto parentAxis = base.getWorldTransform().getBasis().getColumn(1);
    const auto childAxis = body.getWorldTransform().getBasis().getColumn(1);
    const float current = std::atan2(axis.dot(parentAxis.cross(childAxis)), parentAxis.dot(childAxis));
    const bool knee = part == LeftCalf || part == RightCalf;
    flex = std::clamp(flex, knee ? -.05f : -.10f, knee ? 2.15f : 2.30f);

    strength = std::min(strength, 1.5f);
    const float reference = nm_.inertia[part] * strength;
    const float kappa = reference * stiffness * stiffness, c = reference * 2.f * damping * stiffness;
    const float g = fixedStep * fixedStep * kappa + fixedStep * c;
    const auto pivot = jointOrigin(part);
    const float parentInertia = specs[specs[part].parent].mass *
        ((base.getCenterOfMassPosition() - pivot).length2() + .01f);
    const float inverse = 1.f / nm_.inertia[part] + 1.f / std::max(parentInertia, .03f);
    const float rate = (body.getAngularVelocity() - base.getAngularVelocity()).dot(axis);
    float impulse = (fixedStep * kappa * (flex - current) - g * rate) / (1.f + g * inverse);
    const float limit = maxTorque[part] * strength * fixedStep;
    impulse = std::clamp(impulse, -limit, limit);
    if (!std::isfinite(impulse)) return;
    body.activate(true);
    body.applyTorqueImpulse(axis * impulse);
    base.applyTorqueImpulse(-axis * impulse);
}

// Turn the face toward a direction about the neck's own axis.
void Ragdoll::muscleLook(const btVector3& direction, float stiffness, float strength) {
    if (!joints_[Head - 1] || detached(Head) || !(strength > .001f)) return;
    auto& head = *bodies_[Head];
    auto& chest = *bodies_[Chest];
    const auto axis = head.getWorldTransform().getBasis().getColumn(1);
    const auto face = unitOr(planar(head.getWorldTransform().getBasis() * nm_.headForward, axis), nm_.forward);
    const auto wanted = planar(direction, axis);
    if (wanted.length2() < .01f) return;
    const auto target = wanted.normalized();
    float angle = std::atan2(axis.dot(face.cross(target)), face.dot(target));
    // Never ask the neck to look over the shoulder.
    const auto chestFace = unitOr(planar(nm_.forward, axis), face);
    const float offset = std::atan2(axis.dot(chestFace.cross(face)), chestFace.dot(face));
    angle = std::clamp(angle, -.75f - offset, .75f - offset);
    const float reference = .03f * std::min(strength, 1.5f);
    const float kappa = reference * stiffness * stiffness, c = reference * 2.f * stiffness;
    const float g = fixedStep * fixedStep * kappa + fixedStep * c;
    const float rate = (head.getAngularVelocity() - chest.getAngularVelocity()).dot(axis);
    float impulse = (fixedStep * kappa * angle - g * rate) / (1.f + g * (1.f / .03f));
    impulse = std::clamp(impulse, -12.f * fixedStep, 12.f * fixedStep);
    if (!std::isfinite(impulse)) return;
    head.applyTorqueImpulse(axis * impulse);
    chest.applyTorqueImpulse(-axis * impulse);
}

void Ragdoll::driveSpine(float forwardLean, float sideLean, float stiffness, float damping, float strength) {
    const auto desired = unitOr(nm_.hipsUp + nm_.forward * forwardLean + nm_.right * sideLean, nm_.hipsUp);
    muscleSwing(Chest, desired, stiffness, damping, strength);
}

void Ragdoll::driveHead(float forwardLean, float sideLean, const btVector3* look, float stiffness, float strength, float damping) {
    if (detached(Head)) return;
    const auto chest = bodies_[Chest]->getWorldTransform().getBasis().getColumn(1);
    muscleSwing(Head, unitOr(chest + nm_.forward * forwardLean + nm_.right * sideLean, chest), stiffness, damping, strength);
    holdAgainstGravity(Head, strength);
    if (look) muscleLook(*look, stiffness, strength);
}

void Ragdoll::driveArm(unsigned index, const btVector3& target, ArmAction action,
                       float stiffness, float damping, float strength) {
    const auto upper = index == 0 ? LeftUpperArm : RightUpperArm;
    const auto fore = static_cast<Part>(upper + 1);
    auto& control = feedback_.control[index];
    const bool injured = impact_.kind == ImpactKind::Gunshot && (nm_.wound == upper || nm_.wound == fore ||
        impact_.wound == upper || impact_.wound == fore);
    strength *= impact_.armStrength[index] * (injured ? .35f : 1.f);
    if (detached(upper) || detached(fore) || !joints_[fore - 1] || !(strength > .001f) || !finite(target)) {
        control.action = ArmAction::Relaxed;
        control.effort = 0.f;
        return;
    }
    const auto shoulder = jointOrigin(upper);
    const auto elbow = jointOrigin(fore);
    const float first = std::clamp((elbow - shoulder).length(), .10f, .55f);
    const float second = std::clamp(calibration_.lengths[fore], .10f, .55f);
    const float side = index == 0 ? -1.f : 1.f;
    const auto outward = nm_.right * side;
    if (control.action == ArmAction::Relaxed) control.target = hand(index);
    control.target = control.target.lerp(target, 1.f - std::exp(-fixedStep * 32.f));
    control.action = action;
    control.effort = strength;

    const auto delta = control.target - shoulder;
    const auto direction = unitOr(delta, -nm_.up);
    const float distance = std::clamp(delta.length(), std::abs(first - second) + .035f, first + second - .025f);
    const float along = (first * first - second * second + distance * distance) / (2.f * distance);
    const float bend = btSqrt(std::max(0.f, first * first - along * along));
    // Elbows fall outward and a little back, as they do on a person.
    const auto preference = outward * .65f - nm_.up * .25f - nm_.forward * .15f;
    const auto perpendicular = unitOr(preference - direction * preference.dot(direction), outward);
    const auto upperDirection = unitOr(direction * along + perpendicular * bend, -nm_.up);
    const float flex = btAcos(std::clamp((distance * distance - first * first - second * second) /
                                         (2.f * first * second), -1.f, 1.f));
    muscleSwing(upper, upperDirection, stiffness, damping, strength);
    // Weight support is separate from stiffness (NaturalMotion's opposeGravity):
    // a loosened arm should be slow and soft, not unable to lift itself.
    holdAgainstGravity(upper, std::min(1.f, strength * 1.6f));
    muscleHinge(fore, std::clamp(flex, .08f, 2.2f), stiffness, damping, strength);

    // The elbow is a hinge fixed in the upper arm, so the direction above is
    // not enough: the upper arm also has to roll until the forearm's plane
    // contains the target (the rotation that brings a hand across the chest).
    auto& arm = *bodies_[upper];
    auto& chest = *bodies_[Chest];
    const auto axis = arm.getWorldTransform().getBasis().getColumn(1);
    const auto have = planar(bodies_[fore]->getWorldTransform().getBasis().getColumn(1), axis);
    const auto want = planar(control.target - elbow, axis);
    if (have.length2() > .02f && want.length2() > .0025f) {
        const float angle = std::clamp(std::atan2(axis.dot(have.cross(want)), have.dot(want)), -1.2f, 1.2f);
        const float reference = .035f * std::min(strength, 1.5f);
        const float kappa = reference * stiffness * stiffness, c = reference * 2.f * damping * stiffness;
        const float g = fixedStep * fixedStep * kappa + fixedStep * c;
        const float rate = (arm.getAngularVelocity() - chest.getAngularVelocity()).dot(axis);
        float impulse = (fixedStep * kappa * angle - g * rate) / (1.f + g * (1.f / .035f + 1.f / 1.5f));
        const float limit = 30.f * std::min(strength, 1.5f) * fixedStep;
        impulse = std::clamp(impulse, -limit, limit);
        if (std::isfinite(impulse)) {
            arm.applyTorqueImpulse(axis * impulse);
            chest.applyTorqueImpulse(-axis * impulse);
        }
    }
}

// catchFall arms: reach for the surface the body is about to meet, pull in to
// protect the head when falling backward, and give once the arm lands.
void Ragdoll::catchFallArm(unsigned index, float stiffness, float strength) {
    const auto upper = index == 0 ? LeftUpperArm : RightUpperArm;
    const auto fore = static_cast<Part>(upper + 1);
    if (detached(upper) || detached(fore)) { driveArm(index, hand(index), ArmAction::Relaxed, 0.f, 1.f, 0.f); return; }
    const auto& n = groundNormal_;
    const auto shoulder = jointOrigin(upper);
    const float first = std::clamp((jointOrigin(fore) - shoulder).length(), .10f, .55f);
    const float reach = first + std::clamp(calibration_.lengths[fore], .10f, .55f);
    const float side = index == 0 ? -1.f : 1.f;
    const auto outward = nm_.right * side;
    const auto planarVelocity = planar(feedback_.velocity, n);
    const auto lean = nm_.up - n * nm_.upright;
    const auto travel = unitOr(planarVelocity + lean * 1.4f, impact_.direction);
    const bool backward = travel.dot(nm_.forward) < -.30f;

    ArmAction action = ArmAction::Protect;
    // Backward: elbows back and hands near the chest, which keeps the head up.
    auto target = jointOrigin(Chest) + nm_.up * .16f + nm_.forward * .18f + outward * .19f;
    if (!backward) {
        // A falling shoulder has to send the hand ahead of it. Estimate
        // descent during one reach from its own velocity (including roll).
        // The existing surface ray still decides if there is anything to catch.
        float anticipation = 0.f;
        if (euphoriaTuning().adaptiveReactions && nm_.stagger.used && !nm_.torsoTouching &&
            !nm_.overVoid && !nm_.edgeFall && impact_.kind == ImpactKind::Gunshot) {
            const auto& chest = *bodies_[Chest];
            const auto velocity = chest.getVelocityInLocalPoint(shoulder - chest.getCenterOfMassPosition());
            const float lead = clamp01(.5f + .65f * travel.dot(outward));
            const float time = .075f + .10f * lead;
            anticipation = std::clamp(-velocity.dot(n) * time, 0.f, .42f);
        }
        const auto ahead = capped(planarVelocity * .16f + travel * .20f, .34f) + outward * (.035f + .14f * anticipation);
        const auto from = shoulder + n * .025f;
        const auto to = shoulder + ahead - n * (reach + .85f);
        btCollisionWorld::ClosestRayResultCallback ray(from, to);
        ray.m_collisionFilterGroup = bodyGroup;
        ray.m_collisionFilterMask = groundGroup;
        world_.rayTest(from, to, ray);
        if (ray.hasHit() && (ray.m_hitPointWorld - shoulder).length() < reach + .32f + anticipation &&
            (ray.m_hitPointWorld - shoulder).dot(nm_.forward) > -.10f) {
            action = ArmAction::Brace;
            target = ray.m_hitPointWorld + ray.m_hitNormalWorld * .06f;
        }
    }
    const float lateral = travel.dot(nm_.right);
    if (std::abs(lateral) > .45f && lateral * side < 0.f) strength *= .65f;
    if (feedback_.arms[index]) {
        action = ArmAction::Absorb;
        target = shoulder + (hand(index) - shoulder) * .85f;
        strength *= .30f;
    }
    driveArm(index, target, action, stiffness, 1.f, strength);
}

// Two-link leg: a thigh direction and a knee angle that put the ankle on a
// target as seen from a (possibly desired rather than actual) hip position.
void Ragdoll::driveLeg(unsigned index, const btVector3& hip, const btVector3& ankleTarget,
                       float stiffness, float damping, float strength) {
    const auto thigh = index == 0 ? LeftThigh : RightThigh;
    const auto calf = static_cast<Part>(thigh + 1);
    if (detached(thigh) || detached(calf) || !joints_[calf - 1] || !(strength > .001f)) return;
    const float first = nm_.thighLength[index], second = nm_.shinLength[index];
    const auto delta = ankleTarget - hip;
    const auto direction = unitOr(delta, -nm_.up);
    const float distance = std::clamp(delta.length(), std::abs(first - second) + .03f, first + second - .012f);
    const float along = (first * first - second * second + distance * distance) / (2.f * distance);
    const float bend = btSqrt(std::max(0.f, first * first - along * along));
    const auto knee = unitOr(planar(nm_.forward, direction), nm_.forward);
    const auto thighDirection = unitOr(direction * along + knee * bend, direction);
    const float flex = btAcos(std::clamp((distance * distance - first * first - second * second) /
                                         (2.f * first * second), -1.f, 1.f));
    muscleSwing(thigh, thighDirection, stiffness, damping, strength);
    muscleHinge(calf, flex, stiffness, damping, strength);
}

void Ragdoll::releaseLegacyMotors() {
    if (nm_.motorsReleased) return;
    for (const auto part : {LeftForearm, RightForearm, LeftCalf, RightCalf}) {
        if (joints_[part - 1]) static_cast<btHingeConstraint&>(*joints_[part - 1]).enableMotor(false);
    }
    nm_.motorsReleased = true;
}

// ---------------------------------------------------------------------------
// Edges and voids (v0.57)
//
// The floor plane under a body is a fallback the game bridge moves about ten
// times a second; it is infinite, so by itself it would let a body stumble out
// over a drop and stand on nothing. The imported static scenery is the real
// shape of the place. Where that scenery demonstrably holds the floor the body
// is standing on, it is used to find nearby drops and to tell when the body
// has left its floor. Where it does not, none of this runs.
// ---------------------------------------------------------------------------

bool Ragdoll::sceneryRay(const btVector3& from, const btVector3& to, btVector3* point) const {
    if (!sceneryBody_ || !sceneryShape_ || !finite(from) || !finite(to)) return false;
    btCollisionWorld::ClosestRayResultCallback hit(from, to);
    btTransform start, end;
    start.setIdentity(); start.setOrigin(from);
    end.setIdentity(); end.setOrigin(to);
    btCollisionWorld::rayTestSingle(start, end, sceneryBody_.get(), sceneryShape_.get(),
                                    sceneryBody_->getWorldTransform(), hit);
    if (!hit.hasHit()) return false;
    if (point) *point = hit.m_hitPointWorld;
    return true;
}

void Ragdoll::senseScenery() {
    auto& s = nm_;
    const auto& n = groundNormal_;
    if (!sceneryBody_ || s.sceneryRefused || !sceneryComplete_) {
        s.sceneryTrusted = false;
        s.scenerySeen = 0;
    } else if (s.scenerySeen != scenerySignature_ && !s.overVoid && groundEnabled_) {
        // Trust the scenery only if it has the floor the plane says is there,
        // under the pelvis and both feet.
        s.scenerySeen = scenerySignature_;
        int found = 0;
        for (const auto& point : {ankle(0), ankle(1), bodies_[Hips]->getCenterOfMassPosition()}) {
            const auto onFloor = point - n * (n.dot(point) - groundHeight_);
            found += sceneryRay(onFloor + n * .35f, onFloor - n * .35f);
        }
        s.sceneryTrusted = found >= 2;
    }
    if (s.overVoid && n.dot(feedback_.center) < s.voidCeiling - 1.5f) {
        // Well below the floor it left: that floor is history, and whatever
        // is under the body now is simply its floor.
        s.overVoid = false;
        s.scenerySeen = 0;
    }
    feedback_.sceneryTrusted = s.sceneryTrusted;
    feedback_.overVoid = s.overVoid;
    feedback_.wentOver |= s.overVoid;
    feedback_.edgeDistance = s.edgeDistance;
    if (!s.sceneryTrusted || (!groundEnabled_ && !s.overVoid)) return;

    const float ceiling = s.overVoid ? s.voidCeiling : groundHeight_;
    const auto& centre = feedback_.center;
    if (n.dot(centre) < ceiling - .2f) return;                 // already below the floor it left
    const auto above = centre - n * (n.dot(centre) - ceiling) + n * .30f;
    btVector3 below;
    const bool any = sceneryRay(above, above - n * 60.f, &below);
    const float depth = any ? ceiling - n.dot(below) : 1e9f;
    if (!s.overVoid) {
        if (depth > 1.f) {
            // The body's weight is past the edge. Give it the real floor
            // below, or none if there is none in reach.
            s.overVoid = true;
            s.voidByMesh = true;
            s.voidCeiling = groundHeight_;
            if (any) setGroundPlane(n, below); else disableGroundPlane();
            feedback_.overVoid = true;
        }
    } else if (depth < .45f && n.dot(centre) > ceiling + .15f) {
        // Back over the floor it left (thrown back, or it never really went).
        s.overVoid = false;
        setGroundPlane(n, above - n * .30f);
        feedback_.overVoid = false;
    }
}

// Look for the nearest drop a stumbling body could reach: floor all the way
// out, nothing in the way at shin and waist height, then no floor.
void Ragdoll::probeEdges(const btVector3& preferred) {
    auto& s = nm_;
    const auto& tune = euphoriaTuning();
    const auto& n = groundNormal_;
    s.edgeDistance = -1.f;
    s.edgePull = 0.f;
    s.kerbDistance = -1.f;
    if (!s.sceneryTrusted || s.overVoid || !groundEnabled_ || !(tune.edgeFall > 0.f)) return;
    const auto origin = feedback_.center - n * (n.dot(feedback_.center) - groundHeight_);
    btVector3 a, b;
    btPlaneSpace1(n, a, b);
    // Above 100% the setting also widens the search, up to 4 m.
    const float range = std::clamp(tune.edgeRange * std::max(1.f, tune.edgeFall), .8f, 4.f);
    const float drop = std::clamp(tune.edgeDrop, .6f, 6.f);
    constexpr float rings[]{.45f, .80f, 1.15f, 1.50f, 1.90f, 2.40f, 3.00f, 4.00f};
    float nearest = 1e9f, nearestPull = 0.f;
    for (int k = 0; k < 16; ++k) {
        const float angle = SIMD_2_PI * static_cast<float>(k) / 16.f;
        const auto direction = a * std::cos(angle) + b * std::sin(angle);
        for (const float r : rings) {
            if (r > range) break;
            const auto point = origin + direction * r;
            if (sceneryRay(origin + n * .40f, point + n * .40f) || sceneryRay(origin + n * .95f, point + n * .95f)) break;
            btVector3 hit;
            const bool any = sceneryRay(point + n * .35f, point - n * (drop + .6f), &hit);
            const float depth = any ? groundHeight_ - n.dot(hit) : 1e9f;
            if (depth > drop) {
                // Close to a drop the body goes over whichever way it was
                // shot; farther off only if the shot was already sending it
                // that way.
                const float align = std::max(0.f, preferred.dot(direction));
                const float far = clamp01((r - .45f) / (range - .45f));
                const float pull = std::clamp(tune.edgeFall, 0.f, 2.f) * (1.f - far * far) * (.30f + .70f * align);
                // How strongly the body is drawn is decided by the best
                // candidate; where it goes is the shortest way to a drop, so a
                // shot along a roof edge takes the body over it at an angle
                // instead of walking it along the edge.
                s.edgePull = std::max(s.edgePull, std::min(pull, .92f));
                if (r < nearest - .01f || (r < nearest + .01f && pull > nearestPull)) {
                    nearest = r;
                    nearestPull = pull;
                    s.edgeDirection = direction;
                    s.edgeDistance = r;
                    // A kerb below shin height on the way is something to
                    // trip over, not something that stops a body.
                    btVector3 kerb;
                    s.kerbDistance = sceneryRay(origin + n * .14f, point + n * .14f, &kerb) ?
                        planar(kerb - origin, n).length() : -1.f;
                }
                break;
            }
            if (depth > .45f || depth < -.30f) break;   // a step, not a drop: do not look past it
        }
    }
    feedback_.edgeDistance = s.edgeDistance;
}

// A corpse cannot balance. A passive body can still come to rest sitting or
// kneeling upright and then tip over seconds later, which reads as the body
// moving on its own. If a dead body is upright, off the ground and nearly
// still, lean it over the way it is already leaning (or the way it was shot).
void Ragdoll::topplePerched() {
    auto& s = nm_;
    const auto& n = groundNormal_;
    if (!groundEnabled_ || s.vitality > .5f || (impact_.continuingFall && impact_.kind == ImpactKind::Collapse)) return;
    const float hipsHeight = n.dot(bodies_[Hips]->getCenterOfMassPosition()) - groundHeight_;
    const bool still = feedback_.velocity.length() < .30f;
    const bool sitting = s.upright > .45f && s.height > .40f;          // upright on its seat or knees
    const bool propped = !sitting && hipsHeight > .32f && s.height < .40f; // chest down, pelvis held up by folded legs
    s.perchedTime = still && (sitting || propped) ? s.perchedTime + fixedStep : 0.f;
    if (s.perchedTime < .12f) return;
    const float push = smooth((s.perchedTime - .12f) / .25f);
    if (sitting) {
        auto lean = planar(s.up, n);
        if (lean.length2() < .0025f) lean = planar(nm_.shotDirection, n);
        const auto axis = n.cross(unitOr(lean, s.forward));
        bodies_[Chest]->activate(true);
        bodies_[Chest]->applyTorque(axis * (38.f * push));
        bodies_[Hips]->applyTorque(axis * (19.f * push));
    } else {
        // Roll the pelvis off its knees to one side.
        const auto sideways = unitOr(planar(s.right, n), right_) * ((s.seed & 1u) ? 1.f : -1.f);
        bodies_[Hips]->activate(true);
        bodies_[Hips]->applyCentralForce(sideways * (110.f * push) - n * (60.f * push));
    }
}

// ---------------------------------------------------------------------------
// Sensing and behaviour selection
// ---------------------------------------------------------------------------

void Ragdoll::senseBody() {
    auto& s = nm_;
    const auto& tune = euphoriaTuning();
    const auto& n = groundNormal_;
    feedback_.center.setZero();
    feedback_.velocity.setZero();
    float mass = 0.f;
    for (unsigned i = 0; i < PartCount; ++i) if (!detached(static_cast<Part>(i))) {
        feedback_.center += bodies_[i]->getCenterOfMassPosition() * specs[i].mass;
        feedback_.velocity += bodies_[i]->getLinearVelocity() * specs[i].mass;
        mass += specs[i].mass;
    }
    feedback_.center /= mass;
    // A floor refresh can rotate the plane. Project the displacement onto
    // the original normal, never two absolute positions onto different axes.
    if (!nm_.everSensed) { nm_.startCentre=feedback_.center; nm_.initialNormal=n; }
    else if (elapsed_ < .6f) feedback_.startRise = std::max(feedback_.startRise,
        nm_.initialNormal.dot(feedback_.center-nm_.startCentre));
    feedback_.velocity /= mass;

    const auto hips = bodies_[Hips]->getCenterOfMassPosition();
    const auto chest = bodies_[Chest]->getCenterOfMassPosition();
    const auto hipsRotation = (bodies_[Hips]->getWorldTransform() * bodyToBone_[Hips]).getRotation();
    s.up = unitOr(chest - hips, n);
    s.right = unitOr(quatRotate(hipsRotation, calibration_.rightInHips), right_);
    s.right = unitOr(planar(s.right, s.up), right_);
    s.forward = unitOr(s.up.cross(s.right), forward_);
    s.hipsUp = unitOr(quatRotate(hipsRotation, calibration_.upInHips), s.up);
    s.upright = s.up.dot(n);
    s.height = n.dot(chest) - groundHeight_;
    s.shotAge += fixedStep;
    s.phase += fixedStep;
    s.recoilTime=std::max(0.f,s.recoilTime-fixedStep);

    const float speed = feedback_.velocity.length();
    const float planarSpeed = planar(feedback_.velocity, n).length();
    s.airTime = s.contacts == 0 ? s.airTime + fixedStep : 0.f;
    // v0.79: at rest, whatever it is resting on.
    bool still = !s.stagger.active && s.contacts > 0;
    for (const auto part : {Hips, Chest, LeftCalf, RightCalf}) if (!detached(part))
        still &= bodies_[part]->getLinearVelocity().length2() < .28f * .28f && bodies_[part]->getAngularVelocity().length2() < 1.1f * 1.1f;
    s.restTime = still ? s.restTime + fixedStep : 0.f;
    const bool down = torsoContactAt_ >= 0.f && (s.torsoTouching || s.height < .42f);
    s.groundTime = down ? s.groundTime + fixedStep : std::max(0.f, s.groundTime - 3.f * fixedStep);
    s.quietTime = down && speed < 1.1f ? s.quietTime + fixedStep : std::max(0.f, s.quietTime - 2.f * fixedStep);

    const bool alive = s.vitality > .5f;
    const bool corpse = impact_.continuingFall && impact_.kind == ImpactKind::Collapse && !impact_.playerFlight;
    const bool immediate = s.immediate || (!alive && (cuts_ & cutBit(Head)));
    const float reflex = impact_.reflexStrength;
    const float scale = std::clamp(tune.strength, .5f, 1.5f);

    if (corpse || immediate) {
        s.behaviour = Behaviour::Passive;
        s.tone = 0.f;
        s.stagger.active = false;
    } else if (s.stagger.active) {
        s.behaviour = Behaviour::Stagger;
        s.tone = mix(.45f, 1.f, clamp01(s.stagger.strength)) * scale;
    } else if (!alive && s.kneel.active) {
        s.behaviour = Behaviour::Kneeling;
        const float left = s.kneel.length - s.kneel.age;
        s.tone = mix(.80f, .45f, s.kneel.age / s.kneel.length) * smooth(left / .30f) * scale;
    } else if (!alive && updateLastMoments(down, speed)) {
        s.behaviour = Behaviour::Dying;
    } else if (!alive && !s.stagger.used) {
        // Direct collapse of a dying body: the v0.41 reflex stays in charge of
        // arms and knees; the torso and neck get the shot performance on top.
        s.behaviour = Behaviour::Legacy;
        s.tone = reflex * (1.f - smooth((elapsed_ - .12f) / std::max(.1f, tune.relaxFatal))) * scale;
    } else if (!alive) {
        // v0.57: a dying body that goes off an edge gets a last second and a
        // half of flailing on the way down instead of dropping like a sack.
        if (s.overVoid && !s.edgeFall && s.height > 1.2f && (s.tone > .02f || elapsed_ - s.relaxFrom < 1.2f)) {
            s.edgeFall = true;
            s.relaxFrom = elapsed_;
            s.relaxTone = std::max(s.relaxTone, .8f * reflex);
        }
        // shotRelaxPeriod_FatallyInjured: what is left of the effort drains away.
        const float relax = s.edgeFall ? 1.5f : std::max(.1f, tune.relaxFatal);
        s.tone = s.relaxTone * (1.f - smooth((elapsed_ - s.relaxFrom) / relax)) * scale;
        s.behaviour = s.tone <= .01f ? Behaviour::Passive :
            s.edgeFall && tune.airFlail && s.airTime > .08f ? Behaviour::Airborne : Behaviour::Falling;
    } else {
        s.tone = (.55f + .45f * reflex) * scale;
        const float descending = -feedback_.velocity.dot(n);
        const float clearance = n.dot(feedback_.center) - groundHeight_ - .28f;
        const float timeToGround = descending > .4f ? clearance / descending : 9.f;
        const bool thrown = impact_.kind == ImpactKind::Explosion || impact_.kind == ImpactKind::Vehicle || speed > 3.5f;
        if (elapsed_ > 4.2f && (!impact_.playerFlight || down)) s.behaviour = Behaviour::Calm;
        else if (down) {
            if (planarSpeed > 2.2f && s.groundTime < 1.6f) s.behaviour = Behaviour::RollUp;
            else if (!tune.onGround || s.quietTime > s.groundLength) s.behaviour = Behaviour::Calm;
            else s.behaviour = Behaviour::OnGround;
        } else if (tune.airFlail && s.airTime > .12f && thrown && timeToGround > tune.catchFallTime) {
            s.behaviour = Behaviour::Airborne;
        } else {
            // Not falling any more: it leans or sits against something.
            s.behaviour = s.restTime > .55f ? Behaviour::Calm : Behaviour::Falling;
        }
        if (s.behaviour == Behaviour::Calm) s.tone = 0.f;
    }
    feedback_.behaviour = s.behaviour;
    feedback_.tone = s.tone;
    feedback_.balance = s.stagger.active ? s.stagger.strength : 0.f;
    feedback_.steps = static_cast<unsigned>(s.stagger.steps);
    feedback_.swingFoot = s.stagger.active ? s.stagger.swing : -1;
    s.everSensed = true;
}

void Ragdoll::endStagger() {
    auto& g = nm_.stagger;
    if (!g.active) return;
    feedback_.staggerEnd = nm_.endReason ? nm_.endReason : 4;
    feedback_.standing = false;
    g.recovered = false;
    g.active = false;
    g.used = true;
    g.swing = -1;
    nm_.relaxFrom = elapsed_;
    // Enough left to throw the arms out, never more than the body had.
    nm_.relaxTone = std::clamp(nm_.tone, .55f * impact_.reflexStrength, 1.f);
    startKneel();
    nm_.leadKnee = nm_.legStrength[0] < nm_.legStrength[1] ? 0 : nm_.legStrength[1] < nm_.legStrength[0] ? 1 :
                   (nextRandom() < .5f ? 0 : 1);
}

// ---------------------------------------------------------------------------
// The physical stagger
//
// Capture-point stepping on the simulated body. The declared cheats, all of
// which fade with the remaining strength, are the ones NaturalMotion's own
// balancer documents: a weak stay-upright torque, gravity opposition through
// the stance legs, foot-slip compensation, and a lean applied as a force in
// the shot direction. Every one of them reacts on the feet, so the body is
// still pushed around by further bullets, walls, kerbs and cars.
// ---------------------------------------------------------------------------

void Ragdoll::runStagger() {
    auto& s = nm_;
    auto& g = s.stagger;
    const auto& tune = euphoriaTuning();
    const auto& n = groundNormal_;
    const float dt = fixedStep;
    const bool alive = s.vitality > .5f;
    g.age += dt;
    g.leanAge += dt;
    g.sinceStep += dt;

    const bool adaptive = tune.adaptiveReactions && impact_.kind == ImpactKind::Gunshot;
    // An injured leg gives way a little after the hit.
    for (unsigned i = 0; i < 2; ++i) {
        const auto thigh = i == 0 ? LeftThigh : RightThigh;
        const bool struck = s.wound == thigh || s.wound == thigh + 1;
        if (g.injuryAge[i] >= 0.f) g.injuryAge[i] += dt;
        const float age = adaptive ? g.injuryAge[i] : (struck ? s.shotAge : -1.f);
        if (age > tune.woundLegCollapse * (alive ? 1.f : .45f))
            s.legStrength[i] = std::max(.12f, s.legStrength[i] - dt * 1.6f);
        if (detached(thigh)) s.legStrength[i] = 0.f;
    }
    if (detached(LeftThigh) || detached(RightThigh)) { s.endReason = 7; endStagger(); return; }
    if (s.overVoid) { s.endReason = 8; endStagger(); return; }

    // v0.57: a drop within reach pulls the stumble toward it. This is a
    // deliberate bit of staging (EdgeFallPercent): the nearer the edge and the
    // more the shot already points that way, the more of the push goes there.
    const auto shotPlanar = unitOr(planar(s.shotDirection, n), s.forward);
    s.edgeProbeAge += dt;
    if (s.edgeProbeAge > .12f) {
        s.edgeProbeAge = 0.f;
        probeEdges(impact_.kind == ImpactKind::Collapse ? unitOr(planar(feedback_.velocity, n), btVector3(0, 0, 0)) : shotPlanar);
    }
    // Once drawn to a drop the body stays drawn while the drop is in sight.
    g.pulled = !alive && s.edgePull > (g.pulled ? .10f : .25f) && g.age < g.duration + 1.3f;
    const bool pulled = g.pulled;
    // The bullet has its moment first; then the body commits to the drop. A
    // body already at the brink has no room for the first part.
    const float brink = pulled ? clamp01(1.f - (s.edgeDistance - .45f) / .70f) : 0.f;
    const float commit = pulled ? std::max(smooth((g.age - .10f) / .30f), brink) : 0.f;
    if (pulled && s.edgeDistance > 0.f && s.edgeDistance < .5f && g.age > .15f &&
        planar(feedback_.velocity, n).dot(s.edgeDirection) > .25f) {
        // At the brink and still going: nothing left to step onto.
        s.endReason = 8;
        endStagger();
        return;
    }
    if (pulled && s.kerbDistance >= 0.f && s.kerbDistance < .42f && g.age > .15f) {
        // Feet against a kerb with the drop beyond it: it goes over the kerb.
        s.endReason = 9;
        endStagger();
        return;
    }

    // v0.58: a living body is not on a timer. It has what its health leaves
    // it (setReflexStrength), tires a little with every step, and either
    // catches itself or fails the way any body fails: tipped, sagged, or with
    // its weight where no step can reach. (Through v0.57 a living body in
    // here always ran out and went down; nothing started one.)
    const float life = alive ? 1.f : clamp01(1.f - g.age / std::max(.2f, g.duration));
    const float stepLoss = alive ? std::max(.60f, 1.f - .35f * tune.perStepReduction * g.steps) :
                                   std::max(0.f, 1.f - (g.tough ? .45f : 1.f) * tune.perStepReduction * g.steps);
    g.strength = (alive && s.livingStrength >= 0.f ? s.livingStrength : impact_.reflexStrength) * std::pow(life, .55f) * stepLoss;
    if (!alive) g.strength = std::min(g.strength, g.deathCap);
    // v0.79: the legs of one that will not make it go over half a second. Its
    // steps come up short, it sags and it falls the way any body does.
    else if (g.failing) g.strength *= 1.f - .97f * smooth((g.age - g.failAge) / .55f);
    // A body being drawn to an edge keeps enough in its legs to get there.
    if (pulled) g.strength = std::max(g.strength, .50f * impact_.reflexStrength);

    const auto flat = [&](const btVector3& point) { return point - n * (n.dot(point) - groundHeight_); };
    const std::array<btVector3, 2> foot{{ankle(0), ankle(1)}};
    std::array<float, 2> clearance{};
    std::array<bool, 2> stance{};
    int stanceCount = 0;
    for (unsigned i = 0; i < 2; ++i) {
        clearance[i] = n.dot(foot[i]) - groundHeight_ - s.ankleHeight[i];
        // Scenery (a kerb, a step) can hold a foot above the fallback plane.
        // Where the scenery is known to hold this floor, a foot only counts if
        // there is scenery under it: the plane alone would carry a foot that
        // has been put down past an edge.
        const bool supported = (clearance[i] < .085f || feedback_.feet[i]) &&
            (!s.sceneryTrusted || sceneryRay(foot[i] + n * .15f, foot[i] - n * .45f));
        stance[i] = static_cast<int>(i) != g.swing && supported && s.legStrength[i] > .05f;
        stanceCount += stance[i];
    }
    if (feedback_.strideStart && !feedback_.strideCaught) {
        const bool contact = (stance[0] && feedback_.feet[0]) || (stance[1] && feedback_.feet[1]);
        if (!alive || g.age > .245f || s.torsoTouching || s.upright < .70f ||
            n.dot(jointOrigin(Hips)) - groundHeight_ < .63f) {
            s.endReason = 3;
            endStagger();
            return;
        }
        if (!contact) {
            // Extend the lower leg toward the floor using internal torques.
            // No balancing force or credit for a step in mid-air.
            const unsigned lead = clearance[0] < clearance[1] ? 0u : 1u;
            const auto hip = jointOrigin(lead ? RightThigh : LeftThigh);
            const auto ahead = capped(planar(feedback_.velocity, n) * .055f, .20f);
            driveLeg(lead, hip, flat(hip) + ahead + n * .10f, tune.legStiffness, 1.f,
                     s.tone * s.legStrength[lead]);
            return;
        }
        feedback_.strideCaught = true;
        for (unsigned i = 0; i < 2; ++i) {
            g.plant[i] = flat(foot[i]);
            stance[i] = stance[i] && feedback_.feet[i];
        }
        stanceCount = stance[0] + stance[1];
        g.hipHeight = std::min(g.hipHeight, n.dot(jointOrigin(Hips)) - groundHeight_);
    }
    g.offGround = stanceCount == 0 && g.swing < 0 ? g.offGround + dt : 0.f;

    const auto center = feedback_.center;
    const auto velocity = planar(feedback_.velocity, n);
    const auto ground = flat(center);
    const float comHeight = n.dot(center) - groundHeight_;
    btVector3 lean(0, 0, 0);
    // v0.58: a living body leans into the shot for less time the more it has
    // left; a dying one for the whole of it.
    const float leanTime = alive ? g.leanTime * (1.f - .45f * clamp01(g.strength)) : g.leanTime;
    if (impact_.kind != ImpactKind::Collapse && g.leanAge < leanTime) {
        // balanceLeanDirApplyAsForce. GTA IV asks its balancer to lean about
        // 0.3 rad into the shot. A body held at that lean has to accelerate at
        // g*tan(0.3), about 3 m/s^2, to stay under itself, and that is the
        // stumble. v0.42 pushed with half of that and then damped it away.
        const float force = std::clamp(tune.shotForce, 0.f, 2.f);
        lean = shotPlanar * (worldGravity() * std::tan(std::clamp(tune.shotLeanAmount, 0.f, .6f)) * force *
                             (.72f + .80f * s.power) * (impact_.buckshot ? 1.35f : 1.f) *
                             (1.f - .55f * smooth(g.leanAge / leanTime)));
    }
    if (pulled) {
        // Whatever part of the shot's push points away from the drop fades as
        // the body commits, and in its place the body is kept moving toward
        // the drop at a stumbling pace: a speed to hold, not a shove, so the
        // feet can keep up and it walks off rather than being thrown off.
        const float against = std::max(0.f, -shotPlanar.dot(s.edgeDirection));
        lean *= 1.f - commit * against;
        const float pace = 1.15f + .45f * s.power;
        lean += s.edgeDirection * (std::clamp(5.f * (pace - velocity.dot(s.edgeDirection)), 0.f, 4.f) * commit);
    }
    const auto driveDirection = unitOr(lean, shotPlanar);
    s.drive = driveDirection;
    // The body is being driven that way, so it should already want a foot there.
    const auto instant = ground + velocity * btSqrt(std::clamp(comHeight, .45f, 1.5f) / worldGravity());
    const auto capture = instant + lean * .040f;
    const auto hips = jointOrigin(Hips);
    const float hipHeight = n.dot(hips) - groundHeight_;

    btVector3 support = ground;
    if (stanceCount == 2) {
        // Closest point of the segment between the feet.
        const auto a = flat(foot[0]), b = flat(foot[1]);
        const auto span = b - a;
        const float t = span.length2() > 1e-5f ? std::clamp((capture - a).dot(span) / span.length2(), 0.f, 1.f) : .5f;
        support = a + span * t;
    } else if (stanceCount == 1) {
        support = flat(foot[stance[0] ? 0 : 1]);
    }
    // Project the centre of mass a little way into the stride. Estimate how
    // much of the weight each foot carries before trying to spare a hurt knee.
    // Keep the response continuous across liftoff and landing.
    if (adaptive && (g.injuryAge[0] >= 0.f || g.injuryAge[1] >= 0.f)) {
        const auto span = flat(foot[1]) - flat(foot[0]);
        const float rightLoad = stanceCount == 2 ? clamp01((ground + velocity * .065f - flat(foot[0])).dot(span) /
            std::max(.0025f, span.length2())) : (stance[1] ? 1.f : 0.f);
        for (unsigned i = 0; i < 2; ++i) {
            const float load = stance[i] ? (i ? rightLoad : 1.f - rightLoad) : 0.f;
            const float reaction = g.severity[i] * smooth((g.injuryAge[i] - .025f) / .095f);
            const float yield = reaction * (.20f + .80f * load);
            auto& knee = feedback_.kneeYield[i];
            knee += (yield - knee) * (dt * (yield > knee ? 26.f : 9.f));
        }
        const float shift = (feedback_.kneeYield[0] - feedback_.kneeYield[1]) * clamp01(g.strength);
        g.shift += (shift - g.shift) * (dt * 14.f);
        if (stanceCount == 2) {
            const unsigned good = g.shift > 0.f ? 1 : 0;
            support = support.lerp(flat(foot[good]), .60f * std::abs(g.shift));
        }
    }
    const auto error = capture - support;
    const float miss = error.length();

    const float abort = std::clamp(tune.balanceAbort, .5f, 2.f);
    const int budget = g.maxSteps + (pulled ? 3 : 0) + (alive ? 4 : 0);
    // v0.58: a body that is already travelling has its weight well ahead of
    // its feet by definition. That is not yet a lost balance: it gets to try
    // a running step or two before it is given up on. v0.57 ended the stagger
    // of anything moving faster than about 2.5 m/s in its first instant.
    const float reachLimit = (pulled ? 1.15f : .80f) + std::clamp(.45f * (velocity.length() - 1.f), 0.f, 1.6f);
    s.endReason = s.upright < 1.f - .42f * abort ? 1 : hipHeight < g.hipHeight * .60f ? 2 : g.offGround > .22f ? 3 :
                  g.strength < .10f ? 4 : miss > reachLimit * abort ? 5 :
                  (g.steps >= budget && g.swing < 0 && miss > .30f) ? 6 : 0;
    if (alive && !s.endReason) {
        // Caught: both feet down, weight over them, hardly moving, upright.
        const bool steady = g.swing < 0 && stanceCount == 2 && velocity.length() < .32f && miss < .14f &&
                            s.upright > .86f && g.leanAge > .30f;
        g.settled = steady && !g.failing ? g.settled + dt : 0.f;
        if (g.settled > .16f) g.recovered = true;
        if (!g.recovered && g.leanAge > 2.6f) {
            // It has been shuffling for a long time without either catching
            // itself or going down. Call it: standing if it is standing.
            if (stanceCount > 0 && s.upright > .80f && hipHeight > g.hipHeight * .82f) g.recovered = true;
            else s.endReason = 4;
        }
        feedback_.standing = g.recovered;
    }
    if (s.endReason) {
        endStagger();
        return;
    }

    // --- choose a step ------------------------------------------------------
    // legsApartRestep: two planted feet and two straight legs are a truss. If
    // the feet have ended up far apart, the trailing one has to come through
    // or the pelvis cannot follow the body.
    const auto heading = velocity * .5f + lean * .12f + error;
    const float apart = stanceCount == 2 ? (flat(foot[0]) - flat(foot[1])).dot(unitOr(heading, s.forward)) : 0.f;
    const bool restep = std::abs(apart) > .34f && heading.length2() > .0016f && g.sinceStep > .08f;
    if (g.swing < 0 && g.sinceStep > .035f && stanceCount >= 1 && g.steps < budget && (miss > .075f || restep)) {
        const auto along = miss > .02f ? error / miss : unitOr(heading, s.forward);
        int swing;
        if (restep && miss <= .095f) {
            swing = apart > 0.f ? 1 : 0;   // the foot that is behind along the heading
        } else if (stanceCount == 2) {
            const float left = (flat(foot[0]) - support).dot(along), right = (flat(foot[1]) - support).dot(along);
            swing = std::abs(left - right) < .035f ? (g.lastSwing == 0 ? 1 : 0) : (left < right ? 0 : 1);
            if (s.legStrength[swing] > s.legStrength[1 - swing] + .25f && std::abs(left - right) < .12f) swing = 1 - swing;
        } else {
            swing = stance[0] ? 1 : 0;
        }
        // For a lateral hit, open the stance in the direction of travel.
        // Asking the trailing leg to cross the planted leg only produces a
        // tiny shuffle after the anti-crossing clamp below.
        if (adaptive && !pulled && stanceCount == 2 && !restep) {
            const float side = along.dot(s.right);
            const int outside = side > 0.f ? 1 : 0;
            const float width = std::abs((foot[1] - foot[0]).dot(s.right));
            if (std::abs(side) > .70f && s.legStrength[1-outside] > .70f)
                swing = width < .32f ? outside : 1-outside;
        }
        const int planted = 1 - swing;
        if (s.legStrength[swing] > .05f && !detached(swing == 0 ? LeftThigh : RightThigh)) {
            const float speed = velocity.length();
            // predictionTime: step to where the body will be when the foot
            // lands. A strong body oversteps and stops itself; a failing one
            // comes up short, so the stumble carries on into the next step.
            // A body drawn to a drop is not trying to stop: its steps come up
            // short however much its legs can still carry.
            const float reach = pulled ? std::min(clamp01(g.strength), .12f) : clamp01(g.strength);
            auto target = instant + velocity * (.10f + .16f * reach) + along * (.02f + .08f * reach);
            auto stride = target - flat(foot[planted]);
            // Measured compensatory steps are about a third of a metre and
            // longer when the body is moving fast; they are not shuffles.
            const float longest = (.44f + .26f * std::min(speed / 2.f, 1.f)) * std::clamp(tune.stepClampScale, .3f, 1.3f) *
                                  (.55f + .45f * s.legStrength[swing]);
            if (adaptive && !pulled && stanceCount == 2 && along.dot(s.right) * (swing ? 1.f : -1.f) > .70f) {
                // Leave room for the trailing foot to follow the opening step.
                const float width = std::abs((foot[1] - foot[0]).dot(s.right));
                stride += along * std::max(0.f, width + .19f - stride.dot(along));
            }
            if (stride.length() < .16f && miss > .075f) stride = unitOr(stride, along) * .16f;
            if (stride.length() > longest) stride = stride.normalized() * longest;
            // Keep each foot on its own side of the body.
            const auto across = unitOr(planar(s.right, n), right_);
            const float wanted = swing == 0 ? -.12f : .12f;
            const float lateral = stride.dot(across);
            if ((swing == 0 && lateral > wanted) || (swing == 1 && lateral < wanted)) stride += across * (wanted - lateral);
            g.to = flat(foot[planted]) + stride + n * s.ankleHeight[swing];
            if (s.sceneryTrusted && !sceneryRay(g.to + n * .30f, g.to - n * .60f)) {
                // v0.57: the foot it needs would come down on nothing. There
                // is no step to take; the body goes over the edge instead (or
                // against whatever stands between it and the drop).
                const auto shin = n * .30f;
                s.endReason = sceneryRay(flat(foot[planted]) + shin, flat(g.to) + shin) ? 10 : 8;
                endStagger();
                return;
            }
            g.from = foot[swing];
            g.swing = swing;
            g.redirected = g.redirect = false;
            g.swingAge = 0.f;
            const float distance = planar(g.to - g.from, n).length();
            // A swing phase of roughly 0.15 to 0.3 s, as in recorded stepping.
            // v0.58: quicker when the body is already moving fast, as a
            // running step is.
            g.swingTime = std::clamp(.13f + .24f * distance - .035f * std::clamp(speed - 1.5f, 0.f, 3.f), .11f, .30f);
            stance[swing] = false;
            stanceCount = stance[0] + stance[1];
        }
    }

    // --- move the swing foot --------------------------------------------------
    btVector3 swingTarget(0, 0, 0);
    if (g.swing >= 0) {
        const unsigned i = static_cast<unsigned>(g.swing);
        const auto calf = i == 0 ? LeftCalf : RightCalf;
        g.swingAge += dt;
        const float u = clamp01(g.swingAge / g.swingTime);
        // One bounded correction per step. Lock the last third of the
        // swing for touchdown. Blend the new endpoint through the original
        // trajectory, without restarting its clock or moving the planted foot.
        if (g.redirect) {
            g.redirect = false;
            if (adaptive && u < .67f && !pulled && stance[1-i] && s.edgePull < .15f) {
                const auto origin = flat(foot[1-i]);
                const auto across = unitOr(planar(s.right, n), right_);
                const float side = i == 0 ? -1.f : 1.f;
                const float limit = (.44f + .26f * std::min(velocity.length() / 2.f, 1.f)) *
                    std::clamp(tune.stepClampScale, .3f, 1.3f) * (.55f + .45f * s.legStrength[i]);
                const auto predicted = capture + velocity * ((1.f - u) * g.swingTime);
                auto stride = capped(predicted - origin, limit);
                stride += across * (side * std::max(0.f, std::min(.12f, limit) - side * stride.dot(across)));
                const auto goal = origin + capped(stride, limit);
                const auto delta = capped(goal - flat(g.to), .19f * (1.f - u));
                const auto revised = g.to + delta;
                if (delta.length2() > .025f * .025f && (revised-origin).dot(across) * side > .07f &&
                    (!s.sceneryTrusted || sceneryRay(revised + n * .30f, revised - n * .60f))) {
                    g.to = revised;
                    g.redirected = true;
                    ++feedback_.redirectedSteps;
                }
            }
        }
        const float distance = planar(g.to - g.from, n).length();
        swingTarget = g.from.lerp(g.to, smooth(u)) + n * ((.05f + .11f * distance) * 4.f * u * (1.f - u));
        auto& body = *bodies_[calf];
        const auto lever = body.getWorldTransform().getBasis() * footLocal_[i];
        // Track the swing path relative to where the path itself is going, so a
        // fast step is not held back by its own damping term.
        auto pathVelocity = (g.to - g.from) * (6.f * u * (1.f - u) / g.swingTime);
        if (adaptive && (velocity.length2() > 1.55f * 1.55f || std::abs(shotPlanar.dot(s.right)) > .70f)) {
            // Include the vertical derivative during quick or sideways steps.
            // Otherwise damping fights toe clearance even as the target rises.
            pathVelocity += n * std::clamp((.05f + .11f * distance) * 4.f * (1.f - 2.f * u) / g.swingTime, -1.25f, 1.25f);
        }
        const auto pull = capped((swingTarget - foot[i]) * 900.f - (body.getVelocityInLocalPoint(lever) - pathVelocity) * 56.f, 170.f) *
                          (specs[calf].mass * (.45f + .55f * g.strength));
        body.applyForce(pull, lever);
        bodies_[Hips]->applyCentralForce(-pull);
        // Give a late shoe a few ticks to find contact before abandoning
        // the step. A missed plant cannot take weight or count as a catch.
        const bool late = adaptive && u >= 1.f && !feedback_.feet[i] && clearance[i] > .085f;
        const bool landed = (!late && u >= 1.f) || (u > .55f && clearance[i] < .02f);
        if (late && g.swingAge > g.swingTime + .058f) {
            g.swing = -1;
            g.sinceStep = 0.f;
        }
        if (landed) {
            g.plant[i] = flat(foot[i]);
            g.lastSwing = g.swing;
            g.swing = -1;
            ++g.steps;
            g.sinceStep = 0.f;
        }
    }

    // --- no vaulting -------------------------------------------------------------
    // v0.58.1: a stumbling body never gains height. A moving body whose leading
    // foot is planted ahead of it pivots over that stiff leg like a pole
    // vaulter, and a body that starts a few centimetres into the floor is
    // lifted out of it; either reads as a small jump just before the fall. A
    // real knee gives instead. Whatever upward speed the body picks up while
    // it staggers is pressed out of it here.
    {
        const float rising = feedback_.velocity.dot(n);
        if (rising > 0.f) {
            const auto press = -n * (s.mass * std::min(18.f * rising, 1.6f * worldGravity()));
            bodies_[Hips]->applyCentralForce(press * .60f);
            bodies_[Chest]->applyCentralForce(press * .40f);
        }
    }

    // --- carry the weight through the stance legs ------------------------------
    // The pelvis sits lower the longer the stride it is standing over.
    const float spread = stanceCount == 2 ? (flat(foot[0]) - flat(foot[1])).length() : 0.f;
    const float droop = g.hipHeight * (.83f + .17f * clamp01(g.strength)) - .06f * clamp01(miss / .35f) -
                        .10f * clamp01((spread - .30f) / .50f);
    if (stanceCount > 0) {
        float capacity = 0.f;
        std::array<float, 2> share{};
        for (unsigned i = 0; i < 2; ++i) if (stance[i]) {
            share[i] = s.legStrength[i] / ((flat(foot[i]) - ground).length() + .06f);
            share[i] *= 1.f - .65f * feedback_.kneeYield[i];
            capacity = std::max(capacity, s.legStrength[i]);
        }
        const float total = share[0] + share[1];
        if (total > 0.f && adaptive) {
            const float loaded = (share[0] * feedback_.kneeYield[0] + share[1] * feedback_.kneeYield[1]) / total;
            capacity *= 1.f - .38f * loaded;
        }
        const float vertical = bodies_[Hips]->getLinearVelocity().dot(n);
        // Hold the standing height while there is strength to speak of, then
        // let go quickly: legs fail late and all at once, they do not sag
        // evenly from the first moment.
        // v0.58: a living body low on strength sags sooner, so a badly hurt
        // one goes down instead of shuffling.
        const float carry = smooth(g.strength / (alive || g.startedAlive ? .50f : .42f)) * (.35f + .65f * capacity);
        // Softer height hold than v0.42: the pelvis is allowed to drop into a
        // long step and rise out of it instead of gliding at one height.
        const float lift = std::clamp(carry * s.mass * (worldGravity() * .95f + 40.f * (droop - hipHeight) - 9.f * vertical),
                                      0.f, 1.7f * s.mass * worldGravity());
        // A weak ankle strategy only: the feet, not a hidden hand, must catch
        // the body. While the lean is driving the body there is no braking term
        // at all; once it stops, a little, so a strong body can still settle.
        const float driven = clamp01(lean.length() / 1.5f);
        // v0.58: a living body that is no longer being driven brakes with its
        // legs, harder the more it has left, and stops within a step or two.
        // A dying one keeps the weak ankle strategy and stumbles on.
        const float brake = 1.3f + (alive ? 3.4f * clamp01(g.strength) : 0.f);
        const auto sideways = capped((planar(support - ground, n) * 5.f - velocity * (brake * (1.f - driven))) * (carry * s.mass),
                                     (alive ? .34f : .20f) * lift);
        const auto drive = capped(lean * s.mass, .55f * std::max(lift, .35f * s.mass * worldGravity()));
        const auto force = n * lift + sideways + drive;
        bodies_[Hips]->applyCentralForce(force * .60f);
        bodies_[Chest]->applyCentralForce(force * .40f);
        for (unsigned i = 0; i < 2; ++i) if (stance[i] && total > 0.f) {
            const auto calf = i == 0 ? LeftCalf : RightCalf;
            auto& body = *bodies_[calf];
            const auto lever = body.getWorldTransform().getBasis() * footLocal_[i];
            const float weight = share[i] / total;
            // The shoe is rigid with the shin (this body has no ankle joint).
            // A real foot carries the load under the body's centre of mass,
            // anywhere from heel to toe, without levering the shin. Put the
            // reaction there, and pass on only part of it; the remainder is the
            // declared cheat.
            const auto toe = unitOr(planar(body.getWorldTransform().getBasis() *
                calibration_.shoes[i].getBasis().getColumn(0), n), s.forward);
            const float roll = std::clamp((ground + velocity * .08f - flat(foot[i])).dot(toe), -.04f, .14f);
            body.applyForce(-force * (weight * .55f), lever + toe * roll);
            // footSlipCompensation: hold a planted foot against the solver's creep.
            auto slip = planar(g.plant[i] - flat(foot[i]), n);
            if (slip.length2() > .13f * .13f) { g.plant[i] = flat(foot[i]); slip.setZero(); }
            const auto grip = capped((slip * 480.f - planar(body.getVelocityInLocalPoint(lever), n) * 38.f) * specs[calf].mass,
                                     .55f * weight * lift);
            body.applyForce(grip, lever);
        }
    }

    // --- stayUpright ----------------------------------------------------------
    {
        // Lean with the motion and sag as the strength goes.
        // A body stumbling forward pitches well forward over its feet; going
        // backward or sideways it cannot lean nearly as far without falling.
        const float ahead = clamp01(unitOr(velocity + lean * .3f, s.forward).dot(s.forward));
        const auto tilt = capped(velocity * (.20f + .30f * ahead) + lean * (.05f * ahead), .32f + .30f * ahead) +
                          driveDirection * ((1.f - clamp01(g.strength)) * .34f);
        const auto wanted = unitOr(n + tilt + s.right * (.30f * g.shift), n);
        auto axis = s.hipsUp.cross(wanted);
        const float sine = axis.length();
        const float angle = std::min(btAtan2(sine, s.hipsUp.dot(wanted)), .9f);
        if (sine > 1e-5f) axis /= sine; else axis.setZero();
        const float k = tune.shotUprightStiffness * 2.2f;
        auto& body = *bodies_[Hips];
        const auto spin = body.getAngularVelocity();
        const auto tumbling = planar(spin, n);
        const float inertia = 5.5f * (.35f + .65f * clamp01(g.strength)) * (stanceCount > 0 ? 1.f : .35f);
        body.applyTorque(capped((axis * (k * k * angle) - tumbling * (2.f * k)) * inertia, 220.f));
        // v0.57: keep facing the way the body faced. Planted feet do this for
        // a person; here nothing did, so a twist from a hit became a turn of
        // the whole body that the stepping then carried round. The torso can
        // still twist against the pelvis and comes back.
        const float hold = std::clamp(tune.headingHold, 0.f, 10.f);
        if (hold > 0.f) {
            const auto facing = unitOr(planar(s.forward, n), g.heading);
            const float turn = std::atan2(n.dot(facing.cross(g.heading)), facing.dot(g.heading));
            const float rate = spin.dot(n);
            const float yawInertia = 1.6f * (.35f + .65f * clamp01(g.strength)) * (stanceCount > 0 ? 1.f : .3f);
            body.applyTorque(n * std::clamp(yawInertia * (hold * hold * turn - 2.f * hold * rate), -55.f, 55.f));
        }
    }

    // --- legs -------------------------------------------------------------------
    const float legK = tune.legStiffness;
    for (unsigned i = 0; i < 2; ++i) {
        const auto thigh = i == 0 ? LeftThigh : RightThigh;
        const auto hip = jointOrigin(thigh);
        const float power = s.tone * s.legStrength[i];
        if (static_cast<int>(i) == g.swing) {
            driveLeg(i, hip, swingTarget, legK, 1.f, power);
        } else {
            // Ask the stance leg for the length that would put the hips back
            // at their standing height; a sagging pelvis is an extension error.
            const float bend = feedback_.kneeYield[i];
            driveLeg(i, hip + n * (droop - hipHeight - .14f * bend), foot[i], legK, 1.f, power * .8f);
            // A straight knee resting on its stop is a strut that needs no
            // muscle at all. As the strength goes, take the knee off the stop
            // so a failing leg folds instead of propping the body up.
            const auto calf = static_cast<Part>(thigh + 1);
            // v0.58.1: the same for a body being carried up and over a planted
            // leg by its own speed. The knee gives; the body does not vault.
            const float vaulting = clamp01(feedback_.velocity.dot(n) / .22f);
            const float failing = std::max(1.f - clamp01(g.strength * 1.25f) * s.legStrength[i], vaulting);
            if (failing > 0.f && joints_[calf - 1] && !detached(calf)) {
                const auto axis = unitOr(bodies_[thigh]->getWorldTransform().getBasis() * s.hingeAxis[calf], s.right);
                const auto unlock = axis * ((34.f + 60.f * vaulting) * failing + 20.f * bend);
                bodies_[calf]->applyTorque(unlock);
                bodies_[thigh]->applyTorque(-unlock);
            }
        }
    }
}

// ---------------------------------------------------------------------------
// Per-step control
// ---------------------------------------------------------------------------

// A sliding landing can turn into a roll only while a surface can supply
// traction. During a brief loss of contact over a step keep the tuck, but
// apply no impulse. Neither the animation nor a timer pushes the body forward.
void Ragdoll::updateRollContact() {
    auto& s=nm_;
    const auto& tune=euphoriaTuning();
    const bool flight=impact_.playerFlight || impact_.kind==ImpactKind::Vehicle ||
                      impact_.kind==ImpactKind::Explosion;
    const bool eligible=flight && tune.momentumRoll && s.vitality>.5f && !cuts_ &&
        !s.overVoid && s.behaviour!=Behaviour::Calm && s.behaviour!=Behaviour::Passive;
    const auto planarV=planar(feedback_.velocity,groundNormal_);
    const float speed=planarV.length();
    if (eligible && !s.rollStarted && s.rollLoad>0.f && speed>2.2f) {
        s.rollStarted=true;
        // Lead with the lower shoulder. Use the lateral travel on a level landing.
        const float tilt=s.right.dot(groundNormal_);
        s.rollSide=std::abs(tilt)>.045f ? (tilt>0.f ? -1.f : 1.f) :
            (s.right.dot(planarV)<0.f ? -1.f : 1.f);
    }
    if (s.rollStarted) s.rollAge+=fixedStep;
    const bool active=eligible && s.rollStarted && s.rollAge<1.15f && speed>1.15f &&
        (s.torsoTouching || (s.airTime<.09f && s.height<.65f));
    feedback_.rolling=active;
    // Lower drag only through the fast part of a landing. The ordinary
    // material is restored as soon as the slide slows or control is lost.
    const bool slide=eligible && speed>2.6f && s.rollAge<.72f &&
        (torsoContactAt_<0.f || s.rollStarted);
    if (s.sliding!=slide) {
        s.sliding=slide;
        for (auto& b:bodies_) {
            b->setFriction(slide ? .54f : .84f);
            b->setRollingFriction(slide ? .035f : .09f);
        }
    }
    if (!active) { s.rollBlend=0.f; return; }
    s.rollBlend=smooth(s.rollAge/.11f)*smooth((1.15f-s.rollAge)/.38f)*smooth((speed-1.15f)/2.f);
    s.behaviour=feedback_.behaviour=Behaviour::RollUp;
    if (s.rollLoad<=0.f) return;
    auto& b=*bodies_[s.rollPart];
    const auto lever=s.rollPoint-b.getCenterOfMassPosition();
    if (!(lever.length2()<.48f*.48f)) return;
    const auto tangent=planar(b.getVelocityInLocalPoint(lever),s.rollNormal);
    const float slip=tangent.length();
    if (!(slip>.08f && slip<60.f && tangent.dot(planarV)>0.f)) return;
    const auto direction=tangent/slip;
    // Friction opposes actual slip. Clamp to a fraction of the impulse
    // which would stop this contact, so the correction cannot reverse it.
    const float inverse=b.computeImpulseDenominator(s.rollPoint,direction);
    if (!(inverse>1e-5f)) return;
    const float impulse=std::min({.24f*s.rollLoad,.40f*slip/inverse,4.5f});
    b.applyImpulse(-direction*impulse,lever);
    feedback_.rollImpulse+=impulse;
}

void Ragdoll::controlBody() {
    const auto& tune = euphoriaTuning();
    auto& s = nm_;
    if (!tune.enabled || !s.ready) {
        feedback_.behaviour = Behaviour::Legacy;
        if (elapsed_ < 1.2f) controlMuscles();
        return;
    }
    senseBody();
    senseScenery();
    updateRollContact();
    const auto& n = groundNormal_;
    const bool alive = s.vitality > .5f;
    const auto relaxArms = [&] {
        for (auto& control : feedback_.control) { control.action = ArmAction::Relaxed; control.effort = 0.f; }
    };
    const auto damp = [&](float linear, float angular) {
        for (auto& body : bodies_) body->setDamping(linear, angular);
    };
    feedback_.reachArm = -1;
    feedback_.spin = 0.f;
    const bool wasBraced = feedback_.braced;
    feedback_.braced = false;

    if (s.behaviour == Behaviour::Passive || s.behaviour == Behaviour::Calm) {
        if (s.behaviour == Behaviour::Passive && !s.stagger.used && !alive && elapsed_ < 1.2f &&
            !(impact_.continuingFall && impact_.kind == ImpactKind::Collapse)) {
            // Headshots and decapitations keep the v0.41 support-loss sequence.
            controlMuscles();
            return;
        }
        releaseLegacyMotors();
        relaxArms();
        // v0.42 switched to resting damping the moment the effort ended, which
        // slowed a body that was still in the air. Keep it free while it moves
        // and bring the resting damping in as it comes to a stop.
        const float moving = impact_.continuingFall && impact_.kind == ImpactKind::Collapse ? 0.f :
            smooth((feedback_.velocity.length() - .35f) / 1.4f);
        damp(mix(.24f, .03f, moving), mix(.72f, .10f, moving));
        topplePerched();
        return;
    }

    // --- the shot performance, shared by every active behaviour --------------
    const float t = s.shotAge;
    const float dirForward = s.shotDirection.dot(s.forward), dirSide = s.shotDirection.dot(s.right);
    const float exaggerate = (.10f + .22f * s.power) * (impact_.buckshot ? 1.5f : 1.f) * (1.f - smooth(t / .22f));
    const float painEnvelope = smooth(t / .2f) * (1.f - smooth((t - .2f - s.painTime) / (alive ? 1.5f : .6f)));
    const float pain = .16f * s.painGain * painEnvelope;
    float spineForward = dirForward * exaggerate, spineSide = dirSide * exaggerate;
    if (s.wound == Chest || s.wound == Hips) {
        // Shot in the front: fold over the wound. Shot in the back: arch away
        // from it for a moment, then sag forward with the travel.
        spineForward += dirForward > .35f ?
            -pain * .6f * (1.f - smooth((t - .25f) / .30f)) + pain * .5f * smooth((t - .40f) / .40f) :
            pain * (s.wound == Hips ? 1.25f : 1.f);
        spineSide += s.woundSide * pain * .45f;
    } else if (isArm(s.wound)) {
        spineForward += pain * .30f;
        spineSide += s.woundSide * pain * .60f;
    } else if (isLeg(s.wound)) {
        spineForward += pain * .70f;
        spineSide += s.woundSide * pain * .35f;
    }
    const float loosen = t < tune.weaknessHold ? tune.initialWeakness :
        mix(tune.initialWeakness, 1.f, smooth((t - tune.weaknessHold) / std::max(.05f, tune.weaknessRamp)));
    const float neckK = mix(tune.neckStiffnessHit, tune.neckStiffness, smooth((t - .08f) / .4f));
    float headForward = 0.f, headSide = 0.f;
    btVector3 lookDirection(0, 0, 0);
    bool look = false;
    if (t >= tune.lookAtWoundFrom && t < tune.lookAtWoundTo && s.wound != Head) {
        headForward = .40f;
        headSide = s.woundSide * .25f;
    } else if (t >= tune.lookAtWoundTo && t < tune.lookAtShooterTo) {
        look = true;
        lookDirection = -s.shotDirection;
    }

    // shockSpin, decaying, strongest on the chest and halved toward the hips.
    if (std::abs(s.spin) > .5f) {
        const float airborne = s.contacts == 0 ? .5f : 1.f;
        // shockSpinMaxTwistVel: once the chest is already turning this fast
        // the way the spin pushes, the spin adds nothing more.
        const float turning = bodies_[Chest]->getAngularVelocity().dot(s.up) * (s.spin > 0.f ? 1.f : -1.f);
        const float room = 1.f - smooth((turning - .6f * tune.spinMaxTwistVel) / std::max(.2f, .4f * tune.spinMaxTwistVel));
        const float torque = s.spin * .16f * airborne * clamp01(s.tone * 1.5f) * room;
        bodies_[Chest]->applyTorque(s.up * torque);
        bodies_[Hips]->applyTorque(s.up * (torque * tune.shockSpinPerComponent));
        feedback_.spin = torque;
        s.spin *= std::exp(-tune.shockSpinDecay * fixedStep);
    } else {
        s.spin = 0.f;
    }

    if (s.behaviour == Behaviour::Legacy) {
        if (elapsed_ < 1.2f) controlMuscles();
        if (!alive && elapsed_ > .45f && elapsed_ < 1.6f && s.upright > .55f && s.height > .62f) {
            // v0.49 safety net: a dead body does not stand. The v0.41 reflex
            // only asks the knees to bend with a small motor, and a body that
            // happens to be balanced can stay up on locked knees. If it is
            // still upright after 0.45 s, take each loaded knee off its stop.
            for (unsigned i = 0; i < 2; ++i) {
                const auto thigh = i == 0 ? LeftThigh : RightThigh;
                const auto calf = static_cast<Part>(thigh + 1);
                if (!joints_[calf - 1] || detached(calf) || !feedback_.feet[i]) continue;
                const float ramp = smooth((elapsed_ - .45f - (i == 0 ? 0.f : .06f)) / std::clamp(tune.kneeGiveTime, .08f, .6f));
                const auto axis = unitOr(bodies_[thigh]->getWorldTransform().getBasis() * s.hingeAxis[calf], s.right);
                const auto push = axis * (75.f * ramp);
                bodies_[calf]->applyTorque(push);
                bodies_[thigh]->applyTorque(-push);
            }
        }
        if (s.tone <= .01f) topplePerched();
        if (s.tone > .01f && impact_.kind == ImpactKind::Gunshot) {
            // The dying torso still flinches around the wound for a moment.
            driveSpine(spineForward, spineSide, tune.catchTorsoStiffness, tune.shotBodyDamping, s.tone * loosen * .7f);
            driveHead(headForward * .6f, headSide * .6f, nullptr, neckK, s.tone * .7f);
        }
        return;
    }

    releaseLegacyMotors();
    const bool landed = torsoContactAt_ >= 0.f;
    {
        // Muscles do the damping while the body is active. Bullet's own body
        // damping is kept low so limbs keep their momentum, and rises only
        // once the torso is down and the body is slowing.
        const float moving = smooth((feedback_.velocity.length() - .30f) / 1.3f);
        const float lin = landed ? mix(alive ? .14f : .20f, .04f, moving) : .02f;
        const float ang = landed ? mix(alive ? .40f : .55f, .12f, moving) : .06f;
        damp(lin, ang);
    }

    const auto reachTarget = [&] {
        // A hand cannot get behind the back or round the far side of an arm.
        // Hold the same spot on the side of the body that faces forward, which
        // for a shot from behind is where the bullet would have come out.
        const auto& body = *bodies_[s.wound];
        const auto centre = body.getCenterOfMassPosition();
        auto offset = body.getWorldTransform() * s.woundLocal - centre;
        const float depth = offset.dot(s.forward);
        if (depth < 0.f) offset -= s.forward * (2.f * depth);
        if (isArm(s.wound)) offset = s.forward * specs[s.wound].radius + planar(offset, s.forward) * .3f;
        feedback_.wound = centre + offset + s.forward * .03f;
        return feedback_.wound;
    };
    const bool mayReach = tune.reachForWound && s.reachArm >= 0 && impact_.kind == ImpactKind::Gunshot &&
        t > s.reachDelay && s.reachHeld < tune.shotGrabTime && !detached(s.wound);

    // Let the shot land first. Only recover the original aiming direction of
    // an armed, living NPC. Never acquire a new target or fire a weapon here.
    const bool longGun = impact_.grip == Grip::LongGun;
    const bool grip = tune.woundAim && alive && !s.weaponLost && impact_.grip != Grip::None &&
        impact_.kind==ImpactKind::Gunshot && !detached(RightUpperArm) && !detached(RightForearm) &&
        impact_.armStrength[1]>.4f && (!longGun || (!detached(LeftUpperArm) && !detached(LeftForearm) &&
        impact_.armStrength[0]>.4f)) && finite(impact_.aimDirection) && impact_.aimDirection.length2()>.01f;
    const bool floorAim = s.behaviour==Behaviour::OnGround && s.forward.dot(n)>.25f &&
        s.groundTime>.28f && s.quietTime<s.groundLength-.40f && feedback_.velocity.length2()<1.f;
    const auto sight = grip ? unitOr(impact_.aimDirection,forward_) : forward_;
    const bool armed = grip && t>.21f && (floorAim || (s.behaviour==Behaviour::Stagger &&
        s.forward.dot(sight)>.32f && s.stagger.strength>.22f && s.upright>.72f && s.edgePull<.15f));
    const auto raiseWeapon = [&](unsigned index,float effort) {
        // If the body has rolled onto its back, lift the elbow off the road.
        const auto line = unitOr(sight + n*(floorAim ? .45f : .015f),s.forward);
        const auto shoulder = jointOrigin(RightUpperArm);
        auto goal = shoulder + line*(longGun ? .34f : .55f) - s.right*(longGun ? .10f : .05f);
        if (index==0) goal += line*.15f - s.right*.095f - n*.04f;
        if (s.recoilTime>0.f) goal += (n*.115f-line*.085f)*smooth(s.recoilTime/.19f);
        const float ramp=smooth((t-.21f)/.17f)*(floorAim ? smooth((s.groundTime-.28f)/.18f) : 1.f);
        driveArm(index,goal,index==1 ? ArmAction::Aim : ArmAction::SupportGrip,
                 15.f,.93f,effort*(.18f+.82f*ramp));
    };
    // The free hand can still hold a torso wound during a sidearm aim.
    const int reaching = armed && !longGun && !isArm(s.wound) && !isLeg(s.wound) ? 0 : s.reachArm;
    switch (s.behaviour) {
    case Behaviour::Stagger: {
        runStagger();
        if (!s.stagger.active) { relaxArms(); break; }
        const float body = s.tone * loosen;
        driveSpine(spineForward, spineSide, tune.shotBodyStiffness, tune.shotBodyDamping, body);
        holdAgainstGravity(Chest, body * .6f);
        if (armed) driveHead(.04f,0.f,&sight,neckK,s.tone,tune.neckDamping);
        else driveHead(headForward, headSide, look ? &lookDirection : nullptr, neckK, s.tone, tune.neckDamping);

        const auto velocity = planar(feedback_.velocity, n);
        const float speed = velocity.length();
        // How hard the body is fighting for balance: its speed, how fast the
        // torso is tipping, and how recently it was hit.
        const float unrest = clamp01(speed / .9f + planar(bodies_[Chest]->getAngularVelocity(), n).length() * .18f +
                                     .6f * (1.f - smooth(t / .35f)));
        const auto going = unitOr(velocity, s.shotDirection);
        // Couple the free arm to the moving leg. Reaching for the wound
        // and holding a weapon still take precedence over counterbalance.
        const auto& gait = s.stagger;
        const float phase = tune.adaptiveReactions && impact_.kind == ImpactKind::Gunshot && gait.swing >= 0 ?
            clamp01(gait.swingAge / gait.swingTime) : 0.f;
        const float linkage = std::max({smooth((speed - 1.55f) / .65f), smooth(std::abs(gait.shift) / .10f),
            gait.redirected ? 1.f : 0.f, smooth((std::abs(going.dot(s.right)) - .65f) / .25f)});
        const float beat = 4.f * phase * (1.f - phase) * linkage;
        s.brace.seen = false;
        if (tune.braceWall) {
            const auto open = [&](int i) { return !(armed && (i == 1 || longGun)) && !(mayReach && i == reaching) &&
                !detached(i ? RightUpperArm : LeftUpperArm) && !detached(i ? RightForearm : LeftForearm) && impact_.armStrength[i] > .4f; };
            senseWall(going, open(0), open(1));
        }
        for (unsigned i = 0; i < 2; ++i) {
            if (armed && (i==1 || longGun)) { raiseWeapon(i,s.tone); continue; }
            if (s.brace.seen && static_cast<int>(i) == s.brace.arm) {
                driveArm(i, s.brace.point + s.brace.normal * .02f, ArmAction::Brace, 17.f, .9f, s.tone);
                leanOnWall();
                if (feedback_.braced && !wasBraced && s.brace.held < .02f) ++feedback_.braces;
                continue;
            }
            if (mayReach && static_cast<int>(i) == reaching) {
                s.reachHeld += fixedStep;
                feedback_.reachArm = reaching;
                // The clutching hand is a deliberate act; it recovers from the
                // flinch sooner than the rest of the upper body.
                // A fast, slightly under-damped reach: the hand arrives in a
                // few tenths of a second and settles onto the wound.
                driveArm(i, reachTarget(), ArmAction::Wound, 15.f, .75f, s.tone * (.65f + .35f * loosen));
                continue;
            }
            // armsOutOnPush. An arm is thrown out and up against the direction
            // the body is going, as a counterweight, and circles (windmills)
            // once the body is travelling. Loose for the first instant, so the
            // arm is first left behind by the jolt and then recovers.
            const float side = i == 0 ? -1.f : 1.f;
            const auto upper = i == 0 ? LeftUpperArm : RightUpperArm;
            const auto shoulder = jointOrigin(upper);
            const float wheel = clamp01((speed - .7f) / .9f);
            const float angle = s.phase * (SIMD_2_PI / .46f) + (i == 0 ? 0.f : 2.6f);
            const auto forwardOfTravel = -going;
            auto target = shoulder + s.right * (side * (.14f + .30f * unrest)) - s.up * (.46f - .52f * unrest) +
                          forwardOfTravel * (.06f + .26f * unrest);
            target += (forwardOfTravel * std::cos(angle) + n * std::sin(angle)) * (.22f * wheel * (1.f - beat));
            if (beat > 0.f) {
                const float opposite = static_cast<int>(i) == gait.swing ? -1.f : 1.f;
                const auto stride = capped(planar(gait.to - gait.from, n), .55f);
                const auto counter = shoulder + stride * (.73f * opposite) +
                    s.right * (side * .26f) - n * (.18f - .14f * opposite);
                target = target.lerp(counter, beat * .85f);
            }
            driveArm(i, target, wheel > .2f ? ArmAction::Flail : ArmAction::Balance, 10.f + 4.f * unrest,
                     tune.armDamping, s.tone * (.35f + .65f * loosen));
        }
        break;
    }
    case Behaviour::Falling: {
        // catchFall: torso 9, legs 6, arms 15.
        const float power = s.tone;
        const auto travel = unitOr(planar(feedback_.velocity, n) + (s.up - n * s.upright) * 1.4f, impact_.direction);
        const float backward = clamp01(-travel.dot(s.forward));
        const float forward = clamp01(travel.dot(s.forward));
        // Round the back and tuck the chin going backward; hold the face off
        // the ground going forward.
        // Going forward the body first folds at the waist, the way a person
        // pitches over failing legs, and only arches to keep the face up once
        // it is close to the ground.
        const float high = smooth((s.height - .55f) / .35f);
        const bool towardEdge = s.edgePull > .25f && !s.overVoid && t < s.stagger.leanTime + 1.f;
        if (impact_.kind == ImpactKind::Gunshot && s.stagger.used && (t < s.stagger.leanTime || towardEdge) && high > 0.f) {
            // The lean does not stop because the balance did (GTA IV keeps it
            // for 0.6 to 1.2 s). On a body that is no longer supported it acts
            // on the torso, so the body goes over the way it was being driven
            // rather than whichever way its knees happened to fold.
            const auto along = s.drive.length2() > .5f ? s.drive : unitOr(planar(s.shotDirection, n), s.forward);
            const float push = worldGravity() * std::tan(std::clamp(tune.shotLeanAmount, 0.f, .6f)) *
                std::max(std::clamp(tune.shotForce, 0.f, 2.f), towardEdge ? .6f : 0.f) * (.72f + .80f * s.power) *
                (1.f - .55f * smooth(t / s.stagger.leanTime));
            bodies_[Chest]->applyCentralForce(along * (push * 30.f * high * clamp01(power * 1.6f)));
        }
        driveSpine(spineForward + .32f * backward + forward * (.26f * high - .10f * (1.f - high)), spineSide,
                   tune.catchTorsoStiffness, 1.f, power * loosen);
        driveHead(.55f * backward - .35f * forward + headForward * .4f, headSide * .4f, nullptr, tune.neckStiffness, power);
        // Let the loaded knee fold ahead of the other one. Keep the hand on
        // the injury briefly as support disappears, then free it for landing.
        const bool phased = tune.stagedCollapse && !alive && s.stagger.used && !s.edgeFall &&
            !s.overVoid && !landed && !cuts_ && s.wound!=Head && impact_.kind==ImpactKind::Gunshot;
        const float sinceLoss = elapsed_-s.relaxFrom;
        const float drop = tune.adaptiveReactions ? std::clamp(-feedback_.velocity.dot(n) * .14f, 0.f, .44f) : 0.f;
        const bool clutch = phased && s.reachHeld>.0f && sinceLoss<.19f && s.height>.66f+drop &&
            s.upright>.58f && !s.torsoTouching && forward<.8f;
        for (unsigned i = 0; i < 2; ++i) {
            if (((alive && backward > .4f) || (clutch && !feedback_.arms[i])) &&
                mayReach && static_cast<int>(i) == s.reachArm) {
                s.reachHeld += fixedStep;
                feedback_.reachArm = s.reachArm;
                driveArm(i, reachTarget(), ArmAction::Wound, 11.f, 1.f, power * loosen);
            } else {
                catchFallArm(i, tune.catchArmStiffness, power);
            }
            const auto thigh = i == 0 ? LeftThigh : RightThigh;
            const auto calf = static_cast<Part>(thigh + 1);
            const float leg = power * s.legStrength[i] * .8f;
            // Hips flex as the legs go: over planted feet that pitches the
            // pelvis and torso the way the body was already travelling, so a
            // body moving forward goes down forward instead of sitting back.
            const auto hipTarget = unitOr(-s.hipsUp + s.forward * (.22f + .50f * forward * high), -s.hipsUp);
            muscleSwing(thigh, hipTarget, tune.catchLegStiffness + 3.f * forward, 1.f, std::max(leg, .5f * forward * high * power));
            // The legs give way first: a body that has stopped balancing must
            // not be left perched on two locked knees. One knee leads.
            const bool lead = i==static_cast<unsigned>(s.leadKnee);
            const float delay = lead ? 0.f : phased ? (isLeg(s.wound) ? .105f : .075f) : .05f;
            const float onset = phased && !lead ? smooth((sinceLoss-delay)/.04f) : 1.f;
            const float giving = s.upright > .55f && s.height > .62f ?
                onset * (1.f-smooth((sinceLoss-delay)/std::clamp(tune.kneeGiveTime,.1f,1.f))) : 0.f;
            muscleHinge(calf, .85f + .25f * (i == 0 ? forward : backward) + .35f * giving,
                        tune.catchLegStiffness + 5.f * giving, 1.f, std::max(leg, .75f * giving));
            if (giving > 0.f && joints_[calf - 1] && !detached(calf)) {
                // The muscle above is sized to swing a free shin. Unlocking a
                // loaded knee takes a real push; apply it as a bounded torque.
                const auto axis = unitOr(bodies_[thigh]->getWorldTransform().getBasis() * s.hingeAxis[calf], s.right);
                const auto push = axis * (95.f * giving);
                bodies_[calf]->applyTorque(push);
                bodies_[thigh]->applyTorque(-push);
            }
        }
        break;
    }
    case Behaviour::Airborne: {
        // highFall / explosion: windmill the arms, pedal the legs.
        const float power = s.tone;
        driveSpine(.10f, 0.f, tune.airBodyStiffness, 1.f, power);
        const auto ahead = unitOr(feedback_.velocity, s.forward);
        driveHead(.15f, 0.f, &ahead, tune.neckStiffness, power);
        for (unsigned i = 0; i < 2; ++i) {
            const float side = i == 0 ? -1.f : 1.f;
            const auto upper = i == 0 ? LeftUpperArm : RightUpperArm;
            const float arm = s.phase * (SIMD_2_PI / std::max(.3f, tune.windmillPeriod * .5f)) + (i == 0 ? 0.f : 2.3f);
            const auto target = jointOrigin(upper) + s.right * (side * .30f) + s.up * .05f +
                (s.forward * std::cos(arm) + s.up * std::sin(arm)) * .26f;
            driveArm(i, target, ArmAction::Flail, tune.windmillStiffness, 1.f, power);
            const auto thigh = i == 0 ? LeftThigh : RightThigh;
            const float leg = s.phase * tune.pedalSpeed + (i == 0 ? 0.f : SIMD_PI);
            const auto direction = unitOr(-s.up + s.forward * (.20f + .50f * std::sin(leg)) + s.right * (side * .10f), -s.up);
            muscleSwing(thigh, direction, tune.pedalStiffness, 1.f, power * s.legStrength[i]);
            muscleHinge(static_cast<Part>(thigh + 1), .55f + .45f * std::cos(leg), tune.pedalStiffness, 1.f, power * s.legStrength[i]);
        }
        break;
    }
    case Behaviour::RollUp: {
        // bodyRollUp: tuck while the body is still sliding or tumbling.
        const float power = s.tone;
        const float roll=s.rollBlend;
        const float shoulder=s.rollSide*roll;
        driveSpine(.45f+.12f*roll, -.23f*shoulder, tune.rollUpStiffness, 1.f, power);
        driveHead(.60f+.12f*roll, -.16f*shoulder, nullptr, tune.neckStiffness, power);
        for (unsigned i = 0; i < 2; ++i) {
            const float side = i == 0 ? -1.f : 1.f;
            const float lead=side*shoulder;
            const auto target = jointOrigin(Chest) + s.up * (.20f+.06f*lead) + s.forward * (.20f-.06f*lead)
                              + s.right * (side * .16f-.092f*shoulder);
            driveArm(i, target, ArmAction::Protect, tune.rollUpStiffness, 1.f, power);
            const auto thigh = i == 0 ? LeftThigh : RightThigh;
            muscleSwing(thigh, unitOr(-s.up * .45f + s.forward + s.right * (side * .12f), s.forward),
                        tune.rollUpStiffness, 1.f, power * s.legStrength[i]);
            muscleHinge(static_cast<Part>(thigh + 1), 1.45f + (i == 0 ? .12f : -.12f) + .35f*lead, tune.rollUpStiffness, 1.f,
                        power * s.legStrength[i]);
        }
        break;
    }
    case Behaviour::OnGround: {
        // Injured on the ground: hold the wound, draw the knees, breathe. The
        // envelope fades the effort out so the body is quiet for the get-up.
        const float fade = 1.f - smooth((s.quietTime - s.groundLength + .45f) / .45f);
        const float power = s.tone * fade * (.55f + .45f * smooth(s.groundTime / .25f));
        const float facing = s.forward.dot(n);                 // +1 on the back, -1 on the front
        const float back = std::sin(s.phase * SIMD_2_PI / std::max(.4f, tune.writheBackPeriod));
        const float k = tune.writheStiffness, d = tune.writheDamping;
        driveSpine((facing > -.3f ? .16f : -.06f) + .08f * back + pain, s.woundSide * .10f, k, 1.f, power * .8f);
        const auto toShooter = -s.shotDirection;
        driveHead(facing > .2f ? .35f + .10f * back : -.25f, 0.f,
                  armed ? &sight : impact_.kind == ImpactKind::Gunshot ? &toShooter : nullptr, 9.f, power * .8f);
        for (unsigned i = 0; i < 2; ++i) {
            const float side = i == 0 ? -1.f : 1.f;
            if (armed && (i==1 || longGun)) {
                raiseWeapon(i,power*.86f);
            } else if (mayReach && static_cast<int>(i) == reaching) {
                s.reachHeld += fixedStep * .5f;
                feedback_.reachArm = reaching;
                driveArm(i, reachTarget(), ArmAction::Wound, 10.f, 1.f, power);
            } else if (facing < -.3f) {
                // Face down: get a hand under the shoulder.
                catchFallArm(i, 10.f, power * .7f);
            } else {
                const auto target = jointOrigin(i == 0 ? LeftUpperArm : RightUpperArm) + s.right * (side * .30f) -
                                    s.up * .22f + s.forward * .10f;
                driveArm(i, target, ArmAction::Protect, 8.f, 1.f, power * .45f);
            }
            const auto thigh = i == 0 ? LeftThigh : RightThigh;
            const float leg = .5f + .5f * std::sin(s.phase * SIMD_2_PI / std::max(.4f, tune.writheLegPeriod) + (i == 0 ? 0.f : 2.4f));
            const float draw = facing > -.3f ? .25f + .50f * leg : .10f * leg;
            muscleSwing(thigh, unitOr(-s.up + s.forward * draw + s.right * (side * .08f), -s.up), k, d,
                        power * s.legStrength[i] * .7f);
            muscleHinge(static_cast<Part>(thigh + 1), .30f + .75f * leg * (facing > -.3f ? 1.f : .5f), k, d,
                        power * s.legStrength[i] * .7f);
        }
        break;
    }
    case Behaviour::Dying:
        performLastMoments();
        break;
    case Behaviour::Kneeling:
        performKneel();
        break;
    default:
        relaxArms();
        break;
    }
}

// ---------------------------------------------------------------------------
// Down on the knees (v0.73)
//
// The commonest end of a stagger in the v0.72 log was "pelvis dropped": the
// legs go while the torso is still upright. A person then lands on the knees
// and stays there a moment. The support is the same declared cheat the stagger
// uses, and it can only hold up what is already over the knees.
// ---------------------------------------------------------------------------

void Ragdoll::startKneel() {
    auto& s = nm_;
    if (!euphoriaTuning().kneel || s.vitality > .5f || impact_.kind != ImpactKind::Gunshot || cuts_ || s.wound == Head) return;
    if (s.endReason != 2 && s.endReason != 4 && s.endReason != 6 && s.endReason != 5) return;
    const auto velocity = planar(feedback_.velocity, groundNormal_);
    if (s.upright < .74f || velocity.length() > 1.9f || s.overVoid || s.edgePull > .20f) return;
    if (lastRandom() > (impact_.buckshot ? .20f : .46f)) return;
    s.kneel.active = true;
    s.kneel.age = 0.f;
    s.kneel.length = .9f + 1.5f * lastRandom();
    s.kneel.side = lastRandom() * 2.f - 1.f;
}

void Ragdoll::performKneel() {
    auto& s = nm_;
    auto& q = s.kneel;
    const auto& n = groundNormal_;
    const auto& tune = euphoriaTuning();
    q.age += fixedStep;
    feedback_.knelt = q.age;
    const auto hips = jointOrigin(Hips);
    const float hipHeight = n.dot(hips) - groundHeight_;
    const auto velocity = planar(feedback_.velocity, n);
    const bool done = q.age >= q.length;
    if (done || s.upright < .55f || cuts_ || s.overVoid || velocity.length() > 2.6f || feedback_.velocity.dot(n) > 1.2f || detached(Head)) {
        q.active = false;
        s.relaxFrom = elapsed_;
        s.relaxTone = done ? .55f : .7f;
        // It goes over forward, or to the side it was already leaning to.
        if (done) {
            const auto over = unitOr(s.forward * (.55f + .5f * std::abs(q.side)) + s.right * q.side * .9f, s.forward);
            bodies_[Chest]->setAngularVelocity(capped(bodies_[Chest]->getAngularVelocity() + n.cross(over) * 1.5f, 6.f));
            bodies_[Hips]->setAngularVelocity(capped(bodies_[Hips]->getAngularVelocity() + n.cross(over) * .9f, 6.f));
        }
        return;
    }
    const float power = s.tone;
    // Sway: the balance is going.
    const float u = q.age / q.length, sway = std::sin(q.age * 4.1f + q.side * 3.f) * (.05f + .12f * u);
    const auto leaning = unitOr(n + s.forward * (.10f + .16f * u) + s.right * (sway + .10f * q.side * u), n);

    // Fold: knees forward and down, shins back along the ground.
    btVector3 knees(0, 0, 0); int counted = 0;
    float target = 0.f;
    for (unsigned i = 0; i < 2; ++i) {
        const auto thigh = i == 0 ? LeftThigh : RightThigh, calf = static_cast<Part>(thigh + 1);
        const float side = i == 0 ? -1.f : 1.f;
        muscleSwing(thigh, unitOr(-n + s.forward * .16f + s.right * (side * .14f), -n), 14.f, 1.f, 1.1f * power);
        muscleHinge(calf, 1.62f, 14.f, 1.f, 1.1f * power);
        knees += jointOrigin(calf); ++counted;
        target += s.thighLength[i];
        if (hipHeight > s.thighLength[i] + .16f && joints_[calf - 1] && !detached(calf)) {
            // Off its stop first: the same push the fall uses.
            const auto axis = unitOr(bodies_[thigh]->getWorldTransform().getBasis() * s.hingeAxis[calf], s.right);
            bodies_[calf]->applyTorque(axis * 80.f);
            bodies_[thigh]->applyTorque(axis * -80.f);
        }
    }
    knees /= static_cast<float>(counted);
    target = target / counted * .93f + .085f;
    const float strength = clamp01(power / .55f);
    // Brake the drop onto the knees, then sit on them.
    const float vertical = bodies_[Hips]->getLinearVelocity().dot(n);
    const float near = smooth((target + .20f - hipHeight) / .20f);
    const float lift = std::clamp(near * strength * s.mass * (worldGravity() * .90f + 55.f * (target - hipHeight) - 9.f * vertical), 0.f, 1.5f * s.mass * worldGravity());
    const auto toKnees = planar(knees - feedback_.center, n) + s.forward * .02f;
    const auto steady = capped((toKnees * 22.f - velocity * 5.5f) * (s.mass * strength), .55f * std::max(lift, .25f * s.mass * worldGravity()));
    const auto force = n * lift + steady;
    bodies_[Hips]->applyCentralForce(force * .62f);
    bodies_[Chest]->applyCentralForce(force * .38f);
    for (const auto calf : {LeftCalf, RightCalf}) bodies_[calf]->applyCentralForce(-steady * .25f);
    auto axis = s.hipsUp.cross(leaning);
    const float sine = axis.length(), angle = std::min(btAtan2(sine, s.hipsUp.dot(leaning)), .9f);
    if (sine > 1e-5f) axis /= sine; else axis.setZero();
    bodies_[Hips]->applyTorque(capped((axis * (70.f * angle) - planar(bodies_[Hips]->getAngularVelocity(), n) * 15.f) * (5.5f * strength), 260.f));

    // Fold over the wound; the head sinks.
    driveSpine(.12f + .20f * u, s.woundSide * .10f + sway * .6f, 11.f, 1.f, power);
    driveHead(.18f + .42f * smooth((u - .25f) / .5f), s.woundSide * .12f + sway, nullptr, 8.f, power * .85f);
    for (unsigned i = 0; i < 2; ++i) {
        const float side = i == 0 ? -1.f : 1.f;
        const auto upper = i == 0 ? LeftUpperArm : RightUpperArm;
        if (tune.reachForWound && s.reachArm == static_cast<int>(i) && !detached(s.wound)) {
            feedback_.reachArm = s.reachArm;
            const auto& body = *bodies_[s.wound];
            const auto centre = body.getCenterOfMassPosition();
            auto offset = body.getWorldTransform() * s.woundLocal - centre;
            const float depth = offset.dot(s.forward);
            if (depth < 0.f) offset -= s.forward * (2.f * depth);
            feedback_.wound = centre + offset + s.forward * .03f;
            driveArm(i, feedback_.wound, ArmAction::Wound, 12.f, .9f, power);
        } else {
            const auto hang = jointOrigin(upper) - n * .44f + s.right * (side * .13f) + s.forward * (.10f + .10f * u);
            driveArm(i, hang, ArmAction::Protect, 7.f, .8f, power * .5f);
        }
    }
}

// ---------------------------------------------------------------------------
// A hand to the wall (v0.73)
// ---------------------------------------------------------------------------

bool Ragdoll::sceneryHit(const btVector3& from, const btVector3& to, btVector3& point, btVector3& normal) const {
    if (!sceneryBody_ || !sceneryShape_ || !finite(from) || !finite(to)) return false;
    btCollisionWorld::ClosestRayResultCallback hit(from, to);
    btTransform start, end;
    start.setIdentity(); start.setOrigin(from);
    end.setIdentity(); end.setOrigin(to);
    btCollisionWorld::rayTestSingle(start, end, sceneryBody_.get(), sceneryShape_.get(), sceneryBody_->getWorldTransform(), hit);
    if (!hit.hasHit() || !finite(hit.m_hitPointWorld) || hit.m_hitNormalWorld.length2() < .01f) return false;
    point = hit.m_hitPointWorld;
    normal = hit.m_hitNormalWorld.normalized();
    if (normal.dot(to - from) > 0.f) normal = -normal;
    return true;
}

void Ragdoll::senseWall(const btVector3& going, bool leftFree, bool rightFree) {
    auto& b = nm_.brace;
    const auto& n = groundNormal_;
    if (!leftFree && !rightFree) { b.arm = -1; return; }
    b.probe -= fixedStep;
    const auto chest = bodies_[Chest]->getCenterOfMassPosition();
    if (b.probe <= 0.f) {
        // Eight looks a second: where it is going, then either side.
        b.probe = .12f;
        int arm = -1; float nearest = .86f; btVector3 normal(0, 0, 1);
        for (int look = 0; look < 3; ++look) {
            const auto direction = look == 0 ? unitOr(planar(going, n), nm_.forward) : unitOr(planar(nm_.right, n), nm_.right) * (look == 1 ? 1.f : -1.f);
            btVector3 p, m;
            if (!sceneryHit(chest, chest + direction * .86f, p, m) || std::abs(m.dot(n)) > .35f) continue;
            const float distance = (chest - p).dot(m);
            if (distance >= nearest) continue;
            const float side = (-m).dot(nm_.right);
            int use = side > .20f ? 1 : side < -.20f ? 0 : (rightFree ? 1 : 0);
            if (!(use ? rightFree : leftFree)) use = 1 - use;
            // An arm cannot reach a wall behind the other shoulder.
            if (!(use ? rightFree : leftFree) || (use ? side : -side) < -.55f) continue;
            nearest = distance; arm = use; normal = m;
        }
        if (arm != b.arm) b.held = 0.f;
        b.arm = arm; b.normal = normal;
    }
    if (b.arm < 0) return;
    const auto shoulder = jointOrigin(b.arm ? RightUpperArm : LeftUpperArm);
    btVector3 p, m;
    if (!sceneryHit(shoulder, shoulder - b.normal * .80f + n * .03f, p, m)) { b.arm = -1; return; }
    b.seen = true; b.point = p;
    b.distance = (chest - p).dot(b.normal);
}

void Ragdoll::leanOnWall() {
    auto& s = nm_;
    auto& b = s.brace;
    if ((hand(static_cast<unsigned>(b.arm)) - b.point).length() > .17f) { b.held = std::max(0.f, b.held - fixedStep); return; }
    feedback_.braced = true;
    feedback_.bracePoint = b.point; feedback_.braceNormal = b.normal;
    const auto velocity = feedback_.velocity;
    // The arm is a strut: it stops the body running into the wall and lets it
    // lean there. It pushes only away from the wall, and friction only slows.
    const float into = -velocity.dot(b.normal);
    const float push = std::clamp(12.f * (.44f - b.distance) + 5.5f * into, 0.f, 6.5f);
    const auto along = planar(velocity, groundNormal_) - b.normal * planar(velocity, groundNormal_).dot(b.normal);
    const auto force = (b.normal * push - along * 1.4f) * (s.mass * clamp01(s.tone));
    bodies_[Chest]->applyCentralForce(force * .65f);
    bodies_[Hips]->applyCentralForce(force * .35f);
    b.held += fixedStep;
    // Leaning costs less than balancing. Up to about a second and a half more.
    if (s.vitality <= .5f && b.held < 3.f) s.stagger.age = std::max(0.f, s.stagger.age - fixedStep * .5f);
}

// ---------------------------------------------------------------------------
// Last moments (v0.72)
//
// The game has already counted the ped as dead; this is only what its body
// does before it lies still. Everything is scaled by one falling envelope, so
// it always ends limp, and the caller can end it early to free a solver.
// ---------------------------------------------------------------------------

float Ragdoll::lastRandom() {
    auto& state = nm_.last.seed;
    state ^= state << 13; state ^= state >> 17; state ^= state << 5;
    return static_cast<float>(state & 0xffffu) / 65535.f;
}

void Ragdoll::endLastMoments() {
    auto& l = nm_.last;
    if (nm_.kneel.active) nm_.kneel.length = std::min(nm_.kneel.length, nm_.kneel.age + .1f);
    if (l.active) l.length = std::min(l.length, l.age + .25f);
    else { l.decided = true; l.length = 0.f; }
}

bool Ragdoll::updateLastMoments(bool down, float speed) {
    auto& s = nm_;
    auto& l = s.last;
    const float scale = std::clamp(euphoriaTuning().lastMoments, 0.f, 2.f);
    if (!(scale > 0.f)) return false;
    if (!l.decided) {
        if (!down || s.groundTime < .16f || speed > 1.7f || s.height > .60f) return false;
        l.decided = true;
        const bool shot = impact_.kind == ImpactKind::Gunshot, beaten = impact_.kind == ImpactKind::Shove;
        const float roll = lastRandom(), stretch = lastRandom(), face = lastRandom();
        l.lead = lastRandom();
        l.rate = .85f + .35f * lastRandom();
        // Not everyone lingers: a hit to the chest or a shotgun often ends it.
        const float chance = impact_.buckshot ? .45f : s.wound == Chest ? .72f : .88f;
        if (!(shot || beaten) || (shot && s.wound == Head) || cuts_ || impact_.severingCuts || roll > chance) return false;
        l.length = (2.5f + 5.f * stretch * stretch) * scale * (impact_.buckshot ? .7f : 1.f);
        l.crawler = euphoriaTuning().crawl && face < .80f && l.length > 2.7f && !isLeg(s.wound);
        l.roller = !l.crawler && roll < .62f * chance;
        l.active = true;
    }
    if (!l.active) return false;
    l.age += fixedStep;
    // A car, a blast, a drop or a cut takes over from here.
    if (l.age >= l.length || cuts_ || s.overVoid || speed > 3.f || s.height > .85f) {
        l.active = false;
        l.endedAt = elapsed_;
        s.relaxFrom = elapsed_ - 10.f;   // nothing of the fall's effort comes back
        s.stagger.used = true;
        feedback_.crawling = false;
        return false;
    }
    const float u = l.age / l.length;
    const float weaken = mix(1.f, .42f, smooth(u / .90f));
    const float fade = smooth(l.age / .35f) * smooth((l.length - l.age) / std::min(.9f, .3f * l.length));
    s.tone = weaken * fade * std::clamp(euphoriaTuning().strength, .5f, 1.5f);
    feedback_.dyingLength = l.length;
    feedback_.dyingAge = l.age;
    return true;
}

void Ragdoll::performLastMoments() {
    auto& s = nm_;
    auto& l = s.last;
    const auto& tune = euphoriaTuning();
    const auto& n = groundNormal_;
    const float u = l.age / std::max(.1f, l.length), power = s.tone;
    const float facing = s.forward.dot(n);                          // +1 on the back, -1 face down
    // Everything slows as it weakens. Phase is integrated in closed form.
    const float clock = l.age * l.rate * (1.f - .28f * u);
    const float breath = std::sin(clock * SIMD_2_PI / 1.35f) * (1.f - .55f * u);
    const float headLeft = 1.f - smooth((u - .45f) / .30f);          // the head gives up first
    const float k = tune.writheStiffness, d = tune.writheDamping;

    const bool crawling = l.crawler && facing < -.25f && u > .10f && u < .72f && l.dragged < .9f;
    feedback_.crawling = crawling;
    const float stroke = clock / 1.25f + l.lead;                     // one arm per stroke
    const int pulling = static_cast<int>(std::floor(stroke)) & 1;
    const float beat = stroke - std::floor(stroke);
    const float reachOut = 1.f - smooth((beat - .30f) / .20f);       // 1 reaching, 0 pulling

    // Fold a little round the wound, and heave with each breath.
    const float fold = facing > -.25f ? .20f + .10f * breath : crawling ? -.10f : -.03f + .07f * breath;
    // A slow writhe from side to side, out of step with the breathing.
    const float writhe = std::sin(clock * SIMD_2_PI / 2.7f + 6.f * l.lead) * (1.f - .4f * u);
    driveSpine(fold, s.woundSide * .16f + (crawling ? (pulling ? .20f : -.20f) * (1.f - beat) : .20f * writhe), k * 1.2f, 1.f, power);
    if (l.roller && !crawling && facing < .35f && u > .08f && u < .60f && l.age < 3.2f && s.torsoTouching) {
        // Turn over toward the hurt side. Speed-limited, like a tired body.
        const float way = l.lead < .5f ? -1.f : 1.f;
        const float turning = bodies_[Chest]->getAngularVelocity().dot(s.up) * way;
        const float turn = std::clamp((1.7f - turning) * 60.f, 0.f, 78.f) * way * smooth((l.age - .3f) / .4f) * power;
        bodies_[Chest]->applyTorque(s.up * (turn * .6f));
        bodies_[Hips]->applyTorque(s.up * (turn * .4f));
    }
    const auto toShooter = -s.shotDirection;
    const bool looks = !crawling && u > .16f && u < .50f && impact_.kind == ImpactKind::Gunshot;
    driveHead(facing > .2f ? .30f + .12f * breath : crawling ? -.35f : -.12f, s.woundSide * .10f,
              looks ? &toShooter : nullptr, 8.f, power * .8f * headLeft);

    const bool hold = tune.reachForWound && s.reachArm >= 0 && impact_.kind == ImpactKind::Gunshot && !detached(s.wound) && u < .80f;
    for (unsigned i = 0; i < 2; ++i) {
        const float side = i == 0 ? -1.f : 1.f;
        const auto upper = i == 0 ? LeftUpperArm : RightUpperArm;
        if (crawling) {
            // Reach past the head, plant the forearm, draw it back to the ribs.
            const bool mine = static_cast<int>(i) == pulling;
            const float out = mine ? reachOut : .25f;
            const auto target = jointOrigin(upper) + s.up * mix(-.20f, .42f, out) + s.right * (side * .13f) -
                                n * (mine && beat > .22f ? .16f : .07f);
            driveArm(i, target, ArmAction::Protect, 11.f, 1.f, power * (mine ? 1.f : .5f));
        } else if (hold && static_cast<int>(i) == s.reachArm) {
            feedback_.reachArm = s.reachArm;
            // reachTarget()'s rule: the side of the body that faces forward.
            const auto& body = *bodies_[s.wound];
            const auto centre = body.getCenterOfMassPosition();
            auto offset = body.getWorldTransform() * s.woundLocal - centre;
            const float depth = offset.dot(s.forward);
            if (depth < 0.f) offset -= s.forward * (2.f * depth);
            if (isArm(s.wound)) offset = s.forward * specs[s.wound].radius + planar(offset, s.forward) * .3f;
            feedback_.wound = centre + offset + s.forward * .03f;
            driveArm(i, feedback_.wound, ArmAction::Wound, 10.f, 1.f, power);
        } else if (facing < -.25f) {
            catchFallArm(i, 9.f, power * .55f * (.6f + .4f * breath));   // tries to push up, and cannot
        } else {
            const auto target = jointOrigin(upper) + s.right * (side * (.34f + .06f * breath)) - s.up * .20f + s.forward * .06f;
            driveArm(i, target, ArmAction::Protect, 7.f, 1.f, power * .40f);
        }
        // One leg works while the other lies nearly still.
        const auto thigh = i == 0 ? LeftThigh : RightThigh;
        const bool lead = (l.lead < .5f) == (i == 0);
        const float swing = .5f + .5f * std::sin(clock * SIMD_2_PI / (lead ? 1.9f : 3.1f) + (lead ? 0.f : 1.7f));
        const float busy = lead ? 1.f : .35f;
        const float draw = facing > -.25f ? (.12f + .85f * swing) * busy : .10f * swing * busy;
        const float open = facing > -.25f ? .10f : .10f + .42f * swing * busy;   // face down the knee comes out to the side
        muscleSwing(thigh, unitOr(-s.up + s.forward * draw + s.right * (side * open), -s.up),
                    k * 1.25f, d, power * s.legStrength[i] * 1.5f);
        muscleHinge(static_cast<Part>(thigh + 1), .16f + 1.35f * swing * busy * (facing > -.25f ? 1.f : .55f), k * 1.25f, d,
                    power * s.legStrength[i] * 1.5f);
    }

    if (!crawling || reachOut > .6f || !s.torsoTouching) return;
    // The drag itself. A capsule forearm cannot grip a pavement, so the pull is
    // a declared cheat: a push along the ground toward the head that only ever
    // brings the body up to a crawling pace. Walls and kerbs still stop it.
    const auto ahead = planar(s.up, n);
    if (ahead.length2() < .25f) return;
    const auto along = ahead.normalized();
    const float pace = .52f * (1.f - .5f * u) * smooth(power / .35f);
    const float now = feedback_.velocity.dot(along);
    const float push = std::clamp((pace - now) * 40.f, 0.f, 15.f);
    for (const auto part : {Chest, Hips, LeftThigh, RightThigh, LeftCalf, RightCalf, Head})
        if (!detached(part)) bodies_[part]->applyCentralForce(along * (push * specs[part].mass));
    l.dragged += std::max(0.f, now) * fixedStep;
    feedback_.crawled = l.dragged;
}

}  // namespace ragdoll
