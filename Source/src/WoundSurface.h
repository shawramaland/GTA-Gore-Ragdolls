#pragma once
#include "Gore.h"
#include <optional>

namespace ragdoll {
enum class WoundLayer { Rim,Fat,Muscle,Bed,BoneWall,Cortex,Marrow };
struct WoundSample {
    WoundLayer layer=WoundLayer::Rim;
    unsigned edge=0;
    float along=0,radial=1,depth=0,angle=0;
    std::array<unsigned char,4> color{0,0,0,255};
    float u=0,v=0;
    std::array<unsigned char,4> tint{255,255,255,255};
};
struct WoundPlan {
    unsigned boundaryCount=0;
    Part root=Head;
    std::vector<WoundSample> samples;
    std::vector<std::array<std::uint16_t,3>> triangles;
};
WoundPlan planWound(unsigned boundaryCount,Part root,std::uint32_t variation=0);
bool placeWound(const WoundPlan& plan,const std::vector<btVector3>& boundary,btVector3 normal,std::vector<btVector3>& vertices);
struct WoundSite {
    Part root=Head;
    btVector3 body{0,0,0},limb{0,0,0},bodyNormal{0,0,1},limbNormal{0,0,-1};
    float limbLength=0;
};
// Existing model openings qualify only near, and across, a severed joint.
// This prevents filling eyes, mouths, cuffs or unrelated clothing holes.
std::optional<Part> matchWoundBoundary(const std::vector<btVector3>& boundary,
    int island,bool modelOpening,const std::vector<WoundSite>& sites);
// Assign a seam vertex to one component and remove weights from the other
// components. This keeps its visible surface instead of deleting the vertex.
int splitGoreWeights(const std::array<std::uint8_t,4>& indices,std::array<float,4>& weights,
    const Part* parts,int bones,CutMask cuts);
}
