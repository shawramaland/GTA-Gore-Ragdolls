#include "PlayerDeath.h"
#include "RagdollPool.h"
#include "RenderStateScope.h"
#include <iostream>
#include <limits>
#include <map>

using namespace ragdoll;
namespace {
bool passed=true;
void check(bool ok,const char* message){if(!ok){std::cerr<<"FAIL: "<<message<<'\n';passed=false;}}
Pose bodyAt(const btVector3& root){Pose result;for(auto& bone:result)bone=btTransform(btQuaternion::getIdentity(),root);result[Chest].getOrigin()+=btVector3(0,0,.3f);return result;}
PlayerDeathSnapshot dying(std::uint32_t time=1000){PlayerDeathSnapshot s;s.now=time;s.nativeRoot=btVector3(8,12,1);return s;}
struct Record {
    RagdollStage stage=RagdollStage::Running;bool living=false;
    std::uint32_t stillSince=0,captureReadyAt=0;
    std::unique_ptr<int> physics=std::make_unique<int>(1);
    PlayerDeathGuard guard;Pose pose;
};
}
int main() {
    const auto start=dying();
    check(mayStartPlayerDeath(start),"A valid on-foot dying player can use visual ragdoll physics");
    for(const auto phase:{PlayerPhase::Alive,PlayerPhase::Dead,PlayerPhase::Other}){auto s=start;s.phase=phase;check(!mayStartPlayerDeath(s),"Alive, fully dead and respawn states cannot queue player corpse records");}
    {auto s=start;s.inVehicle=true;check(!mayStartPlayerDeath(s),"A player still in a vehicle stays under native death handling");s.inVehicle=false;s.cutscene=true;check(!mayStartPlayerDeath(s),"A cutscene cannot start player death physics");}
    {auto s=start;s.health=100;check(!mayStartPlayerDeath(s),"A player whose health was restored cannot queue a dying pose");}
    for(int fps:{30,60,144}) {
        RagdollPool<Record,4,1> pool;auto& slot=*pool.emptySlot();slot=std::make_unique<Record>();slot->guard={start.now,start.nativeRoot};slot->pose=bodyAt(start.nativeRoot);
        for(int frame=1;frame<fps*2;++frame) {
            auto s=start;s.now+=static_cast<std::uint32_t>(frame*1000/fps);
            slot->pose=bodyAt(start.nativeRoot+btVector3(.4f*frame/fps,0,-.4f*frame/fps));s.body=&slot->pose;
            check(inspectPlayerDeath(slot->guard,s)==PlayerHandover::None,"A nearby finite dying pose remains eligible before native death");
            check(slot->guard.lastNativeRoot==start.nativeRoot,"Visual body motion does not change the tracked native camera anchor");
        }
        auto dead=start;dead.now+=2000;dead.phase=PlayerPhase::Dead;dead.body=&slot->pose;
        check(inspectPlayerDeath(slot->guard,dead)==PlayerHandover::NativeDeath,"The native DEAD state releases the pose before Wasted/respawn");slot.reset();
        check(pool.simulationCount()==0,"Native-death handover releases the player solver");
        auto respawn=start;respawn.phase=PlayerPhase::Alive;respawn.health=100;respawn.nativeRoot=btVector3(300,-90,7);
        check(!mayStartPlayerDeath(respawn),"A hospital respawn cannot reuse the old retained death pose");
    }
    const auto expect=[&](PlayerDeathSnapshot s,PlayerHandover reason){PlayerDeathGuard guard{start.now,start.nativeRoot};check(inspectPlayerDeath(guard,s)==reason,"Unsafe player transition hands control back to the game");};
    {auto s=start;s.sameIdentity=false;expect(s,PlayerHandover::IdentityChanged);}
    {auto s=start;s.health=1;expect(s,PlayerHandover::HealthRestored);}
    {auto s=start;s.inVehicle=true;expect(s,PlayerHandover::Vehicle);}
    {auto s=start;s.cutscene=true;expect(s,PlayerHandover::Cutscene);}
    {auto s=start;s.nativeRoot+=btVector3(20,0,0);expect(s,PlayerHandover::RootJump);}
    {auto s=start;s.now+=6001;expect(s,PlayerHandover::Timeout);}
    {auto s=start;s.now=start.now-1;expect(s,PlayerHandover::Timeout);}
    {auto s=start;auto pose=bodyAt(start.nativeRoot+btVector3(5,0,0));s.body=&pose;expect(s,PlayerHandover::BodyDrift);}
    {auto s=start;auto pose=bodyAt(start.nativeRoot);pose[LeftCalf].getOrigin().setX(std::numeric_limits<float>::quiet_NaN());s.body=&pose;expect(s,PlayerHandover::InvalidPose);}
    {auto s=start;auto pose=bodyAt(start.nativeRoot);pose[Head].getBasis()[0][1]=std::numeric_limits<float>::infinity();s.body=&pose;expect(s,PlayerHandover::InvalidPose);}
    {auto s=start;auto pose=bodyAt(start.nativeRoot);pose[LeftForearm].getOrigin()+=btVector3(10,0,0);s.body=&pose;expect(s,PlayerHandover::InvalidPose);}
    {auto s=start;s.health=std::numeric_limits<float>::quiet_NaN();expect(s,PlayerHandover::InvalidPose);}
    {PlayerDeathGuard guard{0xFFFFFF00u,start.nativeRoot};auto s=start;s.now=50;check(inspectPlayerDeath(guard,s)==PlayerHandover::None,"Timer wrap does not manufacture a six-second death timeout");}
    {
        std::map<unsigned,std::uintptr_t> state{{1,0x12345000u},{3,1},{4,2},{6,0},{7,2},{8,0},{9,2},{10,1},{11,0},{12,0},{14,1},{20,3}};
        const auto before=state;unsigned invalidSets=0;
        const auto get=[&](unsigned key,void* out){const auto found=state.find(key);if(found==state.end())return 0;*static_cast<std::uintptr_t*>(out)=found->second;return 1;};
        const auto set=[&](unsigned key,void* value){if(!state.count(key)){++invalidSets;return 0;}state[key]=reinterpret_cast<std::uintptr_t>(value);return 1;};
        const std::array<unsigned,13> keys{1,3,4,6,7,8,9,10,11,12,14,20,99};
        const auto pass=[&](){RenderStateScope scope(keys,get,set);for(auto& value:state)value.second=0xDEADu;return;};
        pass();check(state==before,"The fragment pass restores texture raster, filtering, addressing, culling and blend states before the death screen");
        check(invalidSets==0,"Unsupported renderer states are never restored as zero values");
    }
    std::cout<<"Player death handover, identity, respawn and render-state checks "<<(passed ? "passed" : "FAILED")<<'\n';return passed ? 0 : 1;
}
