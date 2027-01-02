struct GoreSettings {
    bool enabled=true,blood=true,dismember=true,woundCaps=true,postmortem=true;
    bool wallSplatter=true,growingPools=true,liquidBlood=true,fluidBlood=true;
    bool bloodStreams=true,liquidDrops=true,spurts=true;   // v0.73
    bool tornBlood=true;   // v0.85
    float bloodAmount=1.5f;
    unsigned bloodDrySeconds=75;
    unsigned maxBloodDecals=160,bloodDecalSeconds=180,hitSprayPercent=200;
#ifdef CLASSIC_GTA3
    bool privateBlood=false;
#endif
    bool nativeBloodTextures=true,nativeBloodParticles=true,lazyScene=false;
    bool shotWounds=true,slowBleeding=true,playerWounds=true;
    unsigned maxShotWounds=12,bleedRatePercent=50;
    float woundBleedSeconds=18.f,woundScale=1.f;
    bool playerDeathRagdoll=true;
    ragdoll::PlayerStuntTuning playerStunts;
    bool missionProtection=true;
    bool missionRagdolls=true;
    bool fullMissionEffects=true;
    unsigned testKey=VK_F9;
    unsigned multiplier=2,maxBodies=24,fragmentSeconds=45;
    float bleedSeconds=4.f,bloodScale=1.f;
} goreSettings;
bool goreNativeReady=true;
using RemovePart=void (__thiscall*)(Ped*,int,unsigned char);
RemovePart originalRemovePart=nullptr;
struct GoreDamageContext { Ped* ped=nullptr; bool intercept=false; ragdoll::CutMask cuts=0; };
thread_local GoreDamageContext goreDamageContext;

void loadGoreSettings() {
    char path[MAX_PATH]{};
    if (logPath[0]) { std::strncpy(path,logPath,MAX_PATH-1); std::memcpy(path+std::strlen(path)-4,".ini",5); }
    else std::snprintf(path,sizeof(path),"%s.ini",pluginName);
    goreSettings.enabled=GetPrivateProfileIntA("Gore","Enabled",1,path)!=0;
    goreSettings.playerDeathRagdoll=GetPrivateProfileIntA("Ragdoll","PlayerDeathRagdoll",1,path)!=0;
    {
        auto& t=goreSettings.playerStunts;
        t.highFalls=GetPrivateProfileIntA("PlayerStunts","HighFalls",1,path)!=0;
        t.carCrashes=GetPrivateProfileIntA("PlayerStunts","CarCrashEjection",1,path)!=0;
        t.bikeCrashes=GetPrivateProfileIntA("PlayerStunts","BikeCrashEjection",1,path)!=0;
        t.fallHeight=std::clamp(GetPrivateProfileIntA("PlayerStunts","HighFallMetres",4,path),3u,15u);
        t.carSpeed=std::clamp(GetPrivateProfileIntA("PlayerStunts","CarMinSpeedKmh",90,path),35u,200u)/3.6f;
        t.carCrashDelta=std::clamp(GetPrivateProfileIntA("PlayerStunts","CarSpeedLossKmh",50,path),20u,140u)/3.6f;
        t.carLossRatio=std::clamp(GetPrivateProfileIntA("PlayerStunts","CarSpeedLossPercent",55,path),30u,90u)/100.f;
        t.bikeSpeed=std::clamp(GetPrivateProfileIntA("PlayerStunts","BikeMinSpeedKmh",35,path),20u,120u)/3.6f;
        t.crashDelta=std::clamp(GetPrivateProfileIntA("PlayerStunts","CrashSpeedLossKmh",30,path),18u,90u)/3.6f;
        char message[300];std::snprintf(message,sizeof(message),"Player stunts: high falls %d after %.1f m actual descent; car crashes %d at %.0f km/h with >=%.0f km/h and %.0f%% real speed loss; bike crashes %d at %.0f km/h with %.0f km/h impact loss.\r\n",t.highFalls,t.fallHeight,t.carCrashes,t.carSpeed*3.6f,t.carCrashDelta*3.6f,t.carLossRatio*100.f,t.bikeCrashes,t.bikeSpeed*3.6f,t.crashDelta*3.6f);log(message);
#ifdef CLASSIC_GTA3
        log("GTA III player stunts: high falls supported; vehicle ejection keeps native game handling.\r\n");
#endif
    }
    goreSettings.missionProtection=GetPrivateProfileIntA("Ragdoll","MissionProtection",1,path)!=0;
    goreSettings.missionRagdolls=GetPrivateProfileIntA("Ragdoll","MissionRagdolls",1,path)!=0;
    goreSettings.fullMissionEffects=GetPrivateProfileIntA("Ragdoll","FullMissionEffects",1,path)!=0;
    log(goreSettings.fullMissionEffects && goreSettings.missionRagdolls ?
        "Full mission effects enabled: blood, dismemberment, living reactions and physical death stagger; no mission/cutscene flag suspension. Native script control protected.\r\n" :
        goreSettings.missionProtection ? (goreSettings.missionRagdolls ?
        "Mission protection enabled: continuous mission physics, native DYING deaths and visual hit reactions; script roots preserved.\r\n" :
        "Mission protection enabled: all mission ragdolls suspended.\r\n") :
        "Mission protection disabled in the INI; cutscenes still suspend custom reactions.\r\n");
    {
        // [Euphoria]: the v0.42 behaviour layer on the physical body.
        auto& behaviour=ragdoll::euphoriaTuning();
        const auto flag=[&](const char* key){return GetPrivateProfileIntA("Euphoria",key,1,path)!=0;};
        const auto percent=[&](const char* key,unsigned low,unsigned high){
            return std::clamp(GetPrivateProfileIntA("Euphoria",key,100,path),low,high)*.01f;};
        behaviour.enabled=flag("Enabled");
        behaviour.physicalStagger=flag("PhysicalStagger");
        behaviour.adaptiveReactions=flag("AdaptiveReactions");
        if (behaviour.enabled && behaviour.physicalStagger && behaviour.adaptiveReactions)
            log("Adaptive shot reactions enabled.\r\n");
        behaviour.reachForWound=flag("ReachForWound");
        behaviour.shockSpin=flag("ShockSpin");
        behaviour.airFlail=flag("AirFlail");
        behaviour.onGround=flag("OnGround");
        behaviour.strength=percent("MuscleStrengthPercent",50u,150u);
        behaviour.staggerScale=percent("StaggerPercent",40u,200u);
        behaviour.groundSeconds=1.8f*percent("GroundPercent",25u,160u);
        // v0.49 tempo and weight.
        behaviour.shotForce=percent("ShotForcePercent",0u,200u);
        behaviour.gravityScale=percent("GravityPercent",80u,200u);
        behaviour.snap=percent("SnapPercent",0u,200u);
        // v0.57 edges and facing.
        behaviour.edgeFall=percent("EdgeFallPercent",0u,200u);
        behaviour.headingHold=6.f*percent("KeepFacingPercent",0u,200u);
        // v0.58 living reactions on the simulated body.
        behaviour.livingStagger=flag("LivingStagger");
        behaviour.shapedCars=flag("ShapedCars");
        behaviour.preShotMomentum=flag("PreShotMomentum");
        behaviour.stagedCollapse=flag("StagedCollapse");
        behaviour.woundAim=flag("WoundedAim");
        behaviour.woundedFire=flag("WoundedFire");
        behaviour.momentumRoll=flag("MomentumRoll");
        behaviour.jointRecovery=flag("JointRecovery");
        // v0.72
        behaviour.lastMoments=percent("DyingPercent",0u,200u);
        behaviour.crawl=flag("DyingCrawl");
        behaviour.staggerVariety=flag("LongStaggers");
        behaviour.kneel=flag("DropToKnees");
        behaviour.braceWall=flag("BraceOnWalls");
        // v0.79
        behaviour.livingFall=std::clamp(GetPrivateProfileIntA("Euphoria","LivingFallPercent",70,path),0u,100u)*.01f;
        behaviour.downPush=percent("BulletPushPercent",0u,200u);
        {char line[120];std::snprintf(line,sizeof(line),"Shot reactions: %.0f%% of surviving hits lose their balance, bullet push %.2f.\r\n",behaviour.livingFall*100,behaviour.downPush);log(line);}
        char status[240];
        std::snprintf(status,sizeof(status),"Reaction options: wounded fire %d, momentum roll %d, joint recovery %d, dying %.2f, crawl %d, long staggers %d, knees %d, walls %d.\r\n",
                      behaviour.woundedFire,behaviour.momentumRoll,behaviour.jointRecovery,behaviour.lastMoments,behaviour.crawl,behaviour.staggerVariety,behaviour.kneel,behaviour.braceWall);
        log(status);
        workBudget.enabled=GetPrivateProfileIntA("Performance","Adaptive",1,path)!=0;
        workBudget.lowProfile=GetPrivateProfileIntA("Performance","LowProfile",0,path)!=0;
        workBudget.targetMs=std::clamp(GetPrivateProfileIntA("Performance","BudgetMs",8,path),2u,25u);
        char message[416];
        std::snprintf(message,sizeof(message),
            CLASSIC_PLUGIN_VERSION " options: car profile %d, pre-shot motion %d, staged collapse %d, wounded aim %d, adaptive %d, low profile %d, budget %u ms.\r\n",
            behaviour.shapedCars,behaviour.preShotMomentum,behaviour.stagedCollapse,behaviour.woundAim,
            workBudget.enabled,workBudget.lowProfile,workBudget.targetMs);
        log(message);
        std::snprintf(message,sizeof(message),
            "Behaviour layer %s: physical stagger %d, wound reach %d, shock spin %d, air flail %d, on-ground %d, strength %.2f, stagger %.2f, shot force %.2f, gravity %.2f, snap %.2f, edge fall %.2f, keep facing %.2f, living stagger %d.\r\n",
            behaviour.enabled ? "enabled" : "disabled (v0.41 fall controller)",behaviour.physicalStagger,behaviour.reachForWound,
            behaviour.shockSpin,behaviour.airFlail,behaviour.onGround,behaviour.strength,behaviour.staggerScale,
            behaviour.shotForce,behaviour.gravityScale,behaviour.snap,behaviour.edgeFall,behaviour.headingHold/6.f,behaviour.livingStagger);
        log(message);
    }
    goreSettings.wallSplatter=GetPrivateProfileIntA("Gore","WallSplatter",1,path)!=0;
    goreSettings.liquidBlood=GetPrivateProfileIntA("Gore","LiquidBlood",1,path)!=0;
    goreSettings.fluidBlood=GetPrivateProfileIntA("Gore","FluidBlood",1,path)!=0;
    goreSettings.bloodStreams=GetPrivateProfileIntA("Gore","BloodStreams",1,path)!=0;
    goreSettings.liquidDrops=GetPrivateProfileIntA("Gore","LiquidDrops",1,path)!=0;
    goreSettings.spurts=goreSettings.liquidDrops && GetPrivateProfileIntA("Gore","ArterialSpurts",1,path)!=0;
    goreSettings.tornBlood=GetPrivateProfileIntA("Gore","TornBlood",1,path)!=0;
    goreSettings.bloodAmount=std::clamp(GetPrivateProfileIntA("Gore","BloodAmountPercent",150,path),50u,250u)*.01f;
    goreSettings.bloodDrySeconds=std::clamp(GetPrivateProfileIntA("Gore","BloodDrySeconds",75,path),10u,300u);
    goreSettings.growingPools=GetPrivateProfileIntA("Gore","GrowingBloodPools",1,path)!=0;
    goreSettings.maxBloodDecals=std::clamp(GetPrivateProfileIntA("Gore","MaxBloodDecals",160,path),32u,256u);
    goreSettings.bloodDecalSeconds=std::clamp(GetPrivateProfileIntA("Gore","BloodDecalSeconds",180,path),30u,600u);
    goreSettings.hitSprayPercent=std::clamp(GetPrivateProfileIntA("Gore","HitSprayPercent",200,path),50u,300u);
    goreSettings.nativeBloodTextures=GetPrivateProfileIntA("Gore","NativeBloodTextures",1,path)!=0;
    goreSettings.nativeBloodParticles=GetPrivateProfileIntA("Gore","NativeBloodParticles",1,path)!=0;
    goreSettings.blood=GetPrivateProfileIntA("Gore","Blood",1,path)!=0;
#ifdef CLASSIC_GTA3
    const unsigned requested=GetPrivateProfileIntA("Gore","GTAIIIGraphicsMode",1,path);
    const auto mode=requested<=2 ? requested : 1u;
    const auto policy=ragdoll::graphicsPolicy(true,mode,goreSettings.enabled,goreSettings.blood,
        goreSettings.nativeBloodTextures,goreSettings.nativeBloodParticles);
    goreSettings.enabled=policy.enabled;
    goreSettings.lazyScene=policy.lazyScene;
    goreSettings.privateBlood=policy.privateBlood;
    goreSettings.nativeBloodTextures=policy.sharedTextures;
    goreSettings.nativeBloodParticles=policy.particleHooks;
    if(!policy.enabled)log("GTA III graphics: physics only. No custom blood or fragment renderer.\r\n");
    else if(policy.privateBlood)log("GTA III graphics: private blood art at draw time. Shared pixels and particle callbacks untouched.\r\n");
    else if(mode==1)log("GTA III graphics: private effects only. Stock blood unchanged.\r\n");
    else log("GTA III graphics: optional native styling requested. Scene pass deferred.\r\n");
#endif
    if(goreSettings.enabled && goreSettings.blood && goreSettings.liquidBlood) {
        char info[180];
        std::snprintf(info,sizeof(info),"Liquid blood enabled: 6 pool shapes, downhill spread, progressive wall runs, %u s base drying.\r\n",goreSettings.bloodDrySeconds);
        log(info);
        std::snprintf(info,sizeof(info),"Moving blood: streams %d, falling drops %d, spurts %d, amount %.0f%%, torn limbs and blasts %d.\r\n",
            goreSettings.bloodStreams,goreSettings.liquidDrops,goreSettings.spurts,goreSettings.bloodAmount*100.f,goreSettings.tornBlood);
        log(info);
    }
    goreSettings.playerWounds=GetPrivateProfileIntA("Gore","PlayerWounds",1,path)!=0;
    goreSettings.shotWounds=GetPrivateProfileIntA("Gore","ShotWounds",1,path)!=0;
    goreSettings.slowBleeding=GetPrivateProfileIntA("Gore","SlowBleeding",1,path)!=0;
    goreSettings.bleedRatePercent=std::clamp(static_cast<int>(GetPrivateProfileIntA("Gore","BleedRatePercent",50,path)),0,100);
    // v0.81: twelve holes a body. An older INI says MaxShotWounds=8, the old
    // default and limit; only a lower number there was somebody's choice.
    const unsigned oldLimit=GetPrivateProfileIntA("Gore","MaxShotWounds",8,path);
    goreSettings.maxShotWounds=std::clamp(GetPrivateProfileIntA("Gore","WoundsPerBody",oldLimit>=1u && oldLimit<8u ? oldLimit : 12u,path),1u,16u);
    goreSettings.woundBleedSeconds=std::clamp(GetPrivateProfileIntA("Gore","WoundBleedSeconds",18,path),3u,45u);
    goreSettings.woundScale=std::clamp(GetPrivateProfileIntA("Gore","WoundSizePercent",100,path),50u,150u)*.01f;
    goreSettings.dismember=GetPrivateProfileIntA("Gore","Dismemberment",1,path)!=0;
    goreSettings.woundCaps=GetPrivateProfileIntA("Gore","WoundCaps",1,path)!=0;
    detailedWoundTextures=GetPrivateProfileIntA("Gore","WoundTextures",1,path)!=0;
    goreSettings.postmortem=GetPrivateProfileIntA("Gore","Postmortem",1,path)!=0;
    goreSettings.testKey=std::clamp(GetPrivateProfileIntA("Gore","GoreTestKey",VK_F9,path),1u,255u);
    if(goreSettings.testKey==VK_F10)goreSettings.testKey=VK_F9;
    goreSettings.multiplier=std::clamp(GetPrivateProfileIntA("Gore","BloodMultiplier",2,path),1u,4u);
    if(goreSettings.enabled && goreSettings.blood) {
        char info[128];
        std::snprintf(info,sizeof(info),"Blood tuning: %u%% impact spray, %u%% sustained flow, %.0f s wound lifetime.\r\n",
            goreSettings.hitSprayPercent,goreSettings.bleedRatePercent,goreSettings.woundBleedSeconds);
        log(info);
    }
    goreSettings.maxBodies=std::clamp(GetPrivateProfileIntA("Gore","MaxGoreBodies",24,path),1u,48u);
    goreSettings.fragmentSeconds=std::clamp(GetPrivateProfileIntA("Gore","FragmentLifetime",45,path),15u,120u);
    goreSettings.bleedSeconds=std::clamp(GetPrivateProfileIntA("Gore","BleedSeconds",4,path),1u,10u);
    goreSettings.bloodScale=std::clamp(GetPrivateProfileIntA("Gore","BloodSizePercent",100,path),50u,150u)*.01f;
    log(goreSettings.enabled ? "Gore enabled: mesh-bound wounds, corpse bullet hits; F9/F7 or Shift+J tests.\r\n" :
                               "Gore effects disabled in the INI.\r\n");
}
bool goreEligible(Ped* ped) {
    return goreSettings.enabled && customPedAllowed(ped) && *address<void*>(pedPool) &&
        !field<bool>(ped,pedInVehicle) && ped!=address<Ped* __cdecl()>(getPlayer)();
}
ragdoll::Part goreNodePart(int node) {
    switch (node) {
        case 2:return ragdoll::Head;
        case 3:return ragdoll::LeftUpperArm;
        case 4:return ragdoll::RightUpperArm;
        case 7:return ragdoll::LeftThigh;
        case 8:return ragdoll::RightThigh;
        default:return ragdoll::Hips;
    }
}
void __fastcall removePartHook(Ped* ped,void*,int node,unsigned char direction) {
    const auto part=goreNodePart(node);
    if (customPedAllowed(ped) && goreDamageContext.ped==ped && goreDamageContext.intercept &&
        (ragdoll::allowedCuts&ragdoll::cutBit(part))) {
        goreDamageContext.cuts|=ragdoll::cutBit(part);
        return; // The private mesh and physical cut are committed together.
    }
    originalRemovePart(ped,node,direction);
}
ragdoll::GoreWeapon nativeGoreWeapon(unsigned weapon) {
#ifdef CLASSIC_GTA3
    return ragdoll::goreWeapon(true,weapon);
#else
    return ragdoll::goreWeapon(false,weapon);
#endif
}
bool goreHeavyWeapon(unsigned weapon) { return nativeGoreWeapon(weapon).heavy; }
bool goreExplosiveWeapon(unsigned weapon) { return nativeGoreWeapon(weapon).explosive; }
// Particle emission only. Ground deposits are handled by bleedAtWound.
void emitGoreBlood(const btVector3& position,btVector3 direction,unsigned wanted,bool drip=false) {
    if (customReactionsBlocked() || !goreSettings.enabled || !goreSettings.blood) return;
#ifdef CLASSIC_GTA3
    constexpr std::uintptr_t add=0x50D140;
    constexpr unsigned bloodSmall=5;
    constexpr std::size_t particleBytes=0x68,sizeOffset=0x48,expansionOffset=0x4C,deathOffset=0x24,colorOffset=0x5E;
#else
    constexpr std::uintptr_t add=0x5648F0;
    constexpr unsigned bloodSmall=7;
    constexpr std::size_t particleBytes=0x58,sizeOffset=0x3C,expansionOffset=0x40,deathOffset=0x18,colorOffset=0x4F;
#endif
    static const bool available=imageCode(add,1);
    if (!available || !std::isfinite(position.x()) || !std::isfinite(position.y()) || !std::isfinite(position.z())) return;
    static float tokens=144.f; static std::uint32_t sampledAt=0,burstSerial=0;
    const auto now=*address<const std::uint32_t>(gameTime);
    if (now!=sampledAt) { tokens=std::min(144.f,tokens+std::min(now-sampledAt,250u)*.220f); sampledAt=now; }
    if(!drip)wanted=static_cast<unsigned>(std::min(144.f,wanted*goreSettings.hitSprayPercent*.01f));
    wanted=std::min({wanted,48u,static_cast<unsigned>(tokens)}); tokens-=wanted;
    const auto addParticle=address<void* __cdecl(unsigned,const Vec3&,const Vec3&,void*,float,int,int,int,int)>(add);
    burstSerial+=0x9e3779b9u;
    for (unsigned i=0;i<wanted;++i) {
        const auto drop=ragdoll::bloodDroplet(now^burstSerial,i,direction,drip,goreSettings.bloodScale);
        auto* particle=static_cast<std::byte*>(addParticle(bloodSmall,toRwVector(position+drop.offset),toRwVector(drop.velocity),nullptr,
                    drop.size,0,0,0,static_cast<int>(drop.lifetime)));
        if (!accessible(particle,particleBytes,true)) continue;
        // Only instances created here are changed. Stock blood and the shared
        // particle configuration stay under the game's control.
        const float expansion=0.f;
        std::memcpy(particle+sizeOffset,&drop.size,4);
        std::memcpy(particle+expansionOffset,&expansion,4);
        const auto death=now+drop.lifetime; std::memcpy(particle+deathOffset,&death,4);
        const GoreColor color=nativeSmallBloodArtReady ? GoreColor{255,255,255,drop.color[3]} : GoreColor{drop.color[0],drop.color[1],drop.color[2],drop.color[3]};
        std::memcpy(particle+colorOffset,&color,4);
    }
}
