#include "DeathCapture.h"
#include <iostream>
#include <limits>

int main() {
    using namespace ragdoll;bool passed=true;
    const auto check=[&](bool ok,const char* message){if(!ok){passed=false;std::cerr<<"FAIL: "<<message<<'\n';}};
    for(float distance:{0.f,20.f,28.f,60.f,119.f,150.f,300.f}) {
        check(deathCaptureInRange(true,distance*distance),"A rendered death remains eligible beyond the old nearby/hit limits");
        check(deathCaptureInRange(false,distance*distance)==(distance<120),"Offscreen damage capture uses its separate bounded range");
    }
    check(deathCaptureInRange(true,8.f*8.f+40.f*40.f),"An enemy on another floor has no 2.5 m height exclusion");
    check(!deathCaptureInRange(true,std::numeric_limits<float>::quiet_NaN()),"Invalid coordinates cannot reach death capture");
    DeathCaptureHistory<64> history;
    // All deaths in one update are retained. The former nearest-only scan
    // overwrote its previous-alive list and permanently lost the others.
    for(int batch=0;batch<2;++batch)for(int n=0;n<24;++n) {
        DeathCaptureKey key{static_cast<std::uintptr_t>(n+1),static_cast<std::uintptr_t>(n+100),n};
        check(history.contains(key)==(batch!=0),"A batch of 24 deaths can be captured once each without losing its neighbours");
        if(!history.contains(key))check(history.remember(key),"Every simultaneous death fits in the capture history");
    }
    DeathCaptureKey revived{2,101,1},newClump{2,900,1},newHandle{2,101,257};
    check(!history.contains(newClump) && !history.contains(newHandle),"New clumps and reused pool generations cannot inherit a prior corpse's attempt");
    history.prune([&](const DeathCaptureKey& key){return !(key==revived);});
    check(!history.contains(revived),"Native revival/deletion clears capture history for the actor");
    check(history.remember(revived),"A later death can be captured after native revival");
    DeathCaptureHistory<1> tiny;check(tiny.remember(revived) && !tiny.remember(newClump),"A full history cannot evict or alias an existing corpse");
    tiny.clear();check(!tiny.contains(revived) && tiny.remember(newClump),"World resets clear stale capture generations");
    return passed ? 0 : 1;
}
