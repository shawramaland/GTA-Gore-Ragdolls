// A single handover snapshots the visible pose before freeing its solver.
// Callers must consume any references to physics feedback first.
void startRecovery(ActivePed& actor, std::uint32_t now, const char* message) {
    if (activePeds.beginRecovery(actor, now)) log(message);
}

void recordDeathDuringFall(ActivePed& actor, std::uint32_t now) {
    actor.living = false;
    const auto* hit = recentHit(actor.ped, now);
    const bool launched = hit && hit->fatal &&
        (hit->impact.kind == ragdoll::ImpactKind::Explosion || hit->impact.kind == ragdoll::ImpactKind::Vehicle);
    if (actor.stage == Stage::GettingUp || (launched && actor.simulationStarted)) {
        actor.impact = hit && hit->fatal ? hit->impact : ragdoll::Impact{};
        activePeds.requestResume(actor);
        actor.drawCapturedPose = true;
        actor.physics.reset();
        actor.initialMotion = {};
    } else if (launched) {
        // A fatal hit can arrive before the first skeleton capture.
        // Keep the capture reservation instead of resuming empty data.
        actor.impact = hit->impact;
        actor.useTransitionPose = false;
        actor.initialMotion = {};
    }
    if (actor.physics) actor.physics->setVitality(0.f);
    log("Fallen pedestrian died: ragdoll continues as a corpse.\r\n");
}

void refreshActivePeds(std::uint32_t now) {
    for (auto& active : activePeds) {
        if (!active) continue;
        if(!keepMissionCorpse(*active,now)){active.reset();continue;}
        if((active->player || active->ped==address<Ped* __cdecl()>(getPlayer)()) && !keepPlayerRagdoll(*active,now)){active.reset();continue;}
        if(active->orphan) {
            if(!*address<void*>(pedPool) || now-active->fragmentTouched>=goreSettings.fragmentSeconds*1000u) {
                log("Detached-piece retention expired.\r\n");active.reset();
            }
            continue;
        }
        const auto getPed = address<Ped* __cdecl(int)>(getPedByHandle);
        if (!*address<void*>(pedPool) || getPed(active->handle) != active->ped ||
            field<Clump*>(active->ped, 0x4C) != active->clump ||
            field<bool>(active->ped, pedInVehicle)) {
            if (!active->drewPose) log("Target changed before the ragdoll pose was drawn.\r\n");
            if(!retainFragments(*active,now))active.reset();
            continue;
        }
        if (active->living && (dyingOrDead(active->ped) || field<float>(active->ped, pedHealth) <= 0.f)) {
            recordDeathDuringFall(*active, now);
        }
        if (!active->living && (!active->manual || active->simulationStarted) && !dyingOrDead(active->ped)) {
            if(!retainFragments(*active,now))active.reset();
            continue;
        }
        if (active->living && active->stage == Stage::Running &&
            field<unsigned>(active->ped, pedState) == getUpState) {
            startRecovery(*active, now, "Living ragdoll blending into native get-up.\r\n");
        }
        if (active->living && active->nativeFallen && active->stage == Stage::Running &&
            field<unsigned>(active->ped, pedState) != fallingState) {
            active.reset();
            continue;
        }
        if (activePeds.captureExpired(*active, now)) {
            log("Ragdoll skipped: selected pedestrian did not reach the renderer.\r\n");
            active.reset();
        }
    }
}

// A living stagger starts under native standing AI. Only request a native
// fall once balance is actually lost.
void updateStandingPhase(ActivePed& actor, std::uint32_t now) {
    if (!actor.living || !actor.standingPhase || !actor.physics || actor.stage != Stage::Running) return;
    const auto& feedback = actor.physics->fallFeedback();
    const auto state = field<unsigned>(actor.ped, pedState);
    if (feedback.behaviour != ragdoll::Behaviour::Stagger || state >= airborneState) {
        // It is going down, or the game has knocked it down itself.
        // From here this is the living fall that already existed.
        actor.standingPhase = false;
        actor.standingEndedAt = now;
        // If the game knocked it down while the body was still on its
        // feet, the body has to follow: nothing left to stand on.
        if (feedback.behaviour == ragdoll::Behaviour::Stagger) actor.physics->setReflexStrength(0.f);
        if (state != fallingState && state < airborneState)
            address<void __thiscall(Ped*, int, int, unsigned char)>(setFall)(actor.ped, 2000, 27, 1);
        actor.nativeFallen = field<unsigned>(actor.ped, pedState) == fallingState;
        log(actor.nativeFallen ? "Living stagger lost its balance: living fall continues with health preserved.\r\n" :
                                   "Living stagger lost its balance; the game did not take the fall state.\r\n");
    } else {
        // The body is where the ped is; keep the ped from walking away
        // from under it while it stumbles.
        if (field<unsigned>(actor.ped, pedMoveState) > 1u && imageCode(setMoveState, 1) && imageCode(setMoveAnim, 1)) {
            address<void __thiscall(Ped*, unsigned)>(setMoveState)(actor.ped, 1u);
            address<void __thiscall(Ped*)>(setMoveAnim)(actor.ped);
        }
        if (feedback.standing && now - actor.queuedAt > 300u) {
            syncRagdollPositions();
            // feedback belongs to the solver. Read it before releasing the solver.
            char message[224];
            std::snprintf(message, sizeof(message),
                          "Living stagger caught its balance after %u steps and %.2f s (lower ankle started %.0f cm above the floor, rose %.0f cm): blending back to the game's animation.\r\n",
                          actor.staggerSteps, (now - actor.queuedAt) * .001f, feedback.startAnkle * 100.f, feedback.startRise * 100.f);
            startRecovery(actor, now, message);
        }
    }
}

void recoverWithoutNativeFall(ActivePed& actor, std::uint32_t now) {
    if (!actor.living || !actor.livingStagger || actor.standingPhase || actor.nativeFallen ||
        !actor.physics || actor.stage != Stage::Running || !actor.standingEndedAt) return;
    const auto elapsed = now - actor.standingEndedAt;
    if (elapsed <= 1200u || (elapsed <= 4000u && !actor.physics->readyToGetUp())) return;
    syncRagdollPositions();
    startRecovery(actor, now, "Living stagger released without a native get-up.\r\n");
}

// v0.79. The game refuses to start the get-up animation while the ped touches
// a vehicle: it leaves him lying there, tries again every frame, and hurts the
// player meanwhile. A crash throws people down right next to one. A wall is no
// better place to stand up in. Look for the nearest free floor first.
bool roomToStand(Ped* ped, const btVector3& root) {
    if (!onMap(root, 1.f)) return false;
    // By value, like the game's own CVector. Buildings, vehicles and objects.
    using Sphere = void* (__cdecl*)(Vec3, float, void*, bool, bool, bool, bool, bool, bool);
    const auto touching = address<std::remove_pointer_t<Sphere>>(worldSphere);
    return !touching(toRwVector(root + btVector3(0, 0, .10f)), .40f, ped, true, true, false, true, false, false) &&
           !touching(toRwVector(root - btVector3(0, 0, .45f)), .38f, ped, true, true, false, true, false, false);
}
void clearGetUpSpot(ActivePed& actor) {
    if (!imageCode(worldSphere, 5) || !imageCode(clearSight, 1) || actor.standingHeight < .5f) return;
    const auto root = toVector(field<Vec3>(actor.ped, 0x34));
    const auto body = bodyCentre(actor.pose);
    btVector3 floor, normal;
    if (!sampleGround(btVector3(body.x(), body.y(), std::max(root.z(), body.z())), floor, normal, 4.f)) return;
    const auto rootAt = [&](const btVector3& ground) { return ground + btVector3(0, 0, actor.standingHeight); };
    // The game also remembers the last vehicle he touched, and that alone stops
    // the get-up seven frames out of eight. It clears the field itself, the
    // same way, as soon as he gets up.
    void* const nobody = nullptr;
    const auto forget = [&] { std::memcpy(reinterpret_cast<std::byte*>(actor.ped) + collidingEntity, &nobody, sizeof(nobody)); };
    if (roomToStand(actor.ped, rootAt(floor))) { forget(); return; }
    const auto clear = address<bool __cdecl(const Vec3&, const Vec3&, bool, bool, bool, bool, bool, bool, bool)>(clearSight);
    const float turn = static_cast<float>(static_cast<unsigned>(actor.handle) % 8u) * .7854f;
    for (const float reach : {.35f, .65f, .95f, 1.3f, 1.7f, 2.2f}) for (int k = 0; k < 8; ++k) {
        const float angle = turn + (k & 1 ? -1.f : 1.f) * ((k + 1) / 2) * .7854f;
        const btVector3 beside = body + btVector3(std::cos(angle), std::sin(angle), 0) * reach;
        btVector3 ground;
        if (!sampleGround(btVector3(beside.x(), beside.y(), floor.z() + .8f), ground, normal, 2.f) || std::abs(ground.z() - floor.z()) > .6f) continue;
        const auto spot = rootAt(ground);
        if (!onMap(spot, 1.f) || !onMap(body)) continue;
        // Not through a wall to the other side of it. A car in between is fine.
        if (!clear(toRwVector(body + btVector3(0, 0, .25f)), toRwVector(spot - btVector3(0, 0, .3f)), true, false, false, false, false, false, false) ||
            !roomToStand(actor.ped, spot) || !placePedAt(actor.ped, spot)) continue;
        forget();
        char message[150];
        std::snprintf(message, sizeof(message), "%s would have got up inside a wall or a vehicle: moved %.1f m to free ground first.\r\n",
                      actor.player ? "The player" : "An NPC", (spot - root).length());
        log(message);
        return;
    }
    log("No free ground within two metres for getting up; native position kept.\r\n");
}

void recoverFromNativeFall(ActivePed& actor, std::uint32_t now) {
    if (!actor.living || !actor.nativeFallen || actor.stage != Stage::Running ||
        !actor.physics || scriptPedProtected(actor.ped)) return;
    const auto elapsed = now - actor.queuedAt;
    const bool ready = actor.playerStunt || actor.riderFlight
        ? ragdoll::playerStuntCanRecover(now, actor.queuedAt, actor.playerGroundedAt,
              nativePlayerStanding(actor.ped), actor.physics->readyToGetUp(),
              static_cast<std::uint32_t>(actor.physics->restSeconds() * 1000.f)) ||
              // Wedged and trembling: nine seconds are enough.
              (elapsed > 9000u && actor.physics->linearVelocity().length() < 1.5f)
        : elapsed > 5000u || (elapsed > 1200u && actor.physics->readyToGetUp());
    if (!ready) return;
    syncRagdollPositions();
    if (actor.playerSyncFailed) return;
    clearGetUpSpot(actor);
    address<void __thiscall(Ped*)>(setGetUp)(actor.ped);
    if (field<unsigned>(actor.ped, pedState) == getUpState)
        startRecovery(actor, now, "Living ragdoll blending into native get-up.\r\n");
}
