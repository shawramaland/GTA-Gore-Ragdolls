// Native vehicle routines own seat references, objectives and the in-vehicle
// flag. Hooks only observe completed ejections; physics starts on a later tick.
#ifndef CLASSIC_GTA3
struct PendingRider {
    Ped* ped=nullptr;Clump* clump=nullptr;Ped* vehicle=nullptr;int handle=-1;
    std::uint32_t time=0;btVector3 velocity{0,0,0};bool bike=false;
};
std::array<PendingRider,maxDamageRecords> pendingRiders{};
using BikeExit=Ped* (__thiscall*)(Ped*,unsigned,unsigned char,Ped*,bool);
using CarExit=Ped* (__thiscall*)(Ped*,unsigned,unsigned short,Ped*);
BikeExit originalBikeExit=nullptr;
CarExit originalCarExit=nullptr;

bool riderOwnsSeat(Ped* vehicle,Ped* ped) {
    if(!accessible(vehicle,0x1D0))return false;
    if(field<Ped*>(vehicle,vehicleDriver)==ped)return true;
    // CVehicle::m_apPassengers[8], Plugin-SDK VC, immediately after pDriver.
    for(unsigned i=0;i<8;++i)if(field<Ped*>(vehicle,vehicleDriver+4+i*4)==ped)return true;
    return false;
}
void clearPendingRiders(){pendingRiders.fill({});}
PendingRider riderBeforeExit(Ped* vehicle,Ped* ped,bool bike) {
    PendingRider notice;
    if(!runtimeLifecycle.accepting() || !ped || !accessible(ped,pedInVehicle+1) ||
       !customPedAllowed(ped) || ped==address<Ped* __cdecl()>(getPlayer)() ||
       !field<bool>(ped,pedInVehicle) || field<Ped*>(ped,pedVehicle)!=vehicle || !riderOwnsSeat(vehicle,ped))return notice;
    notice.ped=ped;notice.vehicle=vehicle;notice.clump=field<Clump*>(ped,0x4C);
    notice.handle=address<int __cdecl(Ped*)>(getPedHandle)(ped);
    notice.time=*address<const std::uint32_t>(gameTime);notice.bike=bike;
    notice.velocity=toVector(field<Vec3>(vehicle,moveSpeed))*50.f;
    return notice;
}
void rememberRiderExit(PendingRider notice) {
    if(!notice.ped || notice.handle<0 || !notice.clump || !*address<void*>(pedPool) ||
       address<Ped* __cdecl(int)>(getPedByHandle)(notice.handle)!=notice.ped ||
       field<Clump*>(notice.ped,0x4C)!=notice.clump)return;
    // Retain the native launch as well as forward vehicle momentum. A bounded
    // vector rejects corrupt snapshots instead of feeding NaNs to Bullet.
    const auto nativeVelocity=toVector(field<Vec3>(notice.ped,moveSpeed))*50.f;
    if(!field<bool>(notice.ped,pedInVehicle) && std::isfinite(nativeVelocity.length2())) {
        notice.velocity=notice.velocity*.7f+nativeVelocity*.3f;
        notice.velocity.setZ(nativeVelocity.z());
    }
    const auto speed=notice.velocity.length();
    if(!std::isfinite(speed))return;
    if(speed>40.f)notice.velocity*=40.f/speed;
    auto slot=std::find_if(pendingRiders.begin(),pendingRiders.end(),[&](const auto& item){
        return item.ped==notice.ped && item.handle==notice.handle && item.clump==notice.clump;});
    if(slot==pendingRiders.end())slot=std::find_if(pendingRiders.begin(),pendingRiders.end(),[&](const auto& item){
        return !item.ped || notice.time-item.time>750u;});
    if(slot!=pendingRiders.end())*slot=notice;
}
Ped* __fastcall bikeExitHook(Ped* bike,void*,unsigned weapon,unsigned char direction,Ped* ped,bool getBackOn) {
    const auto notice=riderBeforeExit(bike,ped,true);
    auto* result=originalBikeExit(bike,weapon,direction,ped,getBackOn);
    // Drowning keeps the game's water/death handling.
    if(weapon!=43u)rememberRiderExit(notice);
    return result;
}
Ped* __fastcall carExitHook(Ped* car,void*,unsigned weapon,unsigned short door,Ped* ped) {
    const auto notice=riderBeforeExit(car,ped,false);
    auto* result=originalCarExit(car,weapon,door,ped);
    rememberRiderExit(notice);return result;
}
void noteSeatedRiderDamage(Ped* ped,Ped* source,unsigned weapon,float amount,unsigned piece,unsigned char localDirection) {
    if(!accessible(ped,pedInVehicle+1) || !field<bool>(ped,pedInVehicle))return;
    auto* vehicle=field<Ped*>(ped,pedVehicle);
    if(!accessible(vehicle,0x2A0) || !imageCode(vehicleAppearance,1) ||
       address<int __thiscall(Ped*)>(vehicleAppearance)(vehicle)!=2)return;
    const auto notice=riderBeforeExit(vehicle,ped,true);
    rememberRiderExit(notice);
    if(!notice.ped || notice.handle<0)return;
    auto direction=-toVector(field<Vec3>(ped,0x14));
    if(source && source!=ped && accessible(source,0x40))direction=toVector(field<Vec3>(ped,0x34))-toVector(field<Vec3>(source,0x34));
    else {const auto right=toVector(field<Vec3>(ped,0x04)),forward=toVector(field<Vec3>(ped,0x14));
        const std::array<btVector3,4> directions{-forward,right,forward,-right};direction=directions[localDirection&3u];}
    ragdoll::Impact impact{firearmWeapon(weapon) ? ragdoll::ImpactKind::Gunshot : ragdoll::ImpactKind::Vehicle,
        direction,notice.velocity,std::isfinite(amount) ? std::clamp(amount/75.f,.2f,1.f) : .65f,woundPart(piece)};
    impact.continuingFall=true;impact.buckshot=weapon>=shotgun && weapon<=lastShotgun;
    rememberHit(ped,notice.handle,notice.time,impact,true,false);
}
void processPendingRiders(std::uint32_t now) {
    for(auto& pending:pendingRiders) {
        if(!pending.ped)continue;
        auto* ped=pending.ped;
        ragdoll::RiderSnapshot f;f.age=now-pending.time;
        f.sameIdentity=*address<void*>(pedPool) && address<Ped* __cdecl(int)>(getPedByHandle)(pending.handle)==ped &&
            accessible(ped,pedInVehicle+1) && field<Clump*>(ped,0x4C)==pending.clump;
        if(!f.sameIdentity){pending={};continue;}
        f.blocked=!customPedAllowed(ped) || *address<const bool>(cutsceneRunning);
        f.player=ped==address<Ped* __cdecl()>(getPlayer)();
        f.health=field<float>(ped,pedHealth);f.nativeDead=dyingOrDead(ped);
        f.nativeFalling=field<unsigned>(ped,pedState)==fallingState;
        f.inVehicle=field<bool>(ped,pedInVehicle);f.bike=pending.bike;
        f.scriptProtected=scriptPedProtected(ped);f.speedSquared=pending.velocity.length2();
        f.capacity=activePeds.hasSimulationSlot() && activePeds.emptySlot()!=activePeds.end();
        f.sameSeat=f.inVehicle && field<Ped*>(ped,pedVehicle)==pending.vehicle && riderOwnsSeat(pending.vehicle,ped);
        auto action=ragdoll::riderAction(f);
        if(action==ragdoll::RiderAction::Wait)continue;
        if(action==ragdoll::RiderAction::EjectBike) {
            // Snapshot the record: the native cleanup re-enters our exit hook.
            const auto saved=pending;
            if(!originalBikeExit){pending={};continue;}
            originalBikeExit(saved.vehicle,rammed,0,ped,false);
            if(!*address<void*>(pedPool) || address<Ped* __cdecl(int)>(getPedByHandle)(saved.handle)!=ped ||
               field<Clump*>(ped,0x4C)!=saved.clump || field<bool>(ped,pedInVehicle) || riderOwnsSeat(saved.vehicle,ped)) {
                pending={};continue;
            }
            pending=saved;
            f.inVehicle=false;f.nativeDead=dyingOrDead(ped);f.health=field<float>(ped,pedHealth);
            action=ragdoll::riderAction(f);
        }
        if(action!=ragdoll::RiderAction::LivingFall && action!=ragdoll::RiderAction::Death) {pending={};continue;}
        const auto saved=pending;pending={};
        bool already=false;for(const auto& active:activePeds)if(active && active->ped==ped && active->handle==saved.handle)already=true;
        if(already)continue;
        ragdoll::Impact impact{ragdoll::ImpactKind::Vehicle,saved.velocity.length2()>.001f ? saved.velocity.normalized() : btVector3(0,0,1),
            saved.velocity,.65f};
        impact.continuingFall=true;
        if(const auto* hit=recentHit(ped,now);hit && hit->handle==saved.handle) {
            impact=hit->impact;impact.velocity=saved.velocity;impact.continuingFall=true;
        }
        rememberHit(ped,saved.handle,now,impact,action==ragdoll::RiderAction::Death,false);
        if(action==ragdoll::RiderAction::Death) {
            if(queueRagdoll(ped,saved.handle,toVector(field<Vec3>(ped,0x34))-impact.direction,false))
                log("NPC vehicle death queued after native seat cleanup; rider momentum retained.\r\n");
            continue;
        }
        auto slot=activePeds.emptySlot();if(slot==activePeds.end() || !activePeds.hasSimulationSlot())continue;
        auto target=std::make_unique<ActivePed>();target->ped=ped;target->clump=saved.clump;target->handle=saved.handle;
        target->queuedAt=now;target->manual=false;target->living=true;target->riderFlight=true;
        target->impact=impact;target->standingHeight=1.04f;target->groundedAtImpact=false;
        btTransform space;
        if(!captureModelPose(*target,getSkeleton(saved.clump),space) ||
           (target->pose[ragdoll::Hips].getOrigin()-toVector(field<Vec3>(ped,0x34))).length2()>9.f ||
           !activePeds.reserve(*target,now))continue;
        target->stage=Stage::Captured;target->drawCapturedPose=true;*slot=std::move(target);
        log("NPC rider ragdoll queued after native ejection; health preserved.\r\n");
    }
}
void installRiderHooks() {
    void* trampoline=nullptr;
    if(imageCode(knockOffBike,5) && MH_CreateHook(address<void>(knockOffBike),reinterpret_cast<void*>(&bikeExitHook),&trampoline)==MH_OK) {
        originalBikeExit=reinterpret_cast<BikeExit>(trampoline);
        if(enableHook(address<void>(knockOffBike))!=MH_OK){MH_RemoveHook(address<void>(knockOffBike));originalBikeExit=nullptr;}
    }
    if(imageCode(knockOutCar,5) && MH_CreateHook(address<void>(knockOutCar),reinterpret_cast<void*>(&carExitHook),&trampoline)==MH_OK) {
        originalCarExit=reinterpret_cast<CarExit>(trampoline);
        if(enableHook(address<void>(knockOutCar))!=MH_OK){MH_RemoveHook(address<void>(knockOutCar));originalCarExit=nullptr;}
    }
    log(originalBikeExit ? "NPC bike rider handover enabled: native seat cleanup, then living/dead ragdoll.\r\n" :
        "NPC bike rider hook unavailable; native handling retained.\r\n");
}
#else
void clearPendingRiders(){}
void processPendingRiders(std::uint32_t){}
void noteSeatedRiderDamage(Ped*,Ped*,unsigned,float,unsigned,unsigned char){}
void installRiderHooks(){}
#endif
