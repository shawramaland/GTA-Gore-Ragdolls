#include "FluidBlood.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace ragdoll {
namespace {
constexpr float none = std::numeric_limits<float>::quiet_NaN();
constexpr float edge = .00016f;                       // thinnest film that shows
constexpr float residue = .00082f;                    // what stays behind on asphalt, on average
constexpr float tick = 1.f / 30.f;
bool finite(const btVector3& p) { return std::isfinite(p.length2()); }
float smooth(float x) { x = std::clamp(x, 0.f, 1.f); return x * x * (3.f - 2.f * x); }
std::uint32_t mix(int x, int y, std::uint32_t s) {
    std::uint32_t h = static_cast<std::uint32_t>(x) * 0x8da6b343u ^ static_cast<std::uint32_t>(y) * 0xd8163841u ^ s * 0xcb1ab31fu;
    h ^= h >> 13; h *= 0x5bd1e995u; h ^= h >> 15; return h;
}
float lattice(int x, int y, std::uint32_t s) { return (mix(x, y, s) & 0xffffu) / 65535.f; }
float noise(float x, float y, std::uint32_t s) {
    const int i = static_cast<int>(std::floor(x)), j = static_cast<int>(std::floor(y));
    const float u = smooth(x - i), v = smooth(y - j);
    return (lattice(i, j, s) * (1 - u) + lattice(i + 1, j, s) * u) * (1 - v) + (lattice(i, j + 1, s) * (1 - u) + lattice(i + 1, j + 1, s) * u) * v;
}
struct Dice {
    std::uint32_t state;
    explicit Dice(std::uint32_t seed) : state((seed * 0x9e3779b9u) ^ 0x7f4a7c15u) { if (!state) state = 1; for (int i = 0; i < 3; ++i) roll(); }
    float roll() { state ^= state << 13; state ^= state >> 17; state ^= state << 5; return (state & 0xffffffu) / 16777215.f; }
    float range(float a, float b) { return a + (b - a) * roll(); }
};
int floorDiv(int a, int b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }
}

FilmShade filmShade(float depth, float dry, float light) {
    // Blood swallows light fast: a smear is dark red, a millimetre is nearly
    // black. Drying takes the red out and turns it brown.
    const float d = std::max(0.f, depth) * 1000.f;
    const float deep = 1.f - std::exp(-d / .55f);
    float r = 104.f + (27.f - 104.f) * deep, g = 8.f + (1.f - 8.f) * deep, b = 9.f + (2.f - 9.f) * deep;
    dry = std::clamp(dry, 0.f, 1.f);
    r += (30.f - r) * .62f * dry; g += (11.f - g) * .62f * dry; b += (8.f - b) * .62f * dry;
    const float film = smooth((d - .28f) / .62f) * (.97f - .10f * dry), soak = smooth((d - .10f) / .62f) * (.96f - .10f * dry);
    const auto byte = [](float v) { return static_cast<unsigned char>(std::clamp(v, 0.f, 255.f) + .5f); };
    return {{byte(r * light), byte(g * light), byte(b * light), byte(film * 255.f)}, soak};
}

void fillGrain(unsigned char* rgba, unsigned size, unsigned stride) {
    // Value noise that wraps, five octaves, and hard specks for the stones.
    const auto wrap = [](float x, float y, int period, std::uint32_t s) {
        const int i = static_cast<int>(std::floor(x)), j = static_cast<int>(std::floor(y)); const float u = smooth(x - i), v = smooth(y - j);
        const auto at = [&](int a, int b) { return lattice(((a % period) + period) % period, ((b % period) + period) % period, s); };
        return (at(i, j) * (1 - u) + at(i + 1, j) * u) * (1 - v) + (at(i, j + 1) * (1 - u) + at(i + 1, j + 1) * u) * v;
    };
    for (unsigned y = 0; y < size; ++y) for (unsigned x = 0; x < size; ++x) {
        const float u = float(x) / size, v = float(y) / size;
        const float coarse = wrap(u * 7, v * 7, 7, 1) * .5f + wrap(u * 17, v * 17, 17, 2) * .3f + wrap(u * 37, v * 37, 37, 3) * .2f;
        const float fine = wrap(u * 61, v * 61, 61, 4) * .55f + wrap(u * 113, v * 113, 113, 5) * .45f;
        const float take = std::clamp(.72f + (coarse - .5f) * 1.05f + (fine - .5f) * 1.10f, 0.f, 1.f);
        const float shade = std::clamp(.80f + (fine - .5f) * .55f + (coarse - .5f) * .25f, 0.f, 1.f);
        auto* p = rgba + y * stride + x * 4;
        p[0] = p[1] = p[2] = static_cast<unsigned char>(shade * 255.f); p[3] = static_cast<unsigned char>(smooth(take) * 255.f);
    }
}

float streetLight(int hour) {
    if (hour < 0 || hour > 23) return 1.f;
    constexpr float table[24] = {.44f,.44f,.44f,.44f,.48f,.60f,.78f,.92f,1,1,1,1,1,1,1,1,1,.97f,.90f,.80f,.66f,.54f,.47f,.44f};
    return table[hour];
}

FluidBlood::FluidBlood() : tiles_(capacity), keys_(capacity) {}
void FluidBlood::clear() { for (auto& t : tiles_) { t.used = false; t.mesh.valid = false; } for (auto& k : keys_) k.used = false; sources_ = {}; moving_ = 0; debt_ = 0; }

FluidBlood::Tile* FluidBlood::find(int x, int y, float z) const {
    const Tile* best = nullptr; float gap = 1.1f;
    for (std::size_t i = 0; i < keys_.size(); ++i) {
        const auto& k = keys_[i];
        if (k.x == x && k.y == y && k.used && std::abs(k.base - z) < gap) { gap = std::abs(k.base - z); best = &tiles_[i]; }
    }
    return const_cast<Tile*>(best);
}
void FluidBlood::link(Tile& t) {
    for (int j = -1; j <= 1; ++j) for (int i = -1; i <= 1; ++i) {
        Tile* n = (i || j) ? find(t.x + i, t.y + j, t.base) : &t;
        t.next[(j + 1) * 3 + i + 1] = n;
        if (n && n != &t) n->next[(1 - j) * 3 + 1 - i] = &t;
    }
}
void FluidBlood::close(Tile& t) {
    for (auto& o : tiles_) if (o.used) for (auto& n : o.next) if (n == &t) n = nullptr;
    t.used = false; t.mesh.valid = false; t.next.fill(nullptr); keys_[&t - tiles_.data()].used = false;
}
FluidBlood::Tile* FluidBlood::open(int x, int y, float z) {
    if (auto* t = find(x, y, z)) return t;
    Tile* slot = nullptr;
    for (auto& t : tiles_) if (!t.used) { slot = &t; break; }
    if (!slot) {                                      // the oldest dried pool makes room
        for (auto& t : tiles_) if (!t.awake && (!slot || t.touched < slot->touched)) slot = &t;
        if (!slot) return nullptr;
        close(*slot);
    }
    auto& t = *slot;
    t.used = true; t.awake = false; t.dirty = false; t.ready = false;
    t.x = x; t.y = y; t.base = z; t.touched = clock_; t.built = -9;
    t.stage = 0; t.fineStep = 0; t.node.fill(none); t.fine.fill(0); t.ground.fill(none);
    t.h.fill(0); t.dh.fill(0); t.age.fill(0); t.mesh.valid = false; t.far_ = false;
    keys_[&t - tiles_.data()] = {x, y, z, true};
    for (int j = 0; j < side; ++j) for (int i = 0; i < side; ++i) {
        const int k = j * side + i, wx = x * side + i, wy = y * side + j;
        // The stones hold a film back everywhere the blood has been, more in
        // some places. What runs on is only what lies on top of that.
        t.stays[k] = residue * (.80f + .40f * noise(wx * .37f, wy * .37f, 77u));
        // Sharp ridges and gaps, a hand apart: streams, not a sheet.
        const float ridge = smooth((noise(wx * .23f, wy * .23f, 11u) - .30f) / .40f), broad = noise(wx * .085f, wy * .085f, 5u);
        t.rough[k] = ridge * .78f + broad * .50f;
    }
    link(t);
    return &t;
}

void FluidBlood::pour(const btVector3& point, float volume, float seconds, std::uint32_t seed) {
    if (!finite(point) || !(volume > 0) || !std::isfinite(volume)) return;
    volume = std::min(volume, .004f); seconds = std::clamp(seconds, .05f, 20.f);
    Source* slot = nullptr;
    for (auto& s : sources_) if (!s.active) { slot = &s; break; }
    if (!slot) for (auto& s : sources_) if ((s.point - point).length2() < .3f * .3f) { s.left += volume; s.rate = std::max(s.rate, s.left / seconds); return; }
    if (!slot) return;
    // Drops do not all land on one point.
    Dice dice(seed);
    *slot = {true, point + btVector3(dice.range(-.05f, .05f), dice.range(-.05f, .05f), 0), volume, volume / seconds, seed};
    open(floorDiv(static_cast<int>(std::floor(slot->point.x() / cell)), side), floorDiv(static_cast<int>(std::floor(slot->point.y() / cell)), side), point.z());
}

void FluidBlood::drop(float x, float y, float z, float volume) {
    const int cx = static_cast<int>(std::floor(x / cell)), cy = static_cast<int>(std::floor(y / cell));
    const float fx = x / cell - cx, fy = y / cell - cy;
    for (int j = 0; j < 2; ++j) for (int i = 0; i < 2; ++i) {
        const int gx = cx + i, gy = cy + j, tx = floorDiv(gx, side), ty = floorDiv(gy, side);
        Tile* t = open(tx, ty, z); if (!t) continue;
        const int k = (gy - ty * side) * side + gx - tx * side;
        const float add = volume * (i ? fx : 1 - fx) * (j ? fy : 1 - fy) / (cell * cell);
        if (!(add > 0)) continue;
        t->age[k] *= t->h[k] / (t->h[k] + add);       // fresh blood wets the old
        t->h[k] += add; t->awake = t->dirty = true; t->touched = clock_;
    }
}

void FluidBlood::smear(const btVector3& from, const btVector3& to, float width, float film, std::uint32_t seed) {
    if (!finite(from) || !finite(to) || !(width > 0) || !(film > 0)) return;
    auto along = to - from; along.setZ(0);
    const float length = along.length(); if (length < .02f || length > 1.5f) return;
    along /= length; const btVector3 across(-along.y(), along.x(), 0);
    width = std::min(width, .5f);
    const int a = static_cast<int>(length / (cell * .5f)) + 1, b = static_cast<int>(width / (cell * .5f)) + 1;
    for (int i = 0; i <= a; ++i) for (int k = 0; k <= b; ++k) {
        const float s = float(i) / a, w = float(k) / b * 2 - 1;
        // Streaks run with the body, and break up as the blood wears off.
        const float streak = noise(w * width * 26.f + 40.f, s * length * 3.f, seed) * .75f + .25f * noise(w * 9.f, s * length * 14.f, seed + 7u);
        const float amount = film * (1 - w * w * .6f) * std::clamp((streak - .28f) * 2.3f, 0.f, 1.5f);
        if (amount <= film * .05f) continue;
        const auto p = from + along * (s * length) + across * (w * width * .5f);
        drop(p.x(), p.y(), from.z() + (to.z() - from.z()) * s, amount * cell * cell * .25f);
    }
}

bool FluidBlood::cellAt(const Tile& t, int i, int j, const Tile*& owner, int& index) {
    const int a = i < 0 ? 0 : i < side ? 1 : 2, b = j < 0 ? 0 : j < side ? 1 : 2;
    owner = t.next[b * 3 + a]; if (!owner) return false;
    index = (j - (b - 1) * side) * side + i - (a - 1) * side;
    return true;
}

// Ground height of every cell from the measured nodes.
void FluidBlood::shape(Tile& t) {
    for (int j = 0; j < side; ++j) for (int i = 0; i < side; ++i) {
        const int a = i / 4, b = j / 4, q = b * 4 + a;
        if (t.fine[q] == 2) continue;                 // measured one by one
        const float u = (i % 4) * .25f, v = (j % 4) * .25f;
        const float n00 = t.node[b * nodes + a], n10 = t.node[b * nodes + a + 1], n01 = t.node[(b + 1) * nodes + a], n11 = t.node[(b + 1) * nodes + a + 1];
        t.ground[j * side + i] = (n00 * (1 - u) + n10 * u) * (1 - v) + (n01 * (1 - u) + n11 * u) * v;
    }
}

unsigned FluidBlood::survey(const FluidProbe& probe, unsigned budget, const btVector3& eye) {
    unsigned used = 0;
    while (used < budget) {
        Tile* t = nullptr; float nearest = 1e9f;
        for (auto& c : tiles_) if (c.used && !c.ready) {
            const float d = (btVector3((c.x + .5f) * side * cell, (c.y + .5f) * side * cell, c.base) - eye).length2();
            if (d < nearest) { nearest = d; t = &c; }
        }
        if (!t) break;
        const float ox = t->x * side * cell, oy = t->y * side * cell;
        const auto measure = [&](float x, float y) {
            ++used;
            const auto hit = probe(btVector3(x, y, t->base + .34f), btVector3(x, y, t->base - .75f));
            return hit && finite(hit->point) && hit->normal.z() > .55f ? float(hit->point.z()) : none;
        };
        if (t->stage < nodes * nodes) {
            const int i = t->stage % nodes, j = t->stage / nodes;
            // Shared borders are already known next door.
            float z = none; bool known = false;
            for (int k = 0; k < 9 && !known; ++k) {
                const Tile* n = t->next[k]; if (!n || n == t || !n->ready) continue;
                const int a = i - (n->x - t->x) * (nodes - 1), b = j - (n->y - t->y) * (nodes - 1);
                if (a < 0 || b < 0 || a >= nodes || b >= nodes) continue;
                z = n->node[b * nodes + a]; known = true;
            }
            t->node[t->stage] = known ? z : measure(ox + i * 4 * cell, oy + j * 4 * cell);
            if (++t->stage == nodes * nodes) for (int q = 0; q < 16; ++q) {
                const int a = q % 4, b = q / 4; float low = 1e9f, high = -1e9f; bool hole = false;
                for (int c : {b * nodes + a, b * nodes + a + 1, (b + 1) * nodes + a, (b + 1) * nodes + a + 1}) {
                    if (std::isnan(t->node[c])) { hole = true; continue; }
                    low = std::min(low, t->node[c]); high = std::max(high, t->node[c]);
                }
                t->fine[q] = hole || high - low > .045f;   // a kerb, a step, a wall
            }
            continue;
        }
        int q = 0; while (q < 16 && t->fine[q] != 1) ++q;
        if (q == 16) { shape(*t); t->ready = true; t->awake = t->dirty = true; continue; }
        const int i = (q % 4) * 4 + t->fineStep % 4, j = (q / 4) * 4 + t->fineStep / 4;
        t->ground[j * side + i] = measure(ox + i * cell, oy + j * cell);
        if (++t->fineStep == 16) { t->fineStep = 0; t->fine[q] = 2; }
    }
    return used;
}

void FluidBlood::advance(float seconds, float drySeconds, float lifeSeconds, const btVector3* eye) {
    if (!(seconds > 0)) return;
    debt_ = std::min(debt_ + seconds, .1f);
    while (debt_ >= tick) { debt_ -= tick; step(tick, std::max(5.f, drySeconds), std::max(20.f, lifeSeconds), eye); }
}

void FluidBlood::step(float dt, float drySeconds, float lifeSeconds, const btVector3* eye) {
    clock_ += dt;
    for (auto& s : sources_) if (s.active) {
        const float now = std::min(s.left, s.rate * dt);
        drop(s.point.x(), s.point.y(), s.point.z(), now);
        s.left -= now; if (s.left <= 1e-9f) s.active = false;
    }
    moving_ = 0;
    constexpr int di[8] = {1, 0, -1, 0, 1, -1, -1, 1}, dj[8] = {0, 1, 0, -1, 1, 1, -1, -1};
    for (std::size_t n = 0; n < tiles_.size(); ++n) {
        auto& t = tiles_[n];
        if (!t.used || !t.awake || !t.ready) continue;
        ++moving_;
        t.far_ = eye && (btVector3((t.x + .5f) * side * cell, (t.y + .5f) * side * cell, t.base) - *eye).length2() > 40.f * 40.f;
        if (t.far_) continue;
        for (int j = 0; j < side; ++j) for (int i = 0; i < side; ++i) {
            const int k = j * side + i; const float h = t.h[k], g = t.ground[k];
            if (h <= residue * .6f || std::isnan(g)) continue;
            const float stays = t.stays[k];
            if (h <= stays) continue;
            // Clotting: it gets sticky long before it is dry.
            const float sticky = 1.f / (1.f + 26.f * std::max(0.f, t.age[k] - .05f));
            const float loose = h - stays;
            float out[8], total = 0;
            const Tile* owner[8]; int where[8];
            for (int d = 0; d < 8; ++d) {
                out[d] = 0;
                const int a = i + di[d], b = j + dj[d];
                if (!cellAt(t, a, b, owner[d], where[d])) {
                    // The film has reached unmeasured ground.
                    if (d < 4 && loose > .0005f) open(t.x + (a < 0 ? -1 : a >= side), t.y + (b < 0 ? -1 : b >= side), g);
                    continue;
                }
                if (!owner[d]->ready) continue;
                const float g2 = owner[d]->ground[where[d]], h2 = owner[d]->h[where[d]];
                if (std::isnan(g2)) continue;
                const float slope = g - g2;
                if (slope < -.03f) continue;          // up a step
                float fall = slope + h - h2;
                if (h2 < edge) {
                    // Dry asphalt holds the front back, more in some places.
                    const float rough = owner[d]->rough[where[d]];
                    // On a slope that decides which way the streams go.
                    fall -= (.00125f + 1.02f * std::max(0.f, slope)) * rough * (1.f + 5.f * std::max(0.f, t.age[k] - .03f));
                }
                if (fall <= 0) continue;
                out[d] = std::min(fall, .006f) * (d < 4 ? 1.f : .5f);
                total += out[d];
            }
            if (total <= 0) continue;
            // Never more than there is, and never enough to overshoot.
            // Thick blood runs, a thin film only creeps: that is what keeps the
            // pool where it is while a stream finds its way down.
            const float rate = std::min({loose * .5f, total * .16f, loose * total * 900.f * std::min(1.f, loose / .0026f)}) * sticky;
            if (rate < 1e-8f) continue;
            for (int d = 0; d < 8; ++d) if (out[d] > 0) {
                const float q = rate * out[d] / total; auto& o = const_cast<Tile&>(*owner[d]); const int w = where[d];
                t.dh[k] -= q; o.dh[w] += q;
                const float before = o.h[w] + q;
                o.age[w] = (o.age[w] * o.h[w] + t.age[k] * q) / std::max(1e-9f, before);
                if (!o.awake) o.awake = true;
            }
        }
    }
    unsigned n = 0;
    for (auto& t : tiles_) if (++n; t.used && t.ready) {
        const bool idle = clock_ - t.touched > 2.f;
        float moved = 0, most = 0;
        const bool whole = (t.awake && !t.far_) || clock_ - t.built > 2.5f + (n % 11) * .1f;
        if (!whole) continue;
        const float gone = t.awake && !t.far_ ? dt : std::max(dt, clock_ - t.built);
        for (int k = 0; k < side * side; ++k) {
            if (t.dh[k] != 0) { t.h[k] = std::max(0.f, t.h[k] + t.dh[k]); moved = std::max(moved, std::abs(t.dh[k])); t.dh[k] = 0; }
            if (t.h[k] <= 0) continue;
            t.age[k] += gone / drySeconds * (.55f + .45f * std::min(2.5f, .0011f / t.h[k]));   // thin film dries first
            if (t.age[k] * drySeconds > lifeSeconds) t.h[k] = std::max(0.f, t.h[k] - .00009f * gone);
            most = std::max(most, t.h[k]);
        }
        if (moved > 2.5e-6f || t.far_) { t.touched = clock_; t.dirty = true; }
        else if (idle) t.awake = false;
        if (!t.awake || t.far_) { t.dirty = true; t.built = clock_; }
        if (most <= 0 && idle) close(t);
    }
}

float FluidBlood::depth(const btVector3& p) const {
    const int x = static_cast<int>(std::floor(p.x() / cell + .5f)), y = static_cast<int>(std::floor(p.y() / cell + .5f));
    const int tx = floorDiv(x, side), ty = floorDiv(y, side);
    const Tile* t = find(tx, ty, p.z());
    return t ? t->h[(y - ty * side) * side + x - tx * side] : 0.f;
}
float FluidBlood::wetDepth(const btVector3& p, float drySeconds) const {
    const int x = static_cast<int>(std::floor(p.x() / cell + .5f)), y = static_cast<int>(std::floor(p.y() / cell + .5f));
    const int tx = floorDiv(x, side), ty = floorDiv(y, side);
    const Tile* t = find(tx, ty, p.z()); if (!t) return 0.f;
    const int k = (y - ty * side) * side + x - tx * side;
    return t->age[k] * std::max(5.f, drySeconds) < 55.f && t->age[k] < 1.1f ? t->h[k] : 0.f;
}
float FluidBlood::volumeNear(const btVector3& p, float radius) const {
    float sum = 0;
    for (const auto& t : tiles_) if (t.used && std::abs(t.base - p.z()) < 1.1f) {
        const float ox = t.x * side * cell - p.x(), oy = t.y * side * cell - p.y();
        if (ox > radius || oy > radius || ox < -radius - side * cell || oy < -radius - side * cell) continue;
        for (int j = 0; j < side; ++j) for (int i = 0; i < side; ++i) {
            const float x = ox + i * cell, y = oy + j * cell;
            if (x * x + y * y < radius * radius) sum += t.h[j * side + i];
        }
    }
    for (const auto& s : sources_) if (s.active && (s.point - p).length2() < radius * radius) sum += s.left / (cell * cell);
    return sum * cell * cell;
}
unsigned FluidBlood::tiles() const { unsigned n = 0; for (const auto& t : tiles_) n += t.used; return n; }
float FluidBlood::volume() const { float s = 0; for (const auto& t : tiles_) if (t.used) for (float h : t.h) s += h; s *= cell * cell; for (const auto& q : sources_) if (q.active) s += q.left; return s; }
const FluidBlood::Mesh* FluidBlood::mesh(unsigned i) const { return i < tiles_.size() && tiles_[i].used && tiles_[i].mesh.valid ? &tiles_[i].mesh : nullptr; }

unsigned FluidBlood::rebuild(unsigned limit, float drySeconds, const btVector3& eye) {
    unsigned done = 0;
    while (done < limit) {
        // Moving pools near the camera first; everything gets its turn.
        Tile* best = nullptr; float score = 0;
        for (auto& t : tiles_) if (t.used && t.ready && t.dirty) {
            const float wait = clock_ - t.built; if (t.awake && wait < .05f) continue;
            const float d = (btVector3((t.x + .5f) * side * cell, (t.y + .5f) * side * cell, t.base) - eye).length();
            const float s = (wait + .02f) / (2.f + d);
            if (s > score) { score = s; best = &t; }
        }
        if (!best) break;
        build(*best, drySeconds); best->dirty = false; if (best->awake) best->built = clock_;
        ++done;
    }
    return done;
}

void FluidBlood::build(Tile& t, float drySeconds) {
    (void)drySeconds;
    auto& m = t.mesh; m.vertices.clear(); m.indices.clear(); m.valid = false;
    // Film height with a border, smoothed: surface tension rounds the outline.
    constexpr int pad = 2, wide = side + 1 + 2 * pad;
    std::array<float, wide * wide> raw, film, soil, dry;
    for (int j = 0; j < wide; ++j) for (int i = 0; i < wide; ++i) {
        const Tile* o; int k; const int a = i - pad, b = j - pad, q = j * wide + i;
        if (cellAt(t, a, b, o, k) && o->ready) { raw[q] = o->h[k]; soil[q] = o->ground[k]; dry[q] = o->age[k]; }
        else { raw[q] = 0; soil[q] = none; dry[q] = 0; }
    }
    film.fill(0);
    float peak = 0;
    for (int j = 1; j < wide - 1; ++j) for (int i = 1; i < wide - 1; ++i) {
        const int q = j * wide + i;
        // Nothing real has a clean outline: the grit pulls it in and out.
        const float grit = .62f + .76f * noise((t.x * side + i - pad) * .83f, (t.y * side + j - pad) * .83f, 31u);
        film[q] = (4 * raw[q] + 2 * (raw[q - 1] + raw[q + 1] + raw[q - wide] + raw[q + wide]) +
                   raw[q - wide - 1] + raw[q - wide + 1] + raw[q + wide - 1] + raw[q + wide + 1]) / 16.f;
        film[q] *= grit + (1.f - grit) * smooth((film[q] - .0006f) / .0012f);
        peak = std::max(peak, film[q]);
    }
    if (peak <= edge) return;
    const float ox = t.x * side * cell, oy = t.y * side * cell;
    const auto at = [&](int i, int j) { return (j + pad) * wide + i + pad; };
    const auto gradient = [&](int i, int j) {
        const int q = at(i, j);
        return btVector3((film[q + 1] - film[q - 1]) / (2 * cell), (film[q + wide] - film[q - wide]) / (2 * cell), 0);
    };
    const auto normalOf = [&](const btVector3& g, float x, float y, float wet) {
        // It lies flat. Only the last centimetre bends down to the ground.
        const float rx = (noise(x * 5.f, y * 5.f, 3u) - .5f) * .022f * wet, ry = (noise(x * 5.f, y * 5.f, 9u) - .5f) * .022f * wet;
        btVector3 n(-g.x() * 2.6f + rx, -g.y() * 2.6f + ry, 1); return n.normalized();
    };
    const auto wetness = [](float age) { return 1.f - smooth((age - .16f) / 1.05f); };
    // Too thin to stand above the stones: no mirror.
    const auto stands = [](float d) { return smooth((d - .00062f) / .0007f); };
    std::array<int, (side + 1) * (side + 1)> corner; corner.fill(-1);
    // Edge crossings: outer point (transparent) and inner point, per grid edge.
    std::array<int, 2 * (side + 1) * (side + 1)> cross; cross.fill(-1);
    const auto push = [&](const btVector3& p, const btVector3& n, float depth, float age, bool rim) {
        auto c = filmShade(depth, smooth((age - .10f) / 1.3f), 1.f);
        if (rim) { c.color[3] = 0; c.soak = 0; }
        m.vertices.push_back({p, n, c.color, c.soak, rim ? 0.f : wetness(age) * stands(depth)});
        return static_cast<int>(m.vertices.size()) - 1;
    };
    const auto cornerAt = [&](int i, int j) {
        int& id = corner[j * (side + 1) + i];
        if (id < 0) {
            const int q = at(i, j); const float x = ox + i * cell, y = oy + j * cell;
            const auto g = gradient(i, j);
            id = push({x, y, soil[q] + .003f + film[q]}, normalOf(g, x, y, wetness(dry[q])), film[q], dry[q], false);
        }
        return id;
    };
    const auto crossAt = [&](int i, int j, bool vertical) {
        int& id = cross[(vertical ? (side + 1) * (side + 1) : 0) + j * (side + 1) + i];
        if (id < 0) {
            const int i2 = i + !vertical, j2 = j + vertical, a = at(i, j), b = at(i2, j2);
            const float s = std::clamp((edge - film[a]) / (film[b] - film[a]), .02f, .98f);
            const float x = ox + (i + s * !vertical) * cell, y = oy + (j + s * vertical) * cell;
            const bool up = film[b] > film[a];
            const float z = soil[a] + (soil[b] - soil[a]) * s;
            auto g = gradient(i, j).lerp(gradient(i2, j2), s);
            const float steep = std::max(1e-5f, float(g.length()));
            const btVector3 inward = steep > 2e-5f ? g / steep : btVector3(!vertical ? (up ? 1.f : -1.f) : 0, vertical ? (up ? 1.f : -1.f) : 0, 0);
            const float age = up ? dry[b] : dry[a];
            const auto n = normalOf(g + inward * .035f, x, y, wetness(age));
            id = push({x, y, z + .0026f}, n, edge, age, true);
            push({x + inward.x() * .0075f, y + inward.y() * .0075f, z + .0030f}, n, edge * 1.9f, age, false);
        }
        return id;
    };
    for (int j = 0; j < side; ++j) for (int i = 0; i < side; ++i) {
        const int q[4] = {at(i, j), at(i + 1, j), at(i + 1, j + 1), at(i, j + 1)};
        int mask = 0; bool hole = false; float low = 1e9f, high = -1e9f;
        for (int c = 0; c < 4; ++c) { mask |= (film[q[c]] > edge) << c; hole |= std::isnan(soil[q[c]]); low = std::min(low, soil[q[c]]); high = std::max(high, soil[q[c]]); }
        if (!mask || hole || high - low > .30f) continue;   // too tall a step: it falls, nothing to draw on
        // Walk round the square and collect the wet polygon.
        constexpr int ci[4] = {0, 1, 1, 0}, cj[4] = {0, 0, 1, 1};
        int poly[8], n = 0, lip[8], lips = 0;
        for (int c = 0; c < 4; ++c) {
            const int d = (c + 1) & 3; const bool a = mask >> c & 1, b = mask >> d & 1;
            if (a) poly[n++] = cornerAt(i + ci[c], j + cj[c]);
            if (a != b) {
                const int id = c == 0 ? crossAt(i, j, false) : c == 1 ? crossAt(i + 1, j, true) : c == 2 ? crossAt(i, j + 1, false) : crossAt(i, j, true);
                poly[n++] = id + 1; lip[lips++] = id;
                if (lips > 7) break;
            }
        }
        const auto tri = [&](int a, int b, int c) { for (int v : {a, b, c}) m.indices.push_back(static_cast<std::uint16_t>(v)); };
        const auto band = [&](int a, int b) { tri(a, b, b + 1); tri(a, b + 1, a + 1); };
        if (lips == 4) {                              // two separate corners touching
            const bool first = mask & 1;
            // corners 0 and 2, or 1 and 3, each with its own two crossings
            if (first) { tri(poly[0], poly[1], poly[5]); tri(poly[2], poly[3], poly[4]); band(lip[0], lip[3]); band(lip[2], lip[1]); }
            else { tri(poly[0], poly[1], poly[2]); tri(poly[3], poly[4], poly[5]); band(lip[1], lip[0]); band(lip[3], lip[2]); }
            continue;
        }
        for (int k = 1; k + 1 < n; ++k) tri(poly[0], poly[k], poly[k + 1]);
        if (lips == 2) band(lip[0], lip[1]);
    }
    if (m.indices.empty()) return;
    m.center = btVector3(ox + side * cell * .5f, oy + side * cell * .5f, t.base);
    m.valid = true;
}

// --- drops that landed --------------------------------------------------------
void FleckField::add(const btVector3& point, const btVector3& normal, const btVector3& travel, float width, float stretch, float due, float thin, std::uint32_t seed) {
    if (!finite(point) || !finite(normal) || normal.length2() < .0001f || !(width > .0008f) || !(width < .2f)) return;
    auto& f = flecks_[cursor_]; cursor_ = (cursor_ + 1) % capacity;
    Dice dice(seed);
    const auto n = normal.normalized();
    auto along = finite(travel) ? travel - n * n.dot(travel) : btVector3(0, 0, 0);
    if (along.length2() < 1e-6f) along = n.cross(std::abs(n.z()) < .9f ? btVector3(0, 0, 1) : btVector3(1, 0, 0));
    along.normalize(); const auto across = n.cross(along);
    stretch = std::clamp(stretch, 1.f, 5.5f);
    f.used = true; f.center = point + n * .0032f; f.normal = n; f.size = width; f.due = due; f.thin = std::clamp(thin, 0.f, 1.f);
    const float turn = dice.range(0.f, .5f), tail = std::max(0.f, stretch - 1.25f);
    for (unsigned k = 0; k < Fleck::rim; ++k) {
        const float a = (k + turn) * SIMD_2_PI / Fleck::rim, c = std::cos(a), s = std::sin(a);
        // Round at the back, drawn out to a point in front.
        const float ahead = std::max(0.f, c), body = 1.f + .16f * (dice.roll() - .5f) + (stretch < 1.4f ? .22f * (dice.roll() - .4f) : 0.f);
        const float x = c * (c > 0 ? 1.f + tail * ahead : 1.f) * body, y = s * (1.f - .20f * std::min(1.f, tail) * ahead) * body;
        f.outline[k] = (along * x + across * y) * (width * .5f);
    }
}

FleckField::Count FleckField::build(const btVector3& eye, const Seen& seen, float now, float drySeconds, float lifeSeconds, float light,
    std::vector<FluidVertex>& out, std::vector<std::uint16_t>& pattern, std::vector<FluidVertex>& farOut, std::vector<std::uint16_t>& farPattern) {
    if (pattern.empty()) {
        for (unsigned k = 0; k < Fleck::rim; ++k) {
            const auto a = static_cast<std::uint16_t>(1 + k), b = static_cast<std::uint16_t>(1 + (k + 1) % Fleck::rim);
            const auto c = static_cast<std::uint16_t>(a + Fleck::rim), d = static_cast<std::uint16_t>(b + Fleck::rim);
            pattern.insert(pattern.end(), {0, a, b, a, c, d, a, d, b});
        }
        for (unsigned k = 0; k < Fleck::farRim; ++k)
            farPattern.insert(farPattern.end(), {0, static_cast<std::uint16_t>(1 + k), static_cast<std::uint16_t>(1 + (k + 1) % Fleck::farRim)});
    }
    Count count;
    for (auto& f : flecks_) if (f.used) {
        const float age = now - f.due; if (age < 0) continue;
        if (age > lifeSeconds) { f.used = false; continue; }
        // Smaller than about a pixel: not worth a triangle.
        const float d2 = (f.center - eye).length2(), reach = std::min(46.f, 5.f + f.size * 900.f);
        if (d2 > reach * reach || (seen && !seen(f.center, f.size * 3))) continue;
        const float dry = smooth(age / (drySeconds * (.30f + 11.f * f.size)));
        // A drop is thin enough to stay red, and still covers what is under it.
        const auto shade = filmShade(.00040f + f.size * .010f * (1 - .8f * f.thin), dry, light); auto c = shade.color;
        const float distance = std::sqrt(d2), fade = std::min({1.f, (lifeSeconds - age) / 20.f, (reach - distance) / (reach * .25f)});
        const float strong = std::max(0.f, fade) * (1 - .45f * f.thin), soak = .92f * strong;
        c[3] = static_cast<unsigned char>(228.f * strong);
        const float grow = .72f + .28f * smooth(age / .12f), wet = (1 - dry) * std::max(0.f, 1.f - f.thin);
        // Small drops need the lift more: the far ground is less exact.
        const auto middle = f.center + f.normal * (.0004f * distance);
        if (f.size < distance * .0045f) {
            farOut.push_back({middle, f.normal, c, soak, 0.f});
            for (unsigned k = 0; k < Fleck::farRim; ++k) farOut.push_back({middle + f.outline[k * Fleck::rim / Fleck::farRim] * grow, f.normal, c, soak, 0.f});
            ++count.far_; continue;
        }
        auto rim = c; rim[3] = 0;
        out.push_back({middle + f.normal * (f.size * .03f), f.normal, c, soak, wet * .7f});
        for (const auto& o : f.outline) out.push_back({middle + o * (grow * .86f), (f.normal + o / f.size * .35f).normalized(), c, soak, wet * .4f});
        for (const auto& o : f.outline) out.push_back({middle + o * (grow * 1.14f), f.normal, rim, 0.f, 0.f});
        ++count.near_;
    }
    return count;
}

// --- shoes ------------------------------------------------------------------------
void fillShoe(unsigned char* rgba, unsigned size, unsigned stride) {
    // Four squares: a full print, then drier and drier ones. v runs heel to toe,
    // u towards the outside of the foot.
    const auto soft = [](float d, float w) { return smooth(.5f - d / w); };
    for (unsigned y = 0; y < size; ++y) for (unsigned x = 0; x < size; ++x) {
        const unsigned half = size / 2, stage = x / half + 2 * (y / half);
        const float u = ((x % half) + .5f) / half * 2 - 1, v = ((y % half) + .5f) / half * 2 - 1;   // -1..1
        const float px = u * ShoePrint::halfWidth * 100.f, py = v * ShoePrint::halfLength * 100.f;  // centimetres
        // Outline: the ball is wide, the waist narrow and set to the outside.
        const float s = std::clamp((py + 14.2f) / 28.4f, 0.f, 1.f);
        const float wide = s < .28f ? 3.1f : s < .46f ? 3.1f - .9f * smooth((s - .28f) / .18f) : s < .70f ? 2.2f + 2.4f * smooth((s - .46f) / .24f) : 4.6f;
        const float mid = .55f * smooth((s - .20f) / .25f) - .75f * smooth((s - .55f) / .4f);
        float round = 0;
        if (s < .12f) { const float q = (.12f - s) / .12f; round = 1 - std::sqrt(std::max(0.f, 1 - q * q)); }
        if (s > .76f) { const float q = (s - .76f) / .24f; round = 1 - std::sqrt(std::max(0.f, 1 - q * q)); }
        const float outside = std::max(std::abs(px - mid) - wide * (1 - round), std::abs(py) - 14.2f);
        // The arch hardly touches the ground; the tread leaves bars.
        const float arch = smooth((s - .27f) / .05f) * (1 - smooth((s - .50f) / .06f));
        const float inner = arch * smooth((mid + .5f - px) / 1.2f);
        const float bar = std::abs(std::fmod(py + 40.f + .22f * (px - mid) * (px - mid) * (s > .5f ? .55f : -.4f), 1.55f) - .775f) - .52f;
        const float line = std::abs(px - mid) - wide * (1 - round) + .55f;      // the edge of the sole is one line
        float cover = soft(outside, .30f) * std::max(soft(bar, .26f), soft(-line, .25f)) * (1 - .94f * inner) * (1 - .35f * arch);
        // Wear: less blood reaches fewer places, and those fade from the edges in.
        const float blotch = noise(px * .55f + stage * 19.f, py * .55f + 60.f, 5u + stage) * .55f + noise(px * 1.9f + 30.f, py * 1.9f + 90.f + stage * 31.f, 6u + stage) * .45f;
        const float grit = noise(px * 6.f + 90.f, py * 6.f + 140.f + stage * 50.f, 8u);
        constexpr float need[4] = {.12f, .34f, .47f, .57f};
        cover *= smooth((blotch * .72f + grit * .28f - need[stage]) / .16f);
        auto* p = rgba + y * stride + x * 4;
        const float shade = std::clamp(.72f + .5f * (grit - .4f), 0.f, 1.f);
        p[0] = p[1] = p[2] = static_cast<unsigned char>(shade * 255.f); p[3] = static_cast<unsigned char>(std::clamp(cover, 0.f, 1.f) * 255.f);
    }
}
bool ShoePrint::build(float now, float drySeconds, float lifeSeconds, float light, std::array<FluidVertex, 4>& out, std::array<float, 8>& uv) const {
    const float age = now - born; if (!used || age < 0 || age > lifeSeconds) return false;
    const auto across = along.cross(normal) * (left ? -1.f : 1.f);               // to the outside of this foot
    const float dry = smooth(age / (drySeconds * .35f)), fade = std::min(1.f, (lifeSeconds - age) / 15.f);
    const auto shade = filmShade(.00030f + .00035f * strength, dry, light);
    const float alpha = fade * (.60f + .36f * strength);
    const unsigned stage = strength > .72f ? 0 : strength > .46f ? 1 : strength > .22f ? 2 : 3;
    for (int k = 0; k < 4; ++k) {
        const float a = k == 1 || k == 2 ? 1.f : -1.f, b = k > 1 ? 1.f : -1.f;
        out[k] = {center + across * (a * halfWidth) + along * (b * halfLength) + normal * .0034f, normal, shade.color, alpha, 0};
        // Half a texel in, so the neighbour does not bleed over.
        uv[k * 2] = ((stage & 1) + .5f + a * .492f) * .5f; uv[k * 2 + 1] = ((stage >> 1) + .5f + b * .492f) * .5f;
    }
    return true;
}

bool WallRun::build(float now, float drySeconds, float light, std::vector<FluidVertex>& out, std::vector<std::uint16_t>& index) const {
    const float age = now - born; if (!used || age < 0 || length < .02f) return false;
    const float front = length * (1 - std::exp(-age * speed / length * 1.7f)); if (front < .008f) return false;
    const auto side = normal.cross(down).normalized();
    const float running = std::exp(-age * .35f);
    for (unsigned r = 0; r < rings; ++r) {
        const float s = float(r) / (rings - 1), at = s * front;
        const float bead = std::exp(-(front - at) * (front - at) / (.013f * .013f));
        const float half = width * .5f * (1 - .42f * at / length) * (1 + .20f * std::sin(at * 61.f + seed % 17)) * (1 + (.55f + .5f * running) * bead) * (r + 1 == rings ? .35f : 1.f);
        const float sway = (noise(at * 9.f + seed % 91, 1.f, seed) - .5f) * .022f * std::min(1.f, at * 12.f);
        const float dry = smooth((age - at / speed * .4f) / (drySeconds * .55f));
        const auto shade = filmShade(.0009f + .0014f * bead * (.4f + .6f * running), dry, light); const auto c = shade.color; auto clear = c; clear[3] = 0;
        const auto mid = top + down * at + side * sway + normal * .0036f;
        out.push_back({mid - side * (half * 1.3f), normal, clear, 0, 0});
        out.push_back({mid - side * half, (normal - side * .6f).normalized(), c, shade.soak, (1 - dry) * .6f});
        out.push_back({mid + side * half, (normal + side * .6f).normalized(), c, shade.soak, (1 - dry) * .6f});
        out.push_back({mid + side * (half * 1.3f), normal, clear, 0, 0});
    }
    if (index.empty()) for (unsigned r = 0; r + 1 < rings; ++r) for (unsigned k = 0; k + 1 < across; ++k) {
        const auto a = static_cast<std::uint16_t>(r * across + k), b = static_cast<std::uint16_t>(a + 1), c = static_cast<std::uint16_t>(a + across), d = static_cast<std::uint16_t>(c + 1);
        index.insert(index.end(), {a, b, d, a, d, c});
    }
    return true;
}

// --- what it mirrors ------------------------------------------------------------
void fillSheen(unsigned char* rgba, unsigned size, unsigned stride) {
    // u,v = 0..1; the centre is straight up, the rim is the horizon.
    for (unsigned y = 0; y < size; ++y) for (unsigned x = 0; x < size; ++x) {
        const float u = (x + .5f) / size * 2 - 1, v = (y + .5f) / size * 2 - 1, r = std::sqrt(u * u + v * v);
        const float a = std::atan2(v, u);
        // House fronts stand in front of a pale sky, with gaps between them.
        const float block = noise(a * 3.4f + 20.f, 1.5f, 41u), roof = 1.02f - .72f * smooth(block);
        const float cloud = noise(u * 2.3f + 5.f, v * 2.3f + 8.f, 21u) * .6f + noise(u * 5.f + 2.f, v * 5.f + 3.f, 22u) * .4f;
        const float sky = .50f + .38f * smooth(r / .9f) + .55f * (cloud - .5f);
        const float wall = .09f + .10f * noise(a * 9.f + 40.f, r * 30.f, 43u);
        const float open = 1.f - smooth((r - roof) / .045f);
        float value = wall + (sky - wall) * open;
        // The sun, or a street lamp at night: small and hard.
        const float d2 = (u - .30f) * (u - .30f) + (v + .42f) * (v + .42f);
        const float sun = 1.1f * std::exp(-d2 / .0022f) + .16f * std::exp(-d2 / .03f);
        auto* p = rgba + y * stride + x * 4;
        const auto byte = [](float c) { return static_cast<unsigned char>(std::clamp(c, 0.f, 1.f) * 255.f + .5f); };
        p[0] = byte(value * .93f + sun); p[1] = byte(value * .98f + sun * .97f); p[2] = byte(value * 1.05f + sun * .90f); p[3] = 255;
    }
}
Sheen sheenAt(const btVector3& p, const btVector3& n, const btVector3& eye, float wet, float light) {
    auto view = p - eye; const float d = view.length(); if (d < .001f || wet <= 0) return {.5f, .5f, 0};
    view /= d;
    const float facing = std::clamp(float(-view.dot(n)), 0.f, 1.f);
    auto r = view + n * (2 * facing); if (r.z() < .02f) r.setZ(.02f); r.normalize();
    const float k = 1.f / (1.f + r.z());
    const float grazing = 1 - facing, fresnel = .045f + .95f * grazing * grazing * grazing * grazing;
    const float far = std::clamp((34.f - d) / 14.f, 0.f, 1.f);
    return {.5f + .5f * r.x() * k, .5f + .5f * r.y() * k, std::clamp(fresnel * wet * (.30f + .70f * light) * far, 0.f, 1.f)};
}
}  // namespace ragdoll
