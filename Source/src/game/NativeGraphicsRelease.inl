// Native ABI references: Plugin-SDK VC RenderWare.cpp. These observational
// wrappers call the original destructor exactly once and never suppress a
// fault, repair native allocation lists, or free a game-owned model themselves.
#ifndef CLASSIC_GTA3
using GeometryDestroy=int (__cdecl*)(GoreGeometry*);
using ClumpDestroy=int (__cdecl*)(Clump*);
GeometryDestroy originalGeometryDestroy=nullptr;
ClumpDestroy originalClumpDestroy=nullptr;
DWORD graphicsOwnerThread=0;
struct GraphicsReleaseScope {
    NativeGraphicsTrace saved=nativeGraphicsTrace;
    ~GraphicsReleaseScope(){nativeGraphicsTrace=saved;}
};
int __cdecl observeGeometryDestroy(GoreGeometry* geometry) {
    GraphicsReleaseScope graphics;
    const bool explicitOwner=nativeGraphicsTrace.geometry==geometry && nativeGraphicsTrace.role;
    nativeGraphicsTrace.geometry=geometry;
    if(!explicitOwner)nativeGraphicsTrace.role="native/untracked geometry";
    Ped* actor=nullptr;int handle=-1;
    if(!explicitOwner && GetCurrentThreadId()==graphicsOwnerThread)for(const auto& active:activePeds)if(active && active->goreGraphics) {
        const auto matched=[&](const char* role){nativeGraphicsTrace.role=role;actor=active->ped;handle=active->handle;};
        for(const auto& mesh:active->goreGraphics->meshes) {
            if(mesh->source==geometry)matched("native source geometry referenced by gore record");
            if(mesh->geometry==geometry)matched("private CPU body geometry");
            for(const auto& piece:mesh->pieces)if(piece->geometry==geometry)matched("private CPU fragment geometry");
        }
        for(const auto& cap:active->goreGraphics->caps)if(cap->geometry==geometry)matched("private wound geometry");
    }
    NativePhase phase("native geometry destruction",actor ? static_cast<void*>(actor) : geometry,handle);
    readableMemory.forget();
    return originalGeometryDestroy(geometry);
}
int __cdecl observeClumpDestroy(Clump* clump) {
    GraphicsReleaseScope graphics;
    nativeGraphicsTrace.clump=clump;nativeGraphicsTrace.role="native clump";
    Ped* actor=nullptr;int handle=-1;
    if(GetCurrentThreadId()==graphicsOwnerThread)for(const auto& active:activePeds)if(active && !active->orphan && active->clump==clump) {
        actor=active->ped;handle=active->handle;break;
    }
    NativePhase phase("native clump destruction",actor ? static_cast<void*>(actor) : clump,handle);
    readableMemory.forget();
    return originalClumpDestroy(clump);
}
void installGraphicsReleaseObservers() {
    graphicsOwnerThread=GetCurrentThreadId();
    void* trampoline=nullptr;
    if(imageCode(goreGeoDestroy,5) && MH_CreateHook(address<void>(goreGeoDestroy),
        reinterpret_cast<void*>(&observeGeometryDestroy),&trampoline)==MH_OK) {
        originalGeometryDestroy=reinterpret_cast<GeometryDestroy>(trampoline);
        if(enableHook(address<void>(goreGeoDestroy))!=MH_OK) {
            MH_RemoveHook(address<void>(goreGeoDestroy));originalGeometryDestroy=nullptr;
        }
    }
    constexpr std::uintptr_t clumpDestroy=0x641430;
    if(imageCode(clumpDestroy,5) && MH_CreateHook(address<void>(clumpDestroy),
        reinterpret_cast<void*>(&observeClumpDestroy),&trampoline)==MH_OK) {
        originalClumpDestroy=reinterpret_cast<ClumpDestroy>(trampoline);
        if(enableHook(address<void>(clumpDestroy))!=MH_OK) {
            MH_RemoveHook(address<void>(clumpDestroy));originalClumpDestroy=nullptr;
        }
    }
    log(originalGeometryDestroy && originalClumpDestroy ?
        "Native geometry/clump release tracing enabled; original cleanup preserved.\r\n" :
        "Native graphics release tracing partially unavailable; exception observer retained.\r\n");
}
#else
void installGraphicsReleaseObservers(){}
#endif
