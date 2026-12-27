#pragma once
#include "Ragdoll.h"

namespace ragdoll::fixture {

// Shared upright test pedestrian in metres, with the feet just above z=0.
inline Pose standing() {
    constexpr float xyz[PartCount][3]{
        {0,0,1}, {0,0,1.35f}, {0,0,1.67f},
        {-.21f,0,1.49f}, {-.25f,0,1.23f}, {.21f,0,1.49f}, {.25f,0,1.23f},
        {-.1f,0,.94f}, {-.1f,0,.52f}, {.1f,0,.94f}, {.1f,0,.52f}
    };
    Pose pose;
    for (unsigned i=0; i<PartCount; ++i)
        pose[i]=btTransform(btQuaternion::getIdentity(), {xyz[i][0],xyz[i][1],xyz[i][2]});
    return pose;
}
inline Pose standingAtHeight(float height = 0.f) {
    Pose pose = standing();
    for (auto& part : pose) part.getOrigin()[2] += height;
    return pose;
}

inline const PoseTips tips{{-.25f,0,.99f},{.25f,0,.99f},{-.1f,0,.12f},{.1f,0,.12f}};

} // namespace ragdoll::fixture
