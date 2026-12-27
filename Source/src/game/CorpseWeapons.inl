// All signatures and addresses are the English 1.0 Plugin-SDK ABIs.
#ifdef CLASSIC_GTA3
constexpr std::uintptr_t corpseSightEntry=0x4AF970,corpseDeadFlag=0x95CD8F,corpseBulletArray=0x64D0D8;
constexpr std::uintptr_t corpseInstantEntry=0x55D2E0,corpseShotgunEntry=0x560620,corpseRifleEntry=0x562180,corpseBulletUpdate=0x558550,corpseMeleeEntry=0x55CA20,weaponInfoEntry=0x564FD0;
#define CORPSE_SIGHT_EXTRA
#define CORPSE_SIGHT_PASS
#else
constexpr std::uintptr_t corpseSightEntry=0x4D92D0,corpseDeadFlag=0xA10AEE,corpseBulletArray=0x77FB58;
constexpr std::uintptr_t corpseInstantEntry=0x5D1140,corpseShotgunEntry=0x5CD340,corpseRifleEntry=0x5CBFF0,corpseBulletUpdate=0x5C3DE0,corpseMeleeEntry=0x5D2CE0,weaponInfoEntry=0x5D5710;
#define CORPSE_SIGHT_EXTRA ,bool shootThrough
#define CORPSE_SIGHT_PASS ,shootThrough
#endif
using CorpseSight=bool (__cdecl*)(const Vec3&,const Vec3&,ColPoint&,Ped*&,bool,bool,bool,bool,bool,bool,bool CORPSE_SIGHT_EXTRA);
using CorpseFire2=bool (__thiscall*)(void*,Ped*,Vec3*);
using CorpseFire1=bool (__thiscall*)(void*,Ped*);
CorpseSight originalCorpseSight=nullptr;
CorpseFire2 originalCorpseInstant=nullptr,originalCorpseShotgun=nullptr;
CorpseFire1 originalCorpseRifle=nullptr;
using CorpseMelee=bool (__thiscall*)(void*,Ped*,Vec3&);
CorpseMelee originalCorpseMelee=nullptr;
void (__cdecl* originalCorpseBulletUpdate)()=nullptr;
struct CorpseShotScope {bool active=false,bullets=false;unsigned weapon=0;Ped* shooter=nullptr;bool melee=false;std::byte* projectile=nullptr;bool contact=false;ragdoll::GunLine* gun=nullptr;};
thread_local CorpseShotScope corpseShotScope;
thread_local bool corpseRayBusy=false;

bool validCorpse(const ActivePed& active) {
    return !active.orphan && !active.living && !active.player && active.simulationStarted && active.hasCalibration &&
        (active.stage==Stage::Running || active.stage==Stage::Retained || active.stage==Stage::Captured) &&
        *address<void*>(pedPool) && address<Ped* __cdecl(int)>(getPedByHandle)(active.handle)==active.ped &&
        field<Clump*>(active.ped,0x4C)==active.clump && dyingOrDead(active.ped) && goreEligible(active.ped);
}
void acceptCorpseShot(ActivePed& target,const ragdoll::CorpseRayHit& hit,unsigned weapon,const btVector3& direction) {
    if (customReactionsBlocked() || (!target.orphan && !customPedAllowed(target.ped))) return;
    const auto now=*address<const std::uint32_t>(gameTime);
    if(goreSettings.dismember && goreNativeReady)
        target.requestedCuts|=ragdoll::chooseCuts(hit.part,true,goreHeavyWeapon(weapon),false,.75f,static_cast<unsigned>(target.handle));
    // A shotgun reports several real pellet rays. Bound the extra spray and
    // physical impulse per body while allowing each pellet to select a cut.
    if(target.lastCorpseShot && now-target.lastCorpseShot<70u) {
        // v0.81: a fast gun still leaves a hole for every bullet.
        if(!target.orphan && !(weapon>=shotgun && weapon<=lastShotgun))
            recordBulletWound(target.ped,hit.part,target.pose[hit.part],hit.point,hit.normal,now,goreHeavyWeapon(weapon),&direction);
        return;
    }
    target.lastCorpseShot=now;target.fragmentTouched=now;
    emitGoreBlood(hit.point,direction,8u*goreSettings.multiplier);
    queueWorldBloodHit(hit.point,direction,now,static_cast<std::uint32_t>(target.handle),goreHeavyWeapon(weapon) ? 1.f : .7f,true);
    // The attached wound already has its own clock. Use a short independent
    // fallback only for untracked surfaces, without restarting old cuts.
    const bool attached=!target.orphan && recordBulletWound(target.ped,hit.part,target.pose[hit.part],
        hit.point,hit.normal,now,goreHeavyWeapon(weapon),&direction);
    if(!attached && goreSettings.slowBleeding && goreSettings.bleedRatePercent) {
        auto& wound=target.shotWounds[target.nextShotWound++%target.shotWounds.size()];
        wound={true,hit.part,target.pose[hit.part].inverse()*hit.point,{now,now,0}};
    }
    const float impulse=weapon>=shotgun && weapon<=lastShotgun ? 6.f : goreHeavyWeapon(weapon) ? 4.f : 2.f;
    const bool severing=(target.requestedCuts&~target.cuts&ragdoll::cutBit(ragdoll::severRoot(hit.part)))!=0;
    if(target.physics)target.physics->hit(hit.part,hit.point,direction,impulse,severing);
    else target.pendingShot={true,hit.part,hit.point,direction,impulse,severing};
    char message[120];std::snprintf(message,sizeof(message),"Corpse bullet hit: weapon %u part %u, blood/wound updated.\r\n",weapon,static_cast<unsigned>(hit.part));log(message);
}
bool __cdecl corpseSightHook(const Vec3& origin,const Vec3& target,ColPoint& point,Ped*& entity,
    bool buildings,bool vehicles,bool peds,bool objects,bool dummies,bool seeThrough,bool cameraIgnore CORPSE_SIGHT_EXTRA) {
    // v0.83: the game hands over its own two locals and draws the tracer, the
    // hit and the damage from them afterwards, so changing the end is enough.
    if(corpseShotScope.active && corpseShotScope.gun && !corpseRayBusy && buildings && vehicles && peds) {
        auto end=toVector(target);
        if(corpseShotScope.gun->steer(toVector(origin),end) && onMap(end,2.f))const_cast<Vec3&>(target)=toRwVector(end);
    }
    const bool native=originalCorpseSight(origin,target,point,entity,buildings,vehicles,peds,objects,dummies,seeThrough,cameraIgnore CORPSE_SIGHT_PASS);
    if(customReactionsBlocked() || corpseRayBusy || !corpseShotScope.active || !goreSettings.enabled ||
        !buildings || !vehicles || !peds || !objects || !dummies)return native;
    auto scope=corpseShotScope;
    if(scope.bullets) {
        scope.active=false;
        if(accessible(address<const void>(corpseBulletArray),100u*0x2Cu))for(unsigned i=0;i<100;++i) {
            const auto* bullet=address<const std::byte>(corpseBulletArray)+i*0x2C;
            if(!*reinterpret_cast<const bool*>(bullet+0x0C))continue;
            Vec3 position;std::memcpy(&position,bullet+0x10,sizeof(position));
            if((toVector(position)-toVector(origin)).length2()>.00001f)continue;
            std::memcpy(&scope.weapon,bullet,4);std::memcpy(&scope.shooter,bullet+4,4);scope.projectile=const_cast<std::byte*>(bullet);scope.active=true;break;
        }
        if(!scope.active)return native;
    }
    if(!firearmWeapon(scope.weapon) && !scope.melee)return native;
    if(native && entity && !scope.melee)rememberNativeWoundContact(entity,point,toVector(target)-toVector(origin));
    if(!goreSettings.postmortem)return native;
    const auto from=toVector(origin),to=toVector(target),ray=to-from;
    const auto length2=ray.length2();if(!(length2>.0001f && length2<1e10f))return native;
    std::vector<ActivePed*> corpses;
    bool nativeWasTracked=false;
    for(auto& active:activePeds)if(active) {
        if(active->orphan && active->hasCalibration && active->goreGraphics && active->cuts)corpses.push_back(active.get());
        else if(validCorpse(*active) && active->ped!=scope.shooter) {
            corpses.push_back(active.get());nativeWasTracked|=native && entity==active->ped;
        }
    }
    if(corpses.empty())return native;
    // Hide only the tracked corpses' obsolete native collision proxies while
    // asking the engine for the nearest wall, vehicle or living pedestrian.
    struct CollisionFlag {unsigned char* pointer;unsigned char saved;};
    std::vector<CollisionFlag> flags;flags.reserve(corpses.size());
    for(auto* corpse:corpses) {
        if(corpse->orphan)continue;
        auto* flag=reinterpret_cast<unsigned char*>(corpse->ped)+0x51;
        flags.push_back({flag,*flag});*flag&=~1u;
    }
    auto& deadFlag=*address<bool>(corpseDeadFlag);const bool savedDeadFlag=deadFlag;deadFlag=false;
    corpseRayBusy=true;ColPoint blockPoint{};Ped* blockEntity=nullptr;
    const bool blocked=originalCorpseSight(origin,target,blockPoint,blockEntity,buildings,vehicles,peds,objects,dummies,seeThrough,cameraIgnore CORPSE_SIGHT_PASS);
    corpseRayBusy=false;deadFlag=savedDeadFlag;
    for(const auto& flag:flags)*flag.pointer=static_cast<unsigned char>((*flag.pointer&~1u)|(flag.saved&1u));
    float maximum=blocked && blockEntity ? std::clamp((toVector(blockPoint.point)-from).dot(ray)/length2,0.f,1.f) : 1.f;
    if(native && entity && !nativeWasTracked)
        maximum=std::min(maximum,std::clamp((toVector(point.point)-from).dot(ray)/length2,0.f,1.f));
    ActivePed* selected=nullptr;std::optional<ragdoll::CorpseRayHit> closest;
    for(auto* corpse:corpses) {
        const auto hit=ragdoll::rayCorpse(corpse->pose,corpse->bodyCalibration,from,to,maximum,corpse->orphan ? corpse->goreGraphics->visibleParts() : 0);
        if(hit && (!closest || hit->fraction<closest->fraction)){closest=hit;selected=corpse;}
    }
    if(!selected) {
        if(nativeWasTracked){point=blockPoint;entity=blockEntity;return blocked;}
        return native;
    }
    acceptCorpseShot(*selected,*closest,scope.weapon,ray);
    corpseShotScope.contact=true;
    point={};point.point=toRwVector(closest->point);point.normal=toRwVector(closest->normal);
    constexpr std::array<unsigned char,ragdoll::PartCount> pieces{1,0,6,2,2,3,3,4,4,5,5};
    point.properties[3]=std::byte{pieces[closest->part]}; // CColPoint::pieceB, +0x23 in both games.
    if(selected->orphan) {
        if(scope.projectile && accessible(scope.projectile,0x2C,true))*reinterpret_cast<bool*>(scope.projectile+0x0C)=false;
        entity=nullptr;return false; // No fabricated or dangling native entity for independent debris.
    }
    entity=selected->ped;return true;
}
struct ScopedCorpseShot {
    CorpseShotScope saved=corpseShotScope;
    NativeWoundContact savedContact=nativeWoundContact;
    ScopedCorpseShot(void* weapon,Ped* shooter) {
        unsigned type=0;if(accessible(weapon,4))std::memcpy(&type,weapon,4);
        nativeWoundContact={};corpseShotScope={true,false,type,shooter};
    }
    ~ScopedCorpseShot(){corpseShotScope=saved;nativeWoundContact=savedContact;}
};
// Somebody shooting while he stumbles or falls. Not Tommy or Claude, whose shots
// belong to the player's crosshair, and nobody a mission script controls.
std::optional<ragdoll::GunLine> gunInHand(void* weapon,Ped* shooter) {
    if(customReactionsBlocked() || !shooter || !*address<void*>(pedPool) || shooter==address<Ped* __cdecl()>(getPlayer)() ||
       !accessible(shooter,pedInVehicle+1) || field<bool>(shooter,pedInVehicle) || !accessible(weapon,4))return {};
    const auto hand=drawnGuns.find(shooter,address<int __cdecl(Ped*)>(getPedHandle)(shooter),*address<const std::uint32_t>(gameTime));
    if(!hand || scriptPedProtected(shooter))return {};
    unsigned kind=0;std::memcpy(&kind,weapon,4);
    if(!firearmWeapon(kind) || !imageCode(weaponInfoEntry,1))return {};
    const auto* info=address<const std::byte* __cdecl(unsigned)>(weaponInfoEntry)(kind);
    if(!accessible(info,0x34))return {};
    Vec3 offset{};std::memcpy(&offset,info+0x28,sizeof(offset));
    return ragdoll::GunLine::from(*hand,toVector(offset));
}
template<class Fire> bool fireAlongBarrel(void* weapon,Ped* shooter,Vec3* source,Fire fire) {
    ScopedCorpseShot scope(weapon,shooter);
    auto gun=gunInHand(weapon,shooter);
    if(!gun)return fire(source);
    corpseShotScope.gun=&*gun;
    Vec3 muzzle=toRwVector(gun->muzzle);
    const bool result=fire(&muzzle);
    ++gunLineStats.shots;
    if(gun->turned){++gunLineStats.turned;gunLineStats.degrees+=gun->degrees;}
    return result;
}
bool __fastcall corpseInstantHook(void* weapon,void*,Ped* shooter,Vec3* source) {
    return fireAlongBarrel(weapon,shooter,source,[&](Vec3* from){return originalCorpseInstant(weapon,shooter,from);});
}
bool __fastcall corpseShotgunHook(void* weapon,void*,Ped* shooter,Vec3* source) {
    return fireAlongBarrel(weapon,shooter,source,[&](Vec3* from){return originalCorpseShotgun(weapon,shooter,from);});
}
bool __fastcall corpseRifleHook(void* weapon,void*,Ped* shooter) {
    ScopedCorpseShot scope(weapon,shooter);return originalCorpseRifle(weapon,shooter);
}
void __cdecl corpseBulletUpdateHook() {
    const auto previous=corpseShotScope;const auto contact=nativeWoundContact;nativeWoundContact={};corpseShotScope={true,true,0,nullptr};
    originalCorpseBulletUpdate();corpseShotScope=previous;nativeWoundContact=contact;
}
bool __fastcall corpseMeleeHook(void* weapon,void*,Ped* shooter,Vec3& source) {
    const bool result=originalCorpseMelee(weapon,shooter,source);
    if(customReactionsBlocked() || !goreSettings.enabled || !goreSettings.postmortem || !accessible(shooter,0x60) || !accessible(weapon,4))return result;
    unsigned type=0;std::memcpy(&type,weapon,4);if(!goreHeavyWeapon(type))return result;
    const auto forward=toVector(field<Vec3>(shooter,0x14));
    const auto origin=toRwVector(toVector(source)-forward*.18f),end=toRwVector(toVector(source)+forward*.7f);
    if(!onMap(toVector(source),2.f))return result;
    ScopedCorpseShot scope(weapon,shooter);corpseShotScope.melee=true;
    ColPoint hit{};Ped* victim=nullptr;
#ifdef CLASSIC_GTA3
    const bool extra=corpseSightHook(origin,end,hit,victim,true,true,true,true,true,false,false);
#else
    const bool extra=corpseSightHook(origin,end,hit,victim,true,true,true,true,true,false,false,true);
#endif
    (void)extra;return result || corpseShotScope.contact;
}
void installCorpseHooks() {
    if(!goreSettings.enabled || (!goreSettings.postmortem && !goreSettings.shotWounds))return;
    const auto hook=[](std::uintptr_t at,void* callback,void** trampoline) {
        return imageCode(at,5) && MH_CreateHook(address<void>(at),callback,trampoline)==MH_OK && enableHook(address<void>(at))==MH_OK;
    };
    if(!hook(corpseSightEntry,reinterpret_cast<void*>(&corpseSightHook),reinterpret_cast<void**>(&originalCorpseSight))) {
        log("Corpse bullet ray hook unavailable.\r\n");return;
    }
    unsigned installed=0;
    installed+=hook(corpseInstantEntry,reinterpret_cast<void*>(&corpseInstantHook),reinterpret_cast<void**>(&originalCorpseInstant));
    installed+=hook(corpseShotgunEntry,reinterpret_cast<void*>(&corpseShotgunHook),reinterpret_cast<void**>(&originalCorpseShotgun));
    installed+=hook(corpseRifleEntry,reinterpret_cast<void*>(&corpseRifleHook),reinterpret_cast<void**>(&originalCorpseRifle));
    installed+=hook(corpseBulletUpdate,reinterpret_cast<void*>(&corpseBulletUpdateHook),reinterpret_cast<void**>(&originalCorpseBulletUpdate));
    char message[140];std::snprintf(message,sizeof(message),"Corpse bullet hooks: ray adapter and %u/4 firearm/projectile paths installed.\r\n",installed);log(message);
    if(hook(corpseMeleeEntry,reinterpret_cast<void*>(&corpseMeleeHook),reinterpret_cast<void**>(&originalCorpseMelee)))
        log("Corpse melee contact hook installed.\r\n");
}
#undef CORPSE_SIGHT_EXTRA
#undef CORPSE_SIGHT_PASS
