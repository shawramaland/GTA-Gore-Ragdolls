btVector3 recentPlayerMotion(Ped* player, std::uint32_t now, const btVector3& position) {
    static Ped* previous = nullptr;
    static btVector3 previousPosition(0, 0, 0), approach(0, 0, 0);
    static std::uint32_t sampledAt = 0, movedAt = 0;
    auto motion = toVector(field<Vec3>(player, moveSpeed));
    motion.setZ(0);
    const auto elapsed = now - sampledAt;
    if (previous != player || elapsed > 220u || field<bool>(player, pedInVehicle) || dyingOrDead(player)) {
        approach.setZero();
    } else if (elapsed > 0u) {
        auto measured = (position - previousPosition) * (20.f / elapsed);
        measured.setZ(0);
        if (measured.length2() > motion.length2() && measured.length2() < .075f) motion = measured;
    }
    if (motion.length2() > .00024f && motion.length2() < .075f &&
        !field<bool>(player, pedInVehicle) && !dyingOrDead(player)) {
        approach = motion;
        movedAt = now;
    }
    previous = player;
    previousPosition = position;
    sampledAt = now;
    return now - movedAt < 160u ? approach : btVector3(0, 0, 0);
}

void checkNearbyPeds(Ped* player, bool manual, bool triggerDeaths, bool goreTest=false) {
    if (customReactionsBlocked()) return;
    const auto find = address<void __cdecl(const Vec3&, float, bool, short*, short, Ped**,
                                            bool, bool, bool, bool, bool)>(findNearby);
    const auto getCentre = address<const Vec3& __cdecl()>(playerCentre);
    const auto getHandle = address<int __cdecl(Ped*)>(getPedHandle);
    const auto onScreen = address<bool __thiscall(Ped*)>(isOnScreen);
    const Vec3 centre = getCentre();
    const auto origin = toVector(centre);
    std::array<Ped*, maxNearbyPeds> peds{};
    short count = 0;
    find(centre, nearbyRadius, false, &count, static_cast<short>(peds.size()), peds.data(),
         false, false, true, false, false);

    const auto previousEnd = previousPeds.alive.begin() + previousPeds.count;
    const auto now = *address<const std::uint32_t>(gameTime);
    const auto playerPosition = toVector(field<Vec3>(player, 0x34));
    auto playerMotion = recentPlayerMotion(player, now, playerPosition);
    const float playerSpeed = playerMotion.length();
    const bool canBump = !field<bool>(player, pedInVehicle) && !dyingOrDead(player) &&
                         playerSpeed > .012f && playerSpeed < .28f;
    if (canBump) playerMotion /= playerSpeed;
    ObservedPeds currentPeds;
    Ped* nearestLive = nullptr;
    int liveHandle = -1;
    Ped* bumped = nullptr;
    ragdoll::ShoulderContact* bumpedContact = nullptr;
    int bumpedHandle = -1;
    float bumpStrength = .18f;
    float bumpDistance = 1.06f * 1.06f;
    float liveDistance = nearbyRadius * nearbyRadius;
    bool liveVisible = false;
    const auto limit = std::min<int>(count, peds.size());
    for (int i = 0; i < limit; ++i) {
        auto* ped = peds[i];
        if (!customPedAllowed(ped) || ped == player || field<bool>(ped, pedInVehicle) || !field<Clump*>(ped, 0x4C)) continue;
        if (manual && scriptPedProtected(ped)) continue;
        const auto delta = toVector(field<Vec3>(ped, 0x34)) - origin;
        const auto distance = delta.length2();
        const auto handle = getHandle(ped);
        if (handle < 0) continue;
        if(manual && goreTest && goreEligible(ped)) {
            ragdoll::CutMask used=0;
            for(const auto& active:activePeds)if(active && active->handle==handle)used=active->requestedCuts|active->cuts;
            const bool visible=onScreen(ped);
            if((used&ragdoll::allowedCuts)!=ragdoll::allowedCuts &&
                ((visible && !liveVisible) || (visible==liveVisible && distance<liveDistance))) {
                nearestLive=ped;liveHandle=handle;liveDistance=distance;liveVisible=visible;
            }
        }

        if (dyingOrDead(ped)) {
            const auto* hit = recentHit(ped, now);
            if (triggerDeaths &&
                (!hit || (!hit->queued && !hit->staggering(now))) &&
                std::find(previousPeds.alive.begin(), previousEnd, handle) != previousEnd) {
                // Process every death before replacing the previous-alive
                // snapshot. Selecting only the nearest lost the other deaths.
                if(queueRagdoll(ped,handle,origin,false))log("Detected pedestrian death queued from nearby scan.\r\n");
            }
        } else {
            currentPeds.alive[currentPeds.count++] = handle;
            if(btFabs(delta.z())>2.5f)continue; // Same-level shoulder/debug interaction only.
            const auto bumpDelta = toVector(field<Vec3>(ped, 0x34)) - playerPosition;
            const auto bumpDistanceSquared = bumpDelta.length2();
            bool contactReady = false;
            ragdoll::ShoulderContact* shoulder = nullptr;
            if (bumpDistanceSquared < 1.4f * 1.4f) {
                auto& entry = contactFor(ped, handle, now);
                const bool touching = field<Ped*>(ped, collisionEntity) == player ||
                                      field<Ped*>(player, collisionEntity) == ped ||
                                      bumpDistanceSquared < .84f * .84f;
                const bool pressing = canBump && touching && btFabs(bumpDelta.z()) < .55f &&
                    playerMotion.dot(bumpDelta) > .26f * btSqrt(bumpDistanceSquared);
                contactReady = ragdoll::updateShoulderContact(entry.contact, pressing, (now - entry.seenAt) * .001f);
                entry.seenAt = now;
                shoulder = &entry.contact;
            }
            if (canBump && bumpDistanceSquared > .01f && bumpDistanceSquared < bumpDistance &&
                btFabs(bumpDelta.z()) < .55f && playerMotion.dot(bumpDelta) > .26f * btSqrt(bumpDistanceSquared) &&
                field<unsigned>(ped, pedState) < airborneState && contactReady) {
                const auto* previous = recentHit(ped, now);
                const bool readyForPush = !previous ||
                    (!previous->queued && !previous->fatal && now - previous->lastPushTime >= 280u);
                const bool contact = field<Ped*>(ped, collisionEntity) == player ||
                                     field<Ped*>(player, collisionEntity) == ped;
                if (readyForPush && (contact || (playerSpeed > .019f && bumpDistanceSquared < .84f * .84f))) {
                    bumped = ped;
                    bumpedHandle = handle;
                    bumpedContact = shoulder;
                    bumpDistance = bumpDistanceSquared;
                    auto toward = bumpDelta;
                    toward.setZ(0.f);
                    toward.normalize();
                    const float approachSpeed = playerSpeed * std::max(0.f, playerMotion.dot(toward));
                    const bool sprinting = field<unsigned>(player, pedMoveState) == runMoveState + 1u;
                    bumpStrength = ragdoll::shoulderPushStrength(approachSpeed, sprinting);
                }
            }
            if (manual && !goreTest && field<float>(ped, pedHealth) > 0.f) {
                const bool visible = onScreen(ped);
                if ((visible && !liveVisible) || (visible == liveVisible && distance < liveDistance)) {
                    nearestLive = ped;
                    liveHandle = handle;
                    liveDistance = distance;
                    liveVisible = visible;
                }
            }
        }
    }
    previousPeds = currentPeds;
    if (bumped) {
        bumpedContact->armed = false;
        auto away = toVector(field<Vec3>(bumped, 0x34)) - playerPosition;
        away.setZ(0);
        rememberHit(bumped, bumpedHandle, now,
                    {ragdoll::ImpactKind::Shove, away, btVector3(0, 0, 0),
                     bumpStrength}, false,
                    field<unsigned>(bumped, pedState) < airborneState);
    }
    if (manual) {
        if (nearestLive) {
            ragdoll::CutMask testCuts=0;
            if (goreTest) {
                static unsigned nextPart=0;
                constexpr std::array<ragdoll::Part,5> sequence{ragdoll::LeftUpperArm,ragdoll::RightThigh,
                    ragdoll::Head,ragdoll::RightUpperArm,ragdoll::LeftThigh};
                ragdoll::CutMask used=0;
                for(const auto& active:activePeds)if(active && active->handle==liveHandle)used=active->requestedCuts|active->cuts;
                for(unsigned attempt=0;attempt<sequence.size();++attempt) {
                    const auto candidate=ragdoll::cutBit(sequence[nextPart++%sequence.size()]);
                    if(!(used&candidate)){testCuts=candidate;break;}
                }
                log(dyingOrDead(nearestLive) ? "Gore test selected an existing corpse.\r\n" :
                                                "Gore test selected a living ambient NPC (fatal).\r\n");
            } else log("J selected a nearby pedestrian.\r\n");
            queueRagdoll(nearestLive, liveHandle, origin, true,false,testCuts);
        } else {
            log(count > 1 ? "Test skipped: nearby peds were ineligible.\r\n" :
                            "Test skipped: the game found no nearby pedestrians.\r\n");
        }
    }
}
