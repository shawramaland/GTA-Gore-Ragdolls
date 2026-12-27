#include "RwGeometry.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace ragdoll {
unsigned cpuSurfaceFormat(unsigned sourceFlags, unsigned uvCount) {
    uvCount=std::min(uvCount,8u);
    auto format=sourceFlags & 0x7Au; // positions, prelight, normals, lighting, material colour
    if(uvCount==1)format|=4u;
    else if(uvCount>1)format|=128u;
    return format|(uvCount<<16);
}

std::optional<RwGeometryInfo> decodeRwGeometry(std::uint32_t address,const RwReader& read,std::string& reason,bool fresh) {
    std::array<std::uint32_t,7> prefix{};
    if (!read(address,prefix.data(),sizeof(prefix))) { reason="unreadable geometry header"; return {}; }
    if ((prefix[0]&255u)!=8u) { reason="object is not an RW geometry"; return {}; }
    RwGeometryInfo base;
    base.flags=prefix[2]; base.triangles=static_cast<int>(prefix[4]); base.vertices=static_cast<int>(prefix[5]);
    if (base.triangles<1 || base.triangles>40000 || base.vertices<3 || base.vertices>20000 || prefix[6]!=1) {
        reason="unsupported vertex/triangle/morph counts"; return {};
    }
    // Some pipelines mark instanced geometry while retaining CPU arrays.
    // Accessibility and the owning morph target decide whether it is usable.
    const auto word=[&](std::uint32_t location,std::uint32_t& value) {return read(location,&value,4);};
    // Eight UV slots are used by later RW. Older builds have two slots and
    // may omit numTexCoordSets and/or the legacy surface-properties block.
    for (unsigned materialOffset:{0x20u,0x1Cu}) {
        auto candidate=base; candidate.materialOffset=materialOffset;
        std::uint32_t uvCount=0,materials=0,capacity=0;
        if (materialOffset==0x20u) {
            if (!word(address+0x1C,uvCount) || uvCount>8) continue;
        } else {
            uvCount=(base.flags>>16)&255u;
            if (!uvCount) uvCount=(base.flags&128u) ? 2u : (base.flags&4u) ? 1u : 0u;
        }
        if (uvCount>8 || !word(address+materialOffset,candidate.materialTable) ||
            !word(address+materialOffset+4,materials) || !word(address+materialOffset+8,capacity) ||
            (!fresh && materials<1) || materials>64 || capacity<materials || capacity>4096 ||
            (materials && !read(candidate.materialTable,nullptr,materials*4))) continue;
        candidate.materials=materials; candidate.uvCount=uvCount;
        if (!word(address+materialOffset+12,candidate.triangleData) ||
            !word(address+materialOffset+16,candidate.colors) ||
            !read(candidate.triangleData,nullptr,base.triangles*8u) ||
            ((base.flags&8u) && !read(candidate.colors,nullptr,base.vertices*4u))) continue;
        bool valid=true;
        for (unsigned i=0;i<materials && valid;++i) {
            std::uint32_t material=0;
            valid=word(candidate.materialTable+i*4,material) && read(material,nullptr,8);
        }
        for (int i=0;!fresh && i<std::min(8,base.triangles) && valid;++i) {
            std::array<std::uint16_t,4> triangle{};
            valid=read(candidate.triangleData+i*8,triangle.data(),8) && triangle[0]<base.vertices &&
                triangle[1]<base.vertices && triangle[2]<base.vertices && triangle[3]<materials;
        }
        if (!valid) continue;
        const auto uvStart=address+materialOffset+20;
        for (unsigned slots:{8u,2u}) for (unsigned surfaceBytes:{12u,0u}) {
            if (uvCount>slots) continue;
            auto result=candidate; result.uvSlots=slots;
            result.morphOffset=materialOffset+20+slots*4+surfaceBytes+8;
            if (!word(address+result.morphOffset,result.morph)) continue;
            std::array<std::uint32_t,7> morph{};
            if (!read(result.morph,morph.data(),sizeof(morph)) || morph[0]!=address) continue;
            result.positions=morph[5]; result.normals=morph[6];
            if (!read(result.positions,nullptr,base.vertices*12u) ||
                ((base.flags&16u) && !read(result.normals,nullptr,base.vertices*12u))) continue;
            valid=true;
            for (unsigned i=0;i<uvCount && valid;++i)
                valid=word(uvStart+i*4,result.uv[i]) && read(result.uv[i],nullptr,base.vertices*8u);
            if (!valid) continue;
            reason.clear(); return result;
        }
    }
    reason="no validated geometry layout (material table / morph owner / vertex arrays)";
    return {};
}
}
