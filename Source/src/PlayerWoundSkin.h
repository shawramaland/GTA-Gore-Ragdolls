#pragma once
#include "SkinPose.h"
#include <vector>

namespace ragdoll {
// The pose solver combines several animation nodes into one physical part.
// Clothes use all of those nodes (v0.81: also those of NPCs). Preserve the original skinning
// of the three model vertices under each decal sample, with no RW pointers.
struct WoundInfluence {
    int bone=-1,tag=-1;
    float weight=0;
    btVector3 position{0,0,0},normal{0,0,0};
};
using WoundSkinVertex=std::array<WoundInfluence,4>;
struct WoundPalette {
    int count=0;
    SkinMatrices world;
    SkinValidity valid{};
    std::array<int,MaxSkinBones> tags{};
};
struct WoundSampleRef {
    std::array<std::uint16_t,3> index{};
    btVector3 blend{1,0,0};
};
struct WoundLocation {
    btVector3 position{0,0,0},normal{0,0,0};
};
class PlayerWoundSkin {
    std::vector<WoundSkinVertex> vertices_;
    std::vector<WoundLocation> posed_,next_;
    bool valid_=false;
    unsigned revision_=0;
public:
    WoundSampleRef centre;
    std::vector<WoundSampleRef> stains,details;
    bool bind(const std::vector<WoundSkinVertex>& mesh);
    std::size_t size() const {return vertices_.size();}
    bool active() const {return !vertices_.empty();}
    bool update(const WoundPalette& palette);
    bool locate(const WoundSampleRef& ref,WoundLocation& result) const;
    unsigned revision() const {return revision_;}
};
}
