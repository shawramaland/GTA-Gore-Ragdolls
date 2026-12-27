#pragma once
#include "Gore.h"
#include <optional>

namespace ragdoll {
struct WoundBoundary { int island=0; std::vector<std::uint16_t> vertices; bool modelOpening=false; };
// Only edges shared by a retained face and an omitted seam face qualify.
// Weld UV duplicates; skip open or ambiguous chains instead of guessing discs.
std::vector<WoundBoundary> woundBoundaries(const std::vector<btVector3>& positions,
    const std::vector<int>& islands,const std::vector<std::array<std::uint16_t,3>>& triangles);
std::optional<float> rayCapsule(const btVector3& from,const btVector3& to,
    const btVector3& a,const btVector3& b,float radius);
struct CorpseRayHit { Part part=Chest; float fraction=1; btVector3 point{0,0,0},normal{0,0,1}; };
std::optional<CorpseRayHit> rayCorpse(const Pose& pose,const BodyCalibration& calibration,
    const btVector3& from,const btVector3& to,float maximum=1.f,CutMask visibleCuts=0);
}
