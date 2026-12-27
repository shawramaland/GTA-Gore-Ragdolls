// Behaviour-layer suite (v0.42): muscles, shot performance, physical stagger,
// catch fall, thrown flail and the living on-ground phase.
// Run with a file name to dump one CSV row per frame for the stick-figure
// renderer in tools/render_falls.py.

#include "StandingPose.h"
#include "Ragdoll.h"
#include "EuphoriaTuning.h"
#include "Gore.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <string>

namespace {
using namespace ragdoll;
const btVector3 up(0, 0, 1);
bool passed = true;
void check(bool value, const std::string& message) {
    if (!value) { passed = false; std::cerr << "FAIL: " << message << '\n'; }
}

using ragdoll::fixture::standing;
using ragdoll::fixture::tips;

struct Setup {
    std::string name;
    Impact impact;
    float yaw = 0.f, slope = 0.f, lean = 0.f;   // lean: initial pitch about the body's right axis
    float groundDrop = 0.f;                     // ground this far below the feet
    btVector3 origin{0, 0, 0};
    float seconds = 6.f;   // a stagger delays the fall by a second or more
    int extraShots = 0, cutAt = -1;
    float dieAt = -1.f;
};

struct Result {
    bool finite = true, sawStagger = false, sawFalling = false, sawAirborne = false, sawRollUp = false;
    bool sawGround = false, sawCalm = false, sawLegacy = false, sawPassive = false;
    bool sawWoundArm = false, sawFlail = false, sawBrace = false, sawProtect = false;
    unsigned steps = 0;
    float staggerEnd = 0.f, toneEnd = -1.f, calmAt = -1.f, readyAt = -1.f, performedUntil = 0.f;
    float largestFrame = 0.f, lowest = 10.f, drift = 0.f, chestEnd = 10.f, closestHand = 10.f, maxSpin = 0.f;
    float chestAtStaggerEnd = 0.f, maxEffortAfterRelax = 0.f, peakTwist = 0.f, hipsPeak = 0.f;
    btVector3 travel{0, 0, 0}, endLocal{0, 0, 0};
    bool readyWhilePerforming = false;
    // v0.49 tempo: how fast and how far, not only whether.
    float stride = 0.f, peakSpeed = 0.f, handAt = -1.f, downAt = -1.f, earlyChest = 0.f;
    float retainedAt = -1.f;   // when the game would have stopped simulating this corpse
};

Result run(const Setup& setup, int fps, std::FILE* out = nullptr, int scenario = 0) {
    const btQuaternion turn = btQuaternion(up, setup.yaw) * btQuaternion({1, 0, 0}, setup.slope);
    const btTransform place(turn, setup.origin);
    const auto normal = quatRotate(turn, up);
    const btQuaternion pitch({1, 0, 0}, setup.lean);
    const btTransform tip(pitch, btVector3(0, 0, 1) - quatRotate(pitch, {0, 0, 1}));
    auto pose = standing();
    for (auto& bone : pose) bone = place * (tip * bone);
    const auto move = [&](const btVector3& v) { return place * (tip * v); };
    const PoseTips placed{move(tips.leftHand), move(tips.rightHand), move(tips.leftFoot), move(tips.rightFoot)};
    auto impact = setup.impact;
    impact.direction = quatRotate(turn, impact.direction);
    impact.velocity = quatRotate(turn, impact.velocity);

    Ragdoll body(pose, normal, setup.origin - normal * setup.groundDrop, impact, &placed);
    Result result;
    Pose previous = body.bonePose(), late;
    const auto start = previous[Hips].getOrigin();
    float strideSum = 0.f;
    int strides = 0, lastSwing = -1;
    float stillFor = 0.f;
    btVector3 swingStart(0, 0, 0);
    const int frames = static_cast<int>(setup.seconds * fps);
    for (int frame = 1; frame <= frames; ++frame) {
        const float age = static_cast<float>(frame) / fps;
        if (setup.extraShots && (frame == static_cast<int>(.35f * fps) || (setup.extraShots > 1 && frame == static_cast<int>(.70f * fps)))) {
            const auto chest = body.bonePose()[Chest].getOrigin();
            body.hit(Chest, chest + quatRotate(turn, {.06f, .12f, .12f}), impact.direction, 7.f);
        }
        if (setup.cutAt >= 0 && frame == static_cast<int>(.4f * fps)) body.detach(cutBit(static_cast<Part>(setup.cutAt)));
        if (setup.dieAt >= 0.f && frame == static_cast<int>(setup.dieAt * fps)) body.setVitality(0.f);
        // v0.57: the game stops simulating a corpse that has reported settled
        // for 0.8 s and keeps its pose (RagdollPool::retainIfSettled). Without
        // that here, "comes to rest" was also judging slow creep that no
        // player can see because the body is no longer simulated by then.
        const bool corpse = impact.vitality <= .5f || (setup.dieAt >= 0.f && age > setup.dieAt);
        stillFor = corpse && body.settled() ? stillFor + 1.f / fps : 0.f;
        if (stillFor < .8f) body.advance(1.f / fps);
        else if (result.retainedAt < 0.f) result.retainedAt = age;
        const auto current = body.bonePose();
        const auto t = transformPoseTips(pose, current, placed);
        const auto& f = body.fallFeedback();
        switch (f.behaviour) {
            case Behaviour::Stagger: result.sawStagger = true; result.staggerEnd = age; break;
            case Behaviour::Falling: result.sawFalling = true; break;
            case Behaviour::Airborne: result.sawAirborne = true; break;
            case Behaviour::RollUp: result.sawRollUp = true; break;
            case Behaviour::OnGround: result.sawGround = true; break;
            case Behaviour::Calm: result.sawCalm = true; if (result.calmAt < 0.f) result.calmAt = age; break;
            case Behaviour::Legacy: result.sawLegacy = true; break;
            case Behaviour::Passive: result.sawPassive = true; break;
        }
        if (f.behaviour == Behaviour::Stagger) {
            result.chestAtStaggerEnd = normal.dot(current[Chest].getOrigin() - setup.origin);
            auto pelvis = (current[Hips].getOrigin() - previous[Hips].getOrigin()) * static_cast<float>(fps);
            pelvis -= normal * pelvis.dot(normal);
            result.peakSpeed = std::max(result.peakSpeed, static_cast<float>(pelvis.length()));
            if (f.swingFoot != lastSwing) {
                const btVector3 feet[2]{t.leftFoot, t.rightFoot};
                if (lastSwing >= 0) {
                    auto moved = feet[lastSwing] - swingStart;
                    moved -= normal * moved.dot(normal);
                    strideSum += moved.length();
                    ++strides;
                }
                if (f.swingFoot >= 0) swingStart = feet[f.swingFoot];
                lastSwing = f.swingFoot;
            }
        }
        if (result.handAt < 0.f && f.reachArm >= 0 && ((f.reachArm == 0 ? t.leftHand : t.rightHand) - f.wound).length() < .20f)
            result.handAt = age;
        if (result.downAt < 0.f && normal.dot(current[Chest].getOrigin() - setup.origin) < .38f) result.downAt = age;
        if (age <= .10f) {
            // Peak turning rate of the chest in the first tenth of a second.
            const auto turn = previous[Chest].getRotation().inverse() * current[Chest].getRotation();
            result.earlyChest = std::max(result.earlyChest, static_cast<float>(turn.getAngle()) * fps);
        }
        result.steps = std::max(result.steps, f.steps);
        result.maxSpin = std::max(result.maxSpin, std::abs(f.spin));
        for (unsigned i = 0; i < 2; ++i) {
            const auto& c = f.control[i];
            result.sawWoundArm |= c.action == ArmAction::Wound;
            result.sawFlail |= c.action == ArmAction::Flail;
            result.sawBrace |= c.action == ArmAction::Brace;
            result.sawProtect |= c.action == ArmAction::Protect;
            if (c.action == ArmAction::Wound)
                result.closestHand = std::min(result.closestHand, ((i == 0 ? t.leftHand : t.rightHand) - f.wound).length());
            if (f.behaviour == Behaviour::Passive || f.behaviour == Behaviour::Calm)
                result.maxEffortAfterRelax = std::max(result.maxEffortAfterRelax, c.effort);
        }
        if (body.performing()) {
            result.performedUntil = age;
            result.readyWhilePerforming |= body.readyToGetUp();
        }
        if (result.readyAt < 0.f && body.readyToGetUp()) result.readyAt = age;
        // Early turn of the shoulder line about the vertical, before the
        // stepping has had time to turn the body.
        if (age < .30f) {
            const auto now = current[RightUpperArm].getOrigin() - current[LeftUpperArm].getOrigin();
            const auto then = pose[RightUpperArm].getOrigin() - pose[LeftUpperArm].getOrigin();
            const auto a = now - normal * now.dot(normal), b = then - normal * then.dot(normal);
            if (a.length2() > .001f && b.length2() > .001f)
                result.peakTwist = std::max(result.peakTwist, std::abs(std::atan2(normal.dot(b.cross(a)), a.dot(b))));
        }
        result.hipsPeak = std::max(result.hipsPeak, normal.dot(current[Hips].getOrigin() - start));
        for (unsigned i = 0; i < PartCount; ++i) {
            const auto& point = current[i].getOrigin();
            result.finite &= std::isfinite(point.length2()) && std::isfinite(current[i].getRotation().length2());
            result.largestFrame = std::max(result.largestFrame, (point - previous[i].getOrigin()).length());
            result.lowest = std::min(result.lowest, normal.dot(point - setup.origin));
        }
        if (out) {
            std::fprintf(out, "%d,%.4f", scenario, age);
            for (const auto& bone : current) for (int i = 0; i < 3; ++i) std::fprintf(out, ",%.4f", bone.getOrigin()[i]);
            for (const auto& point : {t.leftHand, t.rightHand, t.leftFoot, t.rightFoot})
                for (int i = 0; i < 3; ++i) std::fprintf(out, ",%.4f", point[i]);
            std::fprintf(out, ",%d,%.3f,%.3f,%u,%d,%d,%d,%d,%.3f\n", static_cast<int>(f.behaviour), f.tone, f.balance,
                         f.steps, f.swingFoot, f.reachArm, static_cast<int>(f.control[0].action),
                         static_cast<int>(f.control[1].action), f.spin);
        }
        previous = current;
        if (frame == static_cast<int>(frames * .8f)) late = current;
    }
    const auto end = body.bonePose();
    result.stride = strides ? strideSum / strides : 0.f;
    result.toneEnd = body.fallFeedback().tone;
    for (unsigned i = 0; i < PartCount; ++i)
        result.drift = std::max(result.drift, (end[i].getOrigin() - late[i].getOrigin()).length());
    result.chestEnd = normal.dot(end[Chest].getOrigin() - setup.origin);
    result.travel = end[Hips].getOrigin() - start;
    result.endLocal = quatRotate(turn.inverse(), result.travel);
    return result;
}

void common(const Setup& setup, const Result& r, int fps, float frameLimit = .38f) {
    const auto label = setup.name + " @" + std::to_string(fps) + " fps: ";
    check(r.finite, label + "pose must stay finite");
    check(r.largestFrame < frameLimit, label + "no joint may jump in one displayed frame (" + std::to_string(r.largestFrame) + ")");
    check(r.lowest > -.18f, label + "no joint may be driven through the floor (" + std::to_string(r.lowest) + ")");
    check(r.drift < .15f, label + "body must come to rest (" + std::to_string(r.drift) + ")");
    check(r.chestEnd < .62f, label + "the fall must finish on the ground (" + std::to_string(r.chestEnd) + ")");
    check(r.maxEffortAfterRelax == 0.f, label + "no arm effort once the body is passive or calm");
}

Impact shot(const btVector3& direction, Part wound, float strength = .35f) {
    Impact impact{ImpactKind::Gunshot, direction, {0, 0, 0}, strength, wound};
    impact.stagger = true;
    return impact;
}

void print(const Setup& setup, int fps, const Result& r) {
    std::printf("%-22s fps %3d steps %u stride %.2f speed %.2f feet %.2fs down %.2fs hand %.2fs/%.2fm travel %+.2f,%+.2f twist %.2f calm %.2f ready %.2f frame %.2f\n",
                setup.name.c_str(), fps, r.steps, r.stride, r.peakSpeed, r.staggerEnd, r.downAt, r.handAt, r.closestHand,
                r.endLocal.x(), r.endLocal.y(), r.peakTwist, r.calmAt, r.readyAt, r.largestFrame);
}

}  // namespace

int main(int argc, char** argv) {
    std::FILE* out = argc > 1 ? std::fopen(argv[1], "w") : nullptr;
    auto& tune = euphoriaTuning();
    const EuphoriaTuning defaults = tune;
    int scenario = 0;

    // ---- dying physical stagger -----------------------------------------
    // The character faces +Y. A shot from the front travels -Y.
    const Setup front{"stagger front", shot({0, -1, 0}, Chest)};
    const Setup back{"stagger back", shot({0, 1, 0}, Chest)};
    const Setup side{"stagger side/arm", shot({1, 0, 0}, LeftUpperArm)};
    const Setup leg{"stagger thigh", shot({0, -1, 0}, RightThigh)};
    Setup turned = front; turned.name = "stagger front yaw"; turned.yaw = 1.1f; turned.origin = {40, -25, 12};
    Setup hill = front; hill.name = "stagger front slope"; hill.slope = .14f;
    Setup multi = front; multi.name = "stagger + 2 bullets"; multi.extraShots = 2;
    Setup offCentre = front; offCentre.name = "stagger off-centre";
    offCentre.impact.hasPoint = true; offCentre.impact.point = {.13f, .10f, 1.45f};
    Setup severed = front; severed.name = "stagger, leg cut"; severed.cutAt = LeftThigh;
    for (int fps : {30, 60, 144}) {
        const bool dump = out && fps == 60;
        const auto f = run(front, fps, dump ? out : nullptr, scenario);
        const auto b = run(back, fps, dump ? out : nullptr, scenario + 1);
        const auto s = run(side, fps, dump ? out : nullptr, scenario + 2);
        const auto l = run(leg, fps, dump ? out : nullptr, scenario + 3);
        const auto t = run(turned, fps), h = run(hill, fps), m = run(multi, fps, dump ? out : nullptr, scenario + 4);
        const auto o = run(offCentre, fps), cut = run(severed, fps);
        common(front, f, fps); common(back, b, fps); common(side, s, fps); common(leg, l, fps);
        common(turned, t, fps); common(hill, h, fps); common(multi, m, fps); common(offCentre, o, fps); common(severed, cut, fps);
        print(front, fps, f); print(back, fps, b); print(side, fps, s); print(leg, fps, l);
        print(turned, fps, t); print(hill, fps, h); print(multi, fps, m); print(offCentre, fps, o); print(severed, fps, cut);

        const Setup* setups[]{&front, &back, &side, &leg, &turned, &hill, &multi};
        const Result* results[]{&f, &b, &s, &l, &t, &h, &m};
        for (unsigned index = 0; index < 7; ++index) {
            const auto& setup = *setups[index];
            const auto& r = *results[index];
            const auto label = setup.name + " @" + std::to_string(fps) + " fps: ";
            check(r.sawStagger, label + "an upright dying body must stagger in physics");
            // Pushed downhill on an 8-degree slope the body can be gone after
            // one step; everywhere else it must take at least two.
            const bool downhill = setup.slope != 0.f;
            check(r.steps >= (downhill ? 1u : 2u) && r.steps <= 8, label + "the stagger must take real catch steps (" + std::to_string(r.steps) + ")");
            check(r.staggerEnd > (downhill ? .25f : .45f) && r.staggerEnd < 1.6f,
                  label + "a dying stagger ends in a bounded time (" + std::to_string(r.staggerEnd) + ")");
            check(r.downAt > 0.f && r.downAt < 2.3f, label + "the body must be on the ground soon after (" + std::to_string(r.downAt) + ")");
            check(r.chestAtStaggerEnd > .85f, label + "the body is still on its feet until the balance ends");
            check(r.sawFalling && r.sawPassive, label + "stagger hands over to a catch fall and then to a passive corpse");
            check(r.toneEnd == 0.f, label + "a corpse has no muscle tone");
            check(r.hipsPeak < .10f, label + "support forces must not launch the pelvis (" + std::to_string(r.hipsPeak) + ")");
            // The shoulder's roll limit stops the hand short of the opposite
            // arm; torso and thigh wounds are within reach.
            const bool arm = setup.impact.wound >= LeftUpperArm && setup.impact.wound <= RightForearm;
            check(r.sawWoundArm && r.closestHand < (arm ? .45f : .30f),
                  label + "a hand must go to the wound (" + std::to_string(r.closestHand) + ")");
        }
        check(f.endLocal.y() < -.25f, "A front shot carries the body backward");
        check(b.endLocal.y() > .25f, "A shot in the back takes the body forward, not back toward the shooter (" + std::to_string(b.endLocal.y()) + ")");
        // Tempo (v0.49). v0.48 measured 0.08 m strides, 0.7 m/s and 0.58 s here.
        check(f.stride > .20f, "Catch steps are strides, not shuffles (" + std::to_string(f.stride) + " m)");
        check(f.peakSpeed > .9f && f.peakSpeed < 3.2f, "A shot body stumbles at a human pace (" + std::to_string(f.peakSpeed) + " m/s)");
        check(f.handAt > 0.f && f.handAt < .55f, "The hand is on the wound within about half a second (" + std::to_string(f.handAt) + " s)");
        check(f.staggerEnd < 1.35f, "A dying body is not kept on its feet (" + std::to_string(f.staggerEnd) + " s)");
        check(s.endLocal.x() > .25f, "A side shot carries the body sideways with the bullet");
        // Each body seeds its own timing from where it stands, so a turned
        // run is a different performance; it must still go the same way.
        check(std::abs(static_cast<int>(t.steps) - static_cast<int>(f.steps)) <= 2 && t.endLocal.y() < -.25f,
              "The stagger follows the character's orientation, not the map axes");
        tune.shockSpin = false;
        const auto still = run(offCentre, fps);
        tune = defaults;
        check(o.maxSpin > 1.f && o.peakTwist > still.peakTwist + .04f,
              "An off-centre torso hit must turn the shoulders (shock spin): " + std::to_string(o.peakTwist) + " vs " + std::to_string(still.peakTwist));
        check(o.peakTwist < 1.0f, "Shock spin stays a twist, not a pirouette (" + std::to_string(o.peakTwist) + ")");
        check(cut.staggerEnd < f.staggerEnd, "Losing a leg ends the stagger early");
    }
    scenario += 5;

    // ---- what must not stagger ---------------------------------------------
    for (int fps : {30, 60, 144}) {
        Setup head{"headshot", shot({0, -1, 0}, Head)};
        const auto h = run(head, fps);
        common(head, h, fps);
        check(!h.sawStagger && !h.sawWoundArm && !h.sawFalling, "A headshot is an immediate limp fall, never a stagger");

        Setup direct{"direct collapse", shot({0, -1, 0}, Chest)};
        direct.impact.stagger = false;
        const auto d = run(direct, fps);
        common(direct, d, fps);
        check(!d.sawStagger && d.sawLegacy && d.toneEnd == 0.f, "Without a stagger request the dying body collapses at once");
        check(d.downAt > 0.f && d.downAt < 1.2f, "A direct collapse reaches the ground in about the time a real fall takes (" + std::to_string(d.downAt) + " s)");

        Setup corpse{"restored corpse", {ImpactKind::Collapse, {0, 1, 0}, {0, 0, 0}, 0.f, Chest, true}};
        corpse.impact.stagger = true;
        const auto c = run(corpse, fps);
        common(corpse, c, fps);
        check(!c.sawStagger && !c.sawFalling && !c.sawLegacy, "A restored corpse stays passive");

        Setup lying = front; lying.name = "already leaning"; lying.lean = -.75f;
        const auto ly = run(lying, fps);
        common(lying, ly, fps);
        check(!ly.sawStagger, "A body that is already toppling cannot start a stagger");

        Setup airborne = front; airborne.name = "airborne"; airborne.groundDrop = 2.f;
        const auto a = run(airborne, fps);
        check(!a.sawStagger && a.finite, "A body with no ground under its feet cannot stagger");

        tune.physicalStagger = false;
        const auto off = run(front, fps);
        tune = defaults;
        common(front, off, fps);
        check(!off.sawStagger && off.sawLegacy, "PhysicalStagger=0 must fall back to the direct collapse");

        tune.enabled = false;
        const auto legacy = run(front, fps);
        tune = defaults;
        check(!legacy.sawStagger && !legacy.sawFalling && !legacy.sawPassive, "Enabled=0 must run only the v0.41 controller");
    }

    // ---- living falls -------------------------------------------------------
    for (int fps : {30, 60, 144}) {
        const bool dump = out && fps == 60;
        Setup fallBack{"living fall back", {ImpactKind::Gunshot, {0, -1, 0}, {0, -1.6f, 0}, .35f, Chest, true}};
        fallBack.impact.vitality = 1.f; fallBack.impact.reflexStrength = .7f; fallBack.lean = .45f;
        Setup fallFront{"living fall front", {ImpactKind::Shove, {0, 1, 0}, {0, 1.8f, 0}, .8f, Chest, true}};
        fallFront.impact.vitality = 1.f; fallFront.lean = -.40f;
        Setup legShot{"living fall, leg", {ImpactKind::Gunshot, {0, -1, 0}, {0, -1.2f, 0}, .35f, LeftThigh, true}};
        legShot.impact.vitality = 1.f; legShot.impact.reflexStrength = .6f; legShot.lean = .40f;
        int living = 0;
        for (const auto* setup : {&fallBack, &fallFront, &legShot}) {
            const auto r = run(*setup, fps, dump ? out : nullptr, scenario + living++);
            common(*setup, r, fps);
            print(*setup, fps, r);
            const auto label = setup->name + " @" + std::to_string(fps) + " fps: ";
            check(r.sawFalling && r.sawGround && r.sawCalm, label + "a living fall catches itself, performs on the ground, then calms");
            check(!r.readyWhilePerforming, label + "get-up must wait for the performance to end");
            check(r.calmAt > 1.0f && r.calmAt < 4.3f, label + "the performance has a bounded length (" + std::to_string(r.calmAt) + ")");
            check(r.readyAt > 0.f && r.readyAt < 4.9f, label + "the body must become ready for the native get-up (" + std::to_string(r.readyAt) + ")");
            check(r.sawBrace || r.sawProtect, label + "the arms must take part in the fall");
        }
        const auto wounded = run(fallBack, fps);
        check(wounded.sawWoundArm && wounded.closestHand < .30f, "A living shot ped holds the wound on the way down or on the ground");
        const auto shoved = run(fallFront, fps);
        check(!shoved.sawWoundArm, "A shove has no wound to reach for");

        Setup dies = fallBack; dies.name = "dies on the ground"; dies.dieAt = 1.0f;
        const auto dead = run(dies, fps);
        common(dies, dead, fps);
        check(dead.sawPassive && !dead.sawCalm && dead.toneEnd == 0.f && dead.performedUntil < 1.0f + 1.f / fps + .02f,
              "Dying mid-performance relaxes the body and ends the performance");

        tune.onGround = false;
        const auto quiet = run(fallBack, fps);
        tune = defaults;
        check(!quiet.sawGround && quiet.sawCalm && quiet.calmAt < wounded.calmAt, "OnGround=0 settles as soon as the body lands");
    }
    scenario += 3;

    // ---- thrown bodies ------------------------------------------------------
    for (int fps : {30, 60, 144}) {
        const bool dump = out && fps == 60;
        Setup blast{"living, blast", {ImpactKind::Explosion, {0, .8f, .6f}, {0, 5.5f, 5.5f}, .8f}};
        blast.impact.vitality = 1.f; blast.seconds = 6.f;
        Setup car{"living, car", {ImpactKind::Vehicle, {0, 1, 0}, {0, 5.f, 1.5f}, .7f}};
        car.impact.vitality = 1.f; car.seconds = 6.f;
        const auto b = run(blast, fps, dump ? out : nullptr, scenario);
        const auto c = run(car, fps, dump ? out : nullptr, scenario + 1);
        common(blast, b, fps, .45f); common(car, c, fps, .45f);
        print(blast, fps, b); print(car, fps, c);
        check(b.sawAirborne && b.sawFlail, "A blast victim windmills in the air");
        check(c.sawAirborne || c.sawRollUp || c.sawFalling, "A car victim is active while thrown");
        check(b.sawCalm && c.sawCalm, "Thrown living bodies still settle for the get-up");
        Setup deadBlast = blast; deadBlast.name = "dead, blast"; deadBlast.impact.vitality = 0.f;
        const auto d = run(deadBlast, fps);
        common(deadBlast, d, fps, .45f);
        check(!d.sawAirborne && !d.sawFlail && !d.sawGround, "A dead blast victim does not flail");
        tune.airFlail = false;
        const auto calm = run(blast, fps);
        tune = defaults;
        check(!calm.sawAirborne && !calm.sawFlail, "AirFlail=0 disables the airborne behaviour");
    }

    // ---- tuning switches ----------------------------------------------------
    {
        tune.reachForWound = false;
        const auto noReach = run(front, 60);
        tune = defaults;
        check(!noReach.sawWoundArm, "ReachForWound=0 keeps both hands for balance");
        tune.shockSpin = false;
        const auto noSpin = run(offCentre, 60);
        tune = defaults;
        check(noSpin.maxSpin == 0.f, "ShockSpin=0 applies no spin torque");
        tune.staggerScale = .5f;
        const auto brief = run(front, 60);
        tune.staggerScale = 1.8f;
        const auto longer = run(front, 60);
        tune = defaults;
        check(brief.staggerEnd < longer.staggerEnd - .3f, "StaggerPercent changes how long the body keeps its feet");
        common(front, brief, 60); common(front, longer, 60);
        // v0.49 settings.
        const auto normal = run(front, 60);
        tune.shotForce = 0.f;
        const auto unpushed = run(front, 60);
        tune.shotForce = 1.8f;
        const auto hard = run(front, 60);
        tune = defaults;
        common(front, unpushed, 60); common(front, hard, 60);
        check(unpushed.peakSpeed < .6f && unpushed.peakSpeed < normal.peakSpeed * .5f && unpushed.downAt > 0.f,
              "ShotForcePercent=0 removes the knock-back; the body flinches and drops where it stood (" +
              std::to_string(unpushed.peakSpeed) + " vs " + std::to_string(normal.peakSpeed) + " m/s on its feet)");
        std::printf("shot force 0 / 1 / 1.8: travel %.2f / %.2f / %.2f m, on feet %.2f / %.2f / %.2f s, peak %.2f / %.2f / %.2f m/s\n",
                    unpushed.endLocal.length(), normal.endLocal.length(), hard.endLocal.length(), unpushed.staggerEnd,
                    normal.staggerEnd, hard.staggerEnd, unpushed.peakSpeed, normal.peakSpeed, hard.peakSpeed);
        check(hard.staggerEnd < normal.staggerEnd || hard.endLocal.length() > normal.endLocal.length(),
              "A higher ShotForcePercent takes the body off its feet sooner or throws it further");
        Setup direct{"direct collapse", shot({0, -1, 0}, Chest)};
        direct.impact.stagger = false;
        const auto earth = run(direct, 60);
        tune.gravityScale = 1.6f;
        const auto heavy = run(direct, 60);
        const auto heavyStagger = run(front, 60);
        tune = defaults;
        common(direct, heavy, 60); common(front, heavyStagger, 60);
        check(heavy.downAt < earth.downAt - .08f, "GravityPercent above 100 brings the body down sooner (" +
              std::to_string(heavy.downAt) + " vs " + std::to_string(earth.downAt) + " s)");
        check(heavyStagger.sawStagger && heavyStagger.steps >= 1, "The stagger still works under a higher gravity");
        tune.snap = 0.f;
        const auto soft = run(front, 60);
        tune = defaults;
        common(front, soft, 60);
        check(soft.earlyChest < normal.earlyChest, "SnapPercent=0 removes the first jolt (" + std::to_string(soft.earlyChest) +
              " vs " + std::to_string(normal.earlyChest) + " rad/s)");

        tune.strength = .5f;
        const auto weak = run(front, 60);
        tune.strength = 1.5f;
        const auto strong = run(front, 60);
        tune = defaults;
        common(front, weak, 60); common(front, strong, 60);
    }

    // ---- randomised robustness ---------------------------------------------
    // Any mix of impact, pose, slope, later bullets, cuts, a wall and a kerb
    // must stay finite and bounded. This checks stability, not appearance.
    {
        std::uint32_t state = 0x9e3779b9u;
        const auto random = [&] { state = state * 1664525u + 1013904223u; return static_cast<float>(state >> 8) / 16777216.f; };
        const ImpactKind kinds[]{ImpactKind::Gunshot, ImpactKind::Gunshot, ImpactKind::Shove, ImpactKind::Vehicle,
                                 ImpactKind::Explosion, ImpactKind::Collapse};
        float worstFrame = 0.f, lowest = 10.f;
        unsigned staggered = 0, runs = 0;
        for (int index = 0; index < 240; ++index, ++runs) {
            const btQuaternion turn = btQuaternion(up, random() * SIMD_2_PI) * btQuaternion({1, 0, 0}, (random() - .5f) * .28f);
            const btVector3 origin((random() - .5f) * 400.f, (random() - .5f) * 400.f, random() * 30.f);
            const btTransform place(turn, origin);
            const auto normal = quatRotate(turn, up);
            const btQuaternion pitch(btVector3(random() - .5f, random() - .5f, 0).normalized(), random() < .5f ? 0.f : (random() - .5f) * 1.2f);
            const btTransform tip(pitch, btVector3(0, 0, 1) - quatRotate(pitch, {0, 0, 1}));
            auto pose = standing();
            for (auto& bone : pose) bone = place * (tip * bone);
            const auto move = [&](const btVector3& v) { return place * (tip * v); };
            const PoseTips placed{move(tips.leftHand), move(tips.rightHand), move(tips.leftFoot), move(tips.rightFoot)};
            Impact impact;
            impact.kind = kinds[static_cast<int>(random() * 6) % 6];
            impact.direction = quatRotate(turn, btVector3(random() - .5f, random() - .5f, (random() - .5f) * .6f));
            impact.velocity = quatRotate(turn, btVector3(random() - .5f, random() - .5f, random() * .5f) * (random() * 8.f));
            impact.strength = random();
            impact.wound = static_cast<Part>(static_cast<int>(random() * PartCount) % PartCount);
            impact.continuingFall = random() < .3f;
            impact.buckshot = impact.kind == ImpactKind::Gunshot && random() < .25f;
            impact.reflexStrength = random();
            impact.armStrength = {{random(), random()}};
            impact.vitality = random() < .5f ? 1.f : 0.f;
            impact.stagger = random() < .7f;
            impact.hasPoint = random() < .3f;
            impact.point = place * btVector3((random() - .5f) * .5f, (random() - .5f) * .5f, .8f + random());
            Ragdoll body(pose, normal, origin, impact, &placed);
            if (random() < .5f) {
                // A wall a short way behind and a kerb in front.
                const auto a = place * btVector3(-2, -.9f, 0), b = place * btVector3(2, -.9f, 0);
                const auto c = place * btVector3(2, -.9f, 2), d = place * btVector3(-2, -.9f, 2);
                const auto e = place * btVector3(-2, .5f, .16f), g = place * btVector3(2, .5f, .16f);
                const auto h = place * btVector3(2, 2.f, .16f), k = place * btVector3(-2, 2.f, .16f);
                body.setWorldGeometry({{a, b, c}, {a, c, d}, {e, g, h}, {e, h, k}});
            }
            const int fps = random() < .34f ? 30 : random() < .5f ? 60 : 144;
            Pose previous = body.bonePose();
            bool finite = true, seen = false;
            for (int frame = 1; frame <= 3 * fps; ++frame) {
                if (random() < 2.5f / fps) {
                    const auto part = static_cast<Part>(static_cast<int>(random() * PartCount) % PartCount);
                    body.hit(part, previous[part].getOrigin(), impact.direction, random() * 9.f, random() < .1f);
                }
                if (random() < .12f / fps) body.detach(cutBit(static_cast<Part>(static_cast<int>(random() * PartCount) % PartCount)));
                if (random() < .10f / fps) body.setVitality(0.f);
                body.advance(1.f / fps);
                const auto current = body.bonePose();
                seen |= body.fallFeedback().behaviour == Behaviour::Stagger;
                for (unsigned i = 0; i < PartCount; ++i) {
                    finite &= std::isfinite(current[i].getOrigin().length2()) && std::isfinite(current[i].getRotation().length2());
                    if (!body.detached(static_cast<Part>(i))) {
                        worstFrame = std::max(worstFrame, (current[i].getOrigin() - previous[i].getOrigin()).length() * fps / 30.f);
                        lowest = std::min(lowest, normal.dot(current[i].getOrigin() - origin));
                    }
                }
                previous = current;
            }
            staggered += seen;
            check(finite, "Randomised run " + std::to_string(index) + " must stay finite");
        }
        std::printf("randomised: %u runs, %u staggered, fastest joint %.2f m per 1/30 s, lowest joint %.2f m\n",
                    runs, staggered, worstFrame, lowest);
        // Blasts in this fixture reach 12 m/s by design (0.40 m per 1/30 s).
        check(worstFrame < .75f, "Randomised runs must not fling a joint (" + std::to_string(worstFrame) + ")");
        check(lowest > -.35f, "Randomised runs must not sink through the ground (" + std::to_string(lowest) + ")");
        check(staggered > 10, "The randomised set must exercise the physical stagger");
    }

    if (out) std::fclose(out);
    std::cout << "Behaviour layer checks " << (passed ? "passed" : "FAILED") << '\n';
    return passed ? 0 : 1;
}
