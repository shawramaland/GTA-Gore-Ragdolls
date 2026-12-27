// v0.72: what a fatally shot body does on the ground before it lies still.
#include "StandingPose.h"
#include "EuphoriaTuning.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <iostream>
#include <vector>

namespace {
using namespace ragdoll;
bool passed = true;
void check(bool value, const char* message) { if (!value) { passed = false; std::cerr << "FAIL: " << message << '\n'; } }

struct Death { bool dying = false, crawled = false, limpEarly = true; float length = 0, worked = 0, dragged = 0, endAt = 0, top = 0, low = 1, fastest = 0, staggered = 0, settledAt = -1; };
Impact shot(Part wound, float yaw, float power) {
    Impact i{ImpactKind::Gunshot, quatRotate(btQuaternion({0,0,1}, yaw), {0,1,0}), {0,0,0}, power, wound};
    i.stagger = true; i.reflexStrength = .85f;
    return i;
}
template<class Each> Death fall(const Impact& impact, int fps, Each each, float seconds = 18.f) {
    Ragdoll body(fixture::standing(), {0,0,1}, {0,0,0}, impact, &fixture::tips);
    Death r; Pose previous = body.bonePose(); float ended = -1; float still = 0;
    for (int f = 1; f <= seconds * fps; ++f) {
        const float t = float(f) / fps;
        each(body, t);
        body.advance(1.f / fps);
        const auto p = body.bonePose(); const auto& b = body.fallFeedback();
        if (b.behaviour == Behaviour::Stagger) r.staggered = t;
        float moved = 0;
        for (unsigned i = 0; i < PartCount; ++i) {
            check(std::isfinite(p[i].getOrigin().length2()), "Poses stay finite");
            moved = std::max(moved, (p[i].getOrigin() - previous[i].getOrigin()).length() * fps);
            r.low = std::min(r.low, float(p[i].getOrigin().z()));
        }
        if (body.dying()) {
            r.dying = true; r.settledAt = -1; r.length = b.dyingLength; r.dragged = b.crawled; r.crawled |= b.crawling; r.endAt = t;
            if (b.dyingAge > .5f) { r.top = std::max(r.top, float(p[Chest].getOrigin().z())); r.fastest = std::max(r.fastest, moved); }
            if (moved > .15f) r.worked += 1.f / fps;
            check(!body.settled(), "A body still in its last moments is not retired as a settled corpse");
        } else if (r.dying && ended < 0) ended = t;
        still = body.settled() ? still + 1.f / fps : 0.f;   // RagdollPool::retainIfSettled: 0.8 s
        if (still >= .8f && r.settledAt < 0) r.settledAt = t;
        previous = p;
    }
    return r;
}
const auto nothing = [](Ragdoll&, float) {};
}

int main() {
    auto& tune = euphoriaTuning();
    // Off (the library default): bit for bit what v0.71 did, and nobody lingers.
    check(tune.lastMoments == 0.f && !tune.staggerVariety, "The library default is the v0.71 behaviour");
    for (float yaw : {0.f, 1.4f, 3.1f}) check(!fall(shot(Chest, yaw, .4f), 60, nothing, 8).dying, "Switched off, nobody lingers");

    tune.lastMoments = 1.f; tune.staggerVariety = true;
    std::vector<Death> all;
    int n = 0;
    for (Part wound : {Chest, Hips, LeftThigh, RightUpperArm}) for (int a = 0; a < 24; ++a) for (float power : {.30f, .42f, .60f, .78f, .95f}) {
        const int fps = n % 3 == 0 ? 30 : n % 3 == 1 ? 60 : 144; ++n;
        all.push_back(fall(shot(wound, a * SIMD_2_PI / 24, power), fps, nothing));
    }
    int late = 0, unsettled = 0; float slowest = 0; int dying = 0, crawlers = 0, working = 0; float longest = 0, shortest = 99, sum = 0, far = 0; std::vector<float> feet;
    for (const auto& r : all) {
        feet.push_back(r.staggered);
        unsettled += r.settledAt < 0;
        check(r.low > -.18f, "Nothing is pushed through the floor");
        if (!r.dying) continue;
        ++dying; crawlers += r.crawled; working += r.worked > .35f * r.length; sum += r.length;
        longest = std::max(longest, r.length); shortest = std::min(shortest, r.length); far = std::max(far, r.dragged);
        check(r.top < .62f, "A dying body stays down; it does not sit or stand up");
        check(r.fastest < 4.5f, "No thrashing: limbs stay under 4.5 m/s");
        check(r.dragged < 1.05f, "A crawl is short");
        late += r.settledAt > r.endAt + 3.f; slowest = std::max(slowest, r.settledAt - r.endAt);
        
    }
    std::sort(feet.begin(), feet.end());
    std::cout << all.size() << " deaths: " << dying << " linger (" << shortest << " to " << longest << " s, mean " << sum / std::max(1, dying)
              << "), settled within 3 s of the end except " << late << " (slowest " << slowest << " s), still restless at 18 s " << unsettled << ", visibly moving in " << working << ", crawling " << crawlers << " up to " << far << " m; on their feet median "
              << feet[feet.size() / 2] << " s, 90th percentile " << feet[feet.size() * 9 / 10] << " s\n";
    check(dying > int(all.size()) * 6 / 10 && dying < int(all.size()) * 95 / 100, "Most linger, some die at once");
    check(crawlers > int(all.size()) / 40 && crawlers < dying / 2, "A few drag themselves");
    check(far > .25f, "A crawl actually gets somewhere");
    check(unsettled <= 5, "Deaths end as settled corpses");
    check(late < dying / 20, "It settles soon after the last movement");
    check(working > dying * 8 / 10, "Lingering is visible movement, not a still body");

    // A head shot and a blast never linger.
    for (float yaw : {0.f, 2.f, 4.f}) {
        check(!fall(shot(Head, yaw, .5f), 60, nothing, 8).dying, "A head shot is instant");
        Impact blast = shot(Chest, yaw, 1.f); blast.kind = ImpactKind::Explosion;
        check(!fall(blast, 60, nothing, 8).dying, "A blast victim does not linger");
    }
    // Finishing shots and an early end asked for by the game.
    int tried = 0;
    for (int a = 0; a < 24 && tried < 6; ++a) {
        const auto impact = shot(Hips, a * SIMD_2_PI / 24, .42f);
        const auto whole = fall(impact, 60, nothing);
        if (!whole.dying || whole.length < 3.5f) continue;
        ++tried;
        const auto finish = [&](Part part) { float began = -1, over = -1; bool done = false;
            fall(impact, 60, [&](Ragdoll& body, float t) {
                if (body.dying() && began < 0) began = t;
                if (began > 0 && t > began + 1.f && !done) { done = true; if (part == PartCount) body.endLastMoments(); else body.hit(part, body.bonePose()[part].getOrigin(), {0,0,-1}, 4.f); }
                if (done && !body.dying() && over < 0) over = t - began - 1.f;
            });
            return over; };
        check(finish(Head) < .35f, "A head shot on the ground ends it");
        check(finish(PartCount) < .35f, "The game can end it early to free a slot");
        const float torso = finish(Chest);
        check(torso < .45f * (whole.length - 1.f) + .2f, "Another round in the chest shortens it");
    }
    check(tried == 6, "Enough long deaths to test");
    // Scale and off.
    tune.lastMoments = 2.f; float two = 0; int m = 0;
    for (int a = 0; a < 12; ++a) { const auto r = fall(shot(Hips, a * SIMD_2_PI / 12, .42f), 60, nothing, 24); if (r.dying) { two += r.length; ++m; } }
    check(m && two / m > 1.4f * sum / dying, "DyingPercent=200 lasts longer");
    tune.lastMoments = 0.f; tune.staggerVariety = false;
    std::cout << "Last moments " << (passed ? "passed" : "FAILED") << '\n';
    return passed ? 0 : 1;
}
