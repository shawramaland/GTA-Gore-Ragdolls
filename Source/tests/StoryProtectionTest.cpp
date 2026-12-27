#include "StoryProtection.h"
#include "RagdollPool.h"
#include <iostream>

namespace {
using namespace ragdoll;
bool passed=true;
void check(bool value,const char* message) {
    if (!value) { passed=false; std::cerr<<"FAIL: "<<message<<'\n'; }
}
const StorySnapshot freeRoam{true,false,true,false}, mission{true,false,true,true},
    cutscene{true,true,true,true}, loading{}, missingDetector{true,false,false,false};

// Exercise the same gate with real pool lifecycle states and callback order.
// This harness does not execute the Windows adapter or either game's scripts.
struct Actor {
    RagdollStage stage=RagdollStage::WaitingForSlot;
    unsigned createdBy=1;
    bool player=false;
    bool living=true;
    unsigned captureReadyAt=0;
};
struct Runtime {
    StoryProtection guard;
    StorySnapshot state=freeRoam;
    RagdollPool<Actor,16,8> pool;
    bool enabled=true;
    bool missionRagdolls=false;
    bool fullMissionEffects=false;
    unsigned hits=0,bumps=0,nativeCalls=0,customCalls=0,cleanupCount=0;
    bool allowed(unsigned createdBy=1,bool player=false) {
        guard.observe(state,enabled,missionRagdolls,fullMissionEffects);
        return guard.allowsActor(createdBy,player,enabled);
    }
    void update() {
        guard.observe(state,enabled,missionRagdolls,fullMissionEffects);
        if (guard.resetPending()) {
            for(auto& actor:pool) actor.reset();
            hits=bumps=0; ++cleanupCount; guard.recordsCleared();
        }
        if (!guard.blocked()) for(auto& actor:pool)
            if(actor && !guard.allowsActor(actor->createdBy,actor->player,enabled)) actor.reset();
    }
    void damage(unsigned createdBy,bool player=false) {
        ++nativeCalls; // Native damage always runs, including protected actors.
        if(allowed(createdBy,player)) {++hits;++customCalls;}
    }
    void draw(unsigned createdBy,bool player=false) {
        if(allowed(createdBy,player)) ++customCalls;
        else ++nativeCalls;
    }
    void add(unsigned createdBy,bool player,RagdollStage stage) {
        if(!allowed(createdBy,player))return;
        auto slot=pool.emptySlot();
        if(slot!=pool.end()) *slot=std::make_unique<Actor>(Actor{stage,createdBy,player});
    }
    bool empty() const {for(const auto& actor:pool)if(actor)return false;return true;}
};

void boundaries() {
    for(const auto reason:{mission,cutscene,loading,missingDetector}) {
        Runtime r;r.update();
        for(auto stage:{RagdollStage::WaitingForSlot,RagdollStage::WaitingForResume,RagdollStage::WaitingForDraw,RagdollStage::Captured,
            RagdollStage::Running,RagdollStage::Retained,RagdollStage::GettingUp})r.add(1,false,stage);
        r.add(1,true,RagdollStage::Running);r.hits=6;r.bumps=3;
        check(!r.empty(),"Free roam has live/retained/queued test records");
        r.state=reason;
        const auto calls=r.customCalls;
        r.damage(1);r.damage(2);r.damage(1,true);r.draw(1);r.draw(2);r.draw(1,true);
        r.add(1,false,RagdollStage::Running);
        check(r.customCalls==calls,"Mission/cutscene/loading blocks every tested custom callback");
        check(r.nativeCalls==6,"Native health/render callbacks remain available during suspension");
        check(!r.empty(),"A nested hook must not destroy records referenced by its caller");
        r.update();
        check(r.empty() && r.hits==0 && r.bumps==0,"Update boundary discards all actor stages and pending impacts");
        const auto clears=r.cleanupCount;
        for(int i=0;i<8;++i) {r.damage(1);r.draw(1);r.update();}
        check(r.cleanupCount==clears,"Continuous protected frames do not repeatedly retire records");
        r.state=freeRoam;r.update();
        check(r.allowed() && r.empty() && r.hits==0,"Returning to free roam cannot replay old falls or hits");
        r.damage(1);check(r.hits==1,"Fresh free-roam reactions resume normally");
    }
}

void midFrameAndActors() {
    Runtime r;r.update();r.add(1,false,RagdollStage::Running);
    r.state=mission;r.draw(1); // Mission starts after update, before rendering.
    r.state=freeRoam;
    check(!r.allowed(),"A quick mission start/end still blocks stale records until cleanup");
    check(!r.empty(),"Render-time detection only latches cleanup");
    r.update();check(r.allowed() && r.empty(),"Safe-point cleanup completes the resume barrier");
    const auto native=r.nativeCalls, custom=r.customCalls;
    for(unsigned type:{0u,2u,3u,255u}) {r.damage(type);r.draw(type);r.add(type,false,RagdollStage::Running);}
    check(r.customCalls==custom && r.nativeCalls==native+8 && r.empty(),
        "Script-created/unknown actors stay native even with the global mission flag clear");
    r.add(1,false,RagdollStage::Running);
    (*r.pool.begin())->createdBy=2;
    r.update();check(r.empty(),"An ambient actor claimed by a script loses its saved custom pose");
    r.state=mission;r.damage(1,true);check(!r.allowed(1,true),"Player reactions are also suspended during missions");
    r.state=loading;r.enabled=false;
    r.update();check(!r.allowed(),"Opt-out does not permit callbacks against an unloaded world");
    r.state=cutscene;r.update();check(!r.allowed(),"Opt-out does not bypass cutscene protection");
    r.state=missingDetector;r.update();check(r.allowed(2),"Explicit opt-out permits experimental mission actors");
    r.enabled=true;
    check(!r.allowed(),"Unavailable detector fails closed when protection is re-enabled");
    r.update();r.state=freeRoam;r.update();
    check(r.allowed(),"A valid mission-state observation can resume free roam");
}

void guardedMissions() {
    Runtime r;r.missionRagdolls=true;r.update();
    r.add(1,false,RagdollStage::Running);r.hits=3;
    r.state=mission;
    check(r.allowed(),"A mission flag alone cannot interrupt existing ambient physics");
    r.update();
    check(!r.empty() && r.hits==3,"Existing bodies and impacts survive a mission boundary");
    check(r.allowed(1,true),"Mission player uses the existing protected death/respawn path");
    check(!r.allowed(2),"Script actors cannot enter native movement, forced-fall or full damage paths");
    check(r.guard.allowsMissionVisual(2,false),"Script actors can receive render-only hit reactions");
    for(unsigned creator:{0u,1u,3u,255u})
        check(!r.guard.allowsMissionCorpse(creator,false,true),"Unknown or ambient actors do not use the script visual exception");
    check(r.guard.allowsMissionCorpse(2,false,true),"Native-confirmed mission deaths are eligible for visual physics");
    check(!r.guard.allowsMissionCorpse(2,false,false) && !r.guard.allowsMissionCorpse(2,true,true),
        "Live NPCs and players cannot enter the script corpse exception");
    check(!r.guard.allowsDebugTests(),"Fatal debug tests cannot change mission outcomes");
    r.damage(1);r.damage(2);r.damage(1,true);
    check(r.nativeCalls==3 && r.hits==5,"Every mission hit reaches native damage; script actors remain separate");
    r.state=freeRoam;check(r.allowed(),"Mission completion cannot blank the saved bodies");
    r.update();check(!r.empty(),"Settled/running bodies survive completion or failure");
    check(r.guard.allowsMissionCorpse(2,false,true),"Script corpses can keep physics when the mission flag ends");
    r.state=mission;r.draw(1);r.state=freeRoam;
    check(r.allowed(),"Rapid mission-flag transitions do not create a one-frame blackout");
    r.state=cutscene;r.draw(1);
    check(!r.guard.allowsMissionVisual(2,false),"Cutscenes take native presentation priority immediately");
    r.update();check(r.empty(),"Cutscene cleanup still retires actor references safely");
    r.state=mission;r.update();check(r.allowed(),"Interactive mission physics resumes after the cutscene");
    r.state=missingDetector;r.update();check(!r.allowed(),"Unavailable mission detection remains protected");
}

void fullMissions() {
    Runtime r;r.missionRagdolls=true;r.fullMissionEffects=true;r.update();
    r.add(1,false,RagdollStage::Running);r.add(2,false,RagdollStage::Running);
    for(const auto state:{mission,cutscene,missingDetector,freeRoam,mission,freeRoam}) {
        r.state=state;
        const auto native=r.nativeCalls, custom=r.customCalls;
        r.damage(1);r.damage(2);r.draw(1);r.draw(2);r.update();
        check(r.allowed(1) && r.allowed(2),"Full effects includes ambient and script NPCs across mission/cutscene flags");
        check(r.nativeCalls==native+2 && r.customCalls==custom+4,
            "Mission/script damage reaches native damage once and the same effects callbacks as ambient damage");
        check(!r.empty() && !r.guard.resetPending(),"Mission changes do not erase existing bodies, wounds or pending impacts");
        check(!r.guard.allowsMissionVisual(2,false) && !r.guard.allowsMissionCorpse(2,false,true),
            "Full mission actors enter ordinary gore/physics instead of the old reduced visual branch");
        if(state.cutscene || state.onMission || !state.missionKnown)
            check(!r.guard.allowsDebugTests(),"Full effects still prevents fatal debug hotkeys changing mission outcomes");
    }
    check(r.guard.protectsNativeControl(2,false) && !r.guard.protectsNativeControl(1,false) &&
          !r.guard.protectsNativeControl(2,true),"Script root and movement protection is separate from effect eligibility");
    for(unsigned creator:{0u,3u,255u})check(!r.allowed(creator),"Unknown actor ownership does not enable unsupported effects");
    r.state=loading;r.damage(2);r.update();
    check(!r.allowed(2) && r.empty(),"World unloading still retires native references at the update boundary");
    r.state=mission;r.update();check(r.allowed(2),"New mission effects resume after a world is loaded");
    r.missionRagdolls=false;r.update();
    check(!r.allowed(2),"An explicit legacy mission-off setting is still respected");
}
}
int main() {
    boundaries();midFrameAndActors();guardedMissions();fullMissions();
    std::cout<<"Story protection checks "<<(passed ? "passed" : "FAILED")<<'\n';
    return passed ? 0 : 1;
}
