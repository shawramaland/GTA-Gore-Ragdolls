// v0.73: legs that give way under an upright body, and a hand to the wall.
#include "StandingPose.h"
#include "EuphoriaTuning.h"
#include <algorithm>
#include <cmath>
#include <iostream>
#include <vector>
using namespace ragdoll;
namespace {
bool passed = true;
void check(bool v, const char* m) { if (!v) { passed = false; std::cerr << "FAIL: " << m << '\n'; } }
struct Run { float knelt = 0, hips = 9, fastest = 0, rise = 0, away = 9, stagger = 0; unsigned braces = 0; bool ended = false, over = false; };
Run fall(Part wound, float yaw, float power, int fps, float wall, float vitality = 0.f, bool finish = false) {
    Impact i{ImpactKind::Gunshot, quatRotate(btQuaternion({0,0,1}, yaw), {0,1,0}), {0,0,0}, power, wound};
    i.stagger = true; i.reflexStrength = .85f; i.vitality = vitality;
    Ragdoll body(fixture::standing(), {0,0,1}, {0,0,0}, i, &fixture::tips);
    if (wall > 0) body.setWorldGeometry({{{-8,-8,0},{8,-8,0},{8,8,0}},{{-8,-8,0},{8,8,0},{-8,8,0}},{{-8,wall,0},{8,wall,0},{8,wall,3}},{{-8,wall,0},{8,wall,3},{-8,wall,3}}});
    Run r; Pose last = body.bonePose(); float kneelHips = 0; bool shot = false;
    for (int f = 1; f <= 12 * fps; ++f) {
        body.advance(1.f / fps); const auto p = body.bonePose(); const auto& b = body.fallFeedback();
        const float hips = p[Hips].getOrigin().z();
        r.knelt = std::max(r.knelt, b.knelt); r.braces = b.braces;
        if (b.behaviour == Behaviour::Stagger) r.stagger = float(f) / fps;
        if (b.behaviour == Behaviour::Kneeling) {
            check(!body.settled(), "A kneeling body is not a settled corpse");
            if (b.knelt > .55f) { r.hips = std::min(r.hips, hips); if (!kneelHips) kneelHips = hips; r.rise = std::max(r.rise, hips - kneelHips); }
            for (unsigned k = 0; k < PartCount; ++k) r.fastest = std::max(r.fastest, float((p[k].getOrigin() - last[k].getOrigin()).length() * fps));
            if (finish && b.knelt > .4f && !shot) { shot = true; body.hit(Head, p[Head].getOrigin(), i.direction, 5.f); }
        }
        if (wall > 0) r.away = std::min(r.away, wall - float(p[Chest].getOrigin().y()));
        for (const auto& bone : p) check(std::isfinite(bone.getOrigin().length2()), "Poses stay finite");
        last = p;
    }
    r.over = last[Chest].getOrigin().z() < .62f; r.ended = body.fallFeedback().behaviour != Behaviour::Kneeling;
    return r;
}
}
int main() {
    auto& t = euphoriaTuning();
    check(!t.kneel && !t.braceWall, "Off in the library");
    check(fall(Chest, 0, .6f, 60, .9f).knelt == 0 && fall(Chest, 0, .6f, 60, .9f).braces == 0, "Switched off, neither happens");
    t.kneel = t.braceWall = true; t.lastMoments = 1.f; t.staggerVariety = true;
    int n = 0, knelt = 0, down = 0, finished = 0; float total = 0, seconds = 0;
    for (Part w : {Chest, Hips, LeftThigh, RightUpperArm}) for (int a = 0; a < 16; ++a) for (float p : {.30f, .60f, .90f}) {
        const int fps = n % 3 == 0 ? 30 : n % 3 == 1 ? 60 : 144; ++n;
        const auto r = fall(w, a * SIMD_2_PI / 16, p, fps, 0); down += r.over;
        if (!r.knelt) continue;
        ++knelt; seconds += r.knelt;
        check(r.ended && r.knelt < 2.6f, "Nobody kneels for ever");
        check(r.fastest < 7.5f, "It drops to the knees; it is not thrown");
        check(r.rise < .10f, "It does not get up again");
        if (r.hips < 9) { total += r.hips; ++finished; }
        if (r.knelt > 1.f) { const auto shot = fall(w, a * SIMD_2_PI / 16, p, fps, 0, 0, true); check(shot.knelt < .75f, "A head shot ends it at once"); }
    }
    std::cout << n << " deaths: " << knelt << " on their knees first (mean " << seconds / std::max(1, knelt) << " s, pelvis at " << total / std::max(1, finished) << " m), " << down << " end on the ground\n";
    check(knelt > n / 4 && knelt < n * 6 / 10, "Some kneel, not everyone");
    check(total / finished > .42f && total / finished < .62f, "The pelvis is held at kneeling height");
    check(down > n * 96 / 100, "They all end up lying down");
    for (int a = 0; a < 8; ++a) check(fall(Chest, a * .8f, .5f, 60, 0, 1.f).knelt == 0, "A survivor is not put on its knees");
    // Shot toward a wall just in front of or behind it.
    int braced = 0, tries = 0; float closest = 9, longer = 0, plain = 0;
    for (Part w : {Chest, Hips, LeftUpperArm}) for (int a = -3; a <= 3; ++a) for (float p : {.4f, .6f, .8f}) for (float wall : {.62f, .85f}) {
        const auto r = fall(w, a * .12f, p, 60, wall); ++tries; braced += r.braces > 0; closest = std::min(closest, r.away); longer += r.stagger;
        t.braceWall = false; plain += fall(w, a * .12f, p, 60, wall).stagger; t.braceWall = true;
    }
    std::cout << tries << " falls toward a wall: " << braced << " put a hand on it; on their feet " << longer / tries << " s against " << plain / tries << " s without\n";
    check(braced > tries * 4 / 10, "A body driven at a wall usually gets a hand to it");
    check(closest > .02f, "and does not go through it");
    check(longer >= plain * .97f, "Leaning does not make it fall sooner");
    std::cout << "Knees and walls " << (passed ? "passed" : "FAILED") << '\n';
    return passed ? 0 : 1;
}
