#pragma once
#include <array>
#include <algorithm>
#include <cstdint>
#include <cmath>

namespace ragdoll {
struct DeathCaptureKey {
    std::uintptr_t actor=0,clump=0;
    int handle=-1;
    bool operator==(const DeathCaptureKey& other)const {
        return actor==other.actor && clump==other.clump && handle==other.handle;
    }
};
// Rendering proves the actor is visible without imposing the old 20/28 m
// or player-relative height gates. Offscreen damage queues stay bounded.
inline bool deathCaptureInRange(bool rendered,float distanceSquared) {
    return std::isfinite(distanceSquared) && distanceSquared>=0 &&
        (rendered || distanceSquared<120.f*120.f);
}
template<std::size_t Capacity>
class DeathCaptureHistory {
public:
    bool contains(const DeathCaptureKey& key)const {
        return std::find(entries_.begin(),entries_.begin()+size_,key)!=entries_.begin()+size_;
    }
    bool remember(const DeathCaptureKey& key) {
        if(!key.actor || !key.clump || key.handle<0)return false;
        if(contains(key))return true;
        if(size_==Capacity)return false;
        entries_[size_++]=key;return true;
    }
    template<class StillDead>void prune(StillDead stillDead) {
        std::size_t kept=0;
        for(std::size_t i=0;i<size_;++i)if(stillDead(entries_[i]))entries_[kept++]=entries_[i];
        size_=kept;
    }
    void clear(){size_=0;}
private:
    std::array<DeathCaptureKey,Capacity> entries_{};
    std::size_t size_=0;
};
}
