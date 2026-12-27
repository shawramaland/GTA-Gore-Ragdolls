#pragma once
#include "BloodArt.h"
#include <array>
#include <cstring>

namespace ragdoll {
// All three keys are borrowed for comparison only. Never attach or transfer
// the private raster to a game texture, texture dictionary, or particle.
enum class StockBlood : unsigned { Pool, Spray, Drop, Count };
constexpr unsigned stockBloodCount=static_cast<unsigned>(StockBlood::Count);
inline bool stockBloodName(StockBlood slot,const char* name) {
    if(!name)return false;
    auto equals=[name](const char* expected) {
        for(unsigned i=0;i<32;++i) {
            const char c=name[i];
            const char folded=c>='A' && c<='Z' ? char(c-'A'+'a') : c;
            if(folded!=expected[i])return false;
            if(!folded)return true;
        }
        return false;
    };
    if(slot==StockBlood::Pool)return equals("bloodpool_64") || equals("bloodpool");
    return (slot==StockBlood::Spray || slot==StockBlood::Drop) && (equals("blood") || equals("bloodsplat2"));
}
constexpr unsigned stockBloodSize=64;
inline bool fillStockBlood(StockBlood slot,unsigned char* pixels,unsigned stride,bool liquid,bool growing) {
    if(!pixels || stride<stockBloodSize*4 || stride>stockBloodSize*4+4096 || slot>=StockBlood::Count)return false;
    const auto art=slot==StockBlood::Pool ? BloodArt::Pool :
                   slot==StockBlood::Spray ? BloodArt::Splatter : BloodArt::Droplet;
    for(unsigned y=0;y<stockBloodSize;++y)for(unsigned x=0;x<stockBloodSize;++x) {
        auto c=stockBloodPixel(art,x,y,stockBloodSize,stockBloodSize,liquid,growing);
        if(!liquid && growing && slot==StockBlood::Pool)c[3]=static_cast<unsigned char>((c[3]*2u+1u)/3u);
        std::memcpy(pixels+y*stride+x*4,c.data(),4);
    }
    return true;
}
struct PrivateBloodBindings {
    struct Entry {
        void* source=nullptr;
        void* replacement=nullptr;
        bool used=false, failed=false;
    };
    std::array<Entry,stockBloodCount> entries{};
    bool owns(void* raster) const {
        for(const auto& e:entries)if(raster && raster==e.replacement)return true;
        return false;
    }
    // RenderWare state 1 selects a raster. All other states, including
    // pointer-sized integers, pass through without interpretation.
    template<class Set>
    int bind(unsigned state,void* value,Set set) {
        if(state==1 && value)for(auto& e:entries) {
            if(value!=e.source || !e.replacement || e.failed || value==e.replacement)continue;
            const int ok=set(state,e.replacement);
            if(ok){e.used=true;return ok;}
            e.failed=true; // Never keep retrying a rejected replacement mid-frame.
            break;
        }
        return set(state,value);
    }
};
}
