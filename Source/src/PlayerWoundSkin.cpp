#include "PlayerWoundSkin.h"
#include <cmath>

namespace ragdoll {
bool PlayerWoundSkin::bind(const std::vector<WoundSkinVertex>& mesh) {
    if(mesh.empty() || mesh.size()>65535 || active())return false;
    std::vector<int> remap(mesh.size(),-1);
    std::vector<WoundSkinVertex> sources;
    auto registerRef=[&](const WoundSampleRef& ref) {
        float sum=0;
        for(unsigned j=0;j<3;++j) {
            const auto i=ref.index[j];
            const auto w=ref.blend[j];
            if(i>=mesh.size() || !std::isfinite(w) || w<0.f)return false;
            sum+=w;
            if(remap[i]>=0)continue;
            float total=0;
            for(const auto& a:mesh[i]) {
                if(!std::isfinite(a.weight) || a.weight<0)return false;
                if(!a.weight)continue;
                if(a.bone<0 || a.bone>=MaxSkinBones || !std::isfinite(a.position.length2()) ||
                   !std::isfinite(a.normal.length2()))return false;
                total+=a.weight;
            }
            if(std::abs(total-1.f)>.001f)return false;
            remap[i]=int(sources.size());
            sources.push_back(mesh[i]);
        }
        return std::abs(sum-1.f)<.001f;
    };
    if(!registerRef(centre))return false;
    for(const auto& ref:stains)if(!registerRef(ref))return false;
    for(const auto& ref:details)if(!registerRef(ref))return false;
    auto compact=[&](WoundSampleRef& ref) {
        for(auto& i:ref.index)i=static_cast<std::uint16_t>(remap[i]);
    };
    compact(centre);
    for(auto& ref:stains)compact(ref);
    for(auto& ref:details)compact(ref);
    vertices_=std::move(sources);
    posed_.resize(vertices_.size());
    return true;
}
bool PlayerWoundSkin::update(const WoundPalette& palette) {
    bool changed=!valid_;
    valid_=false;next_.resize(vertices_.size());
    if(!active() || palette.count<=0 || palette.count>MaxSkinBones)return false;
    for(std::size_t i=0;i<vertices_.size();++i) {
        WoundLocation value;
        for(const auto& a:vertices_[i])if(a.weight>0) {
            if(a.bone>=palette.count || !palette.valid[a.bone] || palette.tags[a.bone]!=a.tag)return false;
            const auto& bone=palette.world[a.bone];
            value.position+=(bone*a.position)*a.weight;
            value.normal+=(bone.getBasis()*a.normal)*a.weight;
        }
        if(!std::isfinite(value.position.length2()) || !std::isfinite(value.normal.length2()))return false;
        // v0.81: a body at rest still trembles by hundredths of a millimetre.
        // Compared with what was last drawn, so it can never creep away.
        changed=changed || (value.position-posed_[i].position).length2()>.0002f*.0002f || (value.normal-posed_[i].normal).length2()>.002f*.002f;
        next_[i]=value;
    }
    if(changed){++revision_;posed_.swap(next_);}
    valid_=true;
    return true;
}
bool PlayerWoundSkin::locate(const WoundSampleRef& ref,WoundLocation& result) const {
    if(!valid_)return false;
    WoundLocation p;
    for(unsigned i=0;i<3;++i) {
        if(ref.index[i]>=posed_.size())return false;
        const auto& v=posed_[ref.index[i]];
        p.position+=v.position*ref.blend[i];
        p.normal+=v.normal*ref.blend[i];
    }
    if(!std::isfinite(p.position.length2()) || !std::isfinite(p.normal.length2()))return false;
    if(p.normal.length2()<1e-6f) {
        // Opposite normals of a folded crease cancel out. One such sample used
        // to blank the whole wound; take its strongest corner instead.
        const auto& b=ref.blend;const unsigned i=b.x()>=b.y() && b.x()>=b.z() ? 0u : b.y()>=b.z() ? 1u : 2u;
        p.normal=posed_[ref.index[i]].normal;
        if(p.normal.length2()<1e-6f)p.normal=btVector3(0,0,1);
    }
    p.normal.normalize();
    result=p;
    return true;
}
}
