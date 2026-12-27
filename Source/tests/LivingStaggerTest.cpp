// v0.58: a surviving NPC's hit reaction on the simulated body.
//
// The game is not running here. This drives the physics the way the bridge
// does for a living stagger: the first bullet starts the body with a strength
// taken from the ped's health, later bullets go to hit() with an updated
// strength, a death is setVitality(0), and "standing" in the feedback is where
// the bridge would blend back to the game's animation. What the game does on
// its side of that hand-over can only be seen in the game.
#include "StandingPose.h"
#include "EuphoriaTuning.h"
#include "Ragdoll.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iostream>
#include <string>
#include <vector>

namespace {
using namespace ragdoll;
const btVector3 up(0, 0, 1);
bool passed = true;
void check(bool value, const std::string& message) {
    if (!value) { passed = false; std::cerr << "FAIL: " << message << '\n'; }
}

using ragdoll::fixture::standing;
using ragdoll::fixture::tips;

// ClassicGame.cpp, livingStrength(): health is 0..1 here.
float strengthFor(float health) { return .05f + .85f * std::clamp(health, 0.f, 1.f); }

struct Later { float at; float healthAfter; float impulse = 2.f; };
struct Case {
    std::string name;
    btVector3 direction{0, -1, 0};
    float health = .75f;                 // left after the first bullet
    btVector3 velocity{0, 0, 0};
    std::vector<Later> later{};
    float dieAt = -1.f;
    Part part = Chest;
    float power = .35f;
    int fps = 60;
    bool release = true;                 // stop at "standing", as the bridge does
};
struct Outcome {
    bool finite = true, recovered = false, fell = false, sawGround = false, sawPassive = false, lostStanding = false;
    unsigned steps = 0;
    int reason = 0;
    float onFeet = 0.f, recoveredAt = -1.f, downAt = -1.f, readyAt = -1.f, travel = 0.f;
    float hipsAtRecovery = 0.f, driftAfter = 0.f, largestFrame = 0.f, lowest = 1.f;
};
Outcome run(const Case& c) {
    Impact hit{ImpactKind::Gunshot, c.direction, c.velocity, c.power, c.part};
    hit.stagger = true;
    hit.vitality = 1.f;
    hit.reflexStrength = strengthFor(c.health);
    const auto pose = standing();
    Ragdoll body(pose, up, {0, 0, 0}, hit, &tips);
    check(body.fallFeedback().staggerStart == 1, c.name + ": the stagger starts (" + std::to_string(body.fallFeedback().staggerStart) + ")");
    Outcome r;
    const auto start = body.fallFeedback().center;
    auto previous = body.bonePose();
    std::size_t next = 0;
    bool dead = false;
    btVector3 hipsAtRecovery(0, 0, 0);
    const float dt = 1.f / c.fps;
    for (int frame = 1; frame <= 7 * c.fps; ++frame) {
        const float t = frame * dt;
        while (next < c.later.size() && t >= c.later[next].at) {
            const auto& shot = c.later[next++];
            const auto now = body.bonePose();
            body.setReflexStrength(strengthFor(shot.healthAfter));
            body.hit(c.part, now[c.part].getOrigin(), c.direction, shot.impulse);
        }
        if (c.dieAt >= 0.f && !dead && t >= c.dieAt) { dead = true; body.setVitality(0.f); }
        body.advance(dt);
        const auto& f = body.fallFeedback();
        const auto current = body.bonePose();
        for (unsigned i = 0; i < PartCount; ++i) {
            const auto point = current[i].getOrigin();
            r.finite &= std::isfinite(point.length2()) && std::isfinite(current[i].getRotation().length2());
            r.largestFrame = std::max(r.largestFrame, (point - previous[i].getOrigin()).length() * c.fps / 30.f);
            r.lowest = std::min(r.lowest, static_cast<float>(point.z()));
        }
        previous = current;
        if (f.behaviour == Behaviour::Stagger) { r.onFeet = t; r.steps = f.steps; r.travel = (f.center - start).length(); }
        else r.fell = true;
        if (f.staggerEnd) r.reason = f.staggerEnd;
        r.sawGround |= f.behaviour == Behaviour::OnGround;
        r.sawPassive |= f.behaviour == Behaviour::Passive;
        if (dead) check(!f.standing, c.name + ": a dead body is never reported as standing");
        if (f.standing && !r.recovered) {
            r.recovered = true;
            r.recoveredAt = t;
            hipsAtRecovery = current[Hips].getOrigin();
            r.hipsAtRecovery = hipsAtRecovery.z();
            if (c.release && next >= c.later.size() && c.dieAt < 0.f) break;
        } else if (r.recovered && !f.standing && next >= c.later.size() && c.dieAt < 0.f) {
            r.lostStanding = true;
        }
        if (r.recovered && f.standing) r.driftAfter = std::max(r.driftAfter, static_cast<float>((current[Hips].getOrigin() - hipsAtRecovery).length()));
        if (r.downAt < 0.f && r.fell && current[Chest].getOrigin().z() < .45f) r.downAt = t;
        if (r.readyAt < 0.f && body.readyToGetUp()) r.readyAt = t;
        if (!c.release && r.recovered && t > r.recoveredAt + .6f) break;
    }
    std::printf("%-46s fps %3d  feet %.2f s %2u steps %.2f m  %s", c.name.c_str(), c.fps, r.onFeet, r.steps, r.travel,
                r.recovered && !r.fell ? "caught itself" : "went down");
    if (r.recovered && !r.fell) std::printf(" at %.2f s, pelvis %.2f m\n", r.recoveredAt, r.hipsAtRecovery);
    else std::printf(" (end %d), chest down %.2f s, ready to get up %.2f s\n", r.reason, r.downAt, r.readyAt);
    check(r.finite, c.name + ": must stay finite");
    check(r.largestFrame < .45f, c.name + ": no joint may jump in a displayed frame (" + std::to_string(r.largestFrame) + ")");
    check(r.lowest > -.18f, c.name + ": no joint may be driven through the floor (" + std::to_string(r.lowest) + ")");
    return r;
}
}  // namespace

int main() {
    // ---- one bullet, plenty of health left: stumble and catch it --------------
    for (const auto& c : {Case{"pistol to the chest from the front, 75%"}, Case{"pistol in the back, 75%", {0, 1, 0}},
                          Case{"pistol from the side, 75%", {1, 0, 0}}, Case{"pistol to the chest, 50%", {0, -1, 0}, .5f},
                          Case{"rifle to the chest, 60%", {0, -1, 0}, .6f, {0, 0, 0}, {}, -1.f, Chest, .55f}}) {
        const auto r = run(c);
        check(r.recovered && !r.fell, c.name + ": a living body with health left catches itself");
        check(r.recoveredAt > .4f && r.recoveredAt < 2.2f, c.name + ": and does so in a stumble's time, not at once and not after seconds (" +
              std::to_string(r.recoveredAt) + " s)");
        check(r.steps >= 2, c.name + ": it stumbles, with real steps (" + std::to_string(r.steps) + ")");
        check(r.travel > .2f && r.travel < 1.6f, c.name + ": over a believable distance (" + std::to_string(r.travel) + " m)");
        check(r.hipsAtRecovery > .80f, c.name + ": it is standing when it hands back (pelvis " + std::to_string(r.hipsAtRecovery) + " m)");
    }
    {
        // If nobody takes it back straight away it must keep standing there.
        Case held{"pistol to the chest, 75%, not released"};
        held.release = false;
        const auto r = run(held);
        check(r.recovered && !r.fell && !r.lostStanding, "A body that has caught itself stays caught while it waits");
        check(r.driftAfter < .15f, "and stays where it is (" + std::to_string(r.driftAfter) + " m in 0.6 s)");
    }
    {
        // Same result whatever the frame rate.
        float first = -1.f;
        for (const int fps : {30, 60, 144}) {
            Case c{"pistol to the chest from the front, 75%"};
            c.fps = fps;
            const auto r = run(c);
            check(r.recovered && !r.fell, "Frame rate " + std::to_string(fps) + ": catches itself");
            if (first < 0.f) first = r.recoveredAt;
            check(std::abs(r.recoveredAt - first) < .12f, "Frame rate " + std::to_string(fps) + ": at the same moment (" +
                  std::to_string(r.recoveredAt) + " vs " + std::to_string(first) + " s)");
        }
    }

    // ---- little health left, or hit again and again: goes down, then gets up ----
    for (const auto& c : {Case{"pistol to the chest, 25%", {0, -1, 0}, .25f},
                          Case{"three pistol hits 0.4 s apart (75, 50, 25%)", {0, -1, 0}, .75f, {0, 0, 0}, {{.4f, .5f}, {.8f, .25f}}},
                          Case{"Uzi, four hits 0.1 s apart (80 .. 20%)", {0, -1, 0}, .8f, {0, 0, 0}, {{.1f, .6f}, {.2f, .4f}, {.3f, .2f}}, -1.f, Chest, .3f}}) {
        const auto r = run(c);
        check(r.fell && r.downAt > 0.f, c.name + ": a badly hurt body goes down");
        check(r.steps >= 2, c.name + ": after stumbling (" + std::to_string(r.steps) + " steps)");
        check(r.downAt < 3.f, c.name + ": without dragging it out (" + std::to_string(r.downAt) + " s)");
        check(r.sawGround, c.name + ": then it is the living fall that already existed (injured on the ground)");
        check(r.readyAt > 0.f && r.readyAt < 6.5f, c.name + ": and it becomes ready for the game's get-up (" + std::to_string(r.readyAt) + " s)");
    }
    {
        // A later bullet takes away a balance that had been found.
        Case again{"pistol, caught, then hit again at 1.6 s (75, 50%)", {0, -1, 0}, .75f, {0, 0, 0}, {{1.6f, .5f}}};
        again.release = false;
        const auto r = run(again);
        check(r.recovered, "The first stumble is caught before the second bullet");
        check(r.lostStanding && !r.fell, "The second bullet takes that balance away and it stumbles again");
    }

    // ---- killed while stumbling ----------------------------------------------
    {
        const auto r = run({"pistol, then killed at 0.5 s", {0, -1, 0}, .75f, {0, 0, 0}, {{.5f, 0.f}}, .5f});
        check(r.fell && r.downAt > .5f && r.downAt < 2.2f, "A body killed in mid-stumble goes down from the stumble (" + std::to_string(r.downAt) + " s)");
        check(r.sawPassive, "and goes limp");
        check(!r.sawGround, "without the living on-the-ground performance");
    }

    // ---- shot while moving ------------------------------------------------------
    {
        const auto walk = run({"walking 1.5 m/s toward the shooter, 75%", {0, -1, 0}, .75f, {0, 1.5f, 0}});
        check(walk.recovered && !walk.fell, "A walking NPC is stopped by the hit and keeps its feet");
        const auto jog = run({"jogging 3 m/s away, shot in the back, 75%", {0, 1, 0}, .75f, {0, 3, 0}});
        check(jog.steps >= 1, "A jogging NPC gets a stumbling step in before it falls (v0.57 gave up in its first instant)");
        check(jog.fell && jog.travel > .8f, "and then goes down forward, carried by its speed (" + std::to_string(jog.travel) + " m)");
        const auto sprint = run({"running 5.5 m/s away, shot in the back, 75%", {0, 1, 0}, .75f, {0, 5.5f, 0}});
        check(sprint.fell && sprint.travel > 1.5f, "A running NPC tumbles a long way (" + std::to_string(sprint.travel) + " m on its feet)");
    }

    // A shot from the side opens the stance. After recovery the game takes
    // over, so measure the step that actually moved the foot before then.
    for (const float sign : {-1.f, 1.f}) {
        const auto pose = standing();
        Impact shot{ImpactKind::Gunshot, {sign,0,0}, {0,0,0}, .38f, Chest};
        shot.vitality = 1.f; shot.reflexStrength = .72f; shot.stagger = true;
        Ragdoll body(pose, up, {0,0,0}, shot, &tips);
        int first = -1;
        float opening = 0.f;
        for (int frame = 0; frame < 60; ++frame) {
            body.advance(1.f/120.f);
            const auto& f = body.fallFeedback();
            if (f.swingFoot >= 0 && first < 0) first = f.swingFoot;
            const auto moved = transformPoseTips(pose, body.bonePose(), tips);
            opening = std::max(opening, (moved.rightFoot - moved.leftFoot).x());
        }
        check(first == (sign > 0.f ? 1 : 0) && opening > .25f, "Side impact opens the stance with the outside foot");
    }

    // Follow-up across the first step. The left knee must still react while
    // the second, upper-body wound owns the reaching hand.
    for (const bool adaptive : {false, true}) {
        auto& tune = euphoriaTuning();
        const auto saved = tune;
        tune.adaptiveReactions = adaptive;
        const auto pose = standing();
        Impact shot{ImpactKind::Gunshot, {0,-1,0}, {0,0,0}, .38f, LeftThigh};
        shot.vitality = 1.f; shot.reflexStrength = .72f; shot.stagger = true;
        Ragdoll body(pose, up, {0,0,0}, shot, &tips);
        float knee = 0.f;
        int brace = -1;
        for (int i = 1; i <= 160; ++i) {
            if (i == 12) {
                body.setReflexStrength(.50f);
                body.hit(Chest, body.bonePose()[Chest].getOrigin()+btVector3(.08f,.10f,.08f), {1,0,0}, 7.f);
            }
            body.advance(1.f/120.f);
            const auto& f = body.fallFeedback();
            if (i >= 20 && f.behaviour == Behaviour::Stagger) knee = std::max(knee, f.kneeYield[0]);
            check(f.kneeYield[1] == 0.f, "A single leg wound spares the other knee");
            for (const auto& arm : f.control) if (brace < 0 && arm.action == ArmAction::Brace) brace = i;
        }
        check(adaptive ? knee > .16f : knee == 0.f, "Leg injury survives the change of wound");
        check(body.fallFeedback().redirectedSteps == (adaptive ? 1u : 0u), "One redirected step with the feature enabled");
        if (adaptive) check(brace > 0 && brace < 120, "A falling shoulder sends a hand toward the ground in advance");
        tune = saved;
    }

    // The captured running pose has no contact. The legs may reach for
    // the ground, but there must be no lift before an actual contact.
    {
        auto pose = standing();
        pose[LeftCalf].getOrigin() = {-.10f,-.17f,.56f};
        pose[RightCalf].getOrigin() = {.10f,.30f,.65f};
        const PoseTips running{tips.leftHand,tips.rightHand,{-.1f,-.48f,.34f},{.1f,.08f,.31f}};
        Impact shot{ImpactKind::Gunshot, {1,0,0}, {0,5.1f,0}, .38f, Chest};
        shot.vitality = 1.f; shot.reflexStrength = .72f; shot.stagger = true;
        Ragdoll body(pose, up, {0,0,0}, shot, &running);
        check(body.fallFeedback().strideStart, "Grounded running pose can wait briefly for a plant");
        bool contact = false;
        for (int i = 1; i <= 36; ++i) {
            body.advance(1.f/120.f);
            const auto& f = body.fallFeedback();
            contact |= f.feet[0] || f.feet[1];
            if (!contact) check(!f.strideCaught && !f.steps && !f.standing, "No step or recovery in the air");
            if (i == 12) check(f.velocity.z() < -.65f, "No artificial lift during a running stride");
        }
        check(contact && body.fallFeedback().strideCaught, "A real plant starts supporting the runner");
        shot.velocity.setZ(2.f);
        check(Ragdoll(pose, up, {0,0,0}, shot, &running).fallFeedback().staggerStart == 6, "No stride catch when jumping");
        shot.velocity.setZero();
        check(Ragdoll(pose, up, {0,0,0}, shot, &running).fallFeedback().staggerStart == 6, "No stride catch while stationary above ground");
    }

    // ---- why a stagger does not start ----------------------------------------------
    {
        const auto pose = standing();
        Impact head{ImpactKind::Gunshot, {0, -1, 0}, {0, 0, 0}, .35f, Head};
        head.stagger = true;
        check(Ragdoll(pose, up, {0, 0, 0}, head, &tips).fallFeedback().staggerStart == 2, "A fatal head shot reports why it does not stagger");
        Impact none{ImpactKind::Gunshot, {0, -1, 0}, {0, 0, 0}, .35f, Chest};
        check(Ragdoll(pose, up, {0, 0, 0}, none, &tips).fallFeedback().staggerStart == 0, "A stagger that was not asked for reports that");
        // Lying on its back: pelvis 0.2 m up.
        const btTransform lay(btQuaternion({1, 0, 0}, SIMD_HALF_PI), {0, 0, .2f});
        auto down = pose;
        for (auto& bone : down) bone = lay * (btTransform(btQuaternion::getIdentity(), {0, 0, -1}) * bone);
        const PoseTips downTips{lay * (tips.leftHand - btVector3(0, 0, 1)), lay * (tips.rightHand - btVector3(0, 0, 1)),
                                lay * (tips.leftFoot - btVector3(0, 0, 1)), lay * (tips.rightFoot - btVector3(0, 0, 1))};
        Impact chest{ImpactKind::Gunshot, {0, -1, 0}, {0, 0, 0}, .35f, Chest};
        chest.stagger = true;
        const int code = Ragdoll(down, up, {0, 0, 0}, chest, &downTips).fallFeedback().staggerStart;
        check(code == 4 || code == 5, "A body that is not standing reports why it does not stagger (" + std::to_string(code) + ")");
        Impact moving{ImpactKind::Gunshot, {0, 1, 0}, {0, 4, 0}, .35f, Chest};
        moving.stagger = true;
        check(std::abs(Ragdoll(pose, up, {0, 0, 0}, moving, &tips).fallFeedback().startSpeed - 4.f) < .01f, "The starting speed is reported");
    }

    // ---- v0.59: a body only goes down ---------------------------------------------
    // Reported against v0.58: "when I shoot him he makes a soft jump and dies".
    // Three ways a body could gain height were found here and are checked.
    {
        // 1. Feet drawn a little into the floor when the simulation takes over
        //    (v0.58 lifted the whole body out: 6 to 7 cm for 8 cm of foot).
        for (const float vitality : {0.f, 1.f}) {
            auto pose = standing();
            for (auto& bone : pose) bone.getOrigin() -= btVector3(0, 0, .08f);
            const btVector3 down(0, 0, .08f);
            const PoseTips sunk{tips.leftHand - down, tips.rightHand - down, tips.leftFoot - down, tips.rightFoot - down};
            Impact hit{ImpactKind::Gunshot, {0, -1, 0}, {0, 0, 0}, .35f, Chest};
            hit.stagger = true;
            hit.vitality = vitality;
            if (vitality > .5f) hit.reflexStrength = strengthFor(.75f);
            Ragdoll body(pose, up, {0, 0, 0}, hit, &sunk);
            check(std::abs(body.fallFeedback().startAnkle - .04f) < .005f, "The starting ankle height is reported");
            for (int frame = 0; frame < 72; ++frame) body.advance(1.f / 120.f);
            const float rise = body.fallFeedback().startRise;
            std::printf("%s body starting with its feet 8 cm into the floor rises %.1f cm\n", vitality > .5f ? "living" : "dying", rise * 100.f);
            check(rise < .03f, "A body whose feet start in the floor is not lifted out of it (" + std::to_string(rise * 100.f) + " cm)");
        }
        // 2. Killed while already hurt and sagging: v0.58 gave the legs back the
        //    strength the stagger began with (0.21 -> 0.48 in this sequence).
        {
            Impact hit{ImpactKind::Gunshot, {0, -1, 0}, {0, 0, 0}, .35f, Chest};
            hit.stagger = true;
            hit.vitality = 1.f;
            hit.reflexStrength = strengthFor(.8f);
            const auto pose = standing();
            Ragdoll body(pose, up, {0, 0, 0}, hit, &tips);
            float atDeath = -1.f, after = 0.f, pelvisAtDeath = 0.f, pelvisRise = 0.f;
            for (int frame = 1; frame <= 180; ++frame) {
                if (frame == 17) { body.setReflexStrength(strengthFor(.2f)); body.hit(Chest, body.bonePose()[Chest].getOrigin(), {0, -1, 0}, 2.f); }
                if (frame == 34) {
                    atDeath = body.fallFeedback().balance;
                    pelvisAtDeath = body.bonePose()[Hips].getOrigin().z();
                    body.setReflexStrength(strengthFor(0.f));
                    body.hit(Chest, body.bonePose()[Chest].getOrigin(), {0, -1, 0}, 2.f);
                    body.setVitality(0.f);
                }
                body.advance(1.f / 120.f);
                if (frame >= 34) {
                    after = std::max(after, body.fallFeedback().balance);
                    pelvisRise = std::max(pelvisRise, static_cast<float>(body.bonePose()[Hips].getOrigin().z()) - pelvisAtDeath);
                }
            }
            std::printf("killed while sagging: strength %.2f at death, at most %.2f after; pelvis rises %.1f cm\n", atDeath, after, pelvisRise * 100.f);
            check(after <= atDeath + .001f, "A body never has more strength dead than it had alive (" + std::to_string(after) + " vs " + std::to_string(atDeath) + ")");
            check(pelvisRise < .01f, "and its pelvis does not come back up when it dies");
        }
        // 3. Moving fast with the leading foot planted ahead: the body pivots
        //    over that leg (v0.58: 9.7 cm in this case; v0.57: 3.2 cm).
        {
            const float lead = .40f, drop = .94f - std::sqrt(.835f * .835f - lead * lead) - .105f;
            auto pose = fixture::standingAtHeight(-drop);
            pose[RightCalf].getOrigin().setY(lead * .5f);
            pose[RightCalf].getOrigin().setZ((pose[RightThigh].getOrigin().z() + .105f) * .5f + .02f);
            pose[LeftCalf].getOrigin().setY(-lead * .35f);
            pose[LeftCalf].getOrigin().setZ(pose[LeftThigh].getOrigin().z() - .40f);
            const PoseTips stride{{-.25f, 0, .99f - drop}, {.25f, 0, .99f - drop}, {-.1f, -lead, .185f}, {.1f, lead, .105f}};
            Impact hit{ImpactKind::Gunshot, {0, 1, 0}, {0, 5, 0}, .35f, Chest};
            hit.stagger = true;
            Ragdoll body(pose, up, {0, 0, 0}, hit, &stride);
            for (int frame = 0; frame < 72; ++frame) body.advance(1.f / 120.f);
            const float rise = body.fallFeedback().startRise;
            std::printf("dying at 5 m/s with the leading foot planted 0.4 m ahead rises %.1f cm\n", rise * 100.f);
            check(rise < .06f, "A fast-moving body does not vault over its leading leg (" + std::to_string(rise * 100.f) + " cm)");
        }
    }

    // ---- v0.60: shot in mid-step ---------------------------------------------------
    // Through v0.59 a body with a foot more than 0.30 m up was refused a stagger
    // and fell at once (14 of 38 refusals in the v0.59 log).
    {
        struct Step { const char* name; float vitality, speed, shotY, lift; };
        for (const Step c : {Step{"surviving, walking 1.4 m/s, shot from the front", 1.f, 1.4f, -1.f, .17f},
                             Step{"surviving, jogging 3 m/s, shot in the back", 1.f, 3.f, 1.f, .25f},
                             Step{"dying, walking 1.4 m/s, shot in the back", 0.f, 1.4f, 1.f, .17f},
                             Step{"dying, jogging 3 m/s, shot from the front", 0.f, 3.f, -1.f, .25f},
                             Step{"dying, running 5 m/s, rear foot 0.45 m up", 0.f, 5.f, 1.f, .45f}}) {
            auto pose = fixture::standing();
            pose[RightCalf].getOrigin().setY(.06f);
            pose[LeftCalf].getOrigin().setY(-.12f);
            pose[LeftCalf].getOrigin().setZ(.58f);
            const PoseTips step{{-.25f, 0, .99f}, {.25f, 0, .99f}, {-.1f, -.18f - .06f * c.speed, .12f + c.lift}, {.1f, .04f, .12f}};
            Impact hit{ImpactKind::Gunshot, {0, c.shotY, 0}, {0, c.speed, 0}, .35f, Chest};
            hit.stagger = true;
            hit.vitality = c.vitality;
            if (c.vitality > .5f) hit.reflexStrength = strengthFor(.75f);
            Ragdoll body(pose, up, {0, 0, 0}, hit, &step);
            check(body.fallFeedback().staggerStart == 1, std::string(c.name) + ": a body in mid-step staggers (" +
                  std::to_string(body.fallFeedback().staggerStart) + ")");
            unsigned steps = 0;
            bool finite = true, caught = false;
            float landed = -1.f;
            for (int frame = 1; frame <= 360; ++frame) {
                body.advance(1.f / 120.f);
                const auto& f = body.fallFeedback();
                if (f.behaviour == Behaviour::Stagger) steps = f.steps;
                if (landed < 0.f && f.steps >= 1) landed = frame / 120.f;
                caught |= f.standing;
                for (const auto& bone : body.bonePose()) finite &= std::isfinite(bone.getOrigin().length2());
                if (caught) break;
            }
            const float rise = body.fallFeedback().startRise;
            std::printf("%-50s %u steps, lifted foot down at %.2f s, rose %.1f cm%s\n", c.name, steps, landed, rise * 100.f,
                        caught ? ", caught itself" : "");
            check(finite, std::string(c.name) + ": stays finite");
            check(landed > 0.f && landed < .35f, std::string(c.name) + ": the lifted foot comes down within a step's time");
            check(rise < .06f, std::string(c.name) + ": and the body does not rise (" + std::to_string(rise * 100.f) + " cm)");
            if (c.vitality > .5f && c.speed < 2.f) check(caught, std::string(c.name) + ": a walking survivor catches itself");
        }
    }

    std::cout << "Living stagger checks " << (passed ? "passed" : "FAILED") << '\n';
    return passed ? 0 : 1;
}
