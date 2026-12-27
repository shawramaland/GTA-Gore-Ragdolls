#include "StandingPose.h"
#include "Ragdoll.h"
#include "RagdollPool.h"
#include "FrameWork.h"

#include <cmath>
#include <iostream>

namespace {
using namespace ragdoll;
using Stage = RagdollStage;

struct Record {
    int id = 0;
    Stage stage = Stage::WaitingForSlot;
    std::uint32_t captureReadyAt = 0, stillSince = 0;
    bool living = false;
    Pose pose;
    Pose recoveryFrom;
    std::uint32_t recoveryAt = 0;
    PoseTips tips;
    std::unique_ptr<Ragdoll> physics;
};

Pose standingPose(float x) {
    auto pose = fixture::standing();
    for (auto& part : pose) part.getOrigin()[0] += x;
    return pose;
}

bool checkCrowd(int fps, bool mesh = false) {
    constexpr int corpses = 24, concurrent = 8;
    RagdollPool<Record, corpses, concurrent> pool;
    std::array<Record*, corpses> identities{};
    std::array<Pose, corpses> saved;
    std::array<bool, corpses> retained{};
    for (int id = 0; id < corpses; ++id) {
        auto record = std::make_unique<Record>();
        record->id = id;
        record->pose = standingPose(id * 3.f);
        record->tips = {btVector3(id*3.f-.25f,0,.99f), btVector3(id*3.f+.25f,0,.99f),
                        btVector3(id*3.f-.10f,0,.12f), btVector3(id*3.f+.10f,0,.12f)};
        pool.reserve(*record, 100);
        const auto slot = pool.emptySlot();
        if (slot == pool.end()) return false;
        identities[id] = record.get();
        *slot = std::move(record);
    }
    if (pool.emptySlot() != pool.end() || pool.simulationCount() != concurrent) return false;
    // Sixteen queued pedestrians must not consume a solver or time out while
    // waiting. In particular, queuing a fifth must not discard the first.
    for (int i = concurrent; i < corpses; ++i)
        if (pool.captureExpired(*identities[i], 5000)) return false;
    int peak = 0, retainedCount = 0;
    FrameWork work;
    for (int frame = 1; frame <= 30 * fps; ++frame) {
        work.beginFrame();
        const auto now = 100u + static_cast<std::uint32_t>(frame * 1000.f / fps);
        for (auto& record : pool) {
            if (!record || record.get() != identities[record->id]) return false;
            if (record->stage == Stage::Retained) {
                for (unsigned part = 0; part < PartCount; ++part) {
                    if ((record->pose[part].getOrigin()-saved[record->id][part].getOrigin()).length2() > 1e-10f)
                        return false;
                    if (btFabs(record->pose[part].getRotation().dot(saved[record->id][part].getRotation())) < .99999f)
                        return false;
                }
                continue;
            }
            if (record->stage == Stage::WaitingForSlot) pool.reserve(*record, now);
            if (record->stage == Stage::WaitingForDraw) {
                record->stage = Stage::Captured;
            }
            if(record->stage == Stage::Captured && work.startRagdoll()) {
                record->physics = std::make_unique<Ragdoll>(record->pose, btVector3(0,0,1), btVector3(0,0,0),
                    Impact{ImpactKind::Shove, btVector3(0,1,0), btVector3(0,0,0), .45f}, &record->tips);
                if (mesh) record->physics->setWorldGeometry({
                    {{-5,-10,0},{80,-10,0},{80,10,0}}, {{-5,-10,0},{80,10,0},{-5,10,0}}
                });
                record->stage = Stage::Running;
            }
            if (!record->physics) continue;
            record->physics->advance(1.f / fps);
            const auto next = record->physics->bonePose();
            record->tips = transformPoseTips(record->pose, next, record->tips);
            record->pose = next;
            if (pool.retainIfSettled(*record, now, record->physics->settled())) {
                if (record->pose[Chest].getOrigin().z() > .65f || record->physics) return false;
                saved[record->id] = record->pose;
                retained[record->id] = true;
                ++retainedCount;
            }
        }
        peak = std::max(peak, static_cast<int>(pool.simulationCount()));
        if (peak > concurrent) return false;
    }
    std::cout << fps << (mesh ? " mesh" : " plane") << " FPS: " << retainedCount << " retained corpses, peak " << peak << " solvers.\n";
    if (retainedCount != corpses || pool.simulationCount() != 0) return false;
    auto& corpse = *identities[0];
    const auto before = corpse.pose;
    const auto tips = corpse.tips;
    VehicleCollider car{1, btTransform(btQuaternion::getIdentity(),
        before[Hips].getOrigin()+btVector3(0,0,.5f)), btVector3(.9f,1.6f,.65f)};
    if (movingVehicleNearPose(before, car, btVector3(0,0,0)) ||
        !movingVehicleNearPose(before, car, btVector3(2,0,0))) return false;
    car.pose.getOrigin() += btVector3(0,0,5);
    if (movingVehicleNearPose(before, car, btVector3(2,0,0))) return false;
    if (!pool.wake(corpse) || pool.simulationCount() != 1 || pool.wake(corpse)) return false;
    Impact passive;
    passive.continuingFall = true;
    corpse.physics = std::make_unique<Ragdoll>(corpse.pose, btVector3(0,0,1), btVector3(0,0,0), passive, &tips);
    const auto restored = corpse.physics->bonePose();
    for (unsigned part = 0; part < PartCount; ++part)
        if ((restored[part].getOrigin()-before[part].getOrigin()).length() > .0001f) return false;
    car.pose.getOrigin() = before[Hips].getOrigin() + btVector3(0, -3.5f, .55f);
    for (int frame = 0; frame < fps; ++frame) {
        car.pose.getOrigin() += btVector3(0, 6.f / fps, 0);
        corpse.physics->setVehicles(&car, 1);
        corpse.physics->advance(1.f / fps);
    }
    const auto moved = corpse.physics->bonePose()[Hips].getOrigin();
    if (!corpse.physics->hasVehicleContact() || (moved-before[Hips].getOrigin()).length() < .08f) return false;
    // Native ped deletion frees exactly its record. A reused slot gets fresh
    // data, while every other corpse keeps its own final pose.
    pool.begin()->reset();
    if (pool.emptySlot() != pool.begin()) return false;
    for (int i = 1; i < corpses; ++i)
        if (identities[i]->id != i || !retained[i]) return false;
    return true;
}

bool checkRecoveryAndTimeout() {
    RagdollPool<Record, 3, 1> pool;
    auto record = std::make_unique<Record>();
    record->living = true;
    if (!pool.reserve(*record, 50)) return false;
    auto& living = *record;
    *pool.emptySlot() = std::move(record);
    if (!pool.captureExpired(living, 1051)) return false;
    living.stage = Stage::Running;
    if (pool.retainIfSettled(living, 2000, true) || pool.retainIfSettled(living, 4000, true) ||
        living.stage != Stage::Running || pool.hasSimulationSlot()) return false;
    living.stage = Stage::GettingUp;
    if (!pool.hasSimulationSlot()) return false;
    Record queued;
    if (pool.captureExpired(queued, 9000) || !pool.reserve(queued, 9000) ||
        pool.captureExpired(queued, 9001)) return false;
    // A brief slow point in a fall must not be mistaken for a settled corpse.
    living.stage = Stage::Running;
    living.living = false;
    if (pool.retainIfSettled(living, 5000, true) || pool.retainIfSettled(living, 5200, false) ||
        pool.retainIfSettled(living, 6000, true) || pool.retainIfSettled(living, 6400, true)) return false;
    return pool.retainIfSettled(living, 6800, true) && living.stage == Stage::Retained;
}

bool checkRecoveryTransition() {
    RagdollPool<Record, 2, 1> pool;
    *pool.emptySlot() = std::make_unique<Record>();
    *pool.emptySlot() = std::make_unique<Record>();
    auto& actor = **pool.begin();
    auto& waiting = **(pool.begin()+1);
    actor.pose = standingPose(3.f);
    actor.stage = Stage::Running;
    actor.physics = std::make_unique<Ragdoll>(actor.pose, btVector3(0,0,1), btVector3(0,0,0), Impact{});
    const std::uint32_t start = 0xfffffff0u;
    if (pool.beginRecovery(actor,start) || !actor.physics) return false;
    actor.living = true;
    if (!pool.beginRecovery(actor,start) || actor.physics || actor.stage != Stage::GettingUp) return false;
    if (!pool.reserve(waiting,start) || pool.recoveryFinished(actor,start+349u)) return false;
    actor.pose = standingPose(8.f);
    if (pool.beginRecovery(actor,start+200u) || actor.recoveryAt!=start) return false;
    if (actor.recoveryFrom[Hips].getOrigin().x()!=3.f || !pool.recoveryFinished(actor,start+350u)) return false;
    actor.living = false;
    pool.requestResume(actor);
    return actor.stage==Stage::WaitingForResume && !pool.recoveryFinished(actor,start+400u);
}

bool checkResumeBudget() {
    RagdollPool<Record, 3, 1> pool;
    for (int i = 0; i < 3; ++i) *pool.emptySlot() = std::make_unique<Record>();
    auto& running = **pool.begin();
    auto& recovering = **(pool.begin()+1);
    auto& corpse = **(pool.begin()+2);
    running.stage = Stage::Running;
    recovering.stage = Stage::GettingUp;
    corpse.stage = Stage::Retained;
    pool.requestResume(recovering);
    if (recovering.stage != Stage::WaitingForResume || pool.wake(corpse) ||
        pool.resume(recovering) || pool.simulationCount() != 1) return false;
    pool.requestResume(running);
    if (running.stage != Stage::Captured || pool.simulationCount() != 1) return false;
    running.stage = Stage::Retained;
    return pool.resume(recovering) && recovering.stage == Stage::Captured && pool.simulationCount() == 1;
}
}  // namespace

int main() {
    bool passed = checkRecoveryAndTimeout() && checkResumeBudget() && checkRecoveryTransition();
    for (int fps : {30, 60, 144}) passed = checkCrowd(fps) && passed;
    passed = checkCrowd(60, true) && passed;
    return passed ? 0 : 1;
}
