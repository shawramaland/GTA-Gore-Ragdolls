#pragma once
#include <btBulletDynamicsCommon.h>
#include <memory>

namespace ragdoll {
// Local axes of a classical game vehicle are X across, +Y toward the nose,
// +Z up. Use the measured bounds, including their offset from the pivot.
// Only passenger-car proportions warrant inventing a cabin.
inline bool carProportions(const btVector3& h) {
    return h.x() >= .68f && h.x() <= 1.14f && h.y() >= 1.50f && h.y() <= 2.96f &&
        h.z() >= .46f && h.z() <= .96f && h.z() < h.x()*1.08f &&
        h.y() > h.x()*1.70f && h.y() < h.x()*3.10f;
}

// Two joined convex volumes avoid separate contacts at every hood seam.
// The chamfered nose meets the legs first. Its low deck can take the hips,
// then the sloping glass guides the upper body over the narrower roof.
struct CarProfile {
    btConvexHullShape deck, cabin;
    btCompoundShape combined{false,2};
    explicit CarProfile(const btVector3& h) {
        auto span=[&](btConvexHullShape& hull,float x,float y,float z) {
            for(float side : {-1.f,1.f}) hull.addPoint({side*x*h.x(),y*h.y(),z*h.z()},false);
        };
        span(deck,.89f,-.95f,-.59f); span(deck,.89f,.93f,-.59f);
        span(deck,.94f,-.99f,-.25f); span(deck,.94f,.99f,-.28f);
        span(deck,.99f,-.91f,.12f);  span(deck,.99f,.90f,.015f);
        span(deck,.98f,.38f,.14f);   span(deck,.98f,-.62f,.16f);
        span(cabin,.94f,-.69f,.09f); span(cabin,.94f,.44f,.08f);
        span(cabin,.77f,-.40f,.97f); span(cabin,.78f,.115f,.97f);
        for(auto* hull : {&deck,&cabin}) {
            hull->setMargin(.012f);
            hull->recalcLocalAabb();
            combined.addChildShape(btTransform::getIdentity(),hull);
        }
    }
    CarProfile(const CarProfile&)=delete;
    CarProfile& operator=(const CarProfile&)=delete;
};
}
