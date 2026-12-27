#pragma once
#include <BulletCollision/CollisionDispatch/btDefaultCollisionConfiguration.h>

namespace ragdoll {
inline btDefaultCollisionConstructionInfo ragdollCollisionAllocation() {
    btDefaultCollisionConstructionInfo info;
    // This world contains eleven body parts, three vehicle proxies and two
    // static objects. Bullet's 4096-entry defaults target much larger worlds.
    // Keep its default dynamic overflow fallback: these are initial reserves,
    // not contact limits, and do not change solver iterations or collision.
    info.m_defaultMaxPersistentManifoldPoolSize=256;
    info.m_defaultMaxCollisionAlgorithmPoolSize=256;
    return info;
}
}
