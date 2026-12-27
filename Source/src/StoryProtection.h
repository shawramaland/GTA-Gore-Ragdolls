#pragma once

namespace ragdoll {

enum class StoryBlock { None, WorldUnavailable, Cutscene, Mission, DetectorUnavailable };
struct StorySnapshot {
    bool worldReady=false, cutscene=false, missionKnown=false, onMission=false;
};

// Hooks can observe a cutscene/loading state between update ticks. Latch the
// need to discard old records, but destroy them at the next update boundary:
// a render/damage callback may still have a reference to one of those records.
class StoryProtection {
public:
    bool observe(const StorySnapshot& state, bool enabled=true, bool missionRagdolls=true, bool fullMissionEffects=false) {
        // A mission flag change alone does not invalidate physical bodies.
        // Actual suspension (cutscene/loading/legacy mission-off) still latches
        // retirement for the update boundary, never a nested native callback.
        missionKnown_=state.missionKnown;
        onMission_=state.onMission;
        missionRagdolls_=missionRagdolls;
        fullMissionEffects_=fullMissionEffects && missionRagdolls;
        cutscene_=state.cutscene;
        const auto reason=!state.worldReady ? StoryBlock::WorldUnavailable :
            state.cutscene && !fullMissionEffects_ ? StoryBlock::Cutscene :
            !enabled ? StoryBlock::None :
            !state.missionKnown && !fullMissionEffects_ ? StoryBlock::DetectorUnavailable :
            state.onMission && !missionRagdolls ? StoryBlock::Mission : StoryBlock::None;
        if (reason!=reason_ && reason!=StoryBlock::None) resetPending_=true;
        reason_=reason;
        return blocked();
    }
    bool blocked() const { return reason_!=StoryBlock::None || resetPending_; }
    bool resetPending() const { return resetPending_; }
    void recordsCleared() { resetPending_=false; }
    StoryBlock reason() const { return reason_; }
    bool onMission() const { return missionKnown_ && onMission_; }
    bool allowsDebugTests() const { return !blocked() && missionKnown_ && !onMission() && !cutscene_; }
    bool allowsActor(unsigned createdBy, bool player, bool enabled=true) const {
        // Full effects includes script NPCs even outside the global mission
        // flag. Unknown creator values still use native rendering.
        return !blocked() && (!enabled || player || createdBy==1u || (fullMissionEffects_ && createdBy==2u));
    }
    bool protectsNativeControl(unsigned createdBy, bool player, bool enabled=true) const {
        return enabled && !player && createdBy==2u;
    }
    bool allowsMissionVisual(unsigned createdBy, bool player, bool enabled=true) const {
        return !fullMissionEffects_ && enabled && !blocked() && missionRagdolls_ && createdBy==2u && !player;
    }
    bool allowsMissionCorpse(unsigned createdBy, bool player, bool nativeDead, bool enabled=true) const {
        // The adapter supplies a confirmed native DYING/DEAD state and finite
        // nonpositive health. Drawing never forces a mission actor to die.
        return allowsMissionVisual(createdBy,player,enabled) && nativeDead;
    }
private:
    StoryBlock reason_=StoryBlock::WorldUnavailable;
    bool resetPending_=true;
    bool missionKnown_=false, onMission_=false, missionRagdolls_=true;
    bool fullMissionEffects_=false, cutscene_=false;
};

inline const char* storyBlockName(StoryBlock reason) {
    switch(reason) {
        case StoryBlock::WorldUnavailable: return "world unavailable";
        case StoryBlock::Cutscene: return "cutscene";
        case StoryBlock::Mission: return "mission active";
        case StoryBlock::DetectorUnavailable: return "mission detector unavailable";
        default: return "free roam";
    }
}

} // namespace ragdoll
