constexpr ragdoll::MapBounds worldMap{worldMinX, worldMaxX};
bool onMap(const btVector3& p, float reach = 0.f) { return worldMap.holds(p.x(), p.y(), reach) && std::isfinite(p.z()); }
bool sampleGround(const btVector3& hips, btVector3& point, btVector3& normal, float depth) {
    if (!onMap(hips)) return false;
    const auto trace = address<bool __cdecl(const Vec3&, float, ColPoint&, void*&,
                                            bool, bool, bool, bool, bool, bool, void*)>(verticalLine);
    const Vec3 start{hips.x(), hips.y(), hips.z() + .35f};
    ColPoint contact{};
    void* entity = nullptr;
    if (!trace(start, hips.z() - depth, contact, entity, true, false, false, false, false, false, nullptr)) {
        return false;
    }
    point = toVector(contact.point);
    normal = toVector(contact.normal);
    const auto normalLength = normal.length2();
    if (!(normalLength > .5f && normalLength < 2.f) ||
        !((point - hips).length2() < (depth + 1.f) * (depth + 1.f))) return false;
    normal.normalize();
    return normal.z() > .55f;
}

bool dyingOrDead(Ped* ped) {
    const auto state = field<unsigned>(ped, pedState);
    return state == dyingState || state == deadState;
}

btVector3 bodyCentre(const ragdoll::Pose& pose) {
    return pose[ragdoll::Hips].getOrigin().lerp(pose[ragdoll::Chest].getOrigin(), .40f);
}

ragdoll::PlayerPhase playerPhase(Ped* ped) {
    const auto state=field<unsigned>(ped,pedState);
    return state==dyingState ? ragdoll::PlayerPhase::Dying : state==deadState ? ragdoll::PlayerPhase::Dead :
        field<float>(ped,pedHealth)>0 ? ragdoll::PlayerPhase::Alive : ragdoll::PlayerPhase::Other;
}
bool keepPlayerRagdoll(ActivePed& target,std::uint32_t now) {
    auto* current=address<Ped* __cdecl()>(getPlayer)();
    if(!target.player && target.ped!=current)return true;
    target.player=true;
    NativePhase phase("player death handover check",target.ped,target.handle,true);
    ragdoll::PlayerDeathSnapshot snapshot;snapshot.now=now;
    snapshot.sameIdentity=current && target.ped==current && *address<void*>(pedPool) &&
        address<Ped* __cdecl(int)>(getPedByHandle)(target.handle)==current &&
        accessible(current,pedInVehicle+1) && field<Clump*>(current,0x4C)==target.clump;
    if(snapshot.sameIdentity) {
        snapshot.phase=playerPhase(current);snapshot.health=field<float>(current,pedHealth);
        snapshot.inVehicle=field<bool>(current,pedInVehicle);snapshot.cutscene=*address<const bool>(cutsceneRunning);
        snapshot.nativeRoot=toVector(field<Vec3>(current,0x34));
        if(target.simulationStarted || target.stage==Stage::Captured)snapshot.body=&target.pose;
    }
    if(target.playerStunt) {
        if(target.playerSyncFailed)return false;
        const auto handover=ragdoll::inspectPlayerStunt(target.playerStuntGuard,snapshot);
        if(handover==ragdoll::StuntHandover::Continue)return true;
        if(handover==ragdoll::StuntHandover::Death) {
            target.playerStunt=false;target.living=false;target.nativeFallen=false;
            target.playerDeath={now,snapshot.nativeRoot};
            if(target.physics)target.physics->setVitality(0.f);
            log("Player flight became a native fatal fall; ragdoll continues into the death handover.\r\n");
            return true;
        }
        log("Living player ragdoll released to native vehicle, cutscene, recovery or identity handling.\r\n");
        return false;
    }
    const auto reason=ragdoll::inspectPlayerDeath(target.playerDeath,snapshot);
    if(reason==ragdoll::PlayerHandover::None)return true;
    for(auto& hit:hits)if(hit.ped==target.ped && hit.handle==target.handle)hit={};
    log("Player ragdoll handed to native death/respawn: ");log(ragdoll::playerHandoverName(reason));log(".\r\n");
    return false;
}

bool keepMissionCorpse(ActivePed& target,std::uint32_t now) {
    if(!target.missionCorpse)return true;
    if(ownsNativePed(target))if(const auto* hit=recentMissionHit(target.ped,now);
        hit && hit->fatal && hit->time>target.queuedAt) {
        log("Mission death visual released: a new native life/death cycle was observed.\r\n");
        return false;
    }
    ragdoll::PlayerDeathSnapshot snapshot;snapshot.now=now;
    snapshot.sameIdentity=ownsNativePed(target) && missionCorpseAllowed(target.ped);
    if(snapshot.sameIdentity) {
        snapshot.phase=playerPhase(target.ped);snapshot.health=field<float>(target.ped,pedHealth);
        snapshot.inVehicle=field<bool>(target.ped,pedInVehicle);snapshot.cutscene=*address<const bool>(cutsceneRunning);
        snapshot.nativeRoot=toVector(field<Vec3>(target.ped,0x34));
        if(target.simulationStarted || target.stage==Stage::Captured)snapshot.body=&target.pose;
    }
    if(ragdoll::keepMissionCorpsePose(target.missionCorpseGuard,snapshot))return true;
    log("Mission death visual released: native ownership, revival, movement or pose changed.\r\n");
    return false;
}

bool placePedAt(Ped* ped, const btVector3& position) {
    static const bool canSync = imageCode(reindexPhysical, 1) && imageCode(updateMatrix, 1) &&
                                imageCode(updateFrame, 1);
    if (!canSync || !field<void*>(ped, sectorEntries) ||
        !(position.x() > worldMinX + 4.f && position.x() < worldMaxX - 4.f &&
          position.y() > -1996.f && position.y() < 1996.f &&
          position.z() > -80.f && position.z() < 400.f)) return false;

    const auto updateWorld = address<void __thiscall(Ped*)>(reindexPhysical);
    const auto updateRwMatrix = address<void __thiscall(void*)>(updateMatrix);
    const auto updateRwFrame = address<void __thiscall(Ped*)>(updateFrame);
    auto* bytes = reinterpret_cast<std::byte*>(ped);
    const auto nativePosition = toRwVector(position);
    std::memcpy(bytes + 0x34, &nativePosition, sizeof(nativePosition));
    updateRwMatrix(bytes + 0x04);
    updateRwFrame(ped);
    updateWorld(ped);
    return true;
}

bool syncPlayerRagdollRoot(ActivePed& target) {
    if(!target.playerStunt || !target.living || !target.physics || !ownsNativePed(target) || target.playerSyncFailed)return false;
    if(target.ped!=address<Ped* __cdecl()>(getPlayer)() || dyingOrDead(target.ped) ||
       !(field<float>(target.ped,pedHealth)>0) || field<bool>(target.ped,pedInVehicle) ||
       *address<const bool>(cutsceneRunning) || *address<const bool>(userPause) || *address<const bool>(codePause))return false;
    NativePhase phase("player physics position synchronization",target.ped,target.handle,true);
    const auto current=toVector(field<Vec3>(target.ped,0x34));
    const auto desired=bodyCentre(target.pose)+target.nativeAnchor;
    btVector3 point,normal;
    const btVector3 probe(desired.x(),desired.y(),std::max(current.z(),desired.z()));
    const bool floorKnown=sampleGround(probe,point,normal,512.f);
    const bool standing=(field<unsigned char>(target.ped,pedStandingFlags)&1u)!=0;
    const auto motion=ragdoll::playerRootMotion(target.pose,target.nativeAnchor,current,target.physics->linearVelocity(),
        floorKnown ? std::optional<btVector3>{point} : std::nullopt,target.standingHeight,standing);
    if(!motion) {target.playerSyncFailed=true;log("Player position synchronization released: invalid or teleport-sized body displacement.\r\n");return false;}
    const auto movement=motion->position-current;
    if(movement.length2()>.0025f && imageCode(clearSight,1) && onMap(current) && onMap(motion->position)) {
        const auto clear=address<bool __cdecl(const Vec3&,const Vec3&,bool,bool,bool,bool,bool,bool,bool)>(clearSight);
        if(!clear(toRwVector(current),toRwVector(motion->position),true,false,false,true,false,false,false)) {
            target.playerSyncFailed=true;log("Player position synchronization released: a native world barrier blocks the body path.\r\n");return false;
        }
    }
    if(!placePedAt(target.ped,motion->position)) {
        target.playerSyncFailed=true;log("Player position synchronization released: native world placement unavailable.\r\n");return false;
    }
    const auto velocity=toRwVector(motion->velocity/50.f);
    std::memcpy(reinterpret_cast<std::byte*>(target.ped)+moveSpeed,&velocity,sizeof(velocity));
    if(!target.loggedAnchor && movement.length2()>.0025f) {
        target.loggedAnchor=true;
        log("Living player position follows ragdoll physics: native collision and camera anchor move with the body.\r\n");
    }
    return true;
}

void syncRagdollPositions() {
    if (customReactionsBlocked()) return;
    const auto getPed = address<Ped* __cdecl(int)>(getPedByHandle);
    for (auto& active : activePeds) {
        if (!active || active->orphan || active->missionCorpse || (active->stage != Stage::Running && active->stage != Stage::Retained)) continue;
        if (!customPedAllowed(active->ped)) continue;
        if (scriptPedProtected(active->ped)) continue; // Script coordinates own triggers, AI and cleanup.
        if(active->player || active->ped==address<Ped* __cdecl()>(getPlayer)()) {
            if(active->playerStunt && active->living)syncPlayerRagdollRoot(*active);
            // Death/respawn keeps the protected native anchor. Retire records
            // at the update/render boundary, never inside this nested sync.
            continue;
        }
        auto* ped = getPed(active->handle);
        if (ped != active->ped || field<Clump*>(ped, 0x4C) != active->clump ||
            (!active->living && !dyingOrDead(ped)) || field<bool>(ped, pedInVehicle)) continue;
        auto position = bodyCentre(active->pose) + active->nativeAnchor;
        if (active->living && !active->riderFlight) {
            btVector3 floor, normal;
            const auto root = toVector(field<Vec3>(ped, 0x34));
            const btVector3 probe(position.x(), position.y(), root.z());
            if (!sampleGround(probe, floor, normal, 3.f)) continue;
            position.setZ(floor.z() + active->standingHeight);
        }
        std::optional<ragdoll::PlayerRootMotion> riderMotion;
        if(active->riderFlight && active->living && active->physics) {
            const auto root=toVector(field<Vec3>(ped,0x34));btVector3 floor,normal;
            const bool floorKnown=sampleGround(btVector3(position.x(),position.y(),std::max(root.z(),position.z())),floor,normal,512.f);
            riderMotion=ragdoll::playerRootMotion(active->pose,active->nativeAnchor,root,active->physics->linearVelocity(),
                floorKnown ? std::optional<btVector3>{floor} : std::nullopt,active->standingHeight,
                (field<unsigned char>(ped,pedStandingFlags)&1u)!=0);
            if(!riderMotion)continue;
            position=riderMotion->position;
        }
        const auto movement = (position - toVector(field<Vec3>(ped, 0x34))).length2();
        if (!(movement > .0004f && movement < 576.f) || !placePedAt(ped, position)) continue;
        if(riderMotion) {
            const auto velocity=toRwVector(riderMotion->velocity/50.f);
            std::memcpy(reinterpret_cast<std::byte*>(ped)+moveSpeed,&velocity,sizeof(velocity));
        }
        if (!active->loggedAnchor && movement > .04f) {
            active->loggedAnchor = true;
            log("Ragdoll visibility anchor moved with the body.\r\n");
        }
    }
}

bool recoveryKind(ragdoll::ImpactKind kind) {
    return kind == ragdoll::ImpactKind::Shove || kind == ragdoll::ImpactKind::Gunshot;
}

bool nativeGaitReady(Ped* ped, float age) {
    const auto movement = field<unsigned>(ped, pedMoveState);
    if (movement < 2 || (movement < runMoveState && age < .22f) || !imageCode(mainAssociation, 1)) return false;
    const auto getMain = address<void* __cdecl(Clump*, int)>(mainAssociation);
    float totalWeight = 0.f, movementWeight = 0.f;
    for (int index = 0; index < 8; ++index) {
        const auto* association = static_cast<const std::byte*>(getMain(field<Clump*>(ped, 0x4C), index));
        if (!accessible(association, associationFlags + sizeof(AnimationFlags))) break;
        float weight;
        AnimationFlags flags;
        std::memcpy(&weight, association + 0x18, sizeof(weight));
        std::memcpy(&flags, association + associationFlags, sizeof(flags));
        if (!(weight > 0.f && weight < 1.01f)) continue;
        totalWeight += weight;
        if ((flags & 0x21u) == 0x21u) movementWeight += weight;
    }
    return movementWeight > .50f && movementWeight >= totalWeight * .75f;
}

bool scriptedHitNativeMoving(Ped* ped,float age) {
    auto velocity=toVector(field<Vec3>(ped,moveSpeed));velocity.setZ(0);
    return velocity.length2()*2500.f>.15f*.15f || nativeGaitReady(ped,age);
}

void limitNativeHitLayers(HitNotice& hit) {
    static const bool canReadAssociations = imageCode(firstAssociation, 1);
    if (!canReadAssociations || !hit.feetCaptured || hit.fatal || dyingOrDead(hit.ped) || scriptPedProtected(hit.ped)) return;
    const auto first = address<std::byte* __cdecl(Clump*)>(firstAssociation);
    auto* association = first(hit.clump);
    for (unsigned count = 0; association && count < 32; ++count) {
        if (!accessible(association, associationFlags + sizeof(AnimationFlags), true)) break;
        std::byte* nextLink;
        AnimationFlags flags;
        const char* name;
        std::memcpy(&nextLink, association + 0x04, sizeof(nextLink));
        std::memcpy(&flags, association + associationFlags, sizeof(flags));
        std::memcpy(&name, association + 0x14, sizeof(name));
        if ((flags & 0x10u) && accessible(name, 24)) {
            char animation[25]{};
            std::memcpy(animation, name, 24);
            ragdoll::AnimationBlend blend;
            std::memcpy(&blend, association + 0x18, sizeof(blend));
            const auto controlled = ragdoll::controlledHitBlend(animation, blend);
            if (controlled.amount != blend.amount || controlled.delta != blend.delta) {
                // Leave flags, animation time, and callbacks to the game.
                std::memcpy(association + 0x18, &controlled, sizeof(controlled));
                if (!hit.loggedNativeLayer) {
                    char message[96];
                    std::snprintf(message, sizeof(message), "Stock reaction blend limited: %s.\r\n", animation);
                    log(message);
                    hit.loggedNativeLayer = true;
                }
            }
        }
        association = nextLink ? nextLink - 0x04 : nullptr;
    }
}

void syncRecoverySteps() {
    if (customReactionsBlocked() ||
        *address<const bool>(userPause) || *address<const bool>(codePause)) return;
    const auto now = *address<const std::uint32_t>(gameTime);
    const auto getPed = address<Ped* __cdecl(int)>(getPedByHandle);
    const auto canStep = address<bool __cdecl(const Vec3&, const Vec3&, bool, bool, bool, bool, bool, bool, bool)>(clearSight);
    const auto pathClear = [&](const btVector3& from, const btVector3& to) {
        return onMap(from) && onMap(to) && canStep(toRwVector(from), toRwVector(to), true, true, false, true, true, false, false);
    };
    for (auto& hit : hits) {
        if (!customPedAllowed(hit.ped) || (scriptPedProtected(hit.ped) && !hit.shotStagger)) continue;
        const float age = (now - hit.time) * .001f;
        const auto elapsed = now - hit.balanceTime;
        const bool stagedShot = hit.shotStagger.has_value();
        if (!hit.feetCaptured || hit.queued || (hit.fatal && !stagedShot) || elapsed == 0 ||
            age >= ragdoll::liveReactionDuration(hit.impact.kind, &hit.balance)) continue;
        auto* ped = getPed(hit.handle);
        if (!ped || ped != hit.ped || field<Clump*>(ped, 0x4C) != hit.clump ||
            field<bool>(ped, pedInVehicle) || (!hit.fatal && !(field<float>(ped, pedHealth) > 0.f))) {
            if (stagedShot) hit.cancelStagger();
            continue;
        }
        const auto position = toVector(field<Vec3>(ped, 0x34));
        if (stagedShot && (now - hit.lastPoseAt > 120u ||
            !((position - hit.shotStagger->root).length2() < 4.f))) {
            hit.cancelStagger();
            continue;
        }
        if (stagedShot && !hit.staggering(now)) {
            if (!hit.fatal) queueLivingFall(hit);
            continue;
        }

        auto& balance = hit.balance;
        if (!scriptPedProtected(ped) && !stagedShot && balance.runLock > 0.f && field<unsigned>(ped, pedState) < airborneState &&
            field<unsigned>(ped, pedMoveState) >= runMoveState &&
            imageCode(setMoveState, 1) && imageCode(setMoveAnim, 1)) {
            address<void __thiscall(Ped*, unsigned)>(setMoveState)(ped, 2u);
            address<void __thiscall(Ped*)>(setMoveAnim)(ped);
            if (!hit.loggedRunInterruption) {
                log("Shot reaction interrupted native running.\r\n");
                hit.loggedRunInterruption = true;
            }
        }
        const auto rejectCatch = [&] {
            ragdoll::blockBalanceCatch(balance);
        };
        if (!stagedShot) {
            limitNativeHitLayers(hit);
            if (field<unsigned>(ped, pedState) == fallingState && hit.lastPose) {
                balance.fallRequested = true;
                queueLivingFall(hit);
                continue;
            }
            if (field<unsigned>(ped, pedState) >= airborneState) ragdoll::stopBalance(balance);
        }
        hit.balanceTime = now;
        const auto previousSteps = balance.steps;
        const bool wasReturning = balance.returningToGait;
        const auto movement = ragdoll::advanceBalance(balance, position, age, std::min(elapsed, 50u) * .001f,
                                                      !stagedShot && nativeGaitReady(ped, age));
        if (balance.fallRequested) {
            if (!hit.fatal) queueLivingFall(hit);
            continue;
        }
        if (!wasReturning && balance.returningToGait) {
            char message[128];
            std::snprintf(message, sizeof(message),
                          "Living reaction handing legs back to native gait at %.2f s after %u catch steps.\r\n",
                          age, balance.steps);
            log(message);
        }
        const bool newStep = balance.steps != previousSteps;
        btVector3 ground, nextGround, normal;
        if (newStep) {
            auto& swing = balance.swing;
            const btVector3 probe(swing.to.x(), swing.to.y(), position.z());
            if (!sampleGround(probe, ground, normal, 2.f) ||
                btFabs(ground.z() + balance.ankleHeight - swing.from.z()) > .16f) {
                rejectCatch();
                log("Balance catch cancelled: no reachable landing floor.\r\n");
                continue;
            }
            swing.to.setZ(ground.z() + balance.ankleHeight);
            const btVector3 toeClearance(0, 0, .06f);
            if (!pathClear(swing.from + toeClearance, swing.to + toeClearance)) {
                rejectCatch();
                log("Balance catch cancelled: swing path blocked.\r\n");
                continue;
            }
        }
        if (scriptPedProtected(ped) || movement.length2() < .000001f) continue;

        const auto direction = movement.normalized();
        auto next = position + movement;
        const auto side = btVector3(-direction.y(), direction.x(), 0) * .22f;
        const auto probe = next + direction * .20f;
        bool clear = true;
        for (const auto& offset : {btVector3(0, 0, -.42f), side, -side}) {
            clear &= pathClear(position + offset, probe + offset);
        }
        if (!clear || !sampleGround(position, ground, normal, 2.f) ||
            !sampleGround(next, nextGround, normal, 2.f) ||
            position.z() - ground.z() > 1.36f || position.z() - ground.z() < .30f ||
            btFabs(nextGround.z() - ground.z()) > .22f) {
            rejectCatch();
            log("Balance catch cancelled: body path blocked.\r\n");
            continue;
        }
        next.setZ(next.z() + nextGround.z() - ground.z());
        if (placePedAt(ped, next)) {
            balance.ground = nextGround.z();
            if (balance.predictive.enabled) {
                balance.predictive.floorPoint = nextGround;
                balance.predictive.floorNormal = normal;
            }
            balance.lastRoot = next;
            if (newStep) {
                log(balance.steps == 1 ? "Balance catch step started.\r\n" :
                                         "Balance catch needed a second step.\r\n");
            }
        } else {
            rejectCatch();
        }
    }
}

#ifndef CLASSIC_GTA3
void __cdecl worldProcessHook() {
    NativePhase phase("motion guard");
    guardMotion(true);
    phase.set("native world processing");
    originalWorldProcess();
    phase.set("world ragdoll synchronization");
    syncRagdollPositions();
    syncRecoverySteps();
}
#endif
