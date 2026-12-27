// Classic III 1.0 English. Read-only identities from Plugin-SDK's
// game_III/CShadows.cpp (gpBloodPoolTex) and CParticle.cpp (gpBlood*).
// The regular input tick prepares the art. The renderer only compares keys.
struct StockBloodSlotIII {
    const char* label;
    std::uintptr_t texture,particleRaster;
};
constexpr std::array<StockBloodSlotIII,ragdoll::stockBloodCount> stockBloodSlotsIII{{
    {"pool",0x9415F8,0},
    {"spray",0x648F4C,0x648F50},
    {"drop",0x649048,0x64904C}
}};
struct PrivateBloodCacheIII {
    ragdoll::PrivateBloodBindings bindings;
    std::array<void*,ragdoll::stockBloodCount> textures{};
    std::array<bool,ragdoll::stockBloodCount> attempted{};
    std::array<unsigned,ragdoll::stockBloodCount> reported{};
    std::uint32_t checked=0;
    bool scanned=false;
} privateBloodIII;
using SetBloodStateIII=int (__cdecl*)(unsigned,void*);
SetBloodStateIII originalBloodStateIII=nullptr;
DWORD bloodThreadIII=0;
int __cdecl setBloodStateIII(unsigned state,void* value) {
    if(state!=1 || !value || GetCurrentThreadId()!=bloodThreadIII || !goreGraphicsAPIEnabled || !runtimeLifecycle.accepting())
        return originalBloodStateIII(state,value);
    // The trampoline must be called directly, including for a failed bind.
    return privateBloodIII.bindings.bind(state,value,originalBloodStateIII);
}

void installPrivateBloodIII() {
    void* trampoline=nullptr;
    if(imageCode(bulletStateSet,5) && imageCode(bulletStateGet,5) &&
       MH_CreateHook(address<void>(bulletStateSet),reinterpret_cast<void*>(&setBloodStateIII),&trampoline)==MH_OK) {
        originalBloodStateIII=reinterpret_cast<SetBloodStateIII>(trampoline);
        bloodThreadIII=GetCurrentThreadId();
        if(enableHook(address<void>(bulletStateSet))==MH_OK) {
            log("GTA III blood: draw-time lookup enabled. Waiting for game blood textures.\r\n");
            return;
        }
        MH_RemoveHook(address<void>(bulletStateSet));
        originalBloodStateIII=nullptr;
    }
    log("GTA III blood: draw-time lookup unavailable. Keeping stock art and private decals.\r\n");
}

void* stockBloodRasterIII(unsigned i) {
    const auto& slot=stockBloodSlotsIII[i];
    if(!accessible(address<void>(slot.texture),sizeof(void*)))return nullptr;
    const auto* texture=*address<const std::byte*>(slot.texture);
    if(!accessible(texture,0x30))return nullptr;
    const auto name=reinterpret_cast<const char*>(texture+0x10);
    if(!ragdoll::stockBloodName(static_cast<ragdoll::StockBlood>(i),name))return nullptr;
    void* raster=nullptr;
    std::memcpy(&raster,texture,sizeof(raster));
    if(!accessible(raster,28))return nullptr;
    if(slot.particleRaster) {
        if(!accessible(address<void>(slot.particleRaster),sizeof(void*)))return nullptr;
        const auto cached=*address<void*>(slot.particleRaster);
        if(cached && cached!=raster)return nullptr;
    }
    return raster;
}

void reportBloodBindingsIII() {
    auto& cache=privateBloodIII;
    for(unsigned i=0;i<stockBloodSlotsIII.size();++i) {
        const auto& entry=cache.bindings.entries[i];
        const unsigned status=entry.failed ? 2u : entry.used ? 1u : 0u;
        if(!status || cache.reported[i]==status)continue;
        char message[136];
        std::snprintf(message,sizeof(message),"GTA III blood: %s %s.\r\n",stockBloodSlotsIII[i].label,
            entry.failed ? "private art unavailable, keeping stock art" : "private art bound");
        log(message);
        cache.reported[i]=status;
    }
}

void updatePrivateBloodIII(std::uint32_t now) {
    if(!originalBloodStateIII || GetCurrentThreadId()!=bloodThreadIII || !goreRwLive())return;
    auto& cache=privateBloodIII;
    reportBloodBindingsIII();
    if(!cache.scanned || now-cache.checked>=1000u) {
        const bool first=!cache.scanned;
        cache.scanned=true;
        cache.checked=now;
        unsigned mask=0;
        bool changed=false;
        for(unsigned i=0;i<stockBloodSlotsIII.size();++i) {
            auto& entry=cache.bindings.entries[i];
            const auto source=stockBloodRasterIII(i);
            if(source!=entry.source) {
                changed=true;
                entry.source=source;
                entry.used=false;
                cache.reported[i]=0;
            }
            if(!source || entry.failed)continue;
            if(!cache.attempted[i]) {
                cache.attempted[i]=true;
                const auto kind=static_cast<ragdoll::StockBlood>(i);
                auto* texture=createBloodTexture<ragdoll::stockBloodSize>([kind](unsigned char* pixels,unsigned stride){
                    return ragdoll::fillStockBlood(kind,pixels,stride,goreSettings.liquidBlood,goreSettings.growingPools);
                });
                cache.textures[i]=texture;
                if(accessible(texture,sizeof(void*)))std::memcpy(&entry.replacement,texture,sizeof(void*));
                if(!entry.replacement)entry.failed=true;
            }
            if(entry.replacement)mask|=1u<<i;
        }
        if(first || changed) {
            char info[142];
            std::snprintf(info,sizeof(info),"GTA III blood art ready: pool %u, spray %u, drop %u. Unmatched effects keep stock art.\r\n",
                mask&1u,(mask>>1)&1u,(mask>>2)&1u);
            log(info);
        }
    }
    // Only use untinted mod droplets once a native draw actually used the art.
    const auto& small=cache.bindings.entries[static_cast<unsigned>(ragdoll::StockBlood::Drop)];
    nativeSmallBloodArtReady=small.source && small.used && !small.failed;
}

void releasePrivateBloodIII() {
    if(!originalBloodStateIII)return;
    nativeSmallBloodArtReady=false;
    reportBloodBindingsIII();
    auto& cache=privateBloodIII;
    const bool live=goreRwLive();
    // The lifecycle has stopped substitutions. Unbind only our own raster
    // before releasing the private textures. No stock object is destroyed.
    if(live && cache.scanned) {
        void* current=nullptr;
        if(address<int __cdecl(unsigned,void*)>(bulletStateGet)(1,&current) && cache.bindings.owns(current))
            originalBloodStateIII(1,nullptr);
    }
    cache.bindings={};
    if(live)for(void* texture:cache.textures)if(texture)address<int __cdecl(void*)>(woundTextureDestroy)(texture);
    cache={};
}
