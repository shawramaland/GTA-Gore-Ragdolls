#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <vector>
#include <LinearMath/btVector3.h>

namespace ragdoll {
// Native PC COL faces occupy eight bytes, with three 16-bit vertex indices.
// The caller validates the face range once before using this CPU-only helper.
inline std::size_t collisionVertexSpan(const std::byte* faces,std::size_t count) {
    if(!faces || !count || count>32768)return 0;
    std::uint16_t largest=0;
    for(std::size_t i=0;i<count;++i){std::uint16_t index[3];std::memcpy(index,faces+i*8,6);for(auto v:index)largest=std::max(largest,v);}
    return std::size_t(largest)+1;
}
class CollisionVertices {
    std::vector<btVector3> positions_;
    std::vector<unsigned char> states_;
public:
    void reset(std::size_t count) {
        count=std::min<std::size_t>(count,65536);
        positions_.resize(count);states_.assign(count,0);
    }
    template<class Read> const btVector3* get(std::size_t index,Read read) {
        if(index>=states_.size())return nullptr;
        auto& state=states_[index];
        if(!state){const std::optional<btVector3> point=read(index);state=2;
            if(point && std::isfinite(point->length2())){positions_[index]=*point;state=1;}}
        return state==1 ? &positions_[index] : nullptr;
    }
};
}
