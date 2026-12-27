#pragma once
// v0.60: decoded static collision, kept per collision model.
//
// Every ragdoll start and every refresh used to decode every face of every
// building within 10 m through the game's vertex function, then keep only
// the faces near the body. Buildings do not change, and the same few models
// are imported over and over, so the decoded model-space faces are kept here
// and only placed and filtered on later imports. Nothing native is touched in
// this file; the caller reads the game's data and builds the key.
#include "Ragdoll.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <unordered_map>
#include <vector>

namespace ragdoll {

// What identifies one model's collision data. Pointers and counts, plus a few
// raw bytes from the start of the face and vertex arrays, so a block that was
// freed and reused for different data at the same address is not mistaken for
// the old one.
struct CollisionModelKey {
    std::uintptr_t collision = 0, faces = 0, vertices = 0, boxes = 0, spheres = 0;
    std::uint16_t faceCount = 0, boxCount = 0, sphereCount = 0;
    std::uint64_t sample = 0;
    bool operator==(const CollisionModelKey& other) const {
        return collision == other.collision && faces == other.faces && vertices == other.vertices &&
               boxes == other.boxes && spheres == other.spheres && faceCount == other.faceCount &&
               boxCount == other.boxCount && sphereCount == other.sphereCount && sample == other.sample;
    }
};

// FNV-1a over the bytes given. Used for CollisionModelKey::sample.
inline std::uint64_t sampleBytes(std::uint64_t hash, const void* bytes, std::size_t size) {
    if (!hash) hash = 1469598103934665603ull;
    const auto* data = static_cast<const unsigned char*>(bytes);
    for (std::size_t i = 0; i < size; ++i) hash = (hash ^ data[i]) * 1099511628211ull;
    return hash;
}

struct CachedCollisionModel {
    std::vector<WorldTriangle> local;      // model space, degenerate faces already dropped
    btVector3 centre{0, 0, 0};             // of the model-space bounding box
    float radius = 0.f;                    // bounding sphere about centre
};

class CollisionModelCache {
public:
    explicit CollisionModelCache(std::size_t triangleBudget = 160000) : budget_(triangleBudget) {}

    const CachedCollisionModel* find(const CollisionModelKey& key, std::uint32_t tick) {
        const auto it = entries_.find(key.collision);
        if (it == entries_.end() || !(it->second.key == key)) { ++misses_; return nullptr; }
        it->second.lastUse = tick;
        ++hits_;
        return &it->second.model;
    }

    // Keeps `local` for this key, replacing any older data at the same
    // address, and drops the least recently used models while over budget.
    // The model just stored is never the one dropped.
    const CachedCollisionModel& store(const CollisionModelKey& key, std::vector<WorldTriangle> local, std::uint32_t tick) {
        auto it = entries_.find(key.collision);
        if (it != entries_.end()) { triangles_ -= it->second.model.local.size(); entries_.erase(it); }
        Entry entry;
        entry.key = key;
        entry.lastUse = tick;
        entry.model.local = std::move(local);
        if (!entry.model.local.empty()) {
            btVector3 low = entry.model.local.front().a, high = low;
            for (const auto& t : entry.model.local)
                for (const auto& p : {t.a, t.b, t.c}) { low.setMin(p); high.setMax(p); }
            entry.model.centre = (low + high) * .5f;
            entry.model.radius = (high - low).length() * .5f;
        }
        triangles_ += entry.model.local.size();
        auto& stored = entries_.emplace(key.collision, std::move(entry)).first->second;
        while (triangles_ > budget_ && entries_.size() > 1) {
            auto oldest = entries_.end();
            for (auto e = entries_.begin(); e != entries_.end(); ++e) {
                if (&e->second == &stored) continue;
                if (oldest == entries_.end() || static_cast<std::int32_t>(e->second.lastUse - oldest->second.lastUse) < 0) oldest = e;
            }
            if (oldest == entries_.end()) break;
            triangles_ -= oldest->second.model.local.size();
            entries_.erase(oldest);
        }
        return stored.model;
    }

    void clear() { entries_.clear(); triangles_ = 0; }
    std::size_t models() const { return entries_.size(); }
    std::size_t triangles() const { return triangles_; }
    std::size_t hits() const { return hits_; }
    std::size_t misses() const { return misses_; }

private:
    struct Entry {
        CollisionModelKey key;
        CachedCollisionModel model;
        std::uint32_t lastUse = 0;
    };
    std::unordered_map<std::uintptr_t, Entry> entries_;
    std::size_t budget_, triangles_ = 0, hits_ = 0, misses_ = 0;
};

// Places a cached model and appends the faces whose bounding box comes within
// `radius` of `centre`, the same test the import has always used. A model
// whose bounding sphere is out of reach is skipped whole. Returns false once
// `out` has reached `limit`.
inline bool appendNearbyTriangles(const CachedCollisionModel& model, const btTransform& placement, const btVector3& centre,
                                  float radius, std::vector<WorldTriangle>& out, std::size_t limit) {
    if (out.size() >= limit) return false;
    const float reach = radius + model.radius;
    if ((placement * model.centre - centre).length2() > reach * reach) return true;
    const float radius2 = radius * radius;
    for (const auto& t : model.local) {
        const btVector3 a = placement * t.a, b = placement * t.b, c = placement * t.c;
        btVector3 low = a, high = a;
        low.setMin(b); low.setMin(c); high.setMax(b); high.setMax(c);
        const btVector3 closest(std::clamp(centre.x(), low.x(), high.x()), std::clamp(centre.y(), low.y(), high.y()),
                                std::clamp(centre.z(), low.z(), high.z()));
        if ((closest - centre).length2() > radius2) continue;
        out.push_back({a, b, c});
        if (out.size() >= limit) return false;
    }
    return true;
}

}  // namespace ragdoll
