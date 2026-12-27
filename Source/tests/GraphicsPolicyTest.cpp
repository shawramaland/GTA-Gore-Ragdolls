#include "GraphicsPolicy.h"
#include <iostream>
using namespace ragdoll;
int main() {
    constexpr auto iii=graphicsPolicy(true,1,true,true,true,true);
    static_assert(iii.enabled && !iii.sharedTextures && !iii.particleHooks && iii.lazyScene && iii.privateBlood);
    constexpr auto native=graphicsPolicy(false,1,true,true,true,true);
    static_assert(native.enabled && native.sharedTextures && native.particleHooks && !native.lazyScene && !native.privateBlood);
    constexpr auto basic=graphicsPolicy(true,2,true,true,true,true);
    static_assert(!basic.enabled && !basic.sharedTextures && !basic.particleHooks);
    constexpr auto old=graphicsPolicy(true,0,true,true,true,true);
    static_assert(old.enabled && old.sharedTextures && old.particleHooks);
    for(unsigned mask=0;mask<16;++mask) {
        const bool on=mask&1,blood=mask&2,tx=mask&4,particles=mask&8;
        for(unsigned mode:{0u,1u,2u}) {
            auto p=graphicsPolicy(true,mode,on,blood,tx,particles);
            if(p.sharedTextures!=(mode==0 && on && blood && tx))return 1;
            if(p.particleHooks!=(mode==0 && on && blood && particles))return 2;
            if(p.enabled!=(mode!=2 && on))return 3;
            if(p.privateBlood!=(mode==1 && on && blood && tx))return 5;
            if(graphicsPolicy(false,mode,on,blood,tx,particles).privateBlood)return 6;
        }
    }
    for(unsigned mask=0;mask<32;++mask) {
        const bool enabled=mask&1,active=mask&2,tried=mask&4,blood=mask&8,cut=mask&16;
        const bool wanted=enabled && !active && !tried && (blood || cut);
        if(needScenePass(enabled,active,tried,blood,cut)!=wanted)return 4;
    }
    std::cout<<"GTA III default, diagnostic, legacy and Vice City policies passed\n";
}
