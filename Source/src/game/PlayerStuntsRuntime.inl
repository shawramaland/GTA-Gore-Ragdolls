ragdoll::PlayerStuntDetector playerStuntDetector;

bool nativePlayerStanding(Ped* player) {return (field<unsigned char>(player,pedStandingFlags)&1u)!=0;}

bool queuePlayerStunt(Ped* player,int handle,const ragdoll::PlayerStuntEvent& event) {
    if(!player || handle<0 || !customPedAllowed(player) || field<bool>(player,pedInVehicle) ||
       dyingOrDead(player) || !(field<float>(player,pedHealth)>0.f) || *address<const bool>(cutsceneRunning))return false;
    for(const auto& active:activePeds)if(active && active->ped==player)return false;
    auto slot=activePeds.emptySlot();if(slot==activePeds.end() || !activePeds.hasSimulationSlot())return false;
    if(!imageCode(setFall,1) || !imageCode(setGetUp,1))return false;
    NativePhase phase("living player flight queue",player,handle,true);
    auto target=std::make_unique<ActivePed>();
    target->ped=player;target->handle=handle;target->clump=field<Clump*>(player,0x4C);
    target->queuedAt=*address<const std::uint32_t>(gameTime);
    target->manual=false;target->player=true;target->living=true;target->playerStunt=true;
    target->playerStuntGuard={target->queuedAt,toVector(field<Vec3>(player,0x34))};
    target->impact.kind=event.kind==ragdoll::PlayerStunt::HighFall ? ragdoll::ImpactKind::Collapse : ragdoll::ImpactKind::Vehicle;
    target->impact.direction=event.velocity.length2()>.001f ? event.velocity.normalized() : btVector3(0,0,-1);
    target->impact.velocity=event.velocity;target->impact.strength=event.strength;
    target->impact.continuingFall=true;target->impact.vitality=1;target->impact.playerFlight=true;
    target->groundedAtImpact=false;
    // Native pedestrian feet clearance is 1.04 m (III/VC FEET_OFFSET).
    // Do not derive it from height above the ground during a high fall.
    target->standingHeight=1.04f;
    if(!activePeds.reserve(*target,target->queuedAt))return false;
    btTransform space;
    if(captureModelPose(*target,getSkeleton(target->clump),space) &&
       (target->pose[ragdoll::Hips].getOrigin()-toVector(field<Vec3>(player,0x34))).length2()<.36f) {
        target->stage=Stage::Captured;target->drawCapturedPose=true;
        log("Player pose captured before fall-state handover; no render wait required.\r\n");
    }
    // SetFall is deferred to beginSimulation. A hidden/unrendered player whose
    // capture times out must not be left in a forced fall by an empty record.
    *slot=std::move(target);
    log("Player stunt queued: ");log(ragdoll::playerStuntName(event.kind));log(".\r\n");
    return true;
}

#ifndef CLASSIC_GTA3
std::optional<btVector3> playerEjectionPoint(Ped* vehicle,bool bike) {
    if(!accessible(vehicle,0x2A0))return {};
    const void* const* models=nullptr;std::memcpy(&models,address<const void>(modelInfoTableOperand),4);
    const int model=field<short>(vehicle,0x5C);
    if(!models || model<0 || model>16383 || !accessible(models+model,4))return {};
    const auto* info=static_cast<const std::byte*>(models[model]);if(!accessible(info,0x20))return {};
    const std::byte* collision=nullptr;std::memcpy(&collision,info+0x1C,4);
    if(!accessible(collision,colBounds+2*sizeof(Vec3)))return {};
    Vec3 minimum,maximum;std::memcpy(&minimum,collision+colBounds,sizeof(minimum));
    std::memcpy(&maximum,collision+colBounds+sizeof(minimum),sizeof(maximum));
    const auto lo=toVector(minimum),hi=toVector(maximum);
    if(!std::isfinite(lo.length2()) || !std::isfinite(hi.length2()) ||
       !(hi.x()-lo.x()>.5f && hi.x()-lo.x()<3.5f && hi.y()-lo.y()>1.f && hi.y()-lo.y()<7.f &&
         hi.z()-lo.z()>.4f && hi.z()-lo.z()<3.f))return {};
    btTransform placement;if(!readTransform(field<RwMatrix>(vehicle,0x04),placement) ||
        placement.getBasis().getColumn(2).z()<.25f)return {};
    // Start above the forward cabin/handlebars, clear of the coarse vehicle
    // collision box. The native exit routine still owns driver/seat cleanup.
    const auto point=placement*btVector3(bike ? 0.f : -.15f,std::max(.5f,hi.y()*.35f),hi.z()+.60f);
    if(!(point.x()>worldMinX+4 && point.x()<worldMaxX-4 && point.y()>-1996 && point.y()<1996 && point.z()>-80 && point.z()<400))return {};
    const auto start=placement*btVector3(0,0,hi.z()+.8f);
    const auto clear=address<bool __cdecl(const Vec3&,const Vec3&,bool,bool,bool,bool,bool,bool,bool)>(clearSight);
    if(!imageCode(clearSight,1) || !onMap(start,1.f))return {};
    for(const auto& offset:{btVector3(0,0,0),btVector3(.3f,0,0),btVector3(-.3f,0,0),btVector3(0,0,.35f),btVector3(0,0,-.35f)})
        if(!clear(toRwVector(start),toRwVector(point+offset),true,false,false,true,false,false,false))return {};
    return point;
}
bool ejectPlayerForCrash(Ped* player,Ped* vehicle,const ragdoll::PlayerStuntEvent& event) {
    const bool bike=event.kind==ragdoll::PlayerStunt::BikeCrash;
    const auto entry=bike ? knockOffBike : knockOutCar;
    if(!imageCode(entry,1) || !field<void*>(player,sectorEntries) || !activePeds.hasSimulationSlot() ||
       activePeds.emptySlot()==activePeds.end() || field<Ped*>(vehicle,vehicleDriver)!=player)return false;
    const auto point=playerEjectionPoint(vehicle,bike);if(!point)return false;
    NativePhase phase("native player crash ejection",player,address<int __cdecl(Ped*)>(getPedHandle)(player),true);
    if(bike)address<void __thiscall(Ped*,unsigned,unsigned char,Ped*,bool)>(knockOffBike)(vehicle,0,0,player,false);
    else address<Ped* __thiscall(Ped*,unsigned,unsigned short,Ped*)>(knockOutCar)(vehicle,0,15,player);
    if(field<bool>(player,pedInVehicle) || field<Ped*>(vehicle,vehicleDriver)==player) {
        log("Player crash ejection skipped: native driver/seat handover did not complete.\r\n");return false;
    }
    if(!placePedAt(player,*point))return false;
    const auto motion=toRwVector(event.velocity/50.f);
    std::memcpy(reinterpret_cast<std::byte*>(player)+moveSpeed,&motion,sizeof(motion));
    // This flag alone is needed because a collision may still have marked
    // the seated ped standing. Native gravity/landing now handles the flight.
    auto* standing=reinterpret_cast<unsigned char*>(player)+pedStandingFlags;
    *standing&=static_cast<unsigned char>(~1u);
    log("Player ejected through native vehicle cleanup; pre-impact momentum carried forward.\r\n");
    return true;
}
#endif

void processPlayerStunts(Ped* player,int handle,std::uint32_t now) {
    ragdoll::PlayerStuntFrame frame;frame.now=now;frame.player=reinterpret_cast<std::uintptr_t>(player);
    frame.valid=player && handle>=0 && accessible(player,pedInVehicle+1) && field<Clump*>(player,0x4C);
    if(!frame.valid){playerStuntDetector.reset();return;}
    const auto state=field<unsigned>(player,pedState);
    frame.health=field<float>(player,pedHealth);frame.inVehicle=field<bool>(player,pedInVehicle);
    frame.blocked=*address<const bool>(cutsceneRunning) || *address<const bool>(userPause) || *address<const bool>(codePause) || dyingOrDead(player);
    frame.position=toVector(field<Vec3>(player,0x34));frame.velocity=toVector(field<Vec3>(player,moveSpeed))*50.f;
    frame.standing=nativePlayerStanding(player);frame.falling=state==fallingState;
    frame.canFall=state<=airborneState || state==fallingState;
    for(const auto& active:activePeds)if(active && active->ped==player)frame.alreadyActive=true;
    Ped* vehicle=nullptr;
#ifndef CLASSIC_GTA3
    if(frame.inVehicle) {
        vehicle=field<Ped*>(player,pedVehicle);
        if(accessible(vehicle,0x2A0) && imageCode(vehicleAppearance,1)) {
            frame.vehicle=reinterpret_cast<std::uintptr_t>(vehicle);
            const int kind=address<int __thiscall(Ped*)>(vehicleAppearance)(vehicle);
            frame.kind=kind==1 ? ragdoll::StuntVehicle::Car : kind==2 ? ragdoll::StuntVehicle::Bike : ragdoll::StuntVehicle::Other;
            frame.driver=state==50u && field<Ped*>(vehicle,vehicleDriver)==player;
            frame.vehicleVelocity=toVector(field<Vec3>(vehicle,moveSpeed))*50.f;
            const float impulse=field<float>(vehicle,vehicleDamageImpulse);
            frame.collision=std::isfinite(impulse) && impulse>1.f && field<void*>(vehicle,collisionEntity);
        }
    }
#endif
    if(!frame.inVehicle && !frame.alreadyActive && goreSettings.playerStunts.highFalls && frame.canFall &&
       !frame.standing && frame.velocity.z()<-2.f) {
        btVector3 floor,normal;frame.floorKnown=sampleGround(frame.position,floor,normal,512.f);
        if(frame.floorKnown)frame.clearance=frame.position.z()-floor.z();
    }
    const auto event=playerStuntDetector.update(frame,goreSettings.playerStunts);
    if(event.carDecision!=ragdoll::CarCrashDecision::None) {
        static std::uint32_t lastCarReport=0;
        if(event.carDecision==ragdoll::CarCrashDecision::Eject || !lastCarReport || now<lastCarReport || now-lastCarReport>=1500u) {
            lastCarReport=now;const float loss=event.speedBefore-event.speedAfter;
            const float percent=event.speedBefore>.001f ? loss/event.speedBefore*100.f : 0.f;
            const char* reason=event.carDecision==ragdoll::CarCrashDecision::Eject ? "severe impact, eject" :
                event.carDecision==ragdoll::CarCrashDecision::TooSlow ? "below minimum speed, stay in car" : "insufficient real speed loss, stay in car";
            char message[200];std::snprintf(message,sizeof(message),"Car impact: %.0f -> %.0f km/h; loss %.0f km/h (%.0f%%): %s.\r\n",
                event.speedBefore*3.6f,event.speedAfter*3.6f,loss*3.6f,percent,reason);log(message);
        }
    }
    if(event.kind==ragdoll::PlayerStunt::None)return;
    if(event.kind==ragdoll::PlayerStunt::CarCrash || event.kind==ragdoll::PlayerStunt::BikeCrash) {
#ifndef CLASSIC_GTA3
        if(!vehicle || !ejectPlayerForCrash(player,vehicle,event)) {
            log("Player crash kept native handling: no free physics slot, clear exit or supported vehicle.\r\n");return;
        }
#else
        return;
#endif
    }
    if(!queuePlayerStunt(player,handle,event))log("Player stunt kept native fall handling: capture/state or physics capacity unavailable.\r\n");
}

