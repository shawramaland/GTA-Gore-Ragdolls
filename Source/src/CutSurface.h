#pragma once
#include "CorpseHits.h"
#include <string>

namespace ragdoll {
using PartWeights=std::array<float,PartCount>;
struct SurfaceFace {
    std::array<std::uint16_t,3> vertices{};
    // Edges i -> (i+1)%3. Existing cut edges survive subsequent cuts.
    std::array<bool,3> seam{};
};
struct SurfacePoint {
    std::array<std::uint16_t,3> source{};
    btVector3 blend{1,0,0};
    int island=0;
};
struct SurfaceTriangle { SurfaceFace face; unsigned sourceFace=0; };
struct CutSurface {
    std::vector<SurfacePoint> points;
    std::vector<SurfaceTriangle> triangles;
    std::vector<WoundBoundary> boundaries;
    std::vector<WoundBoundary> modelOpenings;
};
struct SurfaceRims { std::vector<WoundBoundary> cuts,openings; };
SurfaceRims reconstructSurfaceRims(const CutSurface& surface,const std::vector<btVector3>& positions);
struct SurfaceComponent {
    int island=0;
    std::vector<std::uint16_t> sourceVertices;
    // Local vertex indices; sourceFace is the index in CutSurface::triangles.
    std::vector<SurfaceTriangle> triangles;
};
std::optional<std::vector<SurfaceComponent>> compactCutSurface(const CutSurface& surface);
bool validSurfaceDeformation(const std::vector<btVector3>& reference,
    const std::vector<btVector3>& deformed,const std::vector<SurfaceFace>& faces,
    std::string& reason);
// Split triangles where component weights meet. Every retained polygon has
// its own seam vertices; no triangle bridges two detached components.
std::optional<CutSurface> cutSurface(const std::vector<btVector3>& positions,
    const std::vector<PartWeights>& weights,const std::vector<SurfaceFace>& faces,
    CutMask cuts,std::string& reason);
struct SurfaceAnchor { Part part=Hips;float weight=0;btVector3 position{0,0,0},normal{0,0,1}; };
struct SurfaceBinding { std::array<SurfaceAnchor,4> anchors{}; };
// Bind the displayed point, after clipping, to the surviving component.
// This preserves its position at the instant a blended joint is severed.
std::optional<SurfaceBinding> bindSurfacePoint(const btVector3& position,const btVector3& normal,
    const PartWeights& weights,const Pose& pose,int island,CutMask cuts);
btVector3 surfacePosition(const SurfaceBinding& binding,const Pose& pose);
// v0.84. A body whose head is a mesh of its own ends in a closed neck inside
// that head. Hands the top of the neck over to the head, so that a cut opens
// both. Returns how many vertices changed, 0 when the body has a head already.
unsigned handNeckToHead(std::vector<SurfaceBinding>& vertices,std::vector<btVector3>& positions,
    std::vector<PartWeights>& weights,const Pose& pose);
btVector3 surfaceNormal(const SurfaceBinding& binding,const Pose& pose);
PartWeights surfaceWeights(const SurfaceBinding& binding);
// Interpolate the original per-part skin coordinates, then remove influences
// on the other side of a cut. Preserve the displayed seam with a local delta;
// never bind every influence to the same already-skinned world point.
std::optional<SurfaceBinding> interpolateSurfaceBinding(
    const std::array<SurfaceBinding,3>& source,const btVector3& blend,
    const Pose& pose,int island,CutMask cuts);
}
