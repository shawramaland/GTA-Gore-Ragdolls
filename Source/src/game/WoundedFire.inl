// English 1.0 CWeapon::Fire and CPed::m_pPointGunAt / m_pSeekTarget,
// checked against the public Plugin-SDK layouts for both games.
#ifdef CLASSIC_GTA3
constexpr std::uintptr_t nativeFireEntry=0x55C380;
constexpr unsigned pointAtOffset=0x49C, seekOffset=0x30C;
#else
constexpr std::uintptr_t nativeFireEntry=0x5D45E0;
constexpr unsigned pointAtOffset=0x508, seekOffset=0x3A4;
#endif

// Never point an NPC at a new target. Only sample a live fight with the
// player before the native damage response can clear its aiming fields.
ragdoll::WoundedFire captureWoundedFire(Ped* ped, Ped* source, ragdoll::Grip grip) {
    ragdoll::WoundedFire out;
    if (grip==ragdoll::Grip::None || !ragdoll::euphoriaTuning().woundedFire ||
        storyProtection.onMission() || scriptPedProtected(ped) || !source || source==ped ||
        source!=address<Ped* __cdecl()>(getPlayer)() || !*address<void*>(pedPool) ||
        !accessible(ped,pointAtOffset+4) || !imageCode(nativeFireEntry,5)) return out;
    const auto aim=field<Ped*>(ped,pointAtOffset);
    if (aim!=source && (aim || field<Ped*>(ped,seekOffset)!=source)) return out;
    const auto gun=readEquippedGun(ped);
    if (!gun || !ragdoll::returnFireWeapon(iiiGuns,gun->kind) ||
        !gun->clip || !gun->total || gun->state>1) return out;
    out.initial=*gun;
    out.playerHandle=address<int __cdecl(Ped*)>(getPedHandle)(source);
    return out;
}

bool returnFireClear(const btVector3& muzzle,const btVector3& aim,Ped* player) {
    if (!imageCode(corpseSightEntry,5) || !onMap(muzzle) || !onMap(aim)) return false;
    const auto ray=originalCorpseSight ? originalCorpseSight : reinterpret_cast<CorpseSight>(corpseSightEntry);
    const auto from=toRwVector(muzzle), to=toRwVector(aim);
    ColPoint contact{}; Ped* entity=nullptr;
#ifdef CLASSIC_GTA3
    const bool blocked=ray(from,to,contact,entity,true,true,true,true,true,false,false);
#else
    const bool blocked=ray(from,to,contact,entity,true,true,true,true,true,false,false,false);
#endif
    return blocked && entity==player;
}

// Called once the solver iteration and position sync have finished. Fire can
// synchronously invoke damage and render hooks, so keep no references across it.
void updateWoundedFire(std::uint32_t now) {
    if (gunLineStats.shots && now-gunLineStats.since>=5000u) {
        char message[150];
        std::snprintf(message,sizeof(message),"Shots while stumbling or falling: %u, %u followed the barrel away from the target, %.0f degrees on average.\r\n",
            gunLineStats.shots,gunLineStats.turned,gunLineStats.turned ? gunLineStats.degrees/gunLineStats.turned : 0.f);
        log(message);gunLineStats={0,0,0.f,now};
    }
    static bool dispatching=false;
    const auto& tune=ragdoll::euphoriaTuning();
    if (dispatching || !tune.enabled || !tune.physicalStagger || !tune.livingStagger ||
        !tune.woundAim || !tune.woundedFire || !*address<void*>(pedPool) || corpseShotScope.active) return;
    const auto lookup=address<Ped* __cdecl(int)>(getPedByHandle);
    for (auto& entry : activePeds) {
        if (!entry || !entry->returnShot.active()) continue;
        auto& actor=*entry;
        auto& shot=actor.returnShot;
        if (!actor.living || !actor.livingStagger || actor.orphan || actor.player || actor.manual ||
            actor.missionCorpse || actor.cuts || actor.requestedCuts || storyProtection.onMission() ||
            now-actor.queuedAt>2700u || actor.stage==Stage::GettingUp) { shot.cancel(); continue; }
        if (actor.stage!=Stage::Running || !actor.physics) continue;
        Ped* player=address<Ped* __cdecl()>(getPlayer)();
        Ped* ped=actor.ped;
        if (!player || !ped || player==ped || lookup(shot.playerHandle)!=player || lookup(actor.handle)!=ped ||
            !accessible(ped,pointAtOffset+4) || !accessible(player,pedInVehicle+1) ||
            field<Clump*>(ped,0x4C)!=actor.clump || scriptPedProtected(ped) || !customPedAllowed(ped) ||
            dyingOrDead(ped) || dyingOrDead(player) || !(field<float>(ped,pedHealth)>0.f) ||
            !(field<float>(player,pedHealth)>0.f) || field<bool>(ped,pedInVehicle) || field<bool>(player,pedInVehicle)) {
            shot.cancel(); continue;
        }
        const auto& feedback=actor.physics->fallFeedback();
        const auto current=readEquippedGun(ped);
        const auto state=field<unsigned>(ped,pedState);
        const auto aimedAt=field<Ped*>(ped,pointAtOffset), seeking=field<Ped*>(ped,seekOffset);
        if (!current || (aimedAt && aimedAt!=player) || (seeking && seeking!=player) ||
            (state>=airborneState && state!=fallingState) || actor.impact.grip==ragdoll::Grip::None) {
            shot.cancel(); continue;
        }
        const bool onFloor=feedback.behaviour==ragdoll::Behaviour::OnGround;
        const bool allowed=onFloor ? actor.nativeFallen && state==fallingState :
            actor.standingPhase && (aimedAt==player || seeking==player);
        const auto hand=actor.tips.rightHand;
        const auto aim=toVector(field<Vec3>(player,0x34))+btVector3(0,0,.20f);
        const auto shoulder=actor.pose[ragdoll::RightUpperArm].getOrigin();
        const bool linedUp=allowed && ragdoll::returnFireAligned(feedback,actor.impact.grip,shoulder,hand,aim,actor.impact.aimDirection);
        if (!shot.align(now,now-actor.queuedAt,*current,linedUp)) continue;
        if (!returnFireClear(hand,aim,player)) continue;
        auto* weapon=reinterpret_cast<std::byte*>(ped)+gunInventory+current->slot*0x18;
        if (!accessible(weapon,0x18,true) || !imageCode(nativeFireEntry,5)) { shot.cancel(); continue; }
        auto source=toRwVector(hand);
        shot.cancel(); // at most one attempt for this stagger, even on a rejected shot
        const int handle=actor.handle;
        const auto started=actor.queuedAt;
        dispatching=true;
        const bool fired=reinterpret_cast<CorpseFire2>(nativeFireEntry)(weapon,ped,&source);
        dispatching=false;
        if (fired) for (auto& currentActor:activePeds) {
            if (currentActor && currentActor->handle==handle && currentActor->queuedAt==started &&
                currentActor->ped==ped && currentActor->living && currentActor->physics) {
                currentActor->physics->weaponDischarged();
                break;
            }
        }
        log(!fired ? "Wounded fire declined by native weapon.\r\n" :
            onFloor ? "Wounded NPC fired from the ground.\r\n" : "Wounded NPC fired during a stagger.\r\n");
        return;
    }
}
