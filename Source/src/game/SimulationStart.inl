bool queueRagdoll(Ped* ped, int handle, const btVector3& origin, bool manual, bool player = false,
                  ragdoll::CutMask testCuts=0) {
    if (!customPoseAllowed(ped)) return false;
    if(!ped || handle<0 || !*address<void*>(pedPool) || address<Ped* __cdecl(int)>(getPedByHandle)(handle)!=ped)return false;
    player=player || ped==address<Ped* __cdecl()>(getPlayer)();
    if (scriptPedProtected(ped) && (manual || testCuts)) return false;
    const bool missionCorpse=missionCorpseAllowed(ped);
    if(missionCorpse && (manual || player || testCuts))return false;
    if(player) {
        if(!goreSettings.playerDeathRagdoll)return false;
        NativePhase phase("player death capture queue",ped,handle,true);
        ragdoll::PlayerDeathSnapshot snapshot;snapshot.phase=playerPhase(ped);snapshot.health=field<float>(ped,pedHealth);
        snapshot.nativeRoot=toVector(field<Vec3>(ped,0x34));snapshot.inVehicle=field<bool>(ped,pedInVehicle);snapshot.cutscene=*address<const bool>(cutsceneRunning);
        if(!ragdoll::mayStartPlayerDeath(snapshot))return false;
    }
    for (const auto& active : activePeds) {
        if (active && active->handle == handle) {
            if(active->ped!=ped || active->clump!=field<Clump*>(ped,0x4C))continue;
            if(active->missionCorpse!=missionCorpse)return false;
            active->player|=player;
            if(testCuts && goreEligible(ped) && goreSettings.dismember && goreNativeReady) {
                active->requestedCuts|=testCuts;
                if(!dyingOrDead(ped))address<void __thiscall(Ped*)>(setDead)(ped);
                active->living=false;active->manual=true;
            }
            return true;
        }
    }
    if(missionCorpse) {
        if(missionCorpseVisitCount==missionCorpseVisits.size())return false;
        for(std::size_t i=0;i<missionCorpseVisitCount;++i) {
            const auto& visit=missionCorpseVisits[i];
            if(visit.ped==ped && visit.handle==handle && visit.clump==field<Clump*>(ped,0x4C))return false;
        }
    }
    auto slot = activePeds.emptySlot();
    if (slot == activePeds.end()) {
        log("Ragdoll pose capacity reached: preserving existing pedestrian poses.\r\n");
        return false;
    }
    auto target = std::make_unique<ActivePed>();
    target->handle = handle;
    target->ped = ped;
    target->clump = field<Clump*>(ped, 0x4C);
    target->queuedAt = *address<const std::uint32_t>(gameTime);
    const auto* hit = (manual || missionCorpse) ? nullptr : recentHit(ped, target->queuedAt);
    target->impact = hit && hit->handle == handle ? hit->impact : readImpact(ped, origin, manual);
    target->groundedAtImpact = manual ? field<unsigned>(ped, pedState) < airborneState :
                                       hit && hit->handle == handle && hit->groundedAtImpact;
    target->manual = manual;
    target->player = player;
    target->missionCorpse=missionCorpse;
    if(missionCorpse) {
        target->missionCorpseGuard={target->queuedAt,toVector(field<Vec3>(ped,0x34))};
        // No custom damage, cuts, hit staging, native fall or root writes.
        target->impact={};
        if(const auto* visual=recentMissionHit(ped,target->queuedAt);visual && visual->fatal) {
            target->impact=visual->impact;
            if(visual->seed && target->queuedAt-visual->seedAt<=120u) {
                const auto delta=toVector(field<Vec3>(ped,0x34))-visual->seed->root;
                if(delta.length2()<.75f*.75f) {
                    target->fallSeed=visual->seed->pose;target->seedTips=visual->seed->tips;
                    translateReactionPose(target->fallSeed,target->seedTips,delta);
                    target->useTransitionPose=true;target->transitionPoseAt=visual->seedAt;
                }
            }
        }
        target->groundedAtImpact=false;
        missionCorpseVisits[missionCorpseVisitCount++]={ped,target->clump,handle};
        log("Mission death visual queued during native DYING/DEAD; hit momentum kept, script root preserved.\r\n");
    }
    if(player){target->playerDeath={target->queuedAt,toVector(field<Vec3>(ped,0x34))};log("Player dying-phase capture queued; native root protected.\r\n");}
    if (hit && hit->handle==handle) {
        target->requestedCuts=hit->goreCuts; target->goreHead=hit->goreHead; target->goreHeadRoot=hit->goreHeadRoot;
    }
    if (testCuts && goreEligible(ped) && goreSettings.dismember && goreNativeReady) {
        target->requestedCuts=testCuts;
        target->impact.kind=ragdoll::ImpactKind::Gunshot;
        target->impact.buckshot=true; target->impact.strength=.85f;
    }
    if (hit && !manual && hit->handle == handle && hit->groundedAtImpact && recoveryKind(hit->impact.kind) &&
        seedRecentReaction(*target, *hit)) {
        if (hit->balance.shotCollapse && hit->drawn) {
            target->impact.continuingFall = true;
            target->impact.velocity = hit->balance.momentum;
            log("Gunshot stagger handed off to ragdoll.\r\n");
        }
        if (target->initialMotion.valid) target->impact.velocity = target->initialMotion.translation;
        log("Death handover preserved the last living reaction pose.\r\n");
    } else if (hit && !manual && hit->handle == handle && hit->fatal && hit->groundedAtImpact && hit->deathSeed &&
               target->queuedAt - hit->deathSeedAt <= 250u && ragdoll::euphoriaTuning().enabled &&
               ragdoll::euphoriaTuning().physicalStagger) {
        // v0.58: start from the pose the ped had when the bullet arrived.
        const auto displacement = toVector(field<Vec3>(ped, 0x34)) - hit->deathSeed->root;
        if (displacement.length2() < 1.f) {
            target->fallSeed = hit->deathSeed->pose;
            target->seedTips = hit->deathSeed->tips;
            translateReactionPose(target->fallSeed, target->seedTips, displacement);
            target->initialMotion = {};
            target->useTransitionPose = true;
            target->transitionPoseAt = target->queuedAt;
            log("Fatal hit: ragdoll starts from the pose at the instant of the bullet.\r\n");
        }
    }
    if (!activePeds.reserve(*target, target->queuedAt))
        log("Physics slots busy: pedestrian queued without replacing another pose.\r\n");
    *slot = std::move(target);
    return true;
}

bool queueLivingFall(HitNotice& hit) {
    if (!customPedAllowed(hit.ped)) return false;
    if(hit.ped==address<Ped* __cdecl()>(getPlayer)())return false; // Player flight has its own living lifecycle.
    // Script NPCs can use the full physical living-fall controller whenever
    // native damage/AI has put them into a fall. Do not overwrite an escort's
    // scripted state merely because the visual balance controller lost a step.
    if (scriptPedProtected(hit.ped) && field<unsigned>(hit.ped,pedState)!=fallingState) return false;
    if (hit.queued || hit.fatal || !hit.lastPose || !hit.groundedAtImpact ||
        !imageCode(setFall, 1) || !imageCode(setGetUp, 1)) return false;
    for (const auto& active : activePeds) {
        if (active && active->handle == hit.handle) return false;
    }
    auto slot = activePeds.emptySlot();
    if (slot == activePeds.end() || !activePeds.hasSimulationSlot()) return false;
    auto target = std::make_unique<ActivePed>();
    target->ped = hit.ped;
    target->clump = hit.clump;
    target->handle = hit.handle;
    target->queuedAt = *address<const std::uint32_t>(gameTime);
    target->manual = false;
    target->living = true;
    target->groundedAtImpact = true;
    target->impact = hit.impact;
    target->impact.velocity = hit.balance.momentum;
    target->impact.continuingFall = true;
    if (!seedRecentReaction(*target, hit)) return false;
    if (target->initialMotion.valid) target->impact.velocity = target->initialMotion.translation;
    if (!activePeds.reserve(*target, target->queuedAt)) return false;
    *slot = std::move(target);
    hit.queued = true;
    log("Balance recovery failed: living ragdoll queued.\r\n");
    char message[128];
    std::snprintf(message, sizeof(message), "Fall after %u catch attempts, %u planted steps; accumulated strain %.2f.\r\n",
                  hit.balance.steps, hit.balance.landedSteps, hit.balance.strain);
    log(message);
    return true;
}

// v0.58: a surviving hit on a standing NPC. The body is simulated from the
// pose it had in the instant before the bullet, and the game is left to think
// the ped is standing where the body is. Nothing native is called here.
bool queueLivingStagger(HitNotice& hit, const ShotStaggerPose& seed, const btVector3& approach, std::uint32_t now, const ragdoll::WoundedFire& shot) {
    if (!customPedAllowed(hit.ped) || scriptPedProtected(hit.ped)) return false;
    if (hit.ped == address<Ped* __cdecl()>(getPlayer)()) return false;
    if (hit.queued || hit.fatal || !hit.groundedAtImpact || !imageCode(setFall, 1) || !imageCode(setGetUp, 1)) return false;
    for (const auto& active : activePeds) {
        if (active && (active->handle == hit.handle || active->ped == hit.ped)) return false;
    }
    auto slot = activePeds.emptySlot();
    if (slot == activePeds.end() || !activePeds.hasSimulationSlot()) return false;
    auto target = std::make_unique<ActivePed>();
    target->ped = hit.ped;
    target->clump = hit.clump;
    target->handle = hit.handle;
    target->queuedAt = now;
    target->manual = false;
    target->living = true;
    target->livingStagger = true;
    target->returnShot = shot;
    target->groundedAtImpact = true;
    target->impact = hit.impact;
    target->impact.velocity = btVector3(approach.x(), approach.y(), 0.f);
    if (!(target->impact.velocity.length2() < 12.f * 12.f)) target->impact.velocity.setZero();
    target->impact.continuingFall = false;
    target->fallSeed = seed.pose;
    target->seedTips = seed.tips;
    target->initialMotion = {};
    target->useTransitionPose = true;
    target->transitionPoseAt = now;
    if (!activePeds.reserve(*target, now)) return false;
    *slot = std::move(target);
    hit.queued = true;
    return true;
}

void prepareCapturedPose(ActivePed& target) {
    if (target.useTransitionPose && *address<const std::uint32_t>(gameTime) - target.transitionPoseAt > 120u) {
        target.useTransitionPose = false;
        target.initialMotion = {};
    }
    if (target.useTransitionPose) {
        target.pose = target.fallSeed;
        target.tips = target.seedTips;
        target.drawCapturedPose = true;
        return;
    }
    if (!target.groundedAtImpact || !recoveryKind(target.impact.kind)) return;
    btVector3 ground, normal;
    if (!sampleGround(target.pose[ragdoll::Hips].getOrigin(), ground, normal, 2.f)) return;
    const auto highestAnkle = [&] {
        return std::max(normal.dot(target.tips.leftFoot - ground), normal.dot(target.tips.rightFoot - ground));
    };
    const float before = highestAnkle();
    target.drawCapturedPose = ragdoll::settleGroundedLegs(target.pose, target.tips, ground, normal);
    if (target.drawCapturedPose) {
        char message[128];
        std::snprintf(message, sizeof(message), "Grounded fall pose prepared. Highest ankle %.2f to %.2f m.\r\n",
                      before, highestAnkle());
        log(message);
    }
}
