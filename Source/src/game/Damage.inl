void startShotStagger(HitNotice& hit, ShotStaggerPose seed, const btVector3& approach,
                      std::uint32_t now) {
    if (!customPedAllowed(hit.ped)) return;
    if (hit.lastPose && now - hit.lastPoseAt <= 120u) {
        seed = {*hit.lastPose, hit.lastTips, hit.poseRoot};
    }
    const auto root = toVector(field<Vec3>(hit.ped, 0x34));
    const auto displacement = root - seed.root;
    if (!(displacement.length2() < .75f * .75f)) return;
    translateReactionPose(seed.pose, seed.tips, displacement);
    seed.root = root;

    const auto hips = seed.pose[ragdoll::Hips].getOrigin();
    btVector3 floor, normal;
    if (!sampleGround(hips, floor, normal, 2.f)) return;
    const float height = normal.dot(hips - floor);
    if (!(height > .58f && height < 1.27f) ||
        normal.dot(seed.pose[ragdoll::Chest].getOrigin() - hips) < .13f) return;

    auto impact = hit.impact;
    if (approach.length2() < 100.f) impact.velocity = approach;
    ragdoll::beginShotStagger(hit.balance, seed.pose, seed.tips, impact, root, floor, normal);
    hit.shotStagger = seed;
    hit.feetCaptured = true;
    hit.floorChecked = true;
    hit.balanceTime = now;
    hit.lastPose = seed.pose;
    hit.lastTips = seed.tips;
    hit.lastPoseAt = now;
    hit.poseRoot = root;
    log("Gunshot stagger started before ragdoll handoff.\r\n");
}

bool observeMissionDamage(Ped* ped,Ped* source,unsigned weapon,float amount,
                          unsigned piece,unsigned char localDirection) {
    const auto before=field<float>(ped,pedHealth), armour=field<float>(ped,pedArmour);
    const auto handle=address<int __cdecl(Ped*)>(getPedHandle)(ped);
    const auto clump=field<Clump*>(ped,0x4C);
    const auto now=*address<const std::uint32_t>(gameTime);
    const auto approach=toVector(field<Vec3>(ped,moveSpeed))*50.f;
    const bool grounded=field<unsigned>(ped,pedState)<airborneState;
    const auto bulletPose=firearmWeapon(weapon) && goreSettings.shotWounds ? goreBoneAtHit(ped,woundPart(piece)) : std::optional<btTransform>{};
    std::optional<ShotStaggerPose> seed;
    if(before>0.f && clump && handle>=0) {
        if(auto* previous=recentMissionHit(ped,now);previous && !previous->fatal && previous->seed && now-previous->seedAt<=120u)
            seed=previous->seed;
        else {
            ActivePed capture{}; capture.ped=ped;capture.clump=clump;btTransform space;
            if(captureModelPose(capture,getSkeleton(clump),space))
                seed=ShotStaggerPose{capture.pose,capture.tips,toVector(field<Vec3>(ped,0x34))};
        }
    }
    // Read around exactly one native damage call. No damage interception,
    // health/state/objective writes, native fall calls or custom cuts.
    const bool result=originalDamage(ped,source,weapon,amount,piece,localDirection);
    if(handle<0 || !*address<void*>(pedPool) || address<Ped* __cdecl(int)>(getPedByHandle)(handle)!=ped ||
       !missionVisualActorAllowed(ped) || field<Clump*>(ped,0x4C)!=clump || !clump)return result;
    const auto health=field<float>(ped,pedHealth);
    if(!(before>0.f) || !std::isfinite(health) ||
       !(health<before || field<float>(ped,pedArmour)<armour))return result;
    if(health<before && firearmWeapon(weapon))recordDamagingBulletWound(ped,source,woundPart(piece),bulletPose,localDirection,goreHeavyWeapon(weapon));
    // A positive-health actor may have been revived and hit again between
    // updates. Retire only cache markers here, never an in-use actor record.
    for(std::size_t i=0;i<missionCorpseVisitCount;++i) {
        auto& visit=missionCorpseVisits[i];
        if(visit.ped==ped && visit.handle==handle && visit.clump==clump)visit.ped=nullptr;
    }
    const auto root=toVector(field<Vec3>(ped,0x34));
    const auto right=toVector(field<Vec3>(ped,0x04)),forward=toVector(field<Vec3>(ped,0x14));
    const std::array<btVector3,4> directions{-forward,right,forward,-right};
    auto direction=directions[localDirection&3u];
    if(source && source!=ped && accessible(source,0x40)) {
        const auto delta=root-toVector(field<Vec3>(source,0x34));
        if(delta.length2()>.001f && delta.length2()<1e6f)direction=delta;
    }
    const float strength=std::isfinite(amount) ? std::clamp(amount/75.f,.20f,1.f) : .35f;
    auto impact=readImpact(ped,root-direction,false);
    if(blastContext.active || goreExplosiveWeapon(weapon))
        impact=blastImpact(blastContext.active ? root-blastContext.centre : direction,strength);
    else if(firearmWeapon(weapon)) {
        direction.setZ(0);
        const auto& tuning=ragdoll::euphoriaTuning();
        const auto travel=ragdoll::shotApproach(approach,impact.velocity,grounded && tuning.enabled && tuning.preShotMomentum);
        impact={ragdoll::ImpactKind::Gunshot,direction,travel,strength,woundPart(piece)};
        impact.buckshot=weapon>=shotgun && weapon<=lastShotgun;
    } else if(weapon<firstGun && weapon!=rammed && weapon!=runOver)
        impact={ragdoll::ImpactKind::Shove,direction,impact.velocity,strength,woundPart(piece)};
    auto* notice=recentMissionHit(ped,now);
    if(!notice)notice=&missionHits[nextMissionHit++%missionHits.size()];
    *notice={ped,clump,handle,now,impact,seed,health<=0.f,false,now};
    return result;
}

bool __fastcall damageHook(Ped* ped, void*, Ped* source, unsigned weapon, float amount,
                           unsigned piece, unsigned char localDirection) {
    if (!customPedAllowed(ped)) {
        if(missionVisualActorAllowed(ped))return observeMissionDamage(ped,source,weapon,amount,piece,localDirection);
        return originalDamage(ped,source,weapon,amount,piece,localDirection);
    }
    const auto before = field<float>(ped, pedHealth);
    const auto armour = field<float>(ped, pedArmour);
    const bool wasAlive = !dyingOrDead(ped) && before > 0.f;
    const auto stateBeforeDamage = field<unsigned>(ped, pedState);
    const bool wasGrounded = stateBeforeDamage < airborneState;
    const bool gore=goreEligible(ped) && field<Clump*>(ped,0x4C);
    const auto wound=woundPart(piece);
    std::optional<btTransform> woundPose,headPose;
    const auto rootBefore=toVector(field<Vec3>(ped,0x34));
    const auto approach=toVector(field<Vec3>(ped,moveSpeed))*50.f;
    const auto& tuning=ragdoll::euphoriaTuning();
    const auto grip=wasAlive && wasGrounded && tuning.enabled && tuning.woundAim &&
        firearmWeapon(weapon) && ragdoll::combatState(stateBeforeDamage)
        ? equippedGrip(ped) : ragdoll::Grip::None;
    const auto aimBefore=toVector(field<Vec3>(ped,0x14));
    const auto returnShot=captureWoundedFire(ped,source,grip);
    auto* clumpBefore=field<Clump*>(ped,0x4C);
    std::optional<ShotStaggerPose> staggerSeed;
    if (wasAlive && wasGrounded && firearmWeapon(weapon) && !goreExplosiveWeapon(weapon) &&
        !blastContext.active && wound != ragdoll::Head && clumpBefore &&
        *address<void*>(pedPool) &&
        !field<bool>(ped, pedInVehicle) &&
        ped != address<Ped* __cdecl()>(getPlayer)() &&
        std::none_of(activePeds.begin(), activePeds.end(), [ped](const auto& active) {
            return active && active->ped == ped;
        })) {
        ActivePed beforeHit{};
        beforeHit.ped = ped;
        beforeHit.clump = clumpBefore;
        btTransform space;
        if (captureModelPose(beforeHit, getSkeleton(clumpBefore), space)) {
            staggerSeed = ShotStaggerPose{beforeHit.pose, beforeHit.tips, rootBefore};
        }
    }
    if (gore && (firearmWeapon(weapon) || goreHeavyWeapon(weapon) || goreExplosiveWeapon(weapon) || blastContext.active)) {
        woundPose=goreBoneAtHit(ped,wound);
        headPose=wound==ragdoll::Head ? woundPose : goreBoneAtHit(ped,ragdoll::Head);
    }
    if(!woundPose && firearmWeapon(weapon) && (goreSettings.shotWounds || goreSettings.wallSplatter || goreSettings.growingPools))woundPose=goreBoneAtHit(ped,wound);
    const auto previousGore=goreDamageContext;
    goreDamageContext={ped,gore && goreSettings.dismember && goreNativeReady &&
        (goreHeavyWeapon(weapon) || wound==ragdoll::Head || blastContext.active || goreExplosiveWeapon(weapon)),0};
    const auto result = originalDamage(ped, source, weapon, amount, piece, localDirection);
    const auto intercepted=goreDamageContext.cuts; goreDamageContext=previousGore;
    if (!customPedAllowed(ped)) return result;
    std::optional<btVector3> confirmedPoint;
    if(firearmWeapon(weapon) && (field<float>(ped,pedHealth)<before || !wasAlive))
        confirmedPoint=recordDamagingBulletWound(ped,source,wound,woundPose,localDirection,goreHeavyWeapon(weapon));
    if(wasAlive && field<bool>(ped,pedInVehicle) &&
       (dyingOrDead(ped) || field<float>(ped,pedHealth)<=0.f))noteSeatedRiderDamage(ped,source,weapon,amount,piece,localDirection);
    if ((!wasAlive && !gore) || field<bool>(ped, pedInVehicle) || !field<Clump*>(ped, 0x4C) ||
        !*address<void*>(pedPool)) return result;

    const bool fatal = dyingOrDead(ped) || field<float>(ped, pedHealth) <= 0.f;
    const bool damaged=field<float>(ped,pedHealth)<before || field<float>(ped,pedArmour)<armour;
    if (wasAlive && !fatal && !damaged) return result;
    if (!wasAlive && !firearmWeapon(weapon) && !goreHeavyWeapon(weapon) &&
        !goreExplosiveWeapon(weapon) && !blastContext.active) return result;

    const auto position = toVector(field<Vec3>(ped, 0x34));
    const auto right = toVector(field<Vec3>(ped, 0x04));
    const auto forward = toVector(field<Vec3>(ped, 0x14));
    const std::array<btVector3, 4> directions{-forward, right, forward, -right};
    auto direction = directions[localDirection & 3u];
    auto origin = position - direction;
    if (source && source != ped && accessible(source, 0x40)) {
        const auto from = toVector(field<Vec3>(source, 0x34));
        const auto away = position - from;
        if (away.length2() > .001f && away.length2() < 1e6f) {
            origin = from;
            direction = away;
        }
    }
    const auto strength = std::isfinite(amount) ? std::clamp(amount / 75.f, .20f, 1.f) : .35f;
    auto impact = readImpact(ped, origin, false);
    if (goreExplosiveWeapon(weapon) || blastContext.active) {
        if (blastContext.active) direction = position - blastContext.centre;
        impact = blastImpact(direction, std::clamp(amount / 230.f, .18f, 1.f));
    } else if (firearmWeapon(weapon)) {
        direction.setZ(0);
        const auto travel=ragdoll::shotApproach(approach,impact.velocity,
            wasAlive && wasGrounded && tuning.enabled && tuning.preShotMomentum);
        impact = {ragdoll::ImpactKind::Gunshot, direction, travel, strength, woundPart(piece)};
        if (tuning.enabled && tuning.stagedCollapse && confirmedPoint) {
            impact.hasPoint=true;
            impact.point=*confirmedPoint;
        }
        if (!fatal && grip!=ragdoll::Grip::None && staggerSeed) {
            impact.grip=grip;
            // Preserve the NPC's own firing line even if hit by a third party.
            const auto extension=staggerSeed->tips.rightHand-staggerSeed->pose[ragdoll::RightUpperArm].getOrigin();
            impact.aimDirection=extension.dot(aimBefore)>.22f && extension.length2()<1.f &&
                std::abs(extension.z())<.25f ? extension : aimBefore;
        }
        impact.buckshot = weapon >= shotgun && weapon <= lastShotgun;
    } else if (weapon != rammed && weapon != runOver && weapon < firstGun) {
        direction.setZ(0);
        impact = {ragdoll::ImpactKind::Shove, direction, impact.velocity, strength};
    }
    const auto getHandle = address<int __cdecl(Ped*)>(getPedHandle);
    const auto handle = getHandle(ped);
    if (handle >= 0) {
        const bool shotgunKnockdown = impact.buckshot &&
            (stateBeforeDamage == fallingState || field<unsigned>(ped, pedState) == fallingState);
        const auto now=*address<const std::uint32_t>(gameTime);
        if (wasAlive) rememberHit(ped, handle, now, impact, fatal, wasGrounded || shotgunKnockdown);
        if (gore) {
            const bool explosive=impact.kind==ragdoll::ImpactKind::Explosion;
            const bool cuttingWeapon=firearmWeapon(weapon) || goreHeavyWeapon(weapon) || explosive;
            const auto cuts=goreSettings.dismember && goreNativeReady && cuttingWeapon ? static_cast<ragdoll::CutMask>(intercepted |
                ragdoll::chooseCuts(wound,fatal,goreHeavyWeapon(weapon),explosive,strength,static_cast<std::uint32_t>(handle))) : 0;
            if (fatal && cuttingWeapon) {
                char message[144];
                std::snprintf(message,sizeof(message),"Gore hit rule: weapon %u region %u cuts 0x%X.\r\n",weapon,piece,static_cast<unsigned>(cuts));
                log(message);
            }
            if (auto* hit=recentHit(ped,now); hit && wasAlive) {
                hit->goreCuts|=cuts; hit->goreHead=headPose; hit->goreHeadRoot=rootBefore;
            }
            for (auto& active:activePeds) if (active && active->ped==ped && active->handle==handle) {
                active->requestedCuts|=cuts;
                if(wasAlive && firearmWeapon(weapon) && (cuts&~active->cuts)) {
                    auto cutting=impact;cutting.severingCuts=cuts&~active->cuts;
                    if(active->physics) {
                        if(active->physics->severingShot(cutting))log("Fresh severing shot pushed an existing ragdoll torso.\r\n");
                    } else if(active->simulationStarted) active->pendingSeveringShot=cutting;
                    else active->impact=impact;
                }
                if (headPose) { active->goreHead=headPose; active->goreHeadRoot=rootBefore; }
            }
            // A corpse ray already emitted its spray. Native-only dead hits
            // get their burst from the world event when that pass is active.
            const bool deadBullet=!wasAlive && firearmWeapon(weapon);
            const bool rayHandled=deadBullet && std::any_of(activePeds.begin(),activePeds.end(),[ped,now](const auto& a) {
                return a && !a->orphan && a->ped==ped && a->lastCorpseShot && now-a->lastCorpseShot<70u;
            });
            if (woundPose && !rayHandled && !(deadBullet && fragmentRendererActive && (goreSettings.wallSplatter || goreSettings.growingPools)) &&
                (before>field<float>(ped,pedHealth) || !wasAlive) &&
                (firearmWeapon(weapon) || goreHeavyWeapon(weapon) || explosive)) {
                unsigned count=(fatal ? 12u : 4u)*goreSettings.multiplier;
                if(explosive && fatal && wasAlive && impact.kind==ragdoll::ImpactKind::Explosion) {
                    const auto chest=rootBefore+btVector3(0,0,.25f);
                    blastBlood(chest,blastContext.active ? chest-blastContext.centre : direction,cuts!=0,now,handle);
                }
                // Fold the floor event's spray into this impact, respecting
                // the existing particle cap. The decal still lands separately.
                if(firearmWeapon(weapon) && worldBloodEvents.markBurst(static_cast<std::uint32_t>(handle),now))
                    count+=7u;
                emitGoreBlood(confirmedPoint.value_or(woundPose->getOrigin()),direction,count);
            }
        }
        if (wasAlive && impact.kind == ragdoll::ImpactKind::Gunshot) {
            auto* hit = recentHit(ped, now);
            if (hit && hit->handle == handle) {
                if (hit->shotStagger && (hit->goreCuts || wound == ragdoll::Head)) {
                    hit->cancelStagger();
                } else if (staggerSeed && wound != ragdoll::Head && !hit->shotStagger && !hit->goreCuts &&
                           field<Clump*>(ped,0x4C) == clumpBefore &&
                           (dyingOrDead(ped) || field<unsigned>(ped,pedState) == fallingState)) {
                    // With PhysicalStagger the dying body keeps its feet inside
                    // the simulation instead of in a displayed pose, so later
                    // bullets, walls and cars can still act on it.
                    const auto& behaviour = ragdoll::euphoriaTuning();
                    if (!(behaviour.enabled && behaviour.physicalStagger && dyingOrDead(ped)))
                        startShotStagger(*hit, *staggerSeed, approach, now);
                }
            }
        }
        // ---- v0.58: surviving hits on the simulated body -------------------
        const auto& layer = ragdoll::euphoriaTuning();
        if (layer.enabled && layer.physicalStagger && wasAlive && impact.kind == ragdoll::ImpactKind::Gunshot) {
            auto* hit = recentHit(ped, now);
            ActivePed* body = nullptr;
            for (auto& active : activePeds) if (active && active->ped == ped && active->handle == handle) body = active.get();
            if (body && body->living && body->livingStagger && damaged) {
                // Already simulated: this bullet goes to the body, which is
                // driven again and has less left to stand on.
                if (hit && hit->handle == handle) hit->queued = true;
                // Even hits arriving inside the physical impulse throttle
                // can take the gun out of action.
                if (wound==ragdoll::Head || wound==ragdoll::RightUpperArm ||
                    (body->impact.grip==ragdoll::Grip::LongGun && wound==ragdoll::LeftUpperArm)) {
                    body->returnShot.cancel();
                    if (body->physics) body->physics->releaseGrip();
                    body->impact.grip=ragdoll::Grip::None;
                }
                if (body->physics && (!body->lastLivingShot || now - body->lastLivingShot >= 70u)) {
                    body->lastLivingShot = now;
                    body->physics->setReflexStrength(livingStrength(ped));
                    const float impulse = weapon >= shotgun && weapon <= lastShotgun ? 6.f : goreHeavyWeapon(weapon) ? 4.f : 2.f;
                    const auto joint=body->pose[wound].getOrigin();
                    body->physics->hit(wound, impact.hasPoint && (impact.point-joint).length2()<.55f*.55f ?
                        impact.point : joint, impact.direction, impulse);
                    if (!body->loggedLivingShot) {
                        body->loggedLivingShot = true;
                        log("Living stagger: a further bullet was delivered to the simulated body.\r\n");
                    }
                }
            } else if (!body && hit && hit->handle == handle && staggerSeed && !hit->goreCuts && !hit->shotStagger &&
                       field<Clump*>(ped,0x4C) == clumpBefore) {
                if (fatal) {
                    hit->deathSeed = staggerSeed;
                    hit->deathSeedAt = now;
                } else if (layer.livingStagger && damaged && field<unsigned>(ped,pedState) < airborneState) {
                    queueLivingStagger(*hit, *staggerSeed, approach, now, returnShot);
                }
            }
        }
    }
    return result;
}
