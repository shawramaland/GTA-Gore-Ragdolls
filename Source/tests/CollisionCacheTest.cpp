// v0.60: the per-model collision cache used by the static collision import.
#include "CollisionCache.h"

#include <chrono>
#include <cmath>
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

std::vector<WorldTriangle> building(int faces, std::uint32_t seed, float size = 20.f) {
    std::mt19937 rng(seed);
    std::uniform_real_distribution<float> u(-size * .5f, size * .5f);
    std::vector<WorldTriangle> t;
    for (int i = 0; i < faces; ++i) {
        const btVector3 a(u(rng), u(rng), u(rng) * .2f);
        t.push_back({a, a + btVector3(.6f, 0, 0), a + btVector3(0, .6f, .1f)});
    }
    return t;
}
CollisionModelKey keyFor(std::uintptr_t address, std::uint16_t faces, std::uint64_t sample = 7) {
    CollisionModelKey key;
    key.collision = address; key.faces = address + 0x100; key.vertices = address + 0x200;
    key.faceCount = faces; key.sample = sample;
    return key;
}
// What the import did before v0.60: place every face, then keep the ones whose
// bounding box comes within the radius.
std::vector<WorldTriangle> bruteForce(const std::vector<WorldTriangle>& local, const btTransform& placement,
                                      const btVector3& centre, float radius) {
    std::vector<WorldTriangle> out;
    for (const auto& t : local) {
        const btVector3 a = placement * t.a, b = placement * t.b, c = placement * t.c;
        btVector3 low = a, high = a;
        low.setMin(b); low.setMin(c); high.setMax(b); high.setMax(c);
        const btVector3 closest(std::clamp(centre.x(), low.x(), high.x()), std::clamp(centre.y(), low.y(), high.y()),
                                std::clamp(centre.z(), low.z(), high.z()));
        if ((closest - centre).length2() <= radius * radius) out.push_back({a, b, c});
    }
    return out;
}
bool same(const std::vector<WorldTriangle>& x, const std::vector<WorldTriangle>& y) {
    if (x.size() != y.size()) return false;
    for (std::size_t i = 0; i < x.size(); ++i)
        if ((x[i].a - y[i].a).length2() > 1e-10f || (x[i].b - y[i].b).length2() > 1e-10f || (x[i].c - y[i].c).length2() > 1e-10f) return false;
    return true;
}
}  // namespace

int main() {
    // ---- hits, misses and replacement -------------------------------------------
    {
        CollisionModelCache cache;
        const auto key = keyFor(0x1000, 300);
        check(!cache.find(key, 1), "An unknown model is a miss");
        cache.store(key, building(300, 1), 1);
        check(cache.find(key, 2) != nullptr, "A stored model is a hit");
        check(cache.find(key, 2)->local.size() == 300, "with all its faces");
        auto changed = key; changed.sample = 8;
        check(!cache.find(changed, 3), "Different data at the same address is a miss");
        auto recount = key; recount.faceCount = 301;
        check(!cache.find(recount, 3), "A different face count is a miss");
        cache.store(changed, building(120, 2), 3);
        check(cache.models() == 1 && cache.triangles() == 120, "New data at an old address replaces the old entry");
        check(!cache.find(key, 4), "and the old data is gone");
    }
    // ---- memory budget --------------------------------------------------------------
    {
        CollisionModelCache cache(1000);
        for (int i = 0; i < 6; ++i) cache.store(keyFor(0x1000 + i * 0x1000, 300), building(300, i), static_cast<std::uint32_t>(i));
        check(cache.triangles() <= 1000, "The cache stays within its budget (" + std::to_string(cache.triangles()) + ")");
        check(cache.find(keyFor(0x6000, 300), 10) != nullptr, "The newest model is kept");
        check(!cache.find(keyFor(0x1000, 300), 10), "The least recently used model went first");
        // Touch the oldest survivor, add another; the touched one must survive.
        const auto survivor = keyFor(0x4000, 300);
        check(cache.find(survivor, 20) != nullptr, "An older model is still there before the next store");
        cache.store(keyFor(0x9000, 300), building(300, 9), 21);
        check(cache.find(survivor, 22) != nullptr, "A model in use is not the one dropped");
        CollisionModelCache tiny(10);
        tiny.store(keyFor(0xA000, 50), building(50, 3), 1);
        check(tiny.find(keyFor(0xA000, 50), 2) != nullptr, "A single model larger than the budget is still kept");
    }
    // ---- same faces as before ----------------------------------------------------------
    {
        CollisionModelCache cache;
        const auto local = building(3000, 11, 60.f);
        const auto& model = cache.store(keyFor(0x2000, 3000), local, 1);
        std::mt19937 rng(5);
        std::uniform_real_distribution<float> u(-40.f, 40.f), turn(0.f, 6.28f);
        int cases = 0;
        for (int i = 0; i < 40; ++i) {
            const btTransform placement(btQuaternion(btVector3(0, 0, 1), turn(rng)), btVector3(u(rng), u(rng), u(rng) * .1f));
            const btVector3 centre(u(rng) * .5f, u(rng) * .5f, 1.f);
            for (const float radius : {5.f, 10.f}) {
                std::vector<WorldTriangle> out;
                appendNearbyTriangles(model, placement, centre, radius, out, maxWorldTriangles);
                const auto expected = bruteForce(local, placement, centre, radius);
                check(same(out, expected), "Placed and filtered faces match the pre-v0.60 import (case " + std::to_string(i) + ")");
                cases += !expected.empty();
            }
        }
        check(cases > 10, "The comparison included non-empty imports");
        // Far away: nothing, and the bounding sphere skips the whole model.
        std::vector<WorldTriangle> out;
        appendNearbyTriangles(model, btTransform(btQuaternion::getIdentity(), {500, 0, 0}), {0, 0, 0}, 10.f, out, maxWorldTriangles);
        check(out.empty(), "A model out of reach adds nothing");
        // The limit is respected and reported.
        out.assign(maxWorldTriangles - 3, WorldTriangle{});
        const bool more = appendNearbyTriangles(model, btTransform::getIdentity(), {0, 0, 0}, 40.f, out, maxWorldTriangles);
        check(!more && out.size() == maxWorldTriangles, "The import stops at the triangle limit");
    }
    // ---- cost --------------------------------------------------------------------------
    {
        // A dense block: 40 models of 160 faces around the body. The decode cost
        // of the game's vertex function is not reproduced here; this only shows
        // that placing cached faces is cheap next to rebuilding the mesh.
        CollisionModelCache cache;
        std::vector<std::pair<CollisionModelKey, btTransform>> scene;
        for (int i = 0; i < 40; ++i) {
            const auto key = keyFor(0x10000 + i * 0x1000, 160);
            cache.store(key, building(160, 100 + i, 8.f), 1);
            scene.push_back({key, btTransform(btQuaternion::getIdentity(), btVector3((i % 8) * 4.f - 14.f, (i / 8) * 4.f - 8.f, 0))});
        }
        std::vector<WorldTriangle> out;
        double best = 1e9;
        for (int r = 0; r < 20; ++r) {
            const auto start = std::chrono::steady_clock::now();
            out.clear();
            for (const auto& [key, placement] : scene)
                if (const auto* model = cache.find(key, 2)) appendNearbyTriangles(*model, placement, {0, 0, 1}, 10.f, out, maxWorldTriangles);
            best = std::min(best, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
        }
        std::printf("cached import of %zu faces from 40 models: %.3f ms (hits %zu)\n", out.size(), best, cache.hits());
        check(out.size() > 1000, "The dense block produced a real import");
        check(best < 2.f, "Placing cached faces takes well under a frame (" + std::to_string(best) + " ms)");
    }

    std::cout << "Collision cache checks " << (passed ? "passed" : "FAILED") << '\n';
    return passed ? 0 : 1;
}
