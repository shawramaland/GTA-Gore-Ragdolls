#include "FluidBlood.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <vector>
using namespace ragdoll;
namespace {
void check(bool ok, const char* what) { if (!ok) { std::printf("FAILED: %s\n", what); std::exit(1); } }
template<class F> FluidProbe floorOf(F height) {
    return [height](const btVector3& a, const btVector3& b) -> std::optional<FluidGround> {
        const float z = height(a.x(), a.y());
        if (z > a.z() || z < b.z()) return std::nullopt;
        return FluidGround{btVector3(a.x(), a.y(), z), btVector3(0, 0, 1)};
    };
}
void run(FluidBlood& f, const FluidProbe& p, float seconds, float dry = 1e6f, float life = 1e6f) {
    const btVector3 eye(0, 0, 2);
    for (float t = 0; t < seconds; t += .033f) { f.survey(p, 60, eye); f.advance(.033f, dry, life); f.rebuild(8, dry, eye); }
}
}
int main() {
    { // Level ground: nothing is lost, it spreads and then stops.
        FluidBlood f; const auto p = floorOf([](float, float) { return 0.f; });
        f.pour({0, 0, .05f}, .0010f, 4, 7); run(f, p, 12);
        check(std::fabs(f.volume() - .0010f) < .00005f, "volume is kept");
        check(f.depth({0, 0, 0}) > .0005f && f.depth({.12f, 0, 0}) > 0 && f.depth({1.5f, 0, 0}) == 0, "pool has a size");
        bool drawn = false;
        for (unsigned i = 0; i < FluidBlood::capacity; ++i) if (auto* m = f.mesh(i)) {
            drawn = true;
            for (const auto& v : m->vertices) check(std::isfinite(v.position.length()) && std::fabs(v.position.z()) < .05f && v.wet >= 0 && v.wet <= 1, "mesh is sane");
            for (auto i2 : m->indices) check(i2 < m->vertices.size(), "index in range");
        }
        check(drawn, "pool is drawn");
    }
    { // Two pools that meet become one.
        FluidBlood f; const auto p = floorOf([](float, float) { return 0.f; });
        f.pour({-.2f, 0, .05f}, .0012f, 3, 1); f.pour({.2f, 0, .05f}, .0012f, 3, 2); run(f, p, 12);
        check(f.depth({0, 0, 0}) > 0, "pools merge");
    }
    { // Downhill along +x.
        FluidBlood f; const auto p = floorOf([](float x, float) { return -.12f * x; });
        f.pour({0, 0, .05f}, .0012f, 3, 3); run(f, p, 10);
        check(f.volumeNear({.6f, 0, -.07f}, .55f) > 3 * f.volumeNear({-.6f, 0, .07f}, .55f), "runs downhill");
    }
    { // On a hill part of it stays where it came out, joined to what ran down.
        FluidBlood f; const auto p = floorOf([](float x, float) { return -.15f * x; });
        f.pour({0, 0, .05f}, .0012f, 14, 9); run(f, p, 30, 75, 180);
        for (float x = .09f; x < .5f; x += .03f) { float most = 0; for (float y = -.3f; y < .3f; y += .03f) most = std::max(most, f.depth({x, y, -.15f * x})); check(most > .0005f, "the trail is unbroken"); }
        check(f.volumeNear({0, 0, 0}, .25f) > .00002f && f.volumeNear({4.5f, 0, -.675f}, .9f) < .0001f, "blood stays at the wound, the stream ends");
        check(f.wetDepth({.06f, 0, 0}, 75) >= 0 && f.wetDepth({5, 5, 0}, 75) == 0, "wet only where it is");
    }
    { // Shoes: a whole print first, less and less after it, inside its own square.
        std::vector<unsigned char> art(256 * 256 * 4); fillShoe(art.data(), 256, 1024);
        double sum[4] = {};
        for (int y = 0; y < 256; ++y) for (int x = 0; x < 256; ++x) {
            const int a = art[(y * 256 + x) * 4 + 3]; sum[x / 128 + 2 * (y / 128)] += a;
            if (x % 128 == 0 || x % 128 == 127 || y % 128 == 0 || y % 128 == 127) check(a == 0, "clear border");
        }
        check(sum[0] > sum[1] && sum[1] > 1.5 * sum[2] && sum[2] > 1.4 * sum[3] && sum[3] > 0, "prints wear off");
        ShoePrint print; print.used = true; print.strength = .5f; std::array<FluidVertex, 4> v; std::array<float, 8> uv;
        check(print.build(1, 75, 180, 1, v, uv) && !print.build(200, 75, 180, 1, v, uv), "print lifetime");
        for (float c : uv) check(c > 0 && c < 1, "print picture");
    }
    { // Splashes: near and far shapes, all indices inside their vertices.
        static FleckField field; std::vector<FluidVertex> a, b; std::vector<std::uint16_t> i, k;
        for (int n = 0; n < 5000; ++n) field.add({(n % 70) * .1f, n / 70 * .1f, 0}, {0, 0, 1}, {1, 0, 0}, .004f + (n % 9) * .007f, 1.3f, 0, .1f, n);
        const auto c = field.build({0, 0, 2}, nullptr, 1, 75, 180, 1, a, i, b, k);
        check(c.near_ && c.far_ && c.near_ + c.far_ <= FleckField::capacity && a.size() == c.near_ * Fleck::vertices && b.size() == c.far_ * Fleck::farVertices, "fleck counts");
        check(i.size() == Fleck::indices && k.size() == Fleck::farIndices, "fleck patterns");
        for (auto q : i) check(q < Fleck::vertices, "near index"); for (auto q : k) check(q < Fleck::farVertices, "far index");
    }
    { // Dries, then goes away and frees everything.
        FluidBlood f; const auto p = floorOf([](float, float) { return 0.f; });
        f.pour({0, 0, .05f}, .0006f, 2, 4); run(f, p, 95, 8, 20);
        check(f.volume() < 1e-7f && f.tiles() == 0, "old blood is cleared");
    }
    { // No ground: no crash and no endless work. Far too much: stays within capacity.
        FluidBlood f; const FluidProbe none = [](const btVector3&, const btVector3&) { return std::optional<FluidGround>{}; };
        f.pour({0, 0, 0}, .001f, 1, 5); run(f, none, 5);
        const auto p = floorOf([](float, float) { return 0.f; });
        for (int i = 0; i < 400; ++i) f.pour({float(i % 20), float(i / 20), .05f}, .003f, 2, i);
        run(f, p, 8); check(f.tiles() <= FluidBlood::capacity && std::isfinite(f.volume()), "limits hold");
        f.clear(); check(f.tiles() == 0 && f.volume() == 0, "clear");
    }
    std::puts("OK: fluid blood");
}
