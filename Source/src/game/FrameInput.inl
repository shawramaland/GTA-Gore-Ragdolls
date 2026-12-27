// Native key edges are sampled even when gameplay is suspended, so a held
// test key cannot fire unexpectedly when a mission or pause ends.
struct FrameInput {
    bool pressTest, pressReset, pressGore, gameJ;
};

FrameInput readFrameInput() {
    static bool heldTest = false, heldReset = false, heldGore=false;
    DWORD foregroundProcess = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &foregroundProcess);
    const bool focused = foregroundProcess == GetCurrentProcessId();
    const bool gameJ = address<const short>(standardKeys)['J'] != 0;
    const bool gameF10 = address<const short>(newKeyState)[9] != 0;
    const bool downTest = focused && (gameJ || (GetAsyncKeyState('J') & 0x8000));
    const bool downReset = focused && (gameF10 || (GetAsyncKeyState(VK_F10) & 0x8000));
    const auto goreKey=goreSettings.testKey;
    const bool gameGoreKey=goreKey>=VK_F1 && goreKey<=VK_F12 ? address<const short>(newKeyState)[goreKey-VK_F1]!=0 :
        goreKey>='A' && goreKey<='Z' && address<const short>(standardKeys)[goreKey]!=0;
    const bool downGore=focused && (gameGoreKey || address<const short>(newKeyState)[6] ||
        (GetAsyncKeyState(goreKey)&0x8000) || (GetAsyncKeyState(VK_F7)&0x8000));
    bool pressGore=(downGore && !heldGore) || (downTest && !heldTest && (GetAsyncKeyState(VK_SHIFT)&0x8000));
    heldGore=downGore;
    if(pressGore)log("Gore test key detected: F9/F7, configured key, or Shift+J.\r\n");
    bool pressTest = downTest && !heldTest;
    const bool pressReset = downReset && !heldReset;
    heldTest = downTest;
    heldReset = downReset;
    return {pressTest, pressReset, pressGore, gameJ};
}

void resetForClockChange() {
    // Actor handles in the previous world may already have been reused.
    workBudget.reset();
    clearPendingRiders();
    clearBulletWounds();
    clearWorldBlood();
    for (auto& active : activePeds) active.reset();
    hits.fill({});
    bumpContacts.fill({});
    renderedDeaths.clear();
    missionCorpseVisits.fill({});
    missionCorpseVisitCount=0;
    missionHits.fill({});
    log("World clock reset: old corpse and fragment records cleared.\r\n");
}

void releaseForResetKey() {
    // Unlike a world change, F10 must release native falls while actors exist.
    workBudget.reset();
    clearPendingRiders();
    clearBulletWounds();
    clearWorldBlood();
    playerStuntDetector.reset();
    renderedDeaths.clear();
    for (auto& active : activePeds) {
        if (active) releaseLivingFall(*active);
        active.reset();
    }
    hits.fill({});
    bumpContacts.fill({});
    missionHits.fill({});
    log("F10: ragdolls released.\r\n");
}

void updatePlayerAndNearbyPeds(const FrameInput& input, std::uint32_t now) {
    const bool pressTest = input.pressTest;
    const bool pressGore = input.pressGore;
    const bool pressReset = input.pressReset;
    const auto findPlayer = address<Ped* __cdecl()>(getPlayer);
    if (auto* player = findPlayer(); !player) {
        previousPeds.count = 0;
        playerWasAlive = false;
        if (pressTest) log("Test skipped: no player character is loaded.\r\n");
    } else {
        const bool inVehicle = field<bool>(player, pedInVehicle);
#ifndef CLASSIC_GTA3
        ensureWeaponScope(player);
#endif
        const auto getHandle = address<int __cdecl(Ped*)>(getPedHandle);
        const int playerHandle = *address<void*>(pedPool) ? getHandle(player) : -1;
        if(!pressReset) {processPendingRiders(now);processPlayerStunts(player,playerHandle,now);}
        if ((pressTest || pressGore) && inVehicle) log("Test skipped: player is in a vehicle.\r\n");
        if (!pressReset) {
            queueRecordedDeaths(player, now);
            if (!inVehicle && playerWasAlive && playerHandle >= 0 && previousPlayer == playerHandle &&
                dyingOrDead(player) && field<Clump*>(player, 0x4C)) {
                const auto position = toVector(field<Vec3>(player, 0x34));
                queueRagdoll(player, playerHandle, position - btVector3(0, 1, 0), false, true);
            }
        }
        previousPlayer = playerHandle;
        playerWasAlive = !dyingOrDead(player);
        const bool goreTest=pressGore && goreSettings.enabled && goreSettings.dismember && goreNativeReady;
        if (pressGore && !goreTest) log("Gore test skipped: custom dismemberment is disabled or unavailable.\r\n");
        checkNearbyPeds(player, (pressTest || goreTest) && !inVehicle && !pressReset, !pressReset,goreTest);
    }
}
