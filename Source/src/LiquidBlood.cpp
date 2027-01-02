#include "LiquidBlood.h"
#include <algorithm>
#include <cmath>

namespace ragdoll {
namespace {
float smooth(float x) { x = std::clamp(x, 0.f, 1.f); return x * x * (3.f - 2.f * x); }
bool finite(const btVector3& p) { return std::isfinite(p.length2()); }
struct Dice {
    std::uint32_t state;
    explicit Dice(std::uint32_t seed) : state((seed * 0x9e3779b9u) ^ 0x7f4a7c15u) { if (!state) state = 1; for (int i = 0; i < 3; ++i) roll(); }
    float roll() { state ^= state << 13; state ^= state >> 17; state ^= state << 5; return (state & 0xffffffu) / 16777215.f; }
    float range(float a, float b) { return a + (b - a) * roll(); }
};
// Closest point of a triangle, as barycentric weights (Ericson).
btVector3 nearestBlend(const btVector3& p, const btVector3& a, const btVector3& b, const btVector3& c) {
    const auto ab = b - a, ac = c - a, ap = p - a; const float d1 = ab.dot(ap), d2 = ac.dot(ap);
    if (d1 <= 0 && d2 <= 0) return {1,0,0};
    const auto bp = p - b; const float d3 = ab.dot(bp), d4 = ac.dot(bp);
    if (d3 >= 0 && d4 <= d3) return {0,1,0};
    const float vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0) { const float v = d1 / (d1 - d3); return {1 - v, v, 0}; }
    const auto cp = p - c; const float d5 = ab.dot(cp), d6 = ac.dot(cp);
    if (d6 >= 0 && d5 <= d6) return {0,0,1};
    const float vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0) { const float w = d2 / (d2 - d6); return {1 - w, 0, w}; }
    const float va = d3 * d6 - d5 * d4;
    if (va <= 0 && d4 - d3 >= 0 && d5 - d6 >= 0) { const float w = (d4 - d3) / ((d4 - d3) + (d5 - d6)); return {0, 1 - w, w}; }
    const float inv = 1 / (va + vb + vc), v = vb * inv, w = vc * inv; return {1 - v - w, v, w};
}
const btVector3 gravityDown(0, 0, -1);
}

float BloodStream::front(float age) const {
    // Quick at first, then it thins out: 1 - exp gives a natural slow-down.
    const float whole = length();
    return whole * (1.f - std::exp(-std::max(0.f, age - .12f - delay) * speed / std::max(.05f, whole) * 1.6f));
}

std::optional<BloodStream> traceBloodStream(const std::vector<SurfaceBinding>& vertices, const std::vector<SurfaceFace>& faces,
    const Pose& pose, const SurfaceBinding& start, Part part, float maximum, std::uint32_t seed, CutMask cuts,
    const std::vector<WoundSkinVertex>* skin, const WoundSampleRef* startRef) {
    if (part >= PartCount || vertices.empty() || vertices.size() > 65535 || faces.size() > 65535 ||
        !(maximum > .03f) || !(maximum < 2.f) || !bulletBindingVisible(start, part, cuts)) return {};
    if (!startRef || !skin || skin->size() != vertices.size()) skin = nullptr;
    auto origin = surfacePosition(start, pose);
    auto normal = surfaceNormal(start, pose);
    if (skin) {
        // The hole is where its triangle is now, not where eleven stiff parts
        // would have carried it.
        for (const auto i : startRef->index) if (i >= vertices.size()) return {};
        origin.setZero(); normal.setZero();
        for (unsigned j = 0; j < 3; ++j) {
            origin += surfacePosition(vertices[startRef->index[j]], pose) * startRef->blend[j];
            normal += surfaceNormal(vertices[startRef->index[j]], pose) * startRef->blend[j];
        }
        // A man can wear several meshes: this one must hold the hole.
        if ((origin - surfacePosition(start, pose)).length2() > .30f * .30f) return {};
    }
    if (!finite(origin)) return {};
    const int island = goreIsland(part, cuts);
    // Only the triangles this stream could reach, with their posed corners.
    struct Face { std::array<btVector3,3> p; btVector3 centre; float radius; unsigned index; };
    std::vector<btVector3> posed(vertices.size());
    std::vector<unsigned char> usable(vertices.size(), 0);
    const float reach = maximum + .12f;
    for (std::size_t i = 0; i < vertices.size(); ++i) {
        posed[i] = surfacePosition(vertices[i], pose);
        if (!finite(posed[i]) || (posed[i] - origin).length2() > reach * reach || posed[i].z() > origin.z() + .12f) continue;
        bool same = true;
        for (const auto& a : vertices[i].anchors) if (a.weight > .001f && (a.part >= PartCount || goreIsland(a.part, cuts) != island)) same = false;
        usable[i] = same;
    }
    std::vector<Face> near;
    for (std::size_t f = 0; f < faces.size(); ++f) {
        const auto& v = faces[f].vertices;
        if (v[0] >= vertices.size() || v[1] >= vertices.size() || v[2] >= vertices.size()) return {};
        if (!usable[v[0]] || !usable[v[1]] || !usable[v[2]]) continue;
        Face face{{posed[v[0]], posed[v[1]], posed[v[2]]}, {0,0,0}, 0, static_cast<unsigned>(f)};
        face.centre = (face.p[0] + face.p[1] + face.p[2]) / 3.f;
        for (const auto& p : face.p) face.radius = std::max(face.radius, float((p - face.centre).length()));
        near.push_back(face);
    }
    if (near.empty()) return {};

    Dice dice(seed);
    BloodStream stream;
    stream.seed = seed;
    stream.speed = dice.range(.060f, .125f);
    stream.width = dice.range(.0105f, .0190f);
    stream.downLocal = pose[part].getBasis().transpose() * gravityDown;
    stream.path.push_back({start, 0.f});
    if (skin) { stream.skin.centre = *startRef; stream.skin.stains.push_back(*startRef); }
    auto at = origin;
    if (!finite(normal) || normal.length2() < .0001f) return {};
    normal.normalize();
    btVector3 heading(0,0,0);
    constexpr float step = .019f;
    const float drift = dice.range(-.34f, .34f);   // two runs from one wound part company
    float wander = dice.range(-.75f, .75f), along = 0;
    while (stream.path.size() < maxStreamPoints && along < maximum) {
        auto slope = gravityDown - normal * normal.dot(gravityDown);
        const float steep = slope.length();
        if (steep < .22f) { stream.drips = normal.z() < 0.f; break; }      // lying flat, or an underside: it hangs there
        slope /= steep;
        // Cloth is not glass: the run wanders, and keeps some of its direction.
        wander = std::clamp(wander + dice.range(-.28f, .28f), -.6f, .6f) * .93f;
        auto direction = slope + normal.cross(slope) * (wander + drift) * (1.1f - .6f * steep) + heading * .55f;
        direction -= normal * direction.dot(normal);
        if (direction.length2() < .0001f) break;
        direction.normalize();
        if (direction.z() > -.08f) direction = slope;
        const auto wanted = at + direction * step;
        float best = .021f * .021f; int chosen = -1; btVector3 blend(1,0,0);
        for (std::size_t i = 0; i < near.size(); ++i) {
            const float limit = near[i].radius + .021f;
            if ((near[i].centre - wanted).length2() > limit * limit) continue;
            const auto b = nearestBlend(wanted, near[i].p[0], near[i].p[1], near[i].p[2]);
            const auto p = near[i].p[0] * b.x() + near[i].p[1] * b.y() + near[i].p[2] * b.z();
            const float d2 = (p - wanted).length2();
            if (d2 >= best) continue;
            const auto& v = faces[near[i].index].vertices;
            const auto n = surfaceNormal(vertices[v[0]], pose) * b.x() + surfaceNormal(vertices[v[1]], pose) * b.y() + surfaceNormal(vertices[v[2]], pose) * b.z();
            // Never through to the inside of a sleeve or the other trouser leg.
            if (n.length2() < .0001f || n.normalized().dot(normal) < .10f) continue;
            best = d2; chosen = static_cast<int>(i); blend = b;
        }
        if (chosen < 0) { stream.drips = true; break; }                     // a hem, a cuff, fingertips
        const auto& v = faces[near[chosen].index].vertices;
        blend.setMax(btVector3(0,0,0)); blend /= blend.x() + blend.y() + blend.z();
        const auto binding = interpolateSurfaceBinding({vertices[v[0]], vertices[v[1]], vertices[v[2]]}, blend, pose, island, cuts);
        if (!binding) { stream.drips = true; break; }
        const auto next = surfacePosition(*binding, pose);
        const float moved = (next - at).length();
        if (!finite(next) || moved < step * .30f || next.z() > at.z() + .002f) { stream.drips = true; break; }
        heading = (next - at) / moved;
        at = next; along += moved;
        normal = surfaceNormal(*binding, pose); normal.normalize();
        stream.path.push_back({*binding, along});
        if (skin) stream.skin.stains.push_back({v, blend});
    }
    if (stream.path.size() < 3 || (skin && !stream.skin.bind(*skin))) return {};
    return stream;
}

namespace {
// On the live skin when this frame has it, on the body part otherwise.
WoundLocation streamPoint(const BloodStream& stream, std::size_t i, const Pose& pose) {
    WoundLocation at;
    if (i < stream.skin.stains.size() && stream.skin.locate(stream.skin.stains[i], at)) return at;
    return {surfacePosition(stream.path[i].binding, pose), surfaceNormal(stream.path[i].binding, pose)};
}
// Points still attached to the struck branch, counted from the wound.
unsigned visiblePoints(const BloodStream& stream, CutMask cuts, Part part) {
    unsigned n = 0;
    while (n < stream.path.size() && bulletBindingVisible(stream.path[n].binding, part, cuts)) ++n;
    return n;
}
}

bool buildBloodStream(const BloodStream& stream, const Pose& pose, float age, CutMask cuts, Part part, float drySeconds,
    std::vector<BloodStreamVertex>& vertices, std::vector<std::uint16_t>& indices) {
    const unsigned count = cuts ? visiblePoints(stream, cuts, part) : static_cast<unsigned>(stream.path.size());
    if (count < 2 || !(age >= 0.f) || vertices.size() > 60000) return false;
    const float front = std::min(stream.front(age), stream.path[count - 1].along);
    if (front < .006f) return false;
    std::array<btVector3, maxStreamPoints + 1> points, normals;
    std::array<float, maxStreamPoints + 1> along;
    unsigned used = 0;
    for (unsigned i = 0; i < count && i < maxStreamPoints; ++i) {
        const auto at = streamPoint(stream, i, pose);
        const auto p = at.position; auto n = at.normal;
        if (!finite(p) || !finite(n) || n.length2() < .0001f) return false;
        n.normalize();
        if (used && stream.path[i].along >= front) {
            // Cut the last piece where the front is.
            const float span = stream.path[i].along - along[used - 1];
            const float t = span > .0001f ? std::clamp((front - along[used - 1]) / span, .02f, 1.f) : 1.f;
            points[used] = points[used - 1].lerp(p, t); normals[used] = normals[used - 1].lerp(n, t).normalized();
            along[used++] = front;
            break;
        }
        points[used] = p; normals[used] = n; along[used++] = stream.path[i].along;
    }
    if (used < 2) return false;
    // Blood near black where thick, brighter while fresh, brown when dry.
    const float dry = smooth((age - drySeconds * .25f) / std::max(1.f, drySeconds));
    const float running = std::exp(-age * .12f);
    const auto shade = [&](float wet, float alpha) {
        const float red = (64.f + 34.f * wet) * (1.f - .42f * dry), green = 4.f + 7.f * dry + 5.f * wet, blue = 7.f + 2.f * dry + 5.f * wet;
        return std::array<unsigned char,4>{static_cast<unsigned char>(red), static_cast<unsigned char>(green), static_cast<unsigned char>(blue),
                                           static_cast<unsigned char>(std::clamp(alpha, 0.f, 1.f) * 255.f)};
    };
    const auto base = static_cast<std::uint16_t>(vertices.size());
    for (unsigned i = 0; i < used; ++i) {
        const auto tangent = (points[std::min(i + 1, used - 1)] - points[i ? i - 1 : 0]);
        auto side = normals[i].cross(tangent);
        if (side.length2() < 1e-10f) side = normals[i].cross(btVector3(1,0,0));
        if (side.length2() < 1e-10f) side = btVector3(0,1,0);
        side.normalize();
        const float behind = front - along[i];
        // Uneven film, thinner with distance, with a heavy bead at the front.
        const float ripple = 1.f + .22f * std::sin(along[i] * 95.f + (stream.seed & 255u)) + .12f * std::sin(along[i] * 211.f + (stream.seed >> 8 & 255u));
        const float taper = 1.f - .38f * along[i] / std::max(.05f, stream.length());
        const float bead = 1.f + .85f * std::exp(-behind * behind / (.011f * .011f)) * (.35f + .65f * running);
        const float half = stream.width * .5f * ripple * taper * bead * (i + 1 == used ? .55f : 1.f);
        const float wet = running * (.35f + .65f * std::exp(-behind * 14.f));
        // Cloth drinks from the run: a damp edge that widens for half a minute.
        const float soaked = smooth((age - stream.delay - along[i] * 4.f) / 26.f) * (i + 1 == used ? .3f : 1.f);
        const float damp = half * (1.35f + 1.5f * soaked);
        const auto lifted = points[i] + normals[i] * .0026f;
        const auto edge = shade(0.f, 0.f);
        vertices.push_back({lifted - side * damp - normals[i] * .0006f, normals[i], edge});
        vertices.push_back({lifted - side * half, normals[i], shade(wet * .25f, .74f + .14f * soaked)});
        vertices.push_back({lifted + normals[i] * (half * .22f), normals[i], shade(wet, .98f)});
        vertices.push_back({lifted + side * half, normals[i], shade(wet * .25f, .74f + .14f * soaked)});
        vertices.push_back({lifted + side * damp - normals[i] * .0006f, normals[i], edge});
    }
    for (unsigned i = 0; i + 1 < used; ++i) for (unsigned c = 0; c + 1 < streamWidth; ++c) {
        const auto a = static_cast<std::uint16_t>(base + i * streamWidth + c), b = static_cast<std::uint16_t>(a + 1);
        const auto d = static_cast<std::uint16_t>(a + streamWidth), e = static_cast<std::uint16_t>(d + 1);
        indices.insert(indices.end(), {a, b, d, b, e, d});
    }
    return true;
}

std::optional<btVector3> bloodStreamTip(const BloodStream& stream, const Pose& pose, float age, CutMask cuts, Part part) {
    if (!stream.drips || stream.path.size() < 2 || stream.front(age) < stream.length() * .93f) return {};
    if (!bulletBindingVisible(stream.path.back().binding, part, cuts)) return {};
    const auto p = streamPoint(stream, stream.path.size() - 1, pose).position;
    if (!finite(p)) return {};
    return p + btVector3(0, 0, -.006f);
}

bool bloodStreamTurned(const BloodStream& stream, const Pose& pose, Part part) {
    return part < PartCount && (pose[part].getBasis() * stream.downLocal).dot(gravityDown) < .62f;   // about 52 degrees
}

bool ArterialPulse::chosen(Part part, bool heavy, std::uint32_t seed) {
    const float chance = part == Head ? .34f : part == Chest ? .22f : part == LeftThigh || part == RightThigh ? .30f :
                         part == LeftUpperArm || part == RightUpperArm ? .16f : .06f;
    return Dice(seed ^ 0x51ed270bu).roll() < chance * (heavy ? 1.35f : 1.f);
}

float ArterialPulse::beat(std::uint32_t now, std::uint32_t seed) {
    if (!active || static_cast<std::int32_t>(now - next) < 0) return 0.f;
    if (!beats) started = now;
    const float age = (now - started) * .001f;
    Dice dice(seed + beats * 7919u);
    ++beats;
    // A racing heart that loses pressure: about 8 seconds and 12 beats.
    next = now + static_cast<std::uint32_t>(dice.range(430.f, 540.f) + 55.f * age);
    const float pressure = 1.f - age / 8.5f;
    if (pressure <= .06f || beats > 16) { active = false; return 0.f; }
    return std::clamp(pressure * dice.range(.80f, 1.f), .05f, 1.f);
}

LiquidDrop* LiquidDrops::take() {
    for (unsigned i = 0; i < capacity; ++i) {
        const unsigned slot = (cursor_ + i) % capacity;
        if (!drops_[slot].active) { cursor_ = (slot + 1) % capacity; drops_[slot] = {}; drops_[slot].active = true; return &drops_[slot]; }
    }
    return nullptr;
}

void LiquidDrops::drip(const btVector3& point, float floor, float scale, std::uint32_t seed) {
    if (!finite(point)) return;
    auto* d = take(); if (!d) return;
    Dice dice(seed);
    d->position = point; d->floor = floor; d->seed = seed; d->lead = true;
    d->radius = dice.range(.0052f, .0078f) * std::clamp(scale, .5f, 1.6f);
    d->hang = dice.range(.10f, .24f);
}

void LiquidDrops::burst(const btVector3& point, const btVector3& direction, float floor, float strength, float scale, std::uint32_t seed) {
    if (!finite(point) || !finite(direction) || direction.length2() < .0001f) return;
    const auto forward = direction.normalized();
    const auto side = forward.cross(std::abs(forward.z()) < .9f ? btVector3(0,0,1) : btVector3(1,0,0)).normalized(), up = side.cross(forward);
    strength = std::clamp(strength, .2f, 2.f); scale = std::clamp(scale, .5f, 2.f);
    Dice dice(seed);
    const unsigned total = static_cast<unsigned>(std::clamp(11.f * strength * scale, 6.f, 34.f));
    for (unsigned i = 0; i < total; ++i) {
        auto* d = take(); if (!d) return;
        const bool back = i % 6 == 5;
        const float spread = back ? .9f : .10f + .42f * dice.roll() * dice.roll(), turn = dice.range(0.f, SIMD_2_PI);
        auto heading = (back ? -forward : forward) + (side * std::cos(turn) + up * std::sin(turn)) * spread;
        heading.normalize();
        // Small drops leave fast, heavy ones slower and lower.
        const float heavy = dice.roll();
        d->velocity = heading * ((back ? 1.1f : 2.2f + 3.6f * (1.f - heavy)) * (.75f + .25f * strength)) + btVector3(0, 0, dice.range(.1f, .8f));
        d->radius = (.0034f + .0068f * heavy * heavy) * std::sqrt(scale);
        d->position = point + heading * .02f; d->floor = floor; d->seed = seed + i * 31u; d->lead = i == 0;
    }
}

void LiquidDrops::spurt(const btVector3& point, const btVector3& outward, const btVector3& carried, float floor, float strength, float scale, std::uint32_t seed) {
    if (!finite(point) || !finite(outward) || outward.length2() < .0001f || !(strength > 0.f)) return;
    Dice dice(seed);
    auto forward = outward.normalized() + btVector3(0, 0, .35f);
    forward.normalize();
    const auto side = forward.cross(std::abs(forward.z()) < .9f ? btVector3(0,0,1) : btVector3(1,0,0)).normalized();
    const auto base = finite(carried) && carried.length2() < 64.f ? carried : btVector3(0,0,0);
    const float sway = dice.range(-.16f, .16f), speed = (1.0f + 1.5f * strength);
    const unsigned total = 4 + static_cast<unsigned>(5.f * strength * std::clamp(scale, .5f, 2.f));
    // One rope: the same arc, released over about a tenth of a second.
    for (unsigned i = 0; i < total; ++i) {
        auto* d = take(); if (!d) return;
        d->hang = i * .013f;
        d->velocity = base + (forward + side * (sway + dice.range(-.045f, .045f))) * (speed * (1.f - .035f * i)) + btVector3(0, 0, dice.range(-.05f, .05f));
        d->radius = (.0052f + .0036f * dice.roll()) * (1.f - .05f * i) * std::sqrt(std::clamp(scale, .5f, 2.f));
        d->position = point; d->floor = floor; d->seed = seed + i * 17u; d->lead = i == 0;
    }
}

void LiquidDrops::shed(const btVector3& point, const btVector3& velocity, float floor, float scale, std::uint32_t seed) {
    if (!finite(point) || !finite(velocity) || velocity.length2() > 60.f * 60.f) return;
    auto* d = take(); if (!d) return;
    Dice dice(seed);
    const float heavy = dice.roll();
    d->position = point; d->velocity = velocity; d->floor = floor; d->seed = seed; d->lead = true;
    d->radius = (.0052f + .0070f * heavy * heavy) * std::sqrt(std::clamp(scale, .5f, 2.f));
}

void LiquidDrops::advance(float seconds) {
    if (!(seconds > 0.f)) return;
    seconds = std::min(seconds, .10f);
    for (auto& d : drops_) if (d.active) {
        float dt = seconds;
        if (d.hang > 0.f) { d.hang -= dt; if (d.hang > 0.f) continue; dt = -d.hang; d.hang = 0.f; }
        d.age += dt;
        // Air slows small drops most.
        const float drag = .10f + .0016f / std::max(.0015f, d.radius);
        d.position += d.velocity * dt + btVector3(0, 0, -4.905f * dt * dt);
        d.velocity += btVector3(0, 0, -9.81f * dt);
        d.velocity *= 1.f / (1.f + drag * dt);
        if (d.position.z() <= d.floor || d.age > 2.2f || !finite(d.position)) {
            if (d.position.z() <= d.floor && d.age <= 2.2f && d.lead && landed_ < maxLandings) {
                auto p = d.position; p.setZ(d.floor);
                landings_[landed_++] = {p, d.velocity, d.radius};
            }
            d.active = false;
        }
    }
}

unsigned LiquidDrops::active() const { unsigned n = 0; for (const auto& d : drops_) n += d.active; return n; }

unsigned LiquidDrops::build(const btVector3& eye, float distance, std::vector<BloodStreamVertex>& vertices, std::vector<std::uint16_t>& indices) const {
    unsigned drawn = 0;
    if (!finite(eye)) return 0;
    for (const auto& d : drops_) if (d.active) {
        const auto view = eye - d.position;
        const float range2 = view.length2();
        if (range2 > distance * distance || range2 < .01f) continue;
        const bool hanging = d.hang > 0.f;
        // A drop still in the queue of a rope has not left the wound yet.
        if (hanging && d.velocity.length2() > .0001f) continue;
        const float range = std::sqrt(range2);
        const auto face = view / range;
        const float speed = d.velocity.length();
        // About a 60th of a second of travel, the smear an eye would see; a
        // floor on the size keeps a 3 mm drop from flickering out at range.
        const float r = std::max(d.radius * (hanging ? std::clamp(1.f - d.hang * 3.f, .35f, 1.f) : 1.f), range * .00115f);
        const float tail = hanging ? r * 1.6f : std::clamp(speed * .027f, r * 1.3f, .16f);
        auto axis = speed > .05f && !hanging ? d.velocity / speed : btVector3(0, 0, -1);
        axis -= face * axis.dot(face);
        const float shown = axis.length();
        if (shown < .05f) axis = face.cross(btVector3(1, 0, 0)); 
        if (axis.length2() < 1e-8f) axis = btVector3(0, 1, 0);
        axis.normalize();
        const auto side = face.cross(axis).normalized();
        const float back = std::max(r, tail * std::max(.15f, std::min(1.f, shown)));
        const auto base = static_cast<std::uint16_t>(vertices.size());
        if (vertices.size() + dropVertices > 65000) break;
        constexpr std::array<unsigned char,4> rim{58, 3, 7, 235}, thin{70, 5, 9, 90}, glint{132, 22, 24, 250};
        vertices.push_back({d.position + axis * (r * .15f) + side * (r * .15f), face, glint});
        vertices.push_back({d.position + axis * r, face, rim});
        vertices.push_back({d.position + axis * (r * .55f) + side * (r * .85f), face, rim});
        vertices.push_back({d.position - axis * (r * .35f) + side * (r * .95f), face, rim});
        vertices.push_back({d.position - axis * back, face, thin});
        vertices.push_back({d.position - axis * (r * .35f) - side * (r * .95f), face, rim});
        vertices.push_back({d.position + axis * (r * .55f) - side * (r * .85f), face, rim});
        for (unsigned i = 0; i < 6; ++i)
            indices.insert(indices.end(), {base, static_cast<std::uint16_t>(base + 1 + i), static_cast<std::uint16_t>(base + 1 + (i + 1) % 6)});
        ++drawn;
    }
    return drawn;
}
}  // namespace ragdoll
