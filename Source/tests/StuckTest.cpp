// v0.79: who loses his balance, what a bullet does to a crouching man, and
// bodies that used to stay down because the world held them.
#include "StandingPose.h"
#include "EuphoriaTuning.h"
#include "PlayerStunts.h"
#include <algorithm>
#include <cmath>
#include <iostream>
using namespace ragdoll;
namespace {
bool passed = true;
void check(bool v, const char* m) { if (!v) { passed = false; std::cerr << "FAIL: " << m << '\n'; } }
unsigned seed = 7;
float rnd() { seed = seed * 1664525u + 1013904223u; return float(seed >> 8) / 16777216.f; }
Impact shot(float health, float power) {
    const float a = rnd() * SIMD_2_PI;
    Impact i{ImpactKind::Gunshot, {std::cos(a), std::sin(a), 0}, {(rnd() - .5f) * 1.5f, (rnd() - .5f) * 1.5f, 0}, power, rnd() < .65f ? Chest : LeftThigh};
    i.stagger = true; i.vitality = 1; i.reflexStrength = .05f + .85f * health; return i;
}
// Share of survivors that go down, all of them on their feet for a moment first.
float falls(float health) {
    int down = 0, soon = 0;
    for (int n = 0; n < 80; ++n) {
        Ragdoll body(fixture::standing(), {0,0,1}, {0,0,0}, shot(health, .27f + .3f * rnd()), &fixture::tips);
        for (int f = 1; f < 360; ++f) {
            body.advance(1 / 60.f); const auto& b = body.fallFeedback();
            if (b.standing) break;
            if (b.behaviour != Behaviour::Stagger) { ++down; soon += f < 24; break; }
        }
    }
    check(soon < 14, "They stumble before they go down");
    return down / 80.f;
}
Pose crouched(PoseTips& tips) {
    Pose p = fixture::standing(); const auto set = [&](int i, float x, float y, float z) { p[i].setOrigin({x, y, z}); };
    set(0,0,-.12f,.52f); set(1,0,-.02f,.84f); set(2,0,.10f,1.12f); set(3,-.21f,0,.97f); set(4,-.24f,.14f,.75f); set(5,.21f,0,.97f); set(6,.24f,.14f,.75f);
    set(7,-.1f,-.12f,.50f); set(8,-.12f,.26f,.42f); set(9,.1f,-.12f,.50f); set(10,.12f,.20f,.30f);
    tips = {{-.16f,.36f,.82f},{.16f,.38f,.84f},{-.12f,.12f,.08f},{.12f,-.12f,.12f}}; return p;
}
float pushed(float& worst) {
    float total = 0;
    for (int n = 0; n < 24; ++n) {
        PoseTips tips; const Pose pose = crouched(tips); auto i = shot(.7f, .35f); i.wound = Chest; i.velocity = {0,0,0};
        Ragdoll body(pose, {0,0,1}, {0,0,0}, i, &tips); const auto start = body.fallFeedback().center;
        for (int f = 0; f < 120; ++f) { body.advance(1 / 60.f); worst = std::max(worst, float(body.linearVelocity().length())); }
        total += (body.fallFeedback().center - start).dot(i.direction);
    }
    return total / 24;
}
}
int main() {
    auto& t = euphoriaTuning();
    check(t.livingFall == 0 && t.downPush == 0, "Off in the library");
    const float before = falls(.75f); float w0 = 0, w1 = 0; const float still = pushed(w0);
    t.livingFall = .7f; t.downPush = 1.f;
    const float fit = falls(.95f), hurt = falls(.5f), moved = pushed(w1);
    std::cout << "go down: " << before << " before, now " << fit << " at 95% health and " << hurt << " at 50%; a crouching man is pushed " << still << " -> " << moved << " m\n";
    check(before < .25f && fit > .4f && fit < .85f && hurt >= fit && hurt < .97f, "Most go down, some still catch themselves");
    check(moved > still * 2 && moved > .5f && moved < 1.6f && w1 < 4.5f, "A crouching man is pushed, not thrown");
    // An arm on the far side of a wall comes back, and slumped against it counts as down.
    int ready = 0, through = 0;
    for (int n = 0; n < 24; ++n) {
        auto i = shot(.5f, .5f); i.vitality = 0; i.direction = {rnd() - .5f, 1, 0}; i.direction.normalize();
        Ragdoll body(fixture::standing(), {0,0,1}, {0,0,0}, i, &fixture::tips);
        const float wall = .16f + .01f * n;
        body.setWorldGeometry({{{-8,-8,0},{8,-8,0},{8,8,0}},{{-8,-8,0},{8,8,0},{-8,8,0}},{{-8,wall,0},{8,wall,0},{8,wall,3}},{{-8,wall,0},{8,wall,3},{-8,wall,3}}});
        for (int f = 0; f < 540; ++f) body.advance(1 / 60.f);
        ready += body.readyToGetUp();
        const auto p = body.bonePose(); bool out = false;
        for (int k : {LeftForearm, RightForearm, LeftCalf, RightCalf}) out |= p[k].getOrigin().y() > wall + .03f;
        through += out;
    }
    std::cout << "at a wall: " << ready << " of 24 ready to get up, " << through << " with a limb behind it\n";
    check(ready >= 23 && through <= 1, "Nobody stays caught in the wall");
    // Tommy gets up once he has rested, whatever the game says about standing.
    check(!playerStuntCanRecover(9000, 1000, 0, false, true, 300), "Still rolling: not yet");
    check(!playerStuntCanRecover(9000, 1000, 0, false, false, 2000), "Not without the body being ready");
    check(playerStuntCanRecover(9000, 1000, 0, false, true, 950), "At rest on a car or against a fence: up he gets");
    if (!passed) return 1;
    std::cout << "OK\n"; return 0;
}
