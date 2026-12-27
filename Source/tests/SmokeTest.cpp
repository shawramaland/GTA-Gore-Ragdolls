#include "StandingPose.h"
#include "Ragdoll.h"
#include "LiveReaction.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>

namespace {

using namespace ragdoll;


void raiseRightLeg(Pose& pose, PoseTips& tips) {
    const auto hip = pose[RightThigh].getOrigin();
    const btQuaternion turn(btVector3(1, 0, 0), 1.20f);
    auto& calf = pose[RightCalf];
    calf.setOrigin(hip + quatRotate(turn, calf.getOrigin() - hip));
    calf.setRotation(turn);
    tips.rightFoot = hip + quatRotate(turn, tips.rightFoot - hip);
}

struct Result {
    bool valid = true;
    float travel = 0;
    float drift = 0;
    float separation = 0;
};

Result simulate(ImpactKind kind, float direction, const btVector3& normal, int fps) {
    const auto initial = fixture::standing();
    const bool vehicle = kind == ImpactKind::Vehicle;
    const btVector3 push(direction, 0, 0);
    Ragdoll body(initial, normal, btVector3(0, 0, 0),
                 {kind, push, push * (vehicle ? 2.f : 0.f), vehicle ? .85f : .45f});
    Result result;
    const auto first = body.bonePose();
    for (unsigned i = 0; i < PartCount; ++i) {
        result.valid &= (first[i].getOrigin() - initial[i].getOrigin()).length() < 1e-4f;
    }
    constexpr std::array<Part, PartCount> parent{
        Hips, Hips, Chest, Chest, LeftUpperArm, Chest, RightUpperArm, Hips, LeftThigh, Hips, RightThigh
    };
    const auto distance = [](const Pose& pose, unsigned child, Part base) {
        return (pose[child].getOrigin() - pose[base].getOrigin()).length();
    };
    btVector3 settled(0, 0, 0);
    for (int frame = 1; frame <= 5 * fps; ++frame) {
        body.advance(1.f / fps);
        const auto pose = body.bonePose();
        for (unsigned i = 1; i < PartCount; ++i) {
            const auto error = std::abs(distance(pose, i, parent[i]) - distance(initial, i, parent[i]));
            result.separation = std::max(result.separation, error);
        }
        if (frame == 4 * fps) settled = pose[Chest].getOrigin();
    }
    const auto final = body.bonePose();
    for (const auto& bone : final) {
        const auto p = bone.getOrigin();
        result.valid &= std::isfinite(p.x()) && std::isfinite(p.y()) && std::isfinite(p.z()) &&
                        normal.dot(p) > -.16f;
    }
    const auto chest = final[Chest].getOrigin();
    result.valid &= normal.dot(chest) < .61f;
    result.travel = direction * chest.x();
    result.drift = (chest - settled).length();
    return result;
}

bool checkBlast() {
    const auto pose = fixture::standing();
    const auto start = pose[Hips].getOrigin();
    Ragdoll body(pose, btVector3(0, 0, 1), btVector3(0, 0, 0),
                 {ImpactKind::Explosion, btVector3(1, 0, 0), btVector3(5.5f, 0, 5.f), .8f});
    float peak = start.z();
    for (int frame = 0; frame < 240; ++frame) {
        body.advance(1.f / 60);
        peak = std::max(peak, body.bonePose()[Hips].getOrigin().z());
    }
    const auto end = body.bonePose()[Hips].getOrigin();
    std::cout << "Blast lift " << peak - start.z() << " m, outward travel " << end.x() - start.x() << " m.\n";
    return peak - start.z() > .85f && end.x() - start.x() > 2.f && end.z() < .60f;
}

bool checkMovingVehicle() {
    Ragdoll body(fixture::standing(), btVector3(0, 0, 1), btVector3(0, 0, 0),
                 {ImpactKind::Collapse, btVector3(1, 0, 0), btVector3(0, 0, 0), .5f});
    for (int frame = 0; frame < 300; ++frame) body.advance(1.f / 60);
    const auto start = body.bonePose()[Hips].getOrigin();
    VehicleCollider car{1, btTransform(btQuaternion::getIdentity(), start), btVector3(.85f, 2.f, .62f)};
    for (int frame = 0; frame < 85; ++frame) {
        car.pose.setOrigin(btVector3(start.x() - 4.f + frame * .13f, start.y(), .67f));
        body.setVehicles(&car, 1);
        body.advance(1.f / 60);
    }
    const auto end = body.bonePose()[Hips].getOrigin();
    std::cout << "Vehicle contact moved the settled body " << end.x() - start.x() << " m.\n";
    return body.hasVehicleContact() && end.x() - start.x() > .55f && std::isfinite(end.z());
}

bool checkGroundedFall() {
    auto pose = fixture::standing();
    auto tips = fixture::tips;
    const auto start = pose[Hips].getOrigin();
    raiseRightLeg(pose, tips);
    const auto nativeFootHeight = tips.rightFoot.z();
    const btVector3 floor(0, 0, 0), up(0, 0, 1);
    if (!settleGroundedLegs(pose, tips, floor, up)) return false;
    const auto footLocal = pose[RightCalf].inverse() * tips.rightFoot;
    float hipRise = 0.f;
    float kneeRise = 0.f;
    float footPeak = tips.rightFoot.z();
    for (const auto kind : {ImpactKind::Gunshot, ImpactKind::Shove}) {
        Ragdoll body(pose, up, floor,
                     {kind, btVector3(1, 0, 0), btVector3(0, 0, 3.f), .8f, LeftCalf}, &tips);
        for (int frame = 0; frame < 24; ++frame) {
            body.advance(1.f / 120);
            const auto moving = body.bonePose();
            hipRise = std::max(hipRise, moving[Hips].getOrigin().z() - start.z());
            for (const auto calf : {LeftCalf, RightCalf}) {
                kneeRise = std::max(kneeRise, moving[calf].getOrigin().z() - pose[calf].getOrigin().z());
            }
            footPeak = std::max(footPeak, (moving[RightCalf] * footLocal).z());
        }
    }
    auto airborne = pose;
    for (auto& bone : airborne) bone.getOrigin().setZ(bone.getOrigin().z() + 2.f);
    std::cout << "Grounded hit early rise: hips " << hipRise << " m, knees " << kneeRise << " m.\n";
    std::cout << "Fatal capture moves the stock ankle from " << nativeFootHeight << " m to "
              << tips.rightFoot.z() << " m. Peak during initial fall " << footPeak << " m.\n";
    return nativeFootHeight > .55f && tips.rightFoot.z() < .17f && footPeak < .24f &&
           hipRise < .08f && kneeRise < .15f && !settleGroundedLegs(airborne, tips, floor, up);
}

bool checkShotArms() {
    const auto pose = fixture::standing();
    const auto tips = fixture::tips;
    const Impact impact{ImpactKind::Gunshot, btVector3(-1, 0, 0), btVector3(0, 0, 0), .6f, RightUpperArm};
    const auto recovered = liveReactionPose(pose, tips, impact, liveReactionDuration(impact.kind) + .01f);
    float fastestStep = 0, highestHand = -10.f;
    for (int fps : {30,60,144}) {
        for (const auto forearm : {LeftForearm,RightForearm}) {
            const auto upper = static_cast<Part>(forearm-1);
            const auto tip = forearm==LeftForearm ? tips.leftHand : tips.rightHand;
            const auto localHand = pose[forearm].inverse() * tip;
            auto previousHand = tip;
            for (int frame = 1; frame <= fps; ++frame) {
                const auto moving = liveReactionPose(pose,tips,impact,float(frame)/fps);
                const auto hand = moving[forearm] * localHand;
                fastestStep = std::max(fastestStep,(hand-previousHand).length());
                highestHand = std::max(highestHand,hand.z()-moving[upper].getOrigin().z());
                previousHand = hand;
            }
        }
    }
    const auto armed = liveReactionPose(pose, tips, impact, .25f, true);
    std::cout << "Shot arms stay " << -highestHand << " m below the shoulder; largest hand step " << fastestStep << " m.\n";
    return highestHand < -.20f && fastestStep < .10f &&
           (armed[RightForearm].getOrigin() - pose[RightForearm].getOrigin()).length2() < .00001f &&
           (recovered[LeftForearm].getOrigin() - pose[LeftForearm].getOrigin()).length2() < .00001f;
}

bool checkRecoverySteps() {
    const auto stance = fixture::standing();
    const auto tips = fixture::tips;
    const btVector3 floor(0, 0, 0), up(0, 0, 1);
    struct RecoveryResult {
        unsigned steps = 0;
        bool firstLeft = false;
        bool alternated = false;
        bool landed = false;
        bool fell = false;
        float fallTime = 0.f;
        float travel = 0.f;
        float swingLift = 0.f;
        float plantedDrift = 0.f;
        float landingDip = 0.f;
        float initialFoot = 0.f;
    };

    const auto run = [&](float strength, float direction, int fps, bool obstructed = false,
                         float nativeSpeed = 0.f, bool nativeWalking = false) {
        const Impact hit{ImpactKind::Shove, btVector3(direction, 0, 0), floor, strength};
        auto native = stance;
        auto nativeTips = tips;
        raiseRightLeg(native, nativeTips);
        BalanceRecovery recovery;
        auto root = stance[Hips].getOrigin();
        beginBalance(recovery, native, nativeTips, hit, root, floor, up);
        RecoveryResult result;
        const auto initial = liveReactionPose(native, nativeTips, hit, 0.f, false, &recovery);
        result.initialFoot = (initial[RightCalf] * (native[RightCalf].inverse() * nativeTips.rightFoot)).z();

        const float dt = 1.f / fps;
        for (int frame = 1; frame * dt < .89f; ++frame) {
            const auto age = frame * dt;
            if (age < .24f) root += btVector3(nativeSpeed * dt, 0, 0);
            const auto oldSteps = recovery.steps;
            const auto movement = advanceBalance(recovery, root, age, dt, nativeWalking && age > .10f);
            if (recovery.fallRequested) {
                result.fell = true;
                result.fallTime = age;
                break;
            }
            if (oldSteps != recovery.steps) {
                if (oldSteps == 0) result.firstLeft = recovery.swing.left;
                else result.alternated = result.firstLeft != recovery.swing.left;
                if (obstructed) stopBalance(recovery);
                else ++result.steps;
            }
            if (!recovery.stopped) root += movement;
            recovery.lastRoot = root;
            const auto displacement = root - stance[Hips].getOrigin();
            auto input = stance;
            for (auto& bone : input) bone.getOrigin() += displacement;
            PoseTips moved{tips.leftHand + displacement, tips.rightHand + displacement,
                           tips.leftFoot + displacement, tips.rightFoot + displacement};
            if (age < .30f) raiseRightLeg(input, moved);
            const auto posed = liveReactionPose(input, moved, hit, age, false, &recovery);
            if (recovery.swing.active()) {
                const bool swingLeft = recovery.swing.left;
                const auto foot = [&](Part calf, const btVector3& tip) {
                    return posed[calf] * (input[calf].inverse() * tip);
                };
                const auto swingFoot = swingLeft ? foot(LeftCalf, moved.leftFoot) : foot(RightCalf, moved.rightFoot);
                const auto plantedFoot = swingLeft ? foot(RightCalf, moved.rightFoot) : foot(LeftCalf, moved.leftFoot);
                const auto anchor = swingLeft ? recovery.right : recovery.left;
                result.swingLift = std::max(result.swingLift, swingFoot.z() - recovery.ankleHeight);
                result.plantedDrift = std::max(result.plantedDrift, (plantedFoot - anchor).length());
            }
            if (recovery.landingAge < .06f) {
                result.landed = true;
                result.landingDip = std::max(result.landingDip,
                    input[Hips].getOrigin().z() - posed[Hips].getOrigin().z());
            }
        }
        result.travel = direction * (root - stance[Hips].getOrigin()).x();
        return result;
    };

    const auto light = run(.30f, 1.f, 60);
    const auto medium = run(.61f, 1.f, 60);
    const auto strong = run(.85f, 1.f, 60);
    const auto heavy = run(1.f, 1.f, 60);
    const auto heavySlow = run(1.f, 1.f, 30);
    const auto mirrored = run(.61f, -1.f, 60);
    const auto slow = run(.61f, 1.f, 30);
    const auto blocked = run(.61f, 1.f, 60, true);
    const auto moving = run(.30f, 1.f, 60, false, .8f);
    const auto walking = run(.61f, 1.f, 60, false, .5f, true);
    std::cout << "Balance catches for light, medium and heavy shoves: " << light.steps << ", " << medium.steps
              << ", " << heavy.steps << ".\n";
    std::cout << "Medium catch travels " << medium.travel << " m with " << medium.swingLift
              << " m swing lift, " << medium.plantedDrift << " m of support drift and "
              << medium.landingDip << " m of landing compression.\n";
    std::cout << "Raised stock foot starts at " << medium.initialFoot << " m. Blocked movement "
              << blocked.travel << " m. Steps with native motion " << moving.steps << ".\n";
    std::cout << "Walking NPC completes its catch before release: " << walking.landed << ".\n";
    std::cout << "Strong shove falls at " << strong.fallTime << " s, running impact at " << heavy.fallTime << " s.\n";
    std::cout << "Mirrored catch " << mirrored.steps << ", left " << mirrored.firstLeft
              << ". 30 FPS catch " << slow.steps << ", travel " << slow.travel
              << ", fall " << slow.fell << ". Blocked catches " << blocked.steps << ".\n";
    return light.steps >= 1 && light.landed && !light.fell && moving.steps >= 1 && medium.steps >= 1 &&
           !medium.fell && strong.fell && strong.fallTime >= .28f &&
           heavy.fell && heavySlow.fell && heavy.fallTime >= .16f && heavy.fallTime < strong.fallTime &&
           walking.steps >= 1 && walking.landed &&
           mirrored.steps == medium.steps && mirrored.firstLeft && !medium.firstLeft &&
           slow.steps == medium.steps && std::abs(slow.travel - medium.travel) < .085f &&
           medium.landed && medium.travel > .19f && medium.swingLift > .05f && medium.swingLift < .13f &&
           medium.plantedDrift < .055f && medium.landingDip > .06f &&
           medium.initialFoot < .17f && blocked.travel == 0.f && blocked.steps == 0;
}

bool checkRepeatedPushes() {
    const auto stance = fixture::standing();
    const auto tips = fixture::tips;
    const btVector3 floor(0, 0, 0), up(0, 0, 1);
    struct Result {
        bool fell = false, preservedStep = true;
        unsigned pushes = 1, steps = 0;
        float fallTime = 0.f, finalStrain = 0.f;
    };
    const auto run = [&](float spacing, int fps, float direction = 1.f, bool counterPush = false) {
        Impact hit{ImpactKind::Shove, btVector3(direction, 0, 0), floor, .30f};
        BalanceRecovery balance;
        auto root = stance[Hips].getOrigin();
        beginBalance(balance, stance, tips, hit, root, floor, up);
        Result result;
        for (int frame = 1; frame <= 3 * fps; ++frame) {
            const float age = static_cast<float>(frame) / fps;
            if (result.pushes < 3 && age + .00001f >= spacing * result.pushes) {
                const auto before = balance.swing;
                const auto steps = balance.steps;
                if (counterPush) hit.direction = -hit.direction;
                addBalancePush(balance, hit);
                result.preservedStep &= steps == balance.steps &&
                    before.elapsed == balance.swing.elapsed && before.left == balance.swing.left &&
                    (before.to - balance.swing.to).length2() < .000001f;
                ++result.pushes;
            }
            root += advanceBalance(balance, root, age, 1.f / fps);
            balance.lastRoot = root;
            if (balance.fallRequested) {
                result.fell = true;
                result.fallTime = age;
                break;
            }
        }
        result.steps = balance.steps;
        result.finalStrain = balance.strain;
        return result;
    };
    const auto rapid = run(.20f, 60);
    const auto slowFrames = run(.20f, 30);
    const auto mirrored = run(.20f, 60, -1.f);
    const auto spaced = run(1.f, 60);
    const auto counter = run(.20f, 60, 1.f, true);
    std::cout << "Repeated light pushes fall at " << rapid.fallTime << " s after " << rapid.pushes
              << " pushes; 30 FPS " << slowFrames.fallTime << " s, mirrored " << mirrored.fallTime
              << " s. Spaced pushes fall " << spaced.fell << ", final strain " << spaced.finalStrain
              << ". Opposing pushes fall " << counter.fell << ".\n";
    return rapid.fell && rapid.pushes >= 2 && rapid.steps >= 1 && rapid.fallTime >= .28f &&
        rapid.preservedStep && slowFrames.fell && mirrored.fell &&
        std::abs(slowFrames.fallTime - rapid.fallTime) < .04f && !spaced.fell &&
        spaced.finalStrain < .01f && !counter.fell;
}

bool checkBlockedCatchAndGait() {
    const auto stance = fixture::standing();
    const auto tips = fixture::tips;
    const btVector3 floor(0, 0, 0), up(0, 0, 1);
    float blockedFall = 0.f;
    bool blockedSafe = true, returned = false, landed = false;
    float worstCancelledGait = 0.f;
    for (bool blocked : {true, false}) {
        const Impact hit{ImpactKind::Shove, btVector3(1, 0, 0), floor, blocked ? .85f : .61f};
        BalanceRecovery balance;
        auto root = stance[Hips].getOrigin();
        beginBalance(balance, stance, tips, hit, root, floor, up);
        for (int frame = 1; frame <= 55; ++frame) {
            const float age = frame / 60.f;
            const auto previous = root;
            if (!blocked) root += btVector3(.04f, 0, 0); // Native AI tries to run during the catch.
            const auto steps = balance.steps;
            auto movement = advanceBalance(balance, root, age, 1.f / 60.f, !blocked);
            if (blocked && steps != balance.steps) {
                blockBalanceCatch(balance);
                movement.setZero(); // The game rejects this proposed move before applying it.
            }
            if (blocked && balance.catchBlocked) blockedSafe &= movement.length2() < .000001f;
            root += movement;
            balance.lastRoot = root;
            if (!blocked && !balance.returningToGait) {
                // No double movement from native locomotion while the procedural
                // feet are supporting the body.
                worstCancelledGait = std::max(worstCancelledGait, (root - previous).length());
            }
            landed |= !blocked && balance.landedSteps > 0;
            returned |= !blocked && balance.returningToGait && balance.gaitBlend == 1.f;
            if (balance.fallRequested) {
                if (blocked) blockedFall = age;
                else return false;
                break;
            }
        }
    }
    std::cout << "Blocked strong catch falls at " << blockedFall << " s; obstructed motion stopped "
              << blockedSafe << ". Running AI waits for a planted catch " << landed
              << ", gait restored " << returned << ", largest controlled root step " << worstCancelledGait << " m.\n";
    return blockedFall >= .19f && blockedFall < .4f && blockedSafe && landed && returned && worstCancelledGait < .035f;
}

bool checkShoulderContacts() {
    bool valid = true;
    unsigned fewest = 99, most = 0;
    for (int fps : {30, 60, 144}) {
        ShoulderContact contact;
        unsigned pushes = 0;
        for (int frame = 0; frame < 3 * fps; ++frame) {
            const float age = static_cast<float>(frame) / fps;
            // Hold contact for a full second, briefly separate, then run into
            // the NPC again. A continuous collision must count once.
            const bool pressing = age < 1.f || age >= 1.3f;
            if (updateShoulderContact(contact, pressing, 1.f / fps)) {
                contact.armed = false;
                ++pushes;
            }
            if (age < 1.f) valid &= pushes == 1;
        }
        fewest = std::min(fewest, pushes);
        most = std::max(most, pushes);
        valid &= pushes == 2;
    }
    float strongestRun = 0.f, weakestSprint = 1.f;
    for (float speed : {.08f, .12f, .18f, .24f}) {
        const float runPower = shoulderPushStrength(speed, false);
        const float sprintPower = shoulderPushStrength(speed, true);
        strongestRun = std::max(strongestRun, runPower);
        if (speed >= .18f) weakestSprint = std::min(weakestSprint, sprintPower);
        BalanceRecovery balance;
        auto root = fixture::standing()[Hips].getOrigin();
        const btVector3 floor(0, 0, 0), up(0, 0, 1);
        const Impact hit{ImpactKind::Shove, btVector3(1, 0, 0), floor, runPower};
        beginBalance(balance, fixture::standing(), fixture::tips, hit, root, floor, up);
        for (int frame = 1; frame <= 52; ++frame) {
            root += advanceBalance(balance, root, frame / 60.f, 1.f / 60.f);
            balance.lastRoot = root;
        }
        valid &= !balance.fallRequested && balance.landedSteps >= 1;
    }
    std::cout << "Continuous shoulder contact and re-entry: " << fewest << " to " << most
              << " pushes at 30/60/144 FPS. Maximum ordinary run strength " << strongestRun
              << ", fast sprint strength " << weakestSprint << ".\n";
    return valid && strongestRun <= .70f && weakestSprint > .95f;
}

bool checkFootContacts() {
    const auto stance = fixture::standing();
    const auto tips = fixture::tips;
    const btVector3 up(0, 0, 1), floor(0, 0, 0);
    auto root = stance[Hips].getOrigin();
    Impact impact{ImpactKind::Shove, btVector3(1, 0, 0), floor, 1.f};
    BalanceRecovery balance;
    beginBalance(balance, stance, tips, impact, root, floor, up);
    auto seed = stance;
    auto seedTips = tips;
    PoseMotion transitionMotion;
    for (int frame = 1; frame <= 20; ++frame) {
        const float age = frame / 120.f;
        root += advanceBalance(balance, root, age, 1.f / 120.f);
        balance.lastRoot = root;
        auto input = stance;
        const auto delta = root - stance[Hips].getOrigin();
        for (auto& bone : input) bone.getOrigin() += delta;
        const PoseTips moved{tips.leftHand + delta, tips.rightHand + delta,
                             tips.leftFoot + delta, tips.rightFoot + delta};
        const auto next = liveReactionPose(input, moved, impact, age, false, &balance);
        transitionMotion = estimatePoseMotion(seed, next, 1.f / 120.f);
        seed = next;
        seedTips.leftFoot = seed[LeftCalf] * (input[LeftCalf].inverse() * moved.leftFoot);
        seedTips.rightFoot = seed[RightCalf] * (input[RightCalf].inverse() * moved.rightFoot);
    }
    impact.velocity = balance.momentum;
    impact.continuingFall = true;
    float lowestAnkle = 1.f, lowestSole = 1.f, longestSettle = 0.f;
    float worstJointError = 0.f;
    bool valid = true;
    // Rotate the whole scene onto raised and sloped ground, including a fall
    // whose knee is bent while its foot is still in the recovery swing.
    for (int fps : {30, 60, 144}) {
        for (float slope : {0.f, .18f, -.18f}) {
            const btQuaternion rotation(btVector3(0, 1, 0), slope);
            const btTransform placement(rotation, btVector3(3, 2, 4));
            const auto normal = quatRotate(rotation, up);
            const auto ground = placement.getOrigin();
            auto posed = seed;
            for (auto& bone : posed) bone = placement * bone;
            auto feet = seedTips;
            feet.leftFoot = placement * seedTips.leftFoot;
            feet.rightFoot = placement * seedTips.rightFoot;
            auto hit = impact;
            hit.velocity = quatRotate(rotation, impact.velocity);
            hit.direction = quatRotate(rotation, impact.direction);
            auto motion = transitionMotion;
            motion.translation = quatRotate(rotation, motion.translation);
            for (auto& bone : motion.bones) {
                bone.linear = quatRotate(rotation, bone.linear);
                bone.angular = quatRotate(rotation, bone.angular);
            }
            Ragdoll body(posed, normal, ground, hit, &feet, &motion);
            std::array<btVector3, 2> ankleLocal, heelLocal, toeLocal;
            const auto forward = quatRotate(rotation, btVector3(0, 1, 0));
            for (unsigned foot = 0; foot < 2; ++foot) {
                const auto calf = foot == 0 ? LeftCalf : RightCalf;
                const auto ankle = foot == 0 ? feet.leftFoot : feet.rightFoot;
                ankleLocal[foot] = posed[calf].inverse() * ankle;
                heelLocal[foot] = posed[calf].inverse() * (ankle - forward * .045f - normal * .025f);
                toeLocal[foot] = posed[calf].inverse() * (ankle + forward * .14f - normal * .025f);
            }
            float ready = 0.f;
            for (int frame = 1; frame <= 4 * fps; ++frame) {
                body.advance(1.f / fps);
                const auto current = body.bonePose();
                if (ready == 0.f && body.readyToGetUp()) ready = static_cast<float>(frame) / fps;
                for (unsigned foot = 0; foot < 2; ++foot) {
                    const auto calf = foot == 0 ? LeftCalf : RightCalf;
                    const auto thigh = foot == 0 ? LeftThigh : RightThigh;
                    lowestAnkle = std::min(lowestAnkle, normal.dot(current[calf] * ankleLocal[foot] - ground));
                    for (const auto& end : {heelLocal[foot], toeLocal[foot]}) {
                        lowestSole = std::min(lowestSole, normal.dot(current[calf] * end - ground) - .060f);
                    }
                    const float before = (posed[calf].getOrigin() - posed[thigh].getOrigin()).length();
                    const float after = (current[calf].getOrigin() - current[thigh].getOrigin()).length();
                    worstJointError = std::max(worstJointError, std::abs(before - after));
                }
            }
            valid &= ready > 0.f;
            longestSettle = std::max(longestSettle, ready);
        }
    }
    std::cout << "Running-impact fall on flat/sloped raised ground: lowest ankle " << lowestAnkle
              << " m, shoe penetration " << std::min(0.f, lowestSole) << " m, joint error " << worstJointError
              << " m, settles by " << longestSettle << " s.\n";
    return valid && lowestAnkle > .025f && lowestSole > -.025f && worstJointError < .06f;
}

bool checkNativeHitBlends() {
    const auto push = controlledHitBlend("HIT_walk", {1.f, 8.f});
    const auto shot = controlledHitBlend("SHOT_partial", {.8f, 4.f});
    const auto fading = controlledHitBlend("hit_chest", {.025f, -4.f});
    bool preserved = true;
    for (const auto* name : {"WALK_civi", "RUN_civi", "KO_shot_front", "FLOOR_hit", "GETUP_front", "weapon_fire"}) {
        const auto blend = controlledHitBlend(name, {.75f, -2.f});
        preserved &= blend.amount == .75f && blend.delta == -2.f;
    }
    std::cout << "Stock push and shot blend " << push.amount << ", " << shot.amount
              << ". Existing fade-out rate " << fading.delta << ".\n";
    return push.amount < .04f && shot.amount < .04f && push.delta == 0.f && shot.delta == 0.f &&
           fading.amount == .025f && fading.delta == -4.f && preserved;
}

bool checkKneeFlexion() {
    auto input = fixture::standing();
    auto tips = fixture::tips;
    const btVector3 raised(0, 0, .10f), floor(0, 0, 0), up(0, 0, 1);
    for (auto& bone : input) bone.getOrigin() += raised;
    tips.leftHand += raised;
    tips.rightHand += raised;
    tips.leftFoot += raised;
    tips.rightFoot += raised;
    const Impact impact{ImpactKind::Shove, btVector3(1, 0, 0), floor, .3f};
    BalanceRecovery recovery;
    beginBalance(recovery, input, tips, impact, input[Hips].getOrigin(), floor, up);
    const auto output = liveReactionPose(input, tips, impact, .14f, false, &recovery);
    float minimumFlex = SIMD_PI;
    float highestAnkle = 0.f;
    for (const auto thigh : {LeftThigh, RightThigh}) {
        const auto calf = static_cast<Part>(thigh + 1);
        const auto tip = thigh == LeftThigh ? tips.leftFoot : tips.rightFoot;
        const auto ankle = output[calf] * (input[calf].inverse() * tip);
        const auto upper = (output[thigh].getOrigin() - output[calf].getOrigin()).normalized();
        const auto lower = (ankle - output[calf].getOrigin()).normalized();
        minimumFlex = std::min(minimumFlex, SIMD_PI - btAcos(std::clamp(upper.dot(lower), -1.f, 1.f)));
        highestAnkle = std::max(highestAnkle, ankle.z());
    }
    std::cout << "Elevated hit pose knee bend " << minimumFlex * 180.f / SIMD_PI
              << " degrees, highest ankle " << highestAnkle << " m.\n";
    return minimumFlex > .45f && highestAnkle < .16f;
}

bool checkRunningHandoff() {
    const auto stance = fixture::standing();
    const auto tips = fixture::tips;
    const btVector3 floor(0, 0, 0), up(0, 0, 1);
    const Impact hit{ImpactKind::Gunshot, btVector3(1, 0, 0), floor, .2f};
    BalanceRecovery recovery;
    auto root = stance[Hips].getOrigin();
    beginBalance(recovery, stance, tips, hit, root, floor, up);
    float worstNativeError = 0.f, addedMovement = 0.f, thighLengthError = 0.f, lockedStep = 0.f;
    bool interrupted = false;
    for (int frame = 1; frame <= 72; ++frame) {
        const float age = frame / 60.f;
        const bool running = age >= .13f;
        const auto previous = root;
        if (running) root += btVector3(.04f, 0, 0);
        const auto movement = advanceBalance(recovery, root, age, 1.f / 60.f, running);
        root += movement;
        recovery.lastRoot = root;
        if (age >= .9f) addedMovement += movement.length();
        if (running && age < .5f) {
            interrupted = !recovery.returningToGait && recovery.runLock > 0.f;
            lockedStep = std::max(lockedStep, (root - previous).length());
        }

        const auto displacement = root - stance[Hips].getOrigin();
        auto input = stance;
        auto moved = tips;
        for (auto& bone : input) bone.getOrigin() += displacement;
        moved.leftHand += displacement;
        moved.rightHand += displacement;
        moved.leftFoot += displacement;
        moved.rightFoot += displacement;
        for (const auto thigh : {LeftThigh, RightThigh}) {
            const auto calf = static_cast<Part>(thigh + 1);
            const bool left = thigh == LeftThigh;
            const auto hip = input[thigh].getOrigin();
            const btQuaternion stride(btVector3(1, 0, 0), .7f * std::sin(age * 15.f + (left ? SIMD_PI : 0.f)));
            auto& foot = left ? moved.leftFoot : moved.rightFoot;
            input[thigh].setRotation(stride);
            input[calf].setOrigin(hip + quatRotate(stride, input[calf].getOrigin() - hip));
            input[calf].setRotation(stride);
            foot = hip + quatRotate(stride, foot - hip);
        }
        const auto output = liveReactionPose(input, moved, hit, age, false, &recovery);
        for (const auto thigh : {LeftThigh, RightThigh}) {
            const auto calf = static_cast<Part>(thigh + 1);
            const float nativeLength = (input[calf].getOrigin() - input[thigh].getOrigin()).length();
            const float drawnLength = (output[calf].getOrigin() - output[thigh].getOrigin()).length();
            thighLengthError = std::max(thighLengthError, std::abs(nativeLength - drawnLength));
            if (age >= .90f) {
                worstNativeError = std::max(worstNativeError, (output[calf].getOrigin() - input[calf].getOrigin()).length());
                const auto localFoot = input[calf].inverse() * (thigh == LeftThigh ? moved.leftFoot : moved.rightFoot);
                worstNativeError = std::max(worstNativeError,
                    (output[calf] * localFoot - input[calf] * localFoot).length());
            }
        }
    }
    std::cout << "Running handoff native leg error " << worstNativeError << " m, added root movement "
              << addedMovement << " m, thigh length error " << thighLengthError
              << " m. Run interrupted " << interrupted << ", largest locked step " << lockedStep << " m.\n";
    return recovery.returningToGait && recovery.gaitBlend == 1.f && worstNativeError < .0001f &&
           addedMovement < .00001f && thighLengthError < .0001f && interrupted && lockedStep < .025f;
}

bool checkShotInterruption() {
    const auto stance = fixture::standing();
    const auto tips = fixture::tips;
    const btVector3 floor(0,0,0), up(0,0,1);
    float firstRelease = 10.f, repeatRelease = 10.f, legRelease = 10.f;
    bool valid = true;
    for (int fps : {30,60,144}) for (unsigned scenario = 0; scenario < 3; ++scenario) {
        const Impact impact{ImpactKind::Gunshot, btVector3(1,0,0), floor, .2f,
                            scenario == 2 ? LeftThigh : Chest};
        BalanceRecovery balance;
        auto root = stance[Hips].getOrigin();
        beginBalance(balance, stance, tips, impact, root, floor, up);
        float released = 0.f;
        bool shotAgain = false;
        for (int frame = 1; frame <= fps * 1.3f; ++frame) {
            const float age = static_cast<float>(frame) / fps;
            if (scenario == 1 && !shotAgain && age >= .35f) {
                addBalancePush(balance, impact);
                shotAgain = true;
            }
            root += btVector3(3.f / fps,0,0); // A fleeing AI continually requests a run.
            root += advanceBalance(balance, root, age, 1.f / fps, age > .22f);
            balance.lastRoot = root;
            valid &= !balance.fallRequested;
            if (balance.returningToGait && released == 0.f) released = age;
        }
        valid &= released > 0.f && balance.gaitBlend == 1.f;
        if (scenario == 0) firstRelease = std::min(firstRelease, released);
        if (scenario == 1) repeatRelease = std::min(repeatRelease, released);
        if (scenario == 2) legRelease = std::min(legRelease, released);
    }
    std::cout << "Running resumes after light body shot at " << firstRelease << " s, repeated shot at "
              << repeatRelease << " s, leg shot at " << legRelease << " s across 30/60/144 FPS.\n";
    return valid && firstRelease >= .52f && repeatRelease >= .85f && legRelease >= .85f;
}

bool checkWorldWalls() {
    const btVector3 floor(0, 0, 0), up(0, 0, 1);
    const auto stance = fixture::standing();
    const auto tips = fixture::tips;
    const auto quad = [](std::vector<WorldTriangle>& mesh, const btVector3& a, const btVector3& b,
                         const btVector3& c, const btVector3& d) {
        mesh.push_back({a, b, c}); mesh.push_back({a, c, d});
    };
    std::vector<WorldTriangle> wall;
    quad(wall, btVector3(.85f,-4,0), btVector3(.85f,-4,4), btVector3(.85f,4,4), btVector3(.85f,4,0));
    // A perpendicular surface makes a corner; both surfaces are finite mesh faces.
    quad(wall, btVector3(-4,.85f,0), btVector3(4,.85f,0), btVector3(4,.85f,4), btVector3(-4,.85f,4));
    bool valid = true;
    float furthest = -10.f, openTravel = 0.f;
    for (int fps : {30, 60, 144}) {
        const auto direction = btVector3(1, 1, 0).normalized();
        Impact impact{ImpactKind::Gunshot, direction, direction * 1.2f, .8f};
        impact.buckshot = true;
        Ragdoll body(stance, up, floor, impact, &tips);
        body.setWorldGeometry(wall);
        for (int frame = 0; frame < 3 * fps; ++frame) {
            if (frame == fps) body.setWorldGeometry(wall); // Refresh a loaded mesh while touching it.
            body.advance(1.f / fps);
            for (const auto& joint : body.bonePose()) {
                furthest = std::max(furthest, std::max(joint.getOrigin().x(), joint.getOrigin().y()));
                valid &= std::isfinite(joint.getOrigin().z());
            }
        }
        valid &= body.hasWorldContact();
        body.setWorldGeometry({}); // Streaming cleanup must release all mesh storage safely.
    }
    std::vector<WorldTriangle> doorway;
    quad(doorway, btVector3(.85f,-4,0), btVector3(.85f,-4,4), btVector3(.85f,-1.2f,4), btVector3(.85f,-1.2f,0));
    quad(doorway, btVector3(.85f,1.2f,0), btVector3(.85f,1.2f,4), btVector3(.85f,4,4), btVector3(.85f,4,0));
    Impact impact{ImpactKind::Gunshot, btVector3(1,0,0), btVector3(1.2f,0,0), .8f};
    impact.buckshot = true;
    Ragdoll throughDoor(stance, up, floor, impact, &tips);
    throughDoor.setWorldGeometry(doorway);
    for (int frame = 0; frame < 180; ++frame) throughDoor.advance(1.f / 60.f);
    openTravel = throughDoor.bonePose()[Chest].getOrigin().x();
    std::cout << "Wall/corner collision at 30/60/144 FPS: furthest joint " << furthest
              << " m against walls at 0.85 m; clear doorway travel " << openTravel << " m.\n";
    return valid && furthest < .89f && openTravel > 1.2f;
}

bool checkBuckshot() {
    const btVector3 floor(0, 0, 0), up(0, 0, 1);
    const auto stance = fixture::standing();
    const auto tips = fixture::tips;
    struct Travel { float distance, rise; };
    const auto simulate = [&](bool buckshot, bool continuing, int fps) {
        Impact impact{ImpactKind::Gunshot, btVector3(1,0,0), btVector3(0,0,0), .7f};
        impact.buckshot = buckshot;
        impact.continuingFall = continuing;
        if (continuing) impact.velocity = btVector3(1,0,0);
        Ragdoll body(stance, up, floor, impact, &tips);
        float rise = 0.f;
        for (int frame = 0; frame < 3 * fps; ++frame) {
            body.advance(1.f / fps);
            rise = std::max(rise, body.bonePose()[Hips].getOrigin().z() - 1.f);
        }
        return Travel{body.bonePose()[Chest].getOrigin().x(), rise};
    };
    const auto regular = simulate(false, false, 60);
    const auto pellets = simulate(true, false, 60);
    const auto slow = simulate(true, false, 30);
    const auto fast = simulate(true, false, 144);
    const auto carriedRegular = simulate(false, true, 60);
    const auto carriedBuckshot = simulate(true, true, 60);
    std::cout << "Ordinary shot travel " << regular.distance << " m; shotgun " << pellets.distance
              << " m, rise " << pellets.rise << " m; 30/144 FPS difference " << std::abs(slow.distance-fast.distance)
              << " m. Continued-fall extra kick " << std::abs(carriedRegular.distance-carriedBuckshot.distance) << " m.\n";
    return pellets.distance > regular.distance + .4f && pellets.distance < 5.f && pellets.rise < .20f &&
           std::abs(slow.distance-fast.distance) < .20f &&
           std::abs(carriedRegular.distance-carriedBuckshot.distance) < .005f;
}

bool checkPoseMotionTransfer() {
    const auto stance = fixture::standing();
    const auto tips = fixture::tips;
    const btVector3 floor(0,0,0), up(0,0,1), travel(1.2f,.4f,0);
    constexpr float turnSpeed = 1.2f;
    const auto sample = [&](float time) {
        auto pose = stance;
        const auto hips = stance[Hips].getOrigin();
        const btQuaternion turn(up, turnSpeed * time);
        for (auto& joint : pose) {
            joint.setOrigin(hips + quatRotate(turn, joint.getOrigin()-hips) + travel*time + up*2.f);
            joint.setRotation(turn * joint.getRotation());
        }
        return pose;
    };
    float worstVelocityError = 0.f, worstSpinError = 0.f, initialJump = 0.f, largestJointError = 0.f;
    float retainedTurn = 0.f, uniformTurn = 0.f;
    bool valid = true;
    for (int fps : {30,60,144}) {
        const float dt = 1.f/fps;
        const auto previous = sample(0.f), current = sample(dt);
        const auto motion = estimatePoseMotion(previous, current, dt);
        valid &= motion.valid;
        for (unsigned i=0; i<PartCount; ++i) {
            const auto radius = current[i].getOrigin()-current[Hips].getOrigin();
            const auto expected = (up*turnSpeed).cross(radius);
            worstVelocityError = std::max(worstVelocityError,(motion.bones[i].linear-expected).length());
            worstSpinError = std::max(worstSpinError,(motion.bones[i].angular-up*turnSpeed).length());
        }
        auto moved = tips;
        const btTransform placement(btQuaternion(up,turnSpeed*dt),
            current[Hips].getOrigin()-quatRotate(btQuaternion(up,turnSpeed*dt),stance[Hips].getOrigin()));
        moved.leftFoot=placement*tips.leftFoot;
        moved.rightFoot=placement*tips.rightFoot;
        Impact hit{ImpactKind::Shove,btVector3(1,0,0),motion.translation,.5f};
        hit.continuingFall=true;
        Ragdoll carried(current,up,floor,hit,&moved,&motion);
        Ragdoll uniform(current,up,floor,hit,&moved);
        const auto first=carried.bonePose();
        for (unsigned i=0;i<PartCount;++i)
            initialJump=std::max(initialJump,(first[i].getOrigin()-current[i].getOrigin()).length());
        carried.advance(.025f);
        uniform.advance(.025f);
        const auto turnAmount=[&](const Pose& pose) {
            auto rotation=pose[Hips].getRotation()*current[Hips].getRotation().inverse();
            if(rotation.w()<0.f) rotation=-rotation;
            return 2.f*btAtan2(btVector3(rotation.x(),rotation.y(),rotation.z()).length(),rotation.w());
        };
        retainedTurn=std::max(retainedTurn,turnAmount(carried.bonePose()));
        uniformTurn=std::max(uniformTurn,turnAmount(uniform.bonePose()));
        for (int frame=0;frame<2*fps;++frame) {
            carried.advance(1.f/fps);
            const auto pose=carried.bonePose();
            for (auto part : {LeftCalf,RightCalf,LeftForearm,RightForearm}) {
                const auto parent=static_cast<Part>(part-1);
                const float before=(current[part].getOrigin()-current[parent].getOrigin()).length();
                const float after=(pose[part].getOrigin()-pose[parent].getOrigin()).length();
                largestJointError=std::max(largestJointError,std::abs(before-after));
                valid &= std::isfinite(after);
            }
        }
        auto signFlipped=current;
        for(auto& joint:signFlipped) joint.setRotation(-joint.getRotation());
        const auto equivalent=estimatePoseMotion(current,signFlipped,dt);
        valid &= equivalent.valid && equivalent.bones[Chest].angular.length2()<.000001f;
    }
    auto corrupted=stance;
    corrupted[LeftCalf].getOrigin().setX(std::numeric_limits<float>::quiet_NaN());
    auto teleported=stance;
    for(auto& joint:teleported) joint.getOrigin()+=btVector3(2,0,0);
    auto abrupt=stance;
    abrupt[LeftCalf].setRotation(btQuaternion(btVector3(1,0,0),1.f));
    abrupt[LeftCalf].getOrigin()+=btVector3(0,.3f,.1f);
    const auto bounded=estimatePoseMotion(stance,abrupt,1.f/60.f);
    valid &= !estimatePoseMotion(stance,stance,0.f).valid &&
             !estimatePoseMotion(stance,stance,.5f).valid &&
             !estimatePoseMotion(stance,teleported,1.f/60.f).valid &&
             !estimatePoseMotion(stance,corrupted,1.f/60.f).valid && bounded.valid &&
             bounded.bones[LeftCalf].angular.length()<=4.001f && bounded.bones[LeftCalf].linear.length()<=2.001f;
    std::cout << "Pose motion at 30/60/144 FPS: relative velocity error " << worstVelocityError
              << " m/s, spin error " << worstSpinError << " rad/s, initial pose jump " << initialJump
              << " m. Carried turn " << retainedTurn << ", uniform start " << uniformTurn
              << " rad; maximum joint error " << largestJointError << " m.\n";
    return valid && worstVelocityError<.035f && worstSpinError<.001f && initialJump<.00001f &&
           retainedTurn>.012f && retainedTurn>uniformTurn+.01f && largestJointError<.06f;
}

bool checkLivingFallRecovery() {
    const auto standing = fixture::standing();
    const auto tips = fixture::tips;
    const btVector3 floor(0, 0, 0), up(0, 0, 1);
    const Impact hit{ImpactKind::Shove, btVector3(1, 0, 0), floor, .85f};
    auto root = standing[Hips].getOrigin();
    BalanceRecovery balance;
    beginBalance(balance, standing, tips, hit, root, floor, up);
    auto seed = standing;
    auto seedTips = tips;
    PoseMotion transitionMotion;
    for (int frame = 1; frame <= 60 && !balance.fallRequested; ++frame) {
        const float age = frame / 120.f;
        root += advanceBalance(balance, root, age, 1.f / 120.f);
        balance.lastRoot = root;
        auto input = standing;
        const auto displacement = root - standing[Hips].getOrigin();
        for (auto& bone : input) bone.getOrigin() += displacement;
        const PoseTips moved{tips.leftHand + displacement, tips.rightHand + displacement,
                             tips.leftFoot + displacement, tips.rightFoot + displacement};
        if (!balance.fallRequested) {
            const auto next = liveReactionPose(input, moved, hit, age, false, &balance);
            transitionMotion = estimatePoseMotion(seed, next, 1.f / 120.f);
            seed = next;
            seedTips.leftFoot = seed[LeftCalf] * (input[LeftCalf].inverse() * moved.leftFoot);
            seedTips.rightFoot = seed[RightCalf] * (input[RightCalf].inverse() * moved.rightFoot);
        }
    }
    if (!balance.fallRequested) return false;

    auto fallImpact = hit;
    fallImpact.velocity = balance.momentum;
    fallImpact.continuingFall = true;
    Ragdoll fallen(seed, up, floor, fallImpact, &seedTips, &transitionMotion);
    float readyAt = 0.f;
    for (int frame = 1; frame <= 600; ++frame) {
        fallen.advance(1.f / 120.f);
        if (fallen.readyToGetUp()) {
            readyAt = frame / 120.f;
            break;
        }
    }
    const auto groundPose = fallen.bonePose();
    const auto start = blendGetUpPose(groundPose, standing, 0.f);
    const auto finish = blendGetUpPose(groundPose, standing, .35f);
    float endpointError = 0.f;
    bool finite = true;
    for (unsigned part = 0; part < PartCount; ++part) {
        endpointError = std::max(endpointError, (start[part].getOrigin() - groundPose[part].getOrigin()).length());
        endpointError = std::max(endpointError, (finish[part].getOrigin() - standing[part].getOrigin()).length());
        for (int frame = 0; frame <= 21; ++frame) {
            const auto point = blendGetUpPose(groundPose, standing, frame / 60.f)[part].getOrigin();
            finite &= std::isfinite(point.x()) && std::isfinite(point.y()) && std::isfinite(point.z());
        }
    }
    BalanceRecovery legShot;
    const Impact shot{ImpactKind::Gunshot, btVector3(1, 0, 0), floor, .6f, LeftThigh};
    root = standing[Hips].getOrigin();
    beginBalance(legShot, standing, tips, shot, root, floor, up);
    for (int frame = 1; frame <= 60 && !legShot.fallRequested; ++frame) {
        root += advanceBalance(legShot, root, frame / 120.f, 1.f / 120.f);
        legShot.lastRoot = root;
    }
    std::cout << "Living fall settles for get-up at " << readyAt << " s. Transition endpoint error "
              << endpointError << " m. Leg shot loses balance " << legShot.fallRequested << ".\n";
    return readyAt > 1.f && readyAt < 5.f && groundPose[Hips].getOrigin().z() < .60f &&
           endpointError < .00001f && finite && legShot.fallRequested;
}

}  // namespace

int main() {
    const btVector3 flat(0, 0, 1);
    const auto shot30 = simulate(ImpactKind::Gunshot, 1.f, flat, 30);
    const auto shot144 = simulate(ImpactKind::Gunshot, 1.f, flat, 144);
    const auto shove = simulate(ImpactKind::Shove, -1.f, flat, 60);
    const auto car = simulate(ImpactKind::Vehicle, 1.f, btVector3(.08f, 0, 1).normalized(), 60);

    for (const auto& result : {shot30, shot144, shove, car}) {
        std::cout << "Travel " << result.travel << " m, late drift " << result.drift
                  << " m, largest joint error " << result.separation << " m.\n";
        if (!result.valid || result.drift > .08f || result.separation > .16f) return 1;
    }
    if (shove.travel < .16f || car.travel < shot30.travel + .75f ||
        std::abs(shot30.travel - shot144.travel) > .12f) return 1;
    const bool blast = checkBlast();
    const bool vehicle = checkMovingVehicle();
    const bool groundedFall = checkGroundedFall();
    const bool guard = checkShotArms();
    const bool steps = checkRecoverySteps();
    const bool shoulders = checkShoulderContacts();
    const bool feet = checkFootContacts();
    const bool repeated = checkRepeatedPushes();
    const bool blockedCatch = checkBlockedCatchAndGait();
    const bool running = checkRunningHandoff();
    const bool nativeBlends = checkNativeHitBlends();
    const bool knees = checkKneeFlexion();
    const bool motionTransfer = checkPoseMotionTransfer();
    const bool livingRecovery = checkLivingFallRecovery();
    const bool shotInterruption = checkShotInterruption();
    const bool walls = checkWorldWalls();
    const bool buckshot = checkBuckshot();
    std::cout << "Checks: blast " << blast << ", vehicle " << vehicle << ", fall " << groundedFall
              << ", guard " << guard << ", balance " << steps << ", running " << running
              << ", shoulders " << shoulders << ", feet " << feet << ", repeated " << repeated << ", blocked " << blockedCatch << ", blending " << nativeBlends << ", knees " << knees << ", motion transfer " << motionTransfer << ", get-up " << livingRecovery << ", shot interruption " << shotInterruption << ", walls " << walls << ", buckshot " << buckshot << ".\n";
    return blast && vehicle && groundedFall && guard && steps && running && nativeBlends && knees &&
           livingRecovery && motionTransfer && shoulders && feet && repeated && blockedCatch && shotInterruption && walls && buckshot ? 0 : 1;
}
