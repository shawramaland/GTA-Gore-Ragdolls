#include "MissionCorpse.h"
#include <iostream>
#include <limits>

namespace {
using namespace ragdoll;
bool passed=true;
void check(bool ok,const char* message) { if(!ok){passed=false;std::cerr<<"FAIL: "<<message<<'\n';} }
}
int main() {
    PlayerDeathSnapshot base;base.phase=PlayerPhase::Dead;base.now=2000;base.nativeRoot={12,-8,1};
    MissionCorpseGuard guard{base.now,base.nativeRoot};
    Pose pose;for(auto& bone:pose)bone=btTransform(btQuaternion::getIdentity(),base.nativeRoot);
    base.body=&pose;
    check(keepMissionCorpsePose(guard,base),"Native-dead, finite, on-foot script corpse can keep a visual override");
    for(int fps:{30,60,144})for(int frame=0;frame<fps*10;++frame) {
        auto s=base;s.now+=frame*1000/fps;
        check(keepMissionCorpsePose(guard,s),"An unmoved native corpse remains eligible across frame rates");
        check(guard.nativeRoot==base.nativeRoot && s.nativeRoot==base.nativeRoot,"The visual guard leaves native position unchanged");
    }
    for(auto phase:{PlayerPhase::Alive,PlayerPhase::Other}) {
        auto s=base;s.phase=phase;check(!keepMissionCorpsePose(guard,s),"Living or reused script actors immediately return to native rendering");
    }
    {auto s=base;s.sameIdentity=false;check(!keepMissionCorpsePose(guard,s),"Deleted, streamed-out or changed models cannot keep a saved pose");}
    {auto s=base;s.inVehicle=true;check(!keepMissionCorpsePose(guard,s),"Vehicle transitions release the saved pose");}
    {auto s=base;s.cutscene=true;check(!keepMissionCorpsePose(guard,s),"Cutscenes release the visual override");}
    {auto s=base;s.health=1;check(!keepMissionCorpsePose(guard,s),"Script resurrection cannot retain a corpse pose");}
    {auto s=base;s.health=std::numeric_limits<float>::quiet_NaN();check(!keepMissionCorpsePose(guard,s),"Invalid native health fails closed");}
    {auto s=base;s.nativeRoot+=btVector3(.6f,0,0);check(!keepMissionCorpsePose(guard,s),"Native scripted movement wins over the saved root");}
    {auto s=base;s.now+=120001;check(keepMissionCorpsePose(guard,s),"A valid mission corpse cannot disappear at a fixed timeout");}
    {auto s=base;s.phase=PlayerPhase::Dying;check(keepMissionCorpsePose(guard,s),"Native DYING permits an early visual fall");}
    {auto s=base;s.now-=1;check(!keepMissionCorpsePose(guard,s),"A world clock reset releases old records");}
    for(auto& bone:pose)bone.getOrigin()+=btVector3(9,0,0);
    check(!keepMissionCorpsePose(guard,base),"A simulated body cannot drift far from its unchanged script root");
    for(auto& bone:pose)bone.getOrigin()=base.nativeRoot;
    pose[LeftCalf].getOrigin().setX(std::numeric_limits<float>::quiet_NaN());
    check(!keepMissionCorpsePose(guard,base),"Invalid simulated vertices fail closed before native rendering");
    pose[LeftCalf].getOrigin()=base.nativeRoot;pose[Chest].getBasis().setValue(0,0,0,0,0,0,0,0,0);
    check(!keepMissionCorpsePose(guard,base),"Degenerate simulated bone matrices are rejected");
    std::cout<<"Mission corpse lifecycle checks "<<(passed ? "passed" : "FAILED")<<'\n';
    return passed ? 0 : 1;
}
