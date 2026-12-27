std::size_t nearbyVehicleColliders(const ragdoll::Pose& bodyPose,
    std::array<ragdoll::VehicleCollider, ragdoll::maxVehicleColliders>& nearby) {
    const auto find = address<void __cdecl(const Vec3&, float, bool, short*, short, Ped**,
                                            bool, bool, bool, bool, bool)>(findNearby);
    const auto hips = bodyPose[ragdoll::Hips].getOrigin();
    const auto centre = toRwVector(hips);
    std::array<Ped*, 32> cars{};
    short count = 0;
    find(centre, 11.f, false, &count, static_cast<short>(cars.size()), cars.data(),
         false, true, false, false, false);
    std::array<float, ragdoll::maxVehicleColliders> distances;
    std::size_t size = 0;
    const void* const* models = nullptr;
    std::memcpy(&models, address<const void>(modelInfoTableOperand), sizeof(models));
    for (int i = 0; i < std::min<int>(count, cars.size()); ++i) {
        auto* car = cars[i];
        if (!car || !field<Clump*>(car, 0x4C)) continue;
        const int model = field<short>(car, 0x5C);
        if (!models || model < 0 || model > 16383 || !accessible(models + model, sizeof(void*))) continue;
        const auto* info = static_cast<const std::byte*>(models[model]);
        if (!accessible(info, 0x20)) continue;
        const std::byte* collision;
        std::memcpy(&collision, info + 0x1C, sizeof(collision));
        if (!accessible(collision, colBounds + 2 * sizeof(Vec3))) continue;
        Vec3 min, max;
        std::memcpy(&min, collision + colBounds, sizeof(min));
        std::memcpy(&max, collision + colBounds + sizeof(min), sizeof(max));
        const auto half = (toVector(max) - toVector(min)) * .5f;
        if (!(half.x() > .25f && half.x() < 3.5f && half.y() > .60f && half.y() < 7.f &&
              half.z() > .24f && half.z() < 3.5f)) continue;
        btTransform pose;
        if (!readTransform(field<RwMatrix>(car, 0x04), pose)) continue;
        pose.setOrigin(pose * ((toVector(max) + toVector(min)) * .5f));
        const float distance = (pose.getOrigin() - hips).length2();
        std::size_t slot = size;
        if (size == nearby.size()) {
            slot = std::max_element(distances.begin(), distances.end()) - distances.begin();
            if (distance >= distances[slot]) continue;
        } else {
            ++size;
        }
        distances[slot] = distance;
        const auto& tune=ragdoll::euphoriaTuning();
        const bool shaped=tune.enabled && tune.shapedCars && ragdoll::carProportions(half);
        nearby[slot] = {reinterpret_cast<std::uintptr_t>(car), pose, half * .95f, shaped};
    }
    return size;
}

void syncVehicleColliders(ActivePed& target,std::uint32_t now) {
    // Only empty background searches may wait. Moving support, even a
    // parked car that starts to roll, always has its real transform.
    if(target.background && target.vehicleSampled && !target.vehicleNearby && now-target.vehicleSampleAt<65u) return;
    target.vehicleSampled=true;
    target.vehicleSampleAt=now;
    std::array<ragdoll::VehicleCollider, ragdoll::maxVehicleColliders> nearby;
    const auto count = nearbyVehicleColliders(target.pose, nearby);
    target.vehicleNearby=count!=0;
    target.physics->setVehicles(nearby.data(), count);
    if (!target.loggedCarProfile && std::any_of(nearby.begin(),nearby.begin()+count,
        [](const auto& car){return car.profiled;})) {
        target.loggedCarProfile=true;
        log("Vehicle profile active: low hood, sloping glass and roof.\r\n");
    }
}

void wakeRetainedCorpse(ActivePed& target, std::uint32_t now) {
    if(target.player || target.missionCorpse)return;
    if (target.stage != Stage::Retained || !activePeds.hasSimulationSlot()) return;
    target.wakeCheckAt = now;
    if ((target.requestedCuts!=target.cuts || target.pendingCutKick || target.pendingShot.valid) && activePeds.wake(target)) {
        target.impact={}; target.impact.continuingFall=true; target.initialMotion={};
        target.useTransitionPose=false; target.drawCapturedPose=true;
        log("New wound woke a retained corpse pose.\r\n");
        return;
    }
    std::array<ragdoll::VehicleCollider, ragdoll::maxVehicleColliders> nearby;
    const auto count = nearbyVehicleColliders(target.pose, nearby);
    for (std::size_t i = 0; i < count; ++i) {
        const auto* vehicle = reinterpret_cast<const Ped*>(nearby[i].id);
        if (!accessible(vehicle, moveSpeed + sizeof(Vec3))) continue;
        const auto velocity = toVector(field<Vec3>(vehicle, moveSpeed)) * 50.f;
        if (!ragdoll::movingVehicleNearPose(target.pose, nearby[i], velocity)) continue;
        if (!activePeds.wake(target)) return;
        target.impact = {};
        target.impact.continuingFall = true;
        target.initialMotion = {};
        target.useTransitionPose = false;
        target.drawCapturedPose = true;
        log("Moving vehicle woke a retained corpse pose.\r\n");
        return;
    }
}
