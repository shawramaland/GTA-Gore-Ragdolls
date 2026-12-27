// CGame boundaries are earlier than DLL_PROCESS_DETACH and RW SkinClose.
// Release ONLY mod-owned graphics here. Native models and seat cleanup remain
// with the game. No exception handler repairs or skips a native destructor.
#ifdef CLASSIC_GTA3
constexpr std::uintptr_t gameShutdown=0x48C3A0,gameRestart=0x48C6B0,gameRestartInit=0x48C740;
constexpr std::uintptr_t gameGraphicsShutdown=0x48BCB0,gameInit=0x48BED0;
#else
constexpr std::uintptr_t gameShutdown=0x4A49E0,gameRestart=0x4A47B0,gameRestartInit=0x4A4670;
constexpr std::uintptr_t gameGraphicsShutdown=0x4A5110,gameInit=0x4A4B10;
#endif
bool (__cdecl* originalGameShutdown)()=nullptr;
void (__cdecl* originalGameRestart)()=nullptr;
void (__cdecl* originalGameRestartInit)()=nullptr;
void (__cdecl* originalGraphicsShutdown)()=nullptr;
bool (__cdecl* originalGameInit)(const char*)=nullptr;
#ifndef CLASSIC_GTA3
int (__cdecl* originalRwStop)()=nullptr;
int (__cdecl* originalRwStart)()=nullptr;
#endif
void drainModWorld() {
    NativePhase phase("mod graphics drain before native teardown");
    unsigned records=0;
    for(auto& active:activePeds)if(active){++records;active.reset();}
    // Materials hold atlas references; release their geometry first, cache last.
#ifdef CLASSIC_GTA3
    releasePrivateBloodIII();
#endif
    goreWoundTexture.release();
    clearBulletWounds();clearWorldBlood();releaseWorldBloodGraphics();resetNativeBloodLook();
    hits.fill({});missionHits.fill({});bumpContacts.fill({});renderedDeaths.clear();
    missionCorpseVisits.fill({});missionCorpseVisitCount=0;
    previousPeds.count=0;previousPlayer=-1;playerWasAlive=false;
    clearPendingRiders();playerStuntDetector.reset();
    char message[160];std::snprintf(message,sizeof(message),
        "Lifecycle drain complete: %u mod records and wound texture released before native graphics cleanup.\r\n",records);log(message);
}
bool __cdecl gameShutdownHook(){NativeTeardownScope boundary("CGame shutdown");log("Lifecycle: entering native game shutdown.\r\n");runtimeLifecycle.suspend(false,drainModWorld);const bool ok=originalGameShutdown();log("Lifecycle: native game shutdown returned.\r\n");return ok;}
void __cdecl gameRestartHook(){NativeTeardownScope boundary("CGame restart");runtimeLifecycle.suspend(false,drainModWorld);originalGameRestart();}
void __cdecl gameRestartInitHook(){originalGameRestartInit();runtimeLifecycle.resumeWorld();log("Lifecycle: restarted world ready.\r\n");}
void __cdecl graphicsShutdownHook(){NativeTeardownScope boundary("CGame graphics shutdown");log("Lifecycle: entering native graphics shutdown.\r\n");runtimeLifecycle.suspend(true,drainModWorld);originalGraphicsShutdown();log("Lifecycle: native graphics shutdown returned.\r\n");}
bool __cdecl gameInitHook(const char* data){const bool ok=originalGameInit(data);if(ok)runtimeLifecycle.resumeWorld();return ok;}
#ifndef CLASSIC_GTA3
int __cdecl rwStopHook(){NativeTeardownScope boundary("RwEngineStop");log("Lifecycle: entering native RenderWare stop.\r\n");runtimeLifecycle.suspend(true,drainModWorld);const int ok=originalRwStop();log("Lifecycle: native RenderWare stop returned.\r\n");return ok;}
int __cdecl rwStartHook(){const int ok=originalRwStart();if(ok)runtimeLifecycle.graphicsStarted();return ok;}
#endif
void installLifecycleHooks() {
    const auto attach=[](std::uintptr_t entry,void* hook,auto& original) {
        void* trampoline=nullptr;
        if(!imageCode(entry,5) || MH_CreateHook(address<void>(entry),hook,&trampoline)!=MH_OK)return false;
        original=reinterpret_cast<std::decay_t<decltype(original)>>(trampoline);
        if(enableHook(address<void>(entry))==MH_OK)return true;
        MH_RemoveHook(address<void>(entry));original=nullptr;return false;
    };
    const bool a=attach(gameShutdown,reinterpret_cast<void*>(&gameShutdownHook),originalGameShutdown);
    const bool b=attach(gameRestart,reinterpret_cast<void*>(&gameRestartHook),originalGameRestart);
    const bool c=attach(gameRestartInit,reinterpret_cast<void*>(&gameRestartInitHook),originalGameRestartInit);
    const bool d=attach(gameGraphicsShutdown,reinterpret_cast<void*>(&graphicsShutdownHook),originalGraphicsShutdown);
    attach(gameInit,reinterpret_cast<void*>(&gameInitHook),originalGameInit);
#ifndef CLASSIC_GTA3
    const bool stop=attach(0x642C00,reinterpret_cast<void*>(&rwStopHook),originalRwStop);
    attach(0x642C50,reinterpret_cast<void*>(&rwStartHook),originalRwStart);
#else
    const bool stop=d;
#endif
    if(!a || !b || !c || !d || !stop) {
        // Without the early drain boundary, do not allocate private RW objects.
        goreGraphicsAPIEnabled=false;
        log("Lifecycle hooks incomplete: private gore graphics disabled; base ragdoll physics retained.\r\n");
    } else log("Lifecycle hooks enabled: drain before restart/game shutdown/RenderWare stop.\r\n");
}
