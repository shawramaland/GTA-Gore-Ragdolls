// Replace pixels in the game's existing blood rasters. No texture/raster
// pointers or ownership are replaced, and no game files are written.
#ifdef CLASSIC_GTA3
constexpr std::uintptr_t bloodTxdFind=0x5275D0,bloodTxdPush=0x527900,bloodTxdPop=0x527910,bloodTxdSet=0x5278C0;
constexpr std::uintptr_t bloodTxdCurrent=0x5A7570,bloodTextureFind=0x5A74D0;
constexpr std::uintptr_t bloodParticle9=0x50D140,bloodParticle10=0x50D190;
constexpr bool bloodGameIII=true;
#else
constexpr std::uintptr_t bloodTxdFind=0x580D70,bloodTxdPush=0x580AC0,bloodTxdPop=0x580AA0,bloodTxdSet=0x580AD0;
constexpr std::uintptr_t bloodTxdCurrent=0x64E100,bloodTextureFind=0x64E060;
constexpr std::uintptr_t bloodParticle9=0x5648F0,bloodParticle10=0x563CC0;
constexpr bool bloodGameIII=false;
#endif
bool nativeBloodArtApplied=false;
std::uint32_t nativeBloodArtAttempt=0;
void resetNativeBloodLook(){nativeBloodArtApplied=false;nativeBloodArtAttempt=0;nativeSmallBloodArtReady=false;nativeLargeBloodArtReady=false;}

bool uploadNativeBloodArt(void* texture,ragdoll::BloodArt art,const char* name) {
    if(!accessible(texture,0x10))return false;
    void* raster=nullptr;std::memcpy(&raster,texture,4);
    if(!accessible(raster,28))return false;
    int width=0,height=0,depth=0;
    std::memcpy(&width,static_cast<const std::byte*>(raster)+12,4);
    std::memcpy(&height,static_cast<const std::byte*>(raster)+16,4);
    std::memcpy(&depth,static_cast<const std::byte*>(raster)+20,4);
    if(width<8 || height<8 || width>1024 || height>1024 || (depth!=16 && depth!=32))return false;
    auto* image=address<WoundRwImage* __cdecl(int,int,int)>(woundImageCreate)(width,height,32);
    if(!image)return false;
    struct ImageRelease {WoundRwImage* p;~ImageRelease(){address<int __cdecl(WoundRwImage*)>(woundImageDestroy)(p);}} release{image};
    if(address<WoundRwImage* __cdecl(WoundRwImage*)>(woundImagePixels)(image)!=image ||
       !accessible(image,sizeof(*image)) || image->width!=width || image->height!=height || image->depth!=32 ||
       image->stride<width*4 || image->stride>width*4+4096 || !accessible(image->pixels,image->stride*height,true))return false;
    for(unsigned y=0;y<static_cast<unsigned>(height);++y)for(unsigned x=0;x<static_cast<unsigned>(width);++x) {
        const auto rgba=ragdoll::stockBloodPixel(art,x,y,width,height,goreSettings.liquidBlood,
            goreSettings.growingPools && fragmentRendererActive);std::memcpy(image->pixels+y*image->stride+x*4,rgba.data(),4);
    }
    if(!address<void* __cdecl(void*,WoundRwImage*)>(woundRasterImage)(raster,image))return false;
    char message[180];std::snprintf(message,sizeof(message),"Native blood art updated: %s %dx%d depth %d; original raster/texture ownership retained.\r\n",name,width,height,depth);log(message);
    return true;
}
void applyNativeBloodLook(std::uint32_t now) {
    if(nativeBloodArtApplied || !goreSettings.enabled || !goreSettings.blood || !goreSettings.nativeBloodTextures || !goreRwLive())return;
    if(nativeBloodArtAttempt && now-nativeBloodArtAttempt<2000u)return;nativeBloodArtAttempt=now ? now : 1u;
    for(auto api:{bloodTxdFind,bloodTxdPush,bloodTxdPop,bloodTxdSet,bloodTxdCurrent,bloodTextureFind,woundImageCreate,woundImageDestroy,woundImagePixels,woundRasterImage})
        if(!imageCode(api,1))return;
    const int slot=address<int __cdecl(const char*)>(bloodTxdFind)("particle");if(slot<0)return;
    address<void __cdecl()>(bloodTxdPush)();
    struct RestoreTxd {~RestoreTxd(){address<void __cdecl()>(bloodTxdPop)();}} restore;
    address<void __cdecl(int)>(bloodTxdSet)(slot);
    void* dictionary=address<void* __cdecl()>(bloodTxdCurrent)();if(!dictionary)return;
    struct Item {const char* name;ragdoll::BloodArt art;};
    constexpr Item items[]{{"bloodpool_64",ragdoll::BloodArt::Pool},{"bloodpool",ragdoll::BloodArt::Smear},
        {"blood",ragdoll::BloodArt::Splatter},{"bloodsplat2",ragdoll::BloodArt::Droplet}};
    unsigned pools=0,sprites=0;std::array<void*,4> seen{};unsigned count=0;
    for(const auto& item:items) {
        auto* texture=address<void* __cdecl(void*,const char*)>(bloodTextureFind)(dictionary,item.name);
        if(!texture || std::find(seen.begin(),seen.begin()+count,texture)!=seen.begin()+count)continue;
        seen[count++]=texture;
        if(!uploadNativeBloodArt(texture,item.art,item.name))continue;
        if(item.art==ragdoll::BloodArt::Pool || item.art==ragdoll::BloodArt::Smear)++pools;
        else {++sprites;if(item.art==ragdoll::BloodArt::Droplet)nativeSmallBloodArtReady=true;else nativeLargeBloodArtReady=true;}
    }
    // Unknown or third-party dictionaries fall back without taking ownership.
    nativeBloodArtApplied=pools || sprites;
    if(nativeBloodArtApplied){char message[170];std::snprintf(message,sizeof(message),"Native blood look ready: %u pool / %u particle textures updated in memory; native pool placement/lifetime retained.\r\n",pools,sprites);log(message);}
}

using BloodParticle9=void* (__cdecl*)(unsigned,const Vec3&,const Vec3&,void*,float,int,int,int,int);
// III's reference and VC's pointer both occupy one ABI pointer slot; forward it
// unchanged. The SDK's nine-argument and colour overloads are hooked separately.
using BloodParticle10=void* (__cdecl*)(unsigned,const Vec3&,const Vec3&,void*,float,const void*,int,int,int,int);
BloodParticle9 originalBloodParticle9=nullptr;
BloodParticle10 originalBloodParticle10=nullptr;
thread_local unsigned bloodParticleDepth=0;
struct BloodParticleScope {bool outer=bloodParticleDepth++==0;~BloodParticleScope(){--bloodParticleDepth;}};
void styleNativeBloodParticle(void* value,unsigned type) {
    if(!value || !runtimeLifecycle.accepting() || !goreSettings.enabled || !goreSettings.blood || !goreSettings.nativeBloodParticles)return;
    const unsigned first=bloodGameIII ? 4u : 6u;
    if(type<first || type>first+2)return;
    const bool authored=type==first ? nativeLargeBloodArtReady : nativeSmallBloodArtReady;
#ifdef CLASSIC_GTA3
    constexpr unsigned bytes=0x68,sizeOffset=0x48,expansionOffset=0x4C,colorOffset=0x5E;
#else
    constexpr unsigned bytes=0x58,sizeOffset=0x3C,expansionOffset=0x40,colorOffset=0x4F;
#endif
    if(!accessible(value,bytes,true))return;
    auto* particle=static_cast<std::byte*>(value);float oldSize=0;std::memcpy(&oldSize,particle+sizeOffset,4);
    const auto style=ragdoll::nativeBloodStyle(bloodGameIII,type,oldSize,*address<const std::uint32_t>(gameTime)^static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(value)),authored);
    if(!style)return;
    const float expansion=0;std::memcpy(particle+sizeOffset,&style->size,4);std::memcpy(particle+expansionOffset,&expansion,4);
    // Keep the native alpha/fade timers, movement, flags, lifetime and links.
    std::memcpy(particle+colorOffset,style->color.data(),3);
}
void* __cdecl nativeBloodParticle9(unsigned type,const Vec3& p,const Vec3& v,void* entity,float size,int speed,int rotation,int frame,int life) {
    BloodParticleScope scope;auto* result=originalBloodParticle9(type,p,v,entity,size,speed,rotation,frame,life);
    if(scope.outer)styleNativeBloodParticle(result,type);return result;
}
void* __cdecl nativeBloodParticle10(unsigned type,const Vec3& p,const Vec3& v,void* entity,float size,const void* color,int speed,int rotation,int frame,int life) {
    BloodParticleScope scope;auto* result=originalBloodParticle10(type,p,v,entity,size,color,speed,rotation,frame,life);
    if(scope.outer)styleNativeBloodParticle(result,type);return result;
}
void installNativeBloodHooks() {
    if(!goreSettings.enabled || !goreSettings.blood || !goreSettings.nativeBloodParticles)return;
    const auto attach=[](std::uintptr_t at,void* hook,auto& original) {
        void* trampoline=nullptr;if(!imageCode(at,5) || MH_CreateHook(address<void>(at),hook,&trampoline)!=MH_OK)return false;
        original=reinterpret_cast<std::decay_t<decltype(original)>>(trampoline);
        if(enableHook(address<void>(at))==MH_OK)return true;MH_RemoveHook(address<void>(at));original=nullptr;return false;
    };
    const bool a=attach(bloodParticle9,reinterpret_cast<void*>(&nativeBloodParticle9),originalBloodParticle9);
    const bool b=attach(bloodParticle10,reinterpret_cast<void*>(&nativeBloodParticle10),originalBloodParticle10);
    char message[140];std::snprintf(message,sizeof(message),"Native blood particle styling: %u/2 SDK overloads installed; smaller drops and restrained colour.\r\n",unsigned(a)+unsigned(b));log(message);
}
