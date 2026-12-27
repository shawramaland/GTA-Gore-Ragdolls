#pragma once

// Shared between the physical body (Ragdoll.cpp) and its behaviour layer
// (Euphoria.cpp). Not part of the public interface.
#include "Ragdoll.h"

#include <algorithm>
#include <cmath>

namespace ragdoll {
namespace detail {

struct BodySpec {
    Part parent;
    float mass, radius, length;
    float swing, sideSwing, twist;
};

inline constexpr std::array<BodySpec, PartCount> specs{{
    {Hips,          15,  .145f, .29f, 0,     0,     0},
    {Hips,          23,  .155f, .43f, .37f,  .30f,  .30f},
    {Chest,          5,  .108f, .23f, .55f,  .42f,  .48f},
    {Chest,        2.7f, .071f, .30f, 1.28f, .92f,  .66f},
    {LeftUpperArm, 1.9f, .062f, .30f, 0,     0,     0},
    {Chest,        2.7f, .071f, .30f, 1.28f, .92f,  .66f},
    {RightUpperArm,1.9f, .062f, .30f, 0,     0,     0},
    {Hips,         7.2f, .098f, .42f, .83f,  .56f,  .34f},
    {LeftThigh,    4.4f, .077f, .45f, 0,     0,     0},
    {Hips,         7.2f, .098f, .42f, .83f,  .56f,  .34f},
    {RightThigh,   4.4f, .077f, .45f, 0,     0,     0}
}};

inline constexpr float fixedStep = 1.f / 120.f;
inline constexpr float gravity = 9.81f;
inline constexpr short groundGroup = 1;
inline constexpr short bodyGroup = 2;
inline constexpr short vehicleGroup = 4;
inline const btVector3 up(0, 0, 1);

inline btVector3 unitOr(const btVector3& vector, const btVector3& fallback) {
    const auto squared = vector.length2();
    return squared > 1e-5f && squared < 1e8f ? vector / btSqrt(squared) : fallback;
}

inline btVector3 capped(const btVector3& vector, float maximum) {
    return vector.length2() > maximum * maximum ? vector.normalized() * maximum : vector;
}

}  // namespace detail
}  // namespace ragdoll
