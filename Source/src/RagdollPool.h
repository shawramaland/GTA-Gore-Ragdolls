#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include "RecoveryTiming.h"

namespace ragdoll {

enum class RagdollStage { WaitingForSlot, WaitingForResume, WaitingForDraw, Captured, Running, GettingUp, Retained };

// A pose belongs to its pedestrian, not to a reusable physics slot. Full pools
// reject new records; they never evict an existing corpse or living recovery.
// Record supplies the lifecycle fields and owns physics; the game validates
// native pedestrian identity before accessing a record.
template<class Record, std::size_t Capacity, std::size_t Concurrent>
class RagdollPool {
public:
    auto begin() { return records_.begin(); }
    auto end() { return records_.end(); }
    auto begin() const { return records_.begin(); }
    auto end() const { return records_.end(); }
    auto emptySlot() { return std::find(records_.begin(), records_.end(), nullptr); }

    std::size_t simulationCount() const {
        return static_cast<std::size_t>(std::count_if(begin(), end(), [](const auto& record) {
            if (!record) return false;
            return record->stage == RagdollStage::WaitingForDraw ||
                   record->stage == RagdollStage::Captured || record->stage == RagdollStage::Running;
        }));
    }
    bool hasSimulationSlot() const { return simulationCount() < Concurrent; }
    bool reserve(Record& record, std::uint32_t now) {
        if (record.stage != RagdollStage::WaitingForSlot || !hasSimulationSlot()) return false;
        record.stage = RagdollStage::WaitingForDraw;
        record.captureReadyAt = now;
        return true;
    }
    bool captureExpired(const Record& record, std::uint32_t now) const {
        return record.stage == RagdollStage::WaitingForDraw && now - record.captureReadyAt > 1000u;
    }
    bool retainIfSettled(Record& record, std::uint32_t now, bool settled, std::uint32_t stillMs=800u) {
        if (record.stage != RagdollStage::Running || record.living || !settled) {
            record.stillSince = 0;
            return false;
        }
        if (!record.stillSince) record.stillSince = now;
        else if (now - record.stillSince >= stillMs) {
            record.physics.reset();
            record.stage = RagdollStage::Retained;
            return true;
        }
        return false;
    }
    // The final simulated pose is the first frame of the native blend.
    // Do this exactly once, even if the game announces get-up more than once.
    bool beginRecovery(Record& record, std::uint32_t now) {
        if (!record.living || record.stage != RagdollStage::Running || !record.physics) return false;
        record.recoveryFrom = record.pose;
        record.recoveryAt = now;
        record.stage = RagdollStage::GettingUp;
        record.physics.reset();
        return true;
    }
    bool recoveryFinished(const Record& record, std::uint32_t now) const {
        return record.stage == RagdollStage::GettingUp && now - record.recoveryAt >= recoveryBlendMs;
    }
    bool wake(Record& record) {
        if (record.stage != RagdollStage::Retained || !hasSimulationSlot()) return false;
        record.stage = RagdollStage::Captured;
        record.stillSince = 0;
        return true;
    }
    void requestResume(Record& record) {
        const bool reserved = record.stage == RagdollStage::Running || record.stage == RagdollStage::Captured;
        record.stage = RagdollStage::WaitingForResume;
        if (reserved || hasSimulationSlot()) record.stage = RagdollStage::Captured;
    }
    bool resume(Record& record) {
        if (record.stage != RagdollStage::WaitingForResume || !hasSimulationSlot()) return false;
        record.stage = RagdollStage::Captured;
        return true;
    }

private:
    std::array<std::unique_ptr<Record>, Capacity> records_;
};

}  // namespace ragdoll
