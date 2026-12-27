#include "WoundAtlas.h"
#include "WoundAtlasData.inl"
namespace ragdoll {
std::array<unsigned char,4> woundAtlasPixel(unsigned x,unsigned y) {
    const auto index=((y%WoundAtlasSize)*WoundAtlasSize+(x%WoundAtlasSize))*3;
    return {woundAtlasRGB[index],woundAtlasRGB[index+1],woundAtlasRGB[index+2],255};
}
}
