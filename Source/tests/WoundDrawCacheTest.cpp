// v0.61: wound layers are recomputed only when something about them changed.
#include "BallisticWounds.h"

#include <chrono>
#include <cstdio>
#include <iostream>
#include <random>
#include <string>

namespace {
using namespace ragdoll;
bool passed = true;
void check(bool value, const std::string& message) {
    if (!value) { passed = false; std::cerr << "FAIL: " << message << '\n'; }
}
}  // namespace

int main() {
    Pose pose;
    for (auto& bone : pose) bone = btTransform(btQuaternion(btVector3(0, 0, 1), .3f), btVector3(0, 0, 1));
    std::mt19937 rng(1);
    std::uniform_real_distribution<float> u(-1, 1);
    std::vector<BulletPatchVertex> vertices(650);
    for (auto& v : vertices) {
        v.binding.anchors[0] = {Chest, .7f, {u(rng) * .1f, u(rng) * .1f, .1f}, {0, 0, 1}};
        v.binding.anchors[1] = {Hips, .3f, {u(rng) * .1f, u(rng) * .1f, .3f}, {0, 0, 1}};
        v.x = u(rng); v.y = u(rng);
    }
    std::vector<std::uint16_t> indices;
    for (std::uint16_t i = 0; i + 2 < vertices.size(); ++i) { indices.push_back(i); indices.push_back(i + 1); indices.push_back(i + 2); }

    BulletLayerCache cache;
    check(updateBulletLayer(cache, vertices, indices, pose, Chest, 0, 3.f, 51, false, false) == 7u, "The first draw computes everything");
    check(updateBulletLayer(cache, vertices, indices, pose, Chest, 0, 3.f, 51, false, false) == 0u, "Nothing changed: nothing recomputed");
    check(updateBulletLayer(cache, vertices, indices, pose, Chest, 0, 3.05f, 51, false, false) == 0u, "Colours are kept for 0.1 s while young");
    check(updateBulletLayer(cache, vertices, indices, pose, Chest, 0, 3.11f, 51, false, false) == 2u, "and refreshed after that");
    check(updateBulletLayer(cache, vertices, indices, pose, Chest, 0, 40.f, 51, false, false) == 2u, "An old wound's colours are refreshed once");
    check(updateBulletLayer(cache, vertices, indices, pose, Chest, 0, 42.f, 51, false, false) == 0u, "then kept for 3 s");
    auto moved = pose;
    moved[Chest].getOrigin() += btVector3(.01f, 0, 0);
    check(updateBulletLayer(cache, vertices, indices, moved, Chest, 0, 42.f, 51, false, false) == 1u, "A moving body recomputes the shape only");
    check(updateBulletLayer(cache, vertices, indices, moved, Chest, cutBit(LeftUpperArm), 42.f, 51, false, false) == 4u, "A new cut recomputes the visible triangles only");
    auto turned = moved;
    turned[Hips].setRotation(turned[Hips].getRotation() * btQuaternion(btVector3(1, 0, 0), .01f));
    check(updateBulletLayer(cache, vertices, indices, turned, Chest, cutBit(LeftUpperArm), 42.f, 51, false, false) == 1u, "A turned part counts as movement");

    // The cached result is what v0.60 computed every frame.
    bool sameResult = true;
    for (std::size_t i = 0; i < vertices.size(); ++i) {
        const auto n = surfaceNormal(vertices[i].binding, turned);
        const auto p = surfacePosition(vertices[i].binding, turned) + n * vertices[i].lift;
        const auto c = bulletPatchColor(vertices[i].x, vertices[i].y, 42.f, 51);
        sameResult &= (cache.positions[i] - p).length2() < 1e-12f && (cache.normals[i] - n).length2() < 1e-12f;
        (void)c;
    }
    check(sameResult, "Cached positions and normals equal a fresh computation");
    check(cache.kept == visibleBulletTriangles(vertices, indices, Chest, cutBit(LeftUpperArm)), "Cached triangles equal a fresh computation");
    BulletLayerCache fresh;
    updateBulletLayer(fresh, vertices, indices, turned, Chest, 0, 40.f, 51, false, false);
    check(fresh.colours == cache.colours, "Cached colours equal a fresh computation at the age they were made");

    // Cost of a still corpse's wound, per frame.
    const auto time = [&](auto f) {
        double best = 1e9;
        for (int r = 0; r < 30; ++r) {
            const auto start = std::chrono::steady_clock::now();
            f();
            best = std::min(best, std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count());
        }
        return best;
    };
    float age = 50.f;
    const double still = time([&] { updateBulletLayer(cache, vertices, indices, turned, Chest, cutBit(LeftUpperArm), age += .016f, 51, false, false); });
    const double full = time([&] {
        BulletLayerCache scratch;
        updateBulletLayer(scratch, vertices, indices, turned, Chest, cutBit(LeftUpperArm), 50.f, 51, false, false);
    });
    std::printf("stain layer of 650 vertices: %.1f us every frame before v0.61, %.2f us for a still corpse now\n", full, still);
    check(still * 50.0 < full, "A still corpse's wound costs a small fraction of a full recomputation");

    std::cout << "Wound draw cache checks " << (passed ? "passed" : "FAILED") << '\n';
    return passed ? 0 : 1;
}
