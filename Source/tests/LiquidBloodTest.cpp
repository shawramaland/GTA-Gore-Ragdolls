// v0.73: streams on the body, drops in the air, pulsing wounds.
#include "LiquidBlood.h"
#include <chrono>
#include <cmath>
#include <iostream>
using namespace ragdoll;
namespace {
bool passed = true;
void check(bool value, const char* why) { if (!value) { passed = false; std::cerr << "FAIL: " << why << '\n'; } }
// A clothed torso and one arm: tubes of triangles, skinned to their bones.
struct Body { std::vector<SurfaceBinding> vertices; std::vector<SurfaceFace> faces; Pose pose; };
void tube(Body& b, Part part, const btTransform& frame, float radius, float length, int rings, int sides) {
    const auto base = static_cast<std::uint16_t>(b.vertices.size());
    for (int r = 0; r <= rings; ++r) for (int s = 0; s < sides; ++s) {
        const float a = SIMD_2_PI * s / sides;
        const btVector3 n(std::cos(a), std::sin(a), 0), p = n * radius + btVector3(0, 0, length * (.5f - float(r) / rings));
        SurfaceBinding v; v.anchors[0] = {part, 1.f, frame * p, frame.getBasis() * n}; b.vertices.push_back(v);
    }
    for (int r = 0; r < rings; ++r) for (int s = 0; s < sides; ++s) {
        const int t = (s + 1) % sides;
        const auto at = [&](int ring, int side) { return static_cast<std::uint16_t>(base + ring * sides + side); };
        b.faces.push_back({{at(r, s), at(r + 1, s), at(r, t)}, {}}); b.faces.push_back({{at(r, t), at(r + 1, s), at(r + 1, t)}, {}});
    }
}
Body body() {
    Body b; for (auto& p : b.pose) p.setIdentity();
    b.pose[Chest].setOrigin({0,0,1.3f}); b.pose[LeftUpperArm].setOrigin({-.32f,0,1.4f});
    tube(b, Chest, btTransform(btQuaternion::getIdentity(), {0,0,-.1f}), .15f, .70f, 16, 18);
    tube(b, LeftUpperArm, btTransform(btQuaternion::getIdentity(), {0,0,-.15f}), .05f, .40f, 12, 12);
    return b;
}
SurfaceBinding on(const Body& b, Part part, btVector3 local, btVector3 normal) { (void)b; SurfaceBinding s; s.anchors[0] = {part, 1.f, local, normal}; return s; }
}
int main() {
    const auto b = body();
    unsigned dripping = 0; float shortest = 9, longest = 0;
    for (std::uint32_t seed = 1; seed <= 200; ++seed) {
        const float a = seed * .41f; const btVector3 n(std::cos(a), std::sin(a), 0);
        const auto stream = traceBloodStream(b.vertices, b.faces, b.pose, on(b, Chest, n * .149f + btVector3(0,0,.1f), n), Chest, .55f, seed);
        check(stream.has_value(), "Blood runs down an upright chest"); if (!stream) continue;
        shortest = std::min(shortest, stream->length()); longest = std::max(longest, stream->length()); dripping += stream->drips;
        float last = 9;
        for (const auto& p : stream->path) {
            const auto w = surfacePosition(p.binding, b.pose); const float r = std::hypot(w.x(), w.y());
            check(r > .143f && r < .1505f, "A stream stays on the cloth");
            check(w.z() < last + .003f, "Blood never runs uphill"); last = w.z();
        }
        check(stream->path.size() <= maxStreamPoints, "Streams are bounded");
    }
    std::cout << "200 streams, " << shortest << " to " << longest << " m, " << dripping << " end at an edge\n";
    check(shortest > .30f && longest < .62f, "Streams are long enough to see and end at the hem");
    // Down a sleeve and off the cuff.
    const btVector3 out(-1,0,0);
    const auto sleeve = traceBloodStream(b.vertices, b.faces, b.pose, on(b, LeftUpperArm, {-.05f,0,-.05f}, out), LeftUpperArm, .55f, 7);
    check(sleeve && sleeve->drips, "It drips from the end of a sleeve");
    if (sleeve) {
        const auto end = surfacePosition(sleeve->path.back().binding, b.pose);
        check(std::abs(end.z() - 1.05f) < .03f, "The drip point is the cuff");
        check(!bloodStreamTip(*sleeve, b.pose, .2f, 0, LeftUpperArm) && bloodStreamTip(*sleeve, b.pose, 30.f, 0, LeftUpperArm), "Drops wait until the blood has got there");
        float before = 0; for (float age = 0; age < 20; age += .1f) { const float f = sleeve->front(age); check(f >= before && f <= sleeve->length() + 1e-4f, "The front only advances"); before = f; }
        check(sleeve->front(1.f) > .02f && sleeve->front(1.f) < .20f, "It creeps; it does not appear at once");
        std::vector<BloodStreamVertex> v; std::vector<std::uint16_t> idx;
        check(!buildBloodStream(*sleeve, b.pose, 0.f, 0, LeftUpperArm, 75, v, idx), "Nothing is drawn before it starts");
        check(buildBloodStream(*sleeve, b.pose, 3.f, 0, LeftUpperArm, 75, v, idx) && v.size() <= (maxStreamPoints + 1) * streamWidth && idx.size() % 3 == 0, "A bounded ribbon");
        for (auto i : idx) check(i < v.size(), "Ribbon indices are in range");
        const int red = v[v.size() - 3].color[0];
        std::vector<BloodStreamVertex> old; std::vector<std::uint16_t> oi; buildBloodStream(*sleeve, b.pose, 120.f, 0, LeftUpperArm, 75, old, oi);
        check(red < 105 && old[2].color[0] < 60, "Dark red, and darker once dry");
        auto severed = v; severed.clear(); std::vector<std::uint16_t> si;
        // The arm swings: the ribbon goes with it.
        auto swung = b.pose; swung[LeftUpperArm].setRotation(btQuaternion({0,1,0}, 1.2f));
        check((*bloodStreamTip(*sleeve, swung, 30.f, 0, LeftUpperArm) - *bloodStreamTip(*sleeve, b.pose, 30.f, 0, LeftUpperArm)).length() > .2f, "It moves with the limb");
        check(!bloodStreamTurned(*sleeve, b.pose, LeftUpperArm) && bloodStreamTurned(*sleeve, swung, LeftUpperArm), "A turned limb asks for a new stream");
        const auto second = traceBloodStream(b.vertices, b.faces, swung, on(b, LeftUpperArm, {-.05f,0,-.05f}, out), LeftUpperArm, .55f, 8);
        if (second) check(surfacePosition(second->path.back().binding, swung).z() < surfacePosition(second->path.front().binding, swung).z(), "and that one runs the new way down");
    }
    // Lying flat on its back with the wound on top: nowhere to run far.
    auto lying = b.pose; lying[Chest] = btTransform(btQuaternion({1,0,0}, SIMD_HALF_PI), {0,0,.15f});
    const auto flat = traceBloodStream(b.vertices, b.faces, lying, on(b, Chest, {0,.149f,0}, {0,1,0}), Chest, .55f, 5);
    check(!flat || flat->length() < .40f, "On top of a lying body it only runs round the side");
    check(!traceBloodStream({}, {}, b.pose, {}, Chest, .5f, 1) && !traceBloodStream(b.vertices, b.faces, b.pose, on(b, Chest, {NAN,0,0}, out), Chest, .5f, 1), "Bad input is refused");
    // Severed arm: the stream on it is not drawn across the cut.
    {
        const auto began = std::chrono::steady_clock::now(); int made = 0;
        for (int i = 0; i < 200; ++i) made += traceBloodStream(b.vertices, b.faces, b.pose, on(b, Chest, {.149f,0,.1f}, {1,0,0}), Chest, .55f, i).has_value();
        const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - began).count() / 200;
        std::cout << "trace " << us << " us on " << b.faces.size() << " triangles (" << made << ")\n";
    }

    // Drops.
    LiquidDrops drops;
    drops.drip({0,0,1.2f}, 0.f, 1.f, 3); check(drops.active() == 1, "One drip");
    float landedAt = -1; for (int f = 1; f < 120 && landedAt < 0; ++f) { drops.advance(1 / 60.f); if (drops.landings()) landedAt = f / 60.f; }
    check(landedAt > .55f && landedAt < .80f, "A drop hangs a moment and takes half a second to fall 1.2 m");
    check(std::abs(drops.landing(0).point.z()) < 1e-5f && !drops.active(), "It lands on the floor and is gone"); drops.clearLandings();
    drops.burst({0,0,1.3f}, {0,1,0}, 0.f, 1.f, 1.5f, 9); const unsigned thrown = drops.active(); check(thrown >= 8 && thrown <= 34, "A bounded burst");
    float reach = 0, back = 0; for (int f = 0; f < 150; ++f) { drops.advance(1 / 60.f);
        std::vector<BloodStreamVertex> v; std::vector<std::uint16_t> idx; const unsigned n = drops.build({3,-3,1.6f}, 40.f, v, idx);
        check(v.size() == n * LiquidDrops::dropVertices && idx.size() == n * LiquidDrops::dropIndices, "Seven vertices a drop");
        for (const auto& p : v) { check(std::isfinite(p.position.length2()), "Drops stay finite"); reach = std::max(reach, float(p.position.y())); back = std::min(back, float(p.position.y())); } }
    check(reach > .8f && reach < 5.f && back > -1.2f && back < -.05f, "Most blood goes with the bullet, a little comes back");
    check(!drops.active(), "Nothing stays in the air"); drops.clear();
    for (int i = 0; i < 100; ++i) drops.burst({0,0,1}, {0,1,0}, 0, 2, 2, i); check(drops.active() == LiquidDrops::capacity, "Drops are capped");
    drops.clear(); drops.burst({NAN,0,0}, {0,1,0}, 0, 1, 1, 1); drops.spurt({0,0,1}, {0,0,0}, {0,0,0}, 0, 1, 1, 1); check(!drops.active(), "Bad input makes nothing");

    // A pulsing wound.
    unsigned pulsing = 0; for (std::uint32_t s = 0; s < 4000; ++s) pulsing += ArterialPulse::chosen(Chest, false, s * 977u);
    check(pulsing > 700 && pulsing < 1060, "About one chest wound in five pulses");
    ArterialPulse pulse; pulse.active = true; pulse.next = 5000; unsigned beats = 0; float strongest = 0, weakest = 9; std::uint32_t lastBeat = 0;
    for (std::uint32_t t = 4000; t < 30000; t += 16) { const float s = pulse.beat(t, 11); if (s > 0) { ++beats; if (beats == 1) strongest = s; weakest = s; lastBeat = t; } }
    check(beats >= 9 && beats <= 16 && !pulse.active && lastBeat < 14500, "It beats about a dozen times and stops");
    check(strongest > .75f && weakest < .35f, "and weakens as it goes");
    std::cout << beats << " beats over " << (lastBeat - 5000) * .001f << " s\nLiquid blood " << (passed ? "passed" : "FAILED") << '\n';
    return passed ? 0 : 1;
}
