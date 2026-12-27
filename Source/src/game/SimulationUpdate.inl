// Admit new falls before checking whether resting bodies should wake.
void scheduleSimulation(std::uint32_t now) {
    // v0.72: last moments hold a solver for seconds. When someone new is
    // waiting, the body with the least left to do goes limp first.
    // Two solvers are kept clear as well: a surviving NPC's stumble cannot queue.
    const auto used = activePeds.simulationCount();
    if (used + 2 > maxSimulations) {
        unsigned wanted = 1, freeing = 0;
        for (const auto& active : activePeds) if (active) {
            wanted += active->stage == Stage::WaitingForSlot || active->stage == Stage::WaitingForResume;
            freeing += active->dyingCut && active->stage == Stage::Running;
        }
        ActivePed* spare = nullptr;
        for (auto& active : activePeds) if (active && active->physics && active->stage == Stage::Running &&
            active->physics->dying() && !active->dyingCut && (!spare || active->physics->dyingLeft() < spare->physics->dyingLeft())) spare = active.get();
        if (freeing < wanted && spare) { spare->physics->endLastMoments(); spare->dyingCut = true; }
    }
    for (auto& active : activePeds) {
        if (!active) continue;
        if (active->stage == Stage::WaitingForSlot) activePeds.reserve(*active, now);
        else if (active->stage == Stage::WaitingForResume) activePeds.resume(*active);
    }
    // A multi-kill may capture every visible victim in one scene pass. Start
    // one solver per update, retaining every other capture for the next frame.
    // Initial static collision gets priority over background refreshes.
    for(auto& active:activePeds)if(active && active->stage==Stage::Captured && frameWork.startRagdoll()) {
        if(!beginSimulation(*active)){releaseLivingFall(*active);active.reset();}
    }
    assignSimulationDetail(address<Ped* __cdecl()>(getPlayer)(), now);
    if(frameWork.collisionAvailable()) {
        ActivePed* oldest=nullptr;float selectedMovement=0;
        for(auto& active:activePeds)if(active && worldRefreshDue(*active,now)) {
            const float moved=(bodyCentre(active->pose)-active->worldSampleCentre).length2();
            if(!oldest || ragdoll::collisionRefreshBefore(moved,now-active->worldSampleAt,selectedMovement,now-oldest->worldSampleAt)) {
                oldest=active.get();selectedMovement=moved;
            }
        }
        if(oldest)syncWorldColliders(*oldest);
    }
}

void stepSimulation(ActivePed& actor, std::uint32_t now, std::uint32_t elapsed) {
    if (!actor.physics || elapsed == 0 || elapsed >= 250u) return;
    const float dt = static_cast<float>(std::min(elapsed, std::uint32_t{50})) * .001f;
    if((actor.playerStunt || actor.riderFlight) && actor.living && !scriptPedProtected(actor.ped) && field<unsigned>(actor.ped,pedState)==fallingState) {
        if(nativePlayerStanding(actor.ped)) {
            if(!actor.playerGroundedAt)actor.playerGroundedAt=now;
        } else actor.playerGroundedAt=0;
        // A short rolling hold lets the visible body land before
        // get-up. If the plugin releases, this expires by itself.
        const std::uint32_t recoveryHold=now+300u;
        std::memcpy(reinterpret_cast<std::byte*>(actor.ped)+pedGetUpTimer,&recoveryHold,sizeof(recoveryHold));
    }
    else if(actor.living && actor.nativeFallen && !scriptPedProtected(actor.ped) && now-actor.queuedAt<5000u &&
            field<unsigned>(actor.ped,pedState)==fallingState) {
        // v0.79: the same for NPCs. The game's own two seconds are often up
        // while the body still rolls, and then it gets up wherever that is.
        const std::uint32_t recoveryHold=now+300u;
        std::memcpy(reinterpret_cast<std::byte*>(actor.ped)+pedGetUpTimer,&recoveryHold,sizeof(recoveryHold));
    }
    syncGroundSupport(actor);
    syncVehicleColliders(actor,now);
    if (actor.background && actor.vehicleNearby) {
        actor.background=false;
        actor.physics->setBackgroundSolver(false);
    }
    if(actor.background)++backgroundSteps;
    if (actor.living && actor.livingStagger && actor.impact.grip!=ragdoll::Grip::None &&
        equippedGrip(actor.ped)!=actor.impact.grip) {
        actor.physics->releaseGrip();
        actor.impact.grip=ragdoll::Grip::None;
    }
    {PerformanceScope cost(PerfArea::Physics);actor.physics->advance(dt);}
    const auto nextPose = actor.physics->bonePose();
    actor.tips = ragdoll::transformPoseTips(actor.pose, nextPose, actor.tips);
    actor.pose = nextPose;
    reportFall(actor, now);
    if (activePeds.retainIfSettled(actor, now, actor.physics->settled(), actor.background ? 350u : 800u))
        log("Corpse settled: render pose retained; physics slot released.\r\n");
}

// v0.80: a body that slipped through or off everything is let go. It used to
// fall on until it was off the map.
bool leftTheWorld(ActivePed& actor, std::uint32_t elapsed) {
    if (!actor.physics || actor.player || elapsed == 0 || elapsed >= 250u) return false;
    const auto body = bodyCentre(actor.pose), speed = actor.physics->linearVelocity();
    if (!actor.lost.update(worldMap, body.x(), body.y(), body.z(), -speed.z(), !actor.groundMissing, elapsed * .001f)) return false;
    char message[170];
    std::snprintf(message, sizeof(message), "Body left the world and was released: at %.0f %.0f %.0f, moving %.0f %.0f %.0f m/s, no floor for %.1f s.\r\n",
                  body.x(), body.y(), body.z(), speed.x(), speed.y(), speed.z(), actor.lost.airborne);
    log(message);
    return true;
}

void updateSimulatedPeds(std::uint32_t now, std::uint32_t elapsed) {
    for (auto& active : activePeds) {
        if (!active) continue;
        NativePhase phase("ragdoll simulation step",active->ped,active->handle,active->player);
        if (active->stage == Stage::GettingUp) {
            if (activePeds.recoveryFinished(*active, now)) {
                log("Living ragdoll released to native recovery.\r\n");
                active.reset();
            }
            continue;
        }
        stepSimulation(*active, now, elapsed);
        if (leftTheWorld(*active, elapsed)) {
            releaseLivingFall(*active);
            active.reset();
            continue;
        }
        updateStandingPhase(*active, now);
        recoverWithoutNativeFall(*active, now);
        tickGoreBlood(*active, now);
        recoverFromNativeFall(*active, now);
    }
}
