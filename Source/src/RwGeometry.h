#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>

namespace ragdoll {

// CPU surfaces use the default atomic pipeline. Derive its texture flags from
// the validated UV arrays instead of inheriting a custom skin pipeline's flags.
unsigned cpuSurfaceFormat(unsigned sourceFlags, unsigned uvCount);
// RW pointers are always 32-bit. A null destination requests a bounds probe.
using RwReader=std::function<bool(std::uint32_t,void*,std::size_t)>;
struct RwGeometryInfo {
    unsigned flags=0;
    int triangles=0,vertices=0,materials=0,uvCount=0;
    std::uint32_t materialTable=0,triangleData=0,colors=0,morph=0,positions=0,normals=0;
    std::array<std::uint32_t,8> uv{};
    unsigned materialOffset=0,morphOffset=0,uvSlots=0;
};
// Legacy RW builds differ from the later SDK headers. Resolve the header
// against the morph target's owning-geometry pointer and validate its arrays.
std::optional<RwGeometryInfo> decodeRwGeometry(std::uint32_t geometry,const RwReader& read,std::string& reason,bool fresh=false);
}
