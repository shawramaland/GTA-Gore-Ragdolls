void applyLivingPose(ActivePed& target, HitNotice& hit, float seconds, bool holdingWeapon) {
    const auto player = address<Ped* __cdecl()>(getPlayer)();
    const auto state = field<unsigned>(hit.ped, pedState);
    const auto hips = target.pose[ragdoll::Hips].getOrigin();
    const bool catchingFall = state == fallingState &&
        target.pose[ragdoll::Chest].getOrigin().z() - hips.z() > .13f;
    const ragdoll::BalanceRecovery* recovery = hit.shotStagger ? &hit.balance : nullptr;
    if (!recovery && hit.ped != player && hit.groundedAtImpact && recoveryKind(hit.impact.kind) &&
        (state < airborneState || catchingFall)) {
        if (!hit.feetCaptured && !hit.floorChecked) {
            hit.floorChecked = true;
            btVector3 floor, normal;
            if (sampleGround(hips, floor, normal, 2.f)) {
                const float height = hips.z() - floor.z();
                if (height > .58f && height < 1.27f) {
                    const auto root = toVector(field<Vec3>(hit.ped, 0x34));
                    ragdoll::beginBalance(hit.balance, target.pose, target.tips, hit.impact, root, floor, normal);
#ifdef CLASSIC_GTA3
                    if (hit.impact.kind == ragdoll::ImpactKind::Gunshot)
                        ragdoll::enablePredictiveBalance(hit.balance, target.pose, target.tips, hit.impact, root, floor, normal);
#else
                    ragdoll::enablePredictiveBalance(hit.balance, target.pose, target.tips, hit.impact, root, floor, normal);
                    log("Predictive balance started: mass center, foot support and capture-point stepping.\r\n");
#endif
                    hit.balanceTime = *address<const std::uint32_t>(gameTime);
                    hit.feetCaptured = true;
                    if (catchingFall) ragdoll::stopBalance(hit.balance);
                }
            }
        }
        const float height = hips.z() - hit.balance.ground;
        if (hit.feetCaptured && height > .58f && height < 1.27f) {
            auto offset = hips - toVector(field<Vec3>(hit.ped, 0x34));
            offset.setZ(0.f);
            if (offset.length2() < .18f * .18f) hit.balance.hipOffset = offset;
            recovery = &hit.balance;
        }
    }
    const auto pose = ragdoll::liveReactionPose(target.pose, target.tips, hit.impact, seconds, holdingWeapon, recovery);
    if (recovery) {
        const auto now = *address<const std::uint32_t>(gameTime);
        const float sampleSeconds = hit.lastPose ? (now-hit.lastPoseAt)*.001f : 0.f;
        if (now != hit.lastPoseAt || !hit.lastPose) {
            hit.lastMotion = hit.lastPose ?
                ragdoll::estimatePoseMotion(*hit.lastPose, pose, (now - hit.lastPoseAt) * .001f) : ragdoll::PoseMotion{};
            hit.lastPoseAt = now;
        }
        hit.lastPose = pose;
        hit.poseRoot = toVector(field<Vec3>(hit.ped, 0x34));
        const auto movedTip = [&](ragdoll::Part part, const btVector3& tip) {
            return pose[part] * (target.pose[part].inverse() * tip);
        };
        hit.lastTips = {movedTip(ragdoll::LeftForearm, target.tips.leftHand),
                        movedTip(ragdoll::RightForearm, target.tips.rightHand),
                        movedTip(ragdoll::LeftCalf, target.tips.leftFoot),
                        movedTip(ragdoll::RightCalf, target.tips.rightFoot)};
        if (sampleSeconds > 0.f)
            ragdoll::observePredictiveBalance(hit.balance, pose, hit.lastTips, hit.poseRoot, sampleSeconds);
    }
    if (recovery && !hit.loggedRaisedFoot) {
        const float before = std::max(target.tips.leftFoot.z(), target.tips.rightFoot.z()) - recovery->ground;
        if (before > .24f) {
            const auto left = pose[ragdoll::LeftCalf] *
                (target.pose[ragdoll::LeftCalf].inverse() * target.tips.leftFoot);
            const auto right = pose[ragdoll::RightCalf] *
                (target.pose[ragdoll::RightCalf].inverse() * target.tips.rightFoot);
            char message[128];
            std::snprintf(message, sizeof(message),
                          "Living hit ankle correction at %.2f s: %.2f to %.2f m.\r\n",
                          seconds, before, std::max(left.z(), right.z()) - recovery->ground);
            log(message);
            hit.loggedRaisedFoot = true;
        }
    }
    target.pose = pose;
}

bool renderLiveReaction(Ped* ped, HitNotice* hit, std::uint32_t now) {
    if (!customPedAllowed(ped)) return false;
    if (!hit || hit->queued || field<bool>(ped, pedInVehicle)) return false;
    const bool stagger = hit->staggering(now);
    if (!stagger && (hit->shotStagger || hit->fatal || dyingOrDead(ped))) return false;
    const float seconds = static_cast<float>(now - hit->time) * .001f;
    if (seconds >= ragdoll::liveReactionDuration(hit->impact.kind, &hit->balance)) return false;
    const auto getHandle = address<int __cdecl(Ped*)>(getPedHandle);
    if (getHandle(ped) != hit->handle) return false;
    ActivePed target{};
    target.handle=hit->handle;
    target.player=ped==address<Ped* __cdecl()>(getPlayer)();
    target.ped = ped;
    target.clump = hit->clump;
    const auto skeleton = getSkeleton(target.clump);
    btTransform space;
    if (!captureModelPose(target, skeleton, space)) {
        if (stagger) hit->cancelStagger();
        else hit->time = now - hitRecordLifetime;
        return false;
    }
    if (stagger) {
        const auto& seed = *hit->shotStagger;
        const auto displacement = toVector(field<Vec3>(ped, 0x34)) - seed.root;
        if (!(displacement.length2() < 2.f * 2.f)) {
            hit->cancelStagger();
            return false;
        }
        target.pose = seed.pose;
        target.tips = seed.tips;
        translateReactionPose(target.pose, target.tips, displacement);
    }
    // Prefer the free hand for the guard, so the NPC can keep its weapon grip.
#ifdef CLASSIC_GTA3
    const bool holdingWeapon = equippedGrip(ped)!=ragdoll::Grip::None;
#else
    const bool holdingWeapon = field<Atomic*>(ped, 0x1F0) != nullptr;
#endif
    if(scriptPedProtected(ped) && !stagger) {
        target.pose=ragdoll::missionHitPose(target.pose,target.tips,hit->impact,seconds,holdingWeapon,scriptedHitNativeMoving(ped,seconds));
        if(!hit->drawn)log("Scripted hit response: idle knee load and foot recoil; native moving gait and script root retained.\r\n");
    } else applyLivingPose(target, *hit, seconds, holdingWeapon);
    if (!drawModelPose(target, skeleton, space)) {
        if (stagger) hit->cancelStagger();
        else hit->time = now - hitRecordLifetime;
        return false;
    }

    if (!hit->drawn) {
        hit->drawn = true;
        // v0.58.1: continuous melee damage (a chainsaw) makes a new record
        // every frame; one session's log had 3,867 of the second line.
        static std::uint32_t lastStumbleLine = 0;
        if (hit->impact.kind == ragdoll::ImpactKind::Gunshot) log("Living gunshot reaction drawn.\r\n");
        else if (now - lastStumbleLine > 1000u) { lastStumbleLine = now; log("Living stumble drawn.\r\n"); }
    }
    if (!stagger) limitNativeHitLayers(*hit);
    return true;
}

bool renderMissionHit(Ped* ped,std::uint32_t now) {
    if(!missionVisualActorAllowed(ped) || dyingOrDead(ped) || field<float>(ped,pedHealth)<=0.f ||
       field<unsigned>(ped,pedState)>=airborneState)return false;
    auto* hit=recentMissionHit(ped,now);
    if(!hit || hit->fatal || now-hit->time>=650u || !recoveryKind(hit->impact.kind))return false;
    ActivePed native{};native.ped=ped;native.clump=hit->clump;native.handle=hit->handle;
    const auto skeleton=getSkeleton(native.clump);btTransform space;
    if(!captureModelPose(native,skeleton,space))return false;
    const auto base=native.pose;
#ifdef CLASSIC_GTA3
    const bool occupied=equippedGrip(ped)!=ragdoll::Grip::None;
#else
    const bool occupied=field<Atomic*>(ped,0x1F0)!=nullptr;
#endif
    native.pose=ragdoll::missionHitPose(base,native.tips,hit->impact,(now-hit->time)*.001f,occupied,scriptedHitNativeMoving(ped,(now-hit->time)*.001f));
    if(!drawModelPose(native,skeleton,space))return false;
    hit->seed=ShotStaggerPose{native.pose,ragdoll::transformPoseTips(base,native.pose,native.tips),
        toVector(field<Vec3>(ped,0x34))};
    hit->seedAt=now;
    if(!hit->drawn) {
        hit->drawn=true;
        log("Mission hit visual drawn; native gait, health and objectives preserved.\r\n");
    }
    return true;
}

bool renderGetUp(ActivePed& active) {
    ActivePed native{};
    native.handle=active.handle;
    native.player=active.player;
    native.ped = active.ped;
    native.clump = active.clump;
    const float seconds = (*address<const std::uint32_t>(gameTime) - active.recoveryAt) * .001f;
    const auto skeleton = getSkeleton(native.clump);
    btTransform space;
    if (!captureModelPose(native, skeleton, space)) return false;
    const auto& tune=ragdoll::euphoriaTuning();
    native.pose = tune.enabled && tune.jointRecovery && !active.cuts ?
        ragdoll::blendJointRecovery(active.recoveryFrom,native.pose,seconds) :
        ragdoll::blendGetUpPose(active.recoveryFrom,native.pose,seconds);
    active.pose = native.pose;
    return drawModelPose(native, skeleton, space);
}

void __fastcall renderHook(Ped* ped, void*) {
    NativePhase phase("pedestrian render hook",ped);
    if (!customPoseAllowed(ped)) { renderNativeWounded(ped); return; }
#ifdef CLASSIC_GTA3
    static bool firstRender = true;
    if (firstRender) {
        firstRender = false;
        log("GTA III pedestrian renderer is running.\r\n");
    }
#endif
    const auto findActive = [&] {
        return std::find_if(activePeds.begin(), activePeds.end(), [ped](const auto& active) {
            return active && !active->orphan && active->ped==ped && *address<void*>(pedPool) &&
                address<Ped* __cdecl(int)>(getPedByHandle)(active->handle)==ped && field<Clump*>(ped,0x4C)==active->clump;
        });
    };
    auto slot = findActive();
    if(slot==activePeds.end() && missionCorpseAllowed(ped)) {
        // Render-only physics begins at confirmed native DYING/DEAD, using a
        // recent hit/pose when available. Native death timing remains intact.
        auto* player=address<Ped* __cdecl()>(getPlayer)();
        const auto root=toVector(field<Vec3>(ped,0x34));
        if(player && ragdoll::deathCaptureInRange(true,(root-toVector(field<Vec3>(player,0x34))).length2()) &&
            queueRagdoll(ped,address<int __cdecl(Ped*)>(getPedHandle)(ped),root,false))slot=findActive();
    }
    if (slot == activePeds.end()) {
        const auto now = *address<const std::uint32_t>(gameTime);
        auto* hit = recentHit(ped, now);
        // Damage can land after the input hook. Catch its first draw while the
        // skeleton is available, before the native death pose reaches the screen.
        if (hit && hit->fatal && !hit->queued &&
            *address<void*>(pedPool) &&
            queueRecordedDeath(*hit, address<Ped* __cdecl()>(getPlayer)(), now,true)) {
            slot = findActive();
        }
        if(slot==activePeds.end() && ped!=address<Ped* __cdecl()>(getPlayer)() &&
            customPedAllowed(ped) && dyingOrDead(ped) && !field<bool>(ped,pedInVehicle) &&
            std::isfinite(field<float>(ped,pedHealth)) && field<float>(ped,pedHealth)<=0.f &&
            *address<void*>(pedPool) && (!hit || !hit->staggering(now))) {
            const auto handle=address<int __cdecl(Ped*)>(getPedHandle)(ped);
            const ragdoll::DeathCaptureKey key{reinterpret_cast<std::uintptr_t>(ped),
                reinterpret_cast<std::uintptr_t>(field<Clump*>(ped,0x4C)),handle};
            auto* player=address<Ped* __cdecl()>(getPlayer)();
            const auto root=toVector(field<Vec3>(ped,0x34));
            if(player && !renderedDeaths.contains(key) && ragdoll::deathCaptureInRange(true,
                (root-toVector(field<Vec3>(player,0x34))).length2()) &&
                queueRagdoll(ped,handle,toVector(field<Vec3>(player,0x34)),false)) {
                slot=findActive();
                char message[180];std::snprintf(message,sizeof(message),
                    "Rendered NPC death captured: model %d handle %d at %.1f m; no nearby/height exclusion.\r\n",
                    field<short>(ped,0x5C),handle,(root-toVector(field<Vec3>(player,0x34))).length());log(message);
            }
        }
        if (slot == activePeds.end()) {
            if (!renderMissionHit(ped,now) && !renderLiveReaction(ped, hit, now)) renderNativeWounded(ped);
            return;
        }
    }
    auto& active = *slot;
    if(!active->player && !active->living && dyingOrDead(ped))
        renderedDeaths.remember({reinterpret_cast<std::uintptr_t>(ped),reinterpret_cast<std::uintptr_t>(active->clump),active->handle});
    if((!active->missionCorpse && !customPedAllowed(ped)) ||
        !keepMissionCorpse(*active,*address<const std::uint32_t>(gameTime))) {active.reset();renderNativeWounded(ped);return;}
    if((active->player || active->ped==address<Ped* __cdecl()>(getPlayer)()) && !keepPlayerRagdoll(*active,*address<const std::uint32_t>(gameTime))) {active.reset();renderNativeWounded(ped);return;}
    if (active->stage == Stage::WaitingForResume) activePeds.resume(*active);
    if (active->stage == Stage::WaitingForSlot &&
        !activePeds.reserve(*active, *address<const std::uint32_t>(gameTime))) {
        // While all solvers are occupied, the native death animation continues
        // at its own root position. No lowered root or frozen capture is used.
        renderNativeWounded(ped);
        return;
    }
    if (active->stage == Stage::GettingUp) {
        if (!renderGetUp(*active)) renderNativeWounded(ped);
        return;
    }
    if (active->stage == Stage::Captured && !active->drawCapturedPose) {
        renderNativeWounded(ped);
        return;
    }
    const auto skeleton = getSkeleton(active->clump);
    btTransform space;
    if (active->stage == Stage::WaitingForDraw) {
        if (captureModelPose(*active, skeleton, space)) {
            active->stage = Stage::Captured;
            log(active->hierarchy ? "Captured the rendered skin bone palette.\r\n" :
                                    "Captured the GTA III pedestrian frame tree.\r\n");
            prepareCapturedPose(*active);
            prepareGore(*active,skeleton);
        } else if (skeleton.skinned && skeleton.hierarchy &&
                   *address<const std::uint32_t>(gameTime) - active->captureReadyAt < 400u) {
            // v0.72: the bones of an otherwise supported model can be unusable
            // for a frame. Through v0.71 that cost the ped its ragdoll for good.
            if (!active->poseRetried) log("Ragdoll capture postponed: the skin pose is unusable this frame, trying again.\r\n");
            active->poseRetried = true;
            renderNativeWounded(ped);
            return;
        } else {
            log(skeleton.skinned ? "Ragdoll skipped: skinned model has no supported bone palette.\r\n" :
                                   "Ragdoll skipped: incompatible pedestrian model.\r\n");
            releaseLivingFall(*active);
            active.reset();
        }
        if (!active || !active->drawCapturedPose) {
            renderNativeWounded(ped);
            return;
        }
    }
    if (active->requestedCuts!=active->cuts) prepareGore(*active,skeleton);
    if (!drawModelPose(*active, skeleton, space)) {
        log("Ragdoll released: the rendered skeleton or frame tree changed.\r\n");
        releaseLivingFall(*active);
        active.reset();
        renderNativeWounded(ped);
        return;
    }

    if (active->stage == Stage::Running && !active->drewPose) {
        active->drewPose = true;
        log("Ragdoll pose submitted to the renderer.\r\n");
    }
}

#ifdef CLASSIC_GTA3
bool installRigidRenderer() {
    if (rigidRendererHooked) return true;
    if (!imageCode(pedRenderEntry, 5)) {
        log("GTA III renderer entry is not executable game code.\r\n");
        return false;
    }
    const auto initialized = MH_Initialize();
    if (initialized != MH_OK && initialized != MH_ERROR_ALREADY_INITIALIZED) {
        log("GTA III renderer hook could not initialize.\r\n");
        return false;
    }
    void* trampoline = nullptr;
    auto status = MH_CreateHook(address<void>(pedRenderEntry), reinterpret_cast<void*>(&renderHook), &trampoline);
    if (status != MH_OK) {
        char message[160];
        const auto* bytes = address<const unsigned char>(pedRenderEntry);
        std::snprintf(message, sizeof(message),
            "GTA III renderer hook failed: %s; entry bytes %02X %02X %02X %02X %02X.\r\n",
            MH_StatusToString(status), bytes[0], bytes[1], bytes[2], bytes[3], bytes[4]);
        log(message);
        return false;
    }
    // The trampoline preserves an existing renderer detour as well as the
    // stock function. The old in-function draw call is no longer rewritten.
    originalRender = reinterpret_cast<Render>(trampoline);
    status = enableHook(address<void>(pedRenderEntry));
    if (status != MH_OK) {
        originalRender = address<void __thiscall(Ped*)>(pedRenderEntry);
        MH_RemoveHook(address<void>(pedRenderEntry));
        char message[100];
        std::snprintf(message, sizeof(message), "GTA III renderer hook could not enable: %s.\r\n", MH_StatusToString(status));
        log(message);
        return false;
    }
    rigidRendererHooked = true;
    log("GTA III renderer entry hook installed.\r\n");
    return true;
}
#endif
