#pragma once
#include "Ragdoll.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>

namespace ragdoll {
// v0.83: where the gun in somebody's hand really pointed the last time he was
// drawn in a pose of this plugin. In both games the barrel lies along the X
// axis of the hand bone, and weapon.dat gives the muzzle in the same space.
class DrawnGuns {
    struct Entry { const void* ped = nullptr; int handle = -1; std::uint32_t at = 0; btTransform hand; };
    std::array<Entry, 64> entries_{};
public:
    void remember(const void* ped, int handle, const btTransform& hand, std::uint32_t now) {
        Entry* slot = &entries_[0];
        for (auto& e : entries_) {
            if (e.ped == ped) { slot = &e; break; }
            if (now - e.at > now - slot->at) slot = &e;
        }
        *slot = {ped, handle, now, hand};
    }
    std::optional<btTransform> find(const void* ped, int handle, std::uint32_t now) const {
        for (const auto& e : entries_) if (ped && e.ped == ped && e.handle == handle && now - e.at <= 90u) return e.hand;
        return std::nullopt;
    }
    void clear() { entries_ = {}; }
};

// One pull of the trigger. The game still decides that he shoots and how much
// the shots scatter; only the direction follows the barrel.
struct GunLine {
    bool ready = false, turned = false, decided = false;
    btVector3 muzzle{0, 0, 0}, barrel{1, 0, 0};
    btQuaternion turn = btQuaternion::getIdentity();
    float degrees = 0;

    static std::optional<GunLine> from(const btTransform& hand, const btVector3& fireOffset) {
        GunLine g;
        const auto axis = hand.getBasis() * btVector3(1, 0, 0);
        if (!(axis.length2() > .8f && axis.length2() < 1.25f)) return std::nullopt;
        const bool sane = fireOffset.x() > -.2f && fireOffset.x() < 1.8f && fireOffset.length2() < 1.9f * 1.9f;
        g.barrel = axis.normalized();
        g.muzzle = hand * (sane ? fireOffset : btVector3(.3f, 0, .05f));
        if (!(g.muzzle.length2() < 1e9f)) return std::nullopt;
        g.ready = true;
        return g;
    }
    // Every ray of the shot. A gun that is on target keeps the game's own aim:
    // a hand is never exactly level, and that must not cost him his accuracy.
    bool steer(const btVector3& origin, btVector3& target) {
        if (!ready || (origin - muzzle).length2() > .05f * .05f) return false;
        const auto line = target - origin;
        const float reach = line.length();
        if (!(reach > .5f && reach < 1000.f)) return false;
        const auto wanted = line / reach;
        if (!decided) {
            decided = true;
            const float level = std::clamp(float(wanted.dot(barrel)), -1.f, 1.f);
            degrees = std::acos(level) * 57.29578f;
            turned = degrees > 14.f;
            if (turned) {
                if (level < -.9995f) {
                    const auto side = std::abs(wanted.z()) < .9f ? btVector3(0, 0, 1) : btVector3(1, 0, 0);
                    turn = btQuaternion(wanted.cross(side).normalized(), SIMD_PI);
                } else turn = shortestArcQuat(wanted, barrel);
            }
        }
        if (!turned) return false;
        target = origin + quatRotate(turn, wanted) * reach;
        return true;
    }
};
}
