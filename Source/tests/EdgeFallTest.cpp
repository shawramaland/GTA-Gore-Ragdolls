// v0.57: bodies shot near a drop, and bodies that used to turn round while
// they staggered.
//
// The rooftop fixture is a flat roof 8 m above a street. The game is not
// running here, so the bridge is emulated: every 100 ms the "game" is asked
// for the floor under the body, exactly as syncGroundSupport() does, and the
// answer goes to setGroundPlane(). The scenery mesh is handed over the way
// syncWorldColliders() would. This checks the logic and the physics. It cannot
// check what Vice City's or GTA III's own collision data looks like.
#include "StandingPose.h"
#include "EuphoriaTuning.h"
#include "Ragdoll.h"

#include <cmath>
#include <cstdio>
#include <iostream>
#include <string>
#include <vector>

namespace {
using namespace ragdoll;
const btVector3 up(0, 0, 1);
constexpr float roofHeight = 8.f;
bool passed = true;
void check(bool value, const std::string& message) {
    if (!value) { passed = false; std::cerr << "FAIL: " << message << '\n'; }
}

Pose standing(const btTransform& place) {
    auto pose = fixture::standing();
    for (auto& part : pose) part = place * part;
    return pose;
}
PoseTips tipsAt(const btTransform& place) {
    return {place * btVector3(-.25f, 0, .99f), place * btVector3(.25f, 0, .99f),
            place * btVector3(-.1f, 0, .12f), place * btVector3(.1f, 0, .12f)};
}

// The roof covers y <= 0. Its edge is the line y = 0 and the street is beyond.
struct World {
    enum Kind { Edge, Parapet, Kerb, Open, Hole, StreetOnly, Truncated } kind = Edge;
};
void quad(std::vector<WorldTriangle>& t, btVector3 a, btVector3 b, btVector3 c, btVector3 d) {
    t.push_back({a, b, c});
    t.push_back({a, c, d});
}
std::vector<WorldTriangle> mesh(const World& world) {
    std::vector<WorldTriangle> t;
    const float h = roofHeight;
    if (world.kind == World::Open) { quad(t, {-12,-12,h}, {12,-12,h}, {12,12,h}, {-12,12,h}); return t; }
    // Hole: the mesh stops 0.9 m short of where the game's floor ends.
    const float end = world.kind == World::Hole ? -.9f : 0.f;
    if (world.kind != World::StreetOnly) quad(t, {-12,-12,h}, {12,-12,h}, {12,end,h}, {-12,end,h});
    quad(t, {-12,0,h}, {12,0,h}, {12,0,0}, {-12,0,0});
    quad(t, {-12,0,0}, {12,0,0}, {12,14,0}, {-12,14,0});
    if (world.kind == World::Parapet || world.kind == World::Kerb) {
        const float top = h + (world.kind == World::Parapet ? 1.f : .3f);
        quad(t, {-12,-.15f,h}, {12,-.15f,h}, {12,-.15f,top}, {-12,-.15f,top});
        quad(t, {-12,0,h}, {12,0,h}, {12,0,top}, {-12,0,top});
        quad(t, {-12,-.15f,top}, {12,-.15f,top}, {12,0,top}, {-12,0,top});
    }
    if (world.kind == World::Truncated)
        while (t.size() < maxWorldTriangles) t.push_back({{20,20,0}, {20.1f,20,0}, {20,20.1f,0}});
    return t;
}
float gameFloor(const World& world, const btVector3& point) {
    return world.kind == World::Open || point.y() <= 0.f ? roofHeight : 0.f;
}

struct Roof {
    std::string name;
    float distance = 1.2f;       // from the edge
    float angle = 0.f;           // 0: the bullet pushes straight at the edge, 180: away from it
    World world{};
    float strength = .35f;
    int fps = 60;
};
struct Outcome {
    bool finite = true, wentOver = false, sawEdge = false, trusted = false, refused = false, sawFlail = false, sawStagger = false;
    unsigned steps = 0;
    int reason = 0;
    float onFeet = 0.f, overAt = -1.f, downAt = -1.f, sunk = 0.f, largestFrame = 0.f, flail = 0.f;
    btVector3 rest{0, 0, 0};
};
Outcome fall(const Roof& roof) {
    const btVector3 at(0, -roof.distance, roofHeight);
    const float a = roof.angle * SIMD_PI / 180.f;
    const btVector3 direction(std::sin(a), std::cos(a), 0);
    // The victim faces whoever shot it.
    const btTransform place(btQuaternion(up, std::atan2(-direction.x(), direction.y()) + SIMD_PI), at);
    Impact hit{ImpactKind::Gunshot, direction, {0, 0, 0}, roof.strength, Chest};
    hit.stagger = true;
    const auto pose = standing(place);
    const auto tips = tipsAt(place);
    Ragdoll body(pose, up, at, hit, &tips);
    body.setWorldGeometry(mesh(roof.world));
    Outcome r;
    auto previous = body.bonePose();
    float sampleAge = 1.f;
    const float dt = 1.f / roof.fps;
    for (int frame = 1; frame <= 6 * roof.fps; ++frame) {
        const float t = frame * dt;
        sampleAge += dt;
        if (sampleAge >= .1f) {
            // syncGroundSupport(): under the simulated weight once there is one.
            sampleAge = 0.f;
            const auto& f = body.fallFeedback();
            const auto drawn = previous[Hips].getOrigin().lerp(previous[Chest].getOrigin(), .40f);
            const bool weighed = (f.center - drawn).length2() < 1.f;
            const auto probe = weighed ? f.center : drawn;
            body.setGroundPlane(up, {probe.x(), probe.y(), gameFloor(roof.world, probe)}, weighed);
        }
        body.advance(dt);
        const auto& f = body.fallFeedback();
        const auto current = body.bonePose();
        if (f.behaviour == Behaviour::Stagger) { r.sawStagger = true; r.onFeet = t; r.steps = f.steps; }
        if (f.behaviour == Behaviour::Airborne) { r.sawFlail = true; r.flail += dt; }
        if (f.staggerEnd) r.reason = f.staggerEnd;
        r.sawEdge |= f.edgeDistance > 0.f;
        r.trusted |= f.sceneryTrusted && f.center.z() > roofHeight;   // while it is still up there
        r.refused |= f.sceneryRefused;
        if (f.wentOver && !r.wentOver) { r.wentOver = true; r.overAt = t; }
        if (r.downAt < 0.f && f.center.z() < .6f) r.downAt = t;
        for (unsigned i = 0; i < PartCount; ++i) {
            const auto point = current[i].getOrigin();
            r.finite &= std::isfinite(point.length2()) && std::isfinite(current[i].getRotation().length2());
            r.largestFrame = std::max(r.largestFrame, (point - previous[i].getOrigin()).length() * roof.fps / 30.f);
            // A joint over the game's floor must not go under it.
            const float floor = gameFloor(roof.world, point);
            if (point.z() > floor - 2.f) r.sunk = std::max(r.sunk, floor - point.z());
        }
        previous = current;
    }
    r.rest = body.fallFeedback().center;
    std::printf("%-44s fps %3d  feet %.2f s %u steps end %2d  %-10s at %5.2f s  flail %.2f s  down %5.2f s  rest y %+5.2f z %5.2f\n",
                roof.name.c_str(), roof.fps, r.onFeet, r.steps, r.reason, r.wentOver ? "went over" : "stayed up", r.overAt, r.flail,
                r.downAt, r.rest.y(), r.rest.z());
    check(r.finite, roof.name + ": must stay finite");
    check(r.sunk < .25f, roof.name + ": no joint may sink through the game's floor (" + std::to_string(r.sunk) + " m)");
    // Terminal velocity from 8 m is 12.5 m/s, 0.42 m per 1/30 s.
    check(r.largestFrame < .8f, roof.name + ": no joint may be flung (" + std::to_string(r.largestFrame) + " m per 1/30 s)");
    return r;
}
bool onStreet(const Outcome& r) { return r.rest.z() < .6f && r.rest.y() > 0.f; }
bool onRoof(const Outcome& r) { return r.rest.z() > roofHeight - .1f && r.rest.y() < .3f; }

// ---- facing ----------------------------------------------------------------
float yawOf(const Pose& pose) {
    const auto across = pose[RightThigh].getOrigin() - pose[LeftThigh].getOrigin();
    return std::atan2(across.y(), across.x());
}
struct Turn { float onFeet = 0.f, turned = 0.f, peakSpin = 0.f; unsigned steps = 0; bool staggered = false; };
// A fatal first hit, then (optionally) more bullets into the same place.
Turn turning(Part part, const btVector3& point, const btVector3& direction, float strength, int laterShots, float laterImpulse) {
    Impact hit{ImpactKind::Gunshot, direction, {0, 0, 0}, strength, part};
    hit.stagger = true;
    hit.hasPoint = true;
    hit.point = point;
    const auto pose = standing(btTransform::getIdentity());
    const auto tips = tipsAt(btTransform::getIdentity());
    Ragdoll body(pose, up, {0, 0, 0}, hit, &tips);
    Turn r;
    float previous = yawOf(body.bonePose());
    int fired = 0;
    for (int frame = 1; frame <= 360; ++frame) {
        const float t = frame / 120.f;
        // CorpseWeapons.inl lets through at most one bullet per 70 ms.
        if (fired < laterShots && t * 1000.f >= 70.f * (fired + 1)) {
            const auto now = body.bonePose();
            body.hit(part, now[part].getOrigin() + btVector3(0, .05f, .05f), direction, laterImpulse);
            ++fired;
        }
        body.advance(1.f / 120.f);
        const float yaw = yawOf(body.bonePose());
        float step = yaw - previous;
        while (step > SIMD_PI) step -= SIMD_2_PI;
        while (step < -SIMD_PI) step += SIMD_2_PI;
        previous = yaw;
        const auto& f = body.fallFeedback();
        r.peakSpin = std::max(r.peakSpin, std::abs(f.spin));
        if (f.behaviour == Behaviour::Stagger) { r.staggered = true; r.turned += step; r.onFeet = t; r.steps = f.steps; }
    }
    return r;
}
}  // namespace

int main() {
    auto& tune = euphoriaTuning();
    const EuphoriaTuning defaults{};

    // ---- a drop within reach ------------------------------------------------
    for (const int fps : {30, 60, 144}) {
        const auto toward = fall({"1.2 m from the edge, shot toward it", 1.2f, 0.f, {}, .35f, fps});
        check(toward.trusted && toward.sawEdge, "The scenery under the body is trusted and the drop is seen");
        check(toward.sawStagger && toward.steps >= 1, "The body stumbles before it goes (" + std::to_string(toward.steps) + " steps)");
        check(toward.wentOver && onStreet(toward), "A body shot toward a roof edge 1.2 m away goes over it");
        check(toward.reason == 8, "Its stagger ends because it ran out of roof (reason " + std::to_string(toward.reason) + ")");
        check(toward.sawFlail && toward.flail > .3f, "It flails on the way down instead of dropping limp (" +
              std::to_string(toward.flail) + " s)");
        check(toward.overAt < 2.f, "It is over the edge within two seconds (" + std::to_string(toward.overAt) + " s)");
    }
    {
        // The usual case in play: the shooter is below, so the bullet pushes the
        // victim back from the edge it is standing at.
        const auto below = fall({"1.0 m from the edge, shot from below", 1.f, 180.f});
        check(below.wentOver && onStreet(below), "A body standing at a roof edge goes over it even when shot from below");
        check(below.overAt < 3.f, "and does so within three seconds (" + std::to_string(below.overAt) + " s)");
        const auto along = fall({"1.0 m from the edge, shot along it", 1.f, 90.f});
        check(along.wentOver && onStreet(along), "A body shot along a roof edge a metre away goes over it");
        const auto rifle = fall({"1.2 m, toward, rifle", 1.2f, 0.f, {}, .7f});
        check(rifle.wentOver && onStreet(rifle), "A harder hit goes over as well");
    }
    {
        const auto far = fall({"3.5 m from the edge, shot toward it", 3.5f, 0.f});
        check(!far.wentOver && onRoof(far) && !far.sawEdge, "A drop 3.5 m away is out of reach and changes nothing");
        const auto sideFar = fall({"1.8 m from the edge, shot along it", 1.8f, 90.f});
        check(!sideFar.wentOver && onRoof(sideFar), "Nearly two metres off, a shot along the edge does not send the body over");
    }
    {
        // EdgeFallPercent.
        tune.edgeFall = 0.f;
        const auto off = fall({"1.8 m, toward, EdgeFallPercent=0", 1.8f, 0.f});
        tune = defaults;
        const auto on = fall({"1.8 m, toward, EdgeFallPercent=100", 1.8f, 0.f});
        check(!off.sawEdge && onRoof(off), "EdgeFallPercent=0: no pull, the body falls where the bullet leaves it");
        check(on.wentOver && onStreet(on), "EdgeFallPercent=100: the same shot 1.8 m from the edge ends on the street");
        tune.edgeFall = 0.f;
        const auto physics = fall({"0.6 m, toward, EdgeFallPercent=0", .6f, 0.f});
        tune = defaults;
        check(physics.wentOver && onStreet(physics) && physics.sawFlail,
              "With the pull off, a body the bullet itself carries over still falls and still flails");
    }
    {
        // What stops it.
        const auto parapet = fall({"1.2 m, toward, 1 m parapet", 1.2f, 0.f, {World::Parapet}});
        check(!parapet.wentOver && !parapet.sawEdge && parapet.rest.y() < 0.f && parapet.rest.z() > roofHeight - .1f,
              "A waist-high parapet hides the drop: the body stays on the roof");
        const auto kerb = fall({"1.2 m, toward, 0.3 m kerb", 1.2f, 0.f, {World::Kerb}});
        check(kerb.wentOver && onStreet(kerb), "A kerb below shin height does not: the body trips over it and goes");
        const auto open = fall({"open roof, no edge anywhere", 1.2f, 0.f, {World::Open}});
        check(open.trusted && !open.sawEdge && !open.wentOver && open.rest.z() > roofHeight - .1f,
              "On an open floor nothing is seen and nothing changes");
    }
    {
        // Scenery that cannot be relied on.
        const auto hole = fall({"1.2 m, toward, mesh ends before the floor does", 1.2f, 0.f, {World::Hole}});
        check(hole.refused, "Where the game still has a floor under the body, the mesh is overruled");
        check(hole.sunk < .25f, "and the body is not dropped through that floor (" + std::to_string(hole.sunk) + " m)");
        const auto none = fall({"1.2 m, toward, no roof in the mesh at all", 1.2f, 0.f, {World::StreetOnly}});
        check(!none.trusted && !none.sawEdge, "Scenery that does not hold the floor under the body is not trusted");
        const auto cut = fall({"1.2 m, toward, scenery list cut off at the limit", 1.2f, 0.f, {World::Truncated}});
        check(!cut.trusted && !cut.sawEdge, "A scenery list cut off at the triangle limit is not trusted");
        const auto walked = fall({"0.6 m, toward, no roof in the mesh at all", .6f, 0.f, {World::StreetOnly}});
        check(walked.wentOver && onStreet(walked) && walked.sawFlail,
              "Without trusted scenery the floor probe alone still notices a body going over, and it flails");
    }
    {
        // Enabled=0 must not pick any of this up.
        tune.enabled = false;
        const auto legacy = fall({"1.2 m, toward, behaviour layer off", 1.2f, 0.f});
        tune = defaults;
        check(!legacy.wentOver && !legacy.sawEdge && !legacy.trusted && !legacy.sawFlail,
              "With Enabled=0 none of the edge logic runs");
    }

    // ---- facing ---------------------------------------------------------------
    // Measured with this same fixture, v0.56 turned the whole body 27 to 46
    // degrees while it stepped after one off-centre hit, and 37 to 76 degrees
    // when more bullets followed. The torso may twist; the feet must not walk
    // the body round.
    {
        struct Shot { const char* name; Part part; btVector3 point, direction; float strength; };
        const Shot shots[]{
            {"pistol, left shoulder, from the front", LeftUpperArm, {-.21f, .05f, 1.45f}, {0, -1, 0}, .35f},
            {"rifle, left shoulder, from the front", LeftUpperArm, {-.21f, .05f, 1.45f}, {0, -1, 0}, .7f},
            {"rifle, right shoulder, from behind", RightUpperArm, {.21f, -.05f, 1.45f}, {0, 1, 0}, .7f},
            {"rifle, left shoulder, at 45 degrees", LeftUpperArm, {-.21f, .05f, 1.45f}, {.7f, -.7f, 0}, .7f},
        };
        for (const auto& shot : shots) {
            const auto held = turning(shot.part, shot.point, shot.direction, shot.strength, 0, 0.f);
            tune.headingHold = 0.f;
            const auto loose = turning(shot.part, shot.point, shot.direction, shot.strength, 0, 0.f);
            tune = defaults;
            std::printf("%-44s turned %+5.1f deg on its feet in %.2f s (%u steps); without the hold %+5.1f deg\n", shot.name,
                        held.turned * SIMD_DEGS_PER_RAD, held.onFeet, held.steps, loose.turned * SIMD_DEGS_PER_RAD);
            check(held.staggered && held.steps >= 1, std::string(shot.name) + ": still staggers and steps");
            check(std::abs(held.turned) < 18.f * SIMD_RADS_PER_DEG, std::string(shot.name) + ": the body must not turn round while it steps (" +
                  std::to_string(held.turned * SIMD_DEGS_PER_RAD) + " deg)");
            check(std::abs(held.turned) < std::abs(loose.turned), std::string(shot.name) + ": KeepFacingPercent is what holds it");
        }
        struct Burst { const char* name; float impulse; int shots; };
        for (const Burst burst : {Burst{"uzi, 10 more into the left shoulder", 2.f, 10}, Burst{"m60, 10 more into the left shoulder", 4.f, 10},
                                  Burst{"uzi, 5 more then stop", 2.f, 5}}) {
            const auto held = turning(LeftUpperArm, {-.21f, .05f, 1.45f}, {0, -1, 0}, .35f, burst.shots, burst.impulse);
            std::printf("%-44s turned %+5.1f deg on its feet in %.2f s (%u steps), peak spin torque %.0f\n", burst.name,
                        held.turned * SIMD_DEGS_PER_RAD, held.onFeet, held.steps, held.peakSpin);
            // Ten rifle bullets into one shoulder carry real angular momentum.
            // v0.58: a body driven fast by a burst now keeps its feet longer
            // (0.77 s against 0.43 s), so the same turn rate adds up to more.
            check(std::abs(held.turned) < 35.f * SIMD_RADS_PER_DEG && std::abs(held.turned) < 50.f * SIMD_RADS_PER_DEG * held.onFeet, std::string(burst.name) +
                  ": automatic fire must not turn the body round (" + std::to_string(held.turned * SIMD_DEGS_PER_RAD) + " deg)");
            // One bullet's worth, not ten: the applied torque is 0.16 of the
            // stored spin and the store is capped at 1.5 times shockSpinMax.
            check(held.peakSpin <= 1.5f * defaults.shockSpinMax * .16f + .5f, std::string(burst.name) +
                  ": shock spin must not stack bullet on bullet (" + std::to_string(held.peakSpin) + ")");
        }
    }

    std::cout << "Edge fall and facing checks " << (passed ? "passed" : "FAILED") << '\n';
    return passed ? 0 : 1;
}
