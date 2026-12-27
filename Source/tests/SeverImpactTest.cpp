#include "StandingPose.h"
#include "Gore.h"
#include <algorithm>
#include <cmath>
#include <iostream>

namespace {
using namespace ragdoll;
const btVector3 up(0,0,1);
bool passed=true;
void check(bool ok,const char* message) {if(!ok){passed=false;std::cerr<<"FAIL: "<<message<<'\n';}}
using ragdoll::fixture::standing;
using ragdoll::fixture::tips;
btVector3 core(const Pose& p) {return (p[Hips].getOrigin()*15.f+p[Chest].getOrigin()*23.f)/38.f;}
struct Result {float coreTravel=0,partTravel=0,peak=0;Pose end;};
Result run(Part part,btVector3 direction,int fps,bool fixed,bool pellets=false,bool continuation=false) {
    const auto pose=standing();
    Impact hit{ImpactKind::Gunshot,direction,{0,0,0},.65f,part,continuation,pellets};
    const auto cuts=cutBit(severRoot(part));
    if(fixed)hit.severingCuts=cuts;
    Ragdoll body(pose,up,{0,0,0},hit,&tips);
    body.detach(cuts);
    const auto start=body.bonePose();
    for(unsigned i=0;i<PartCount;++i)check((start[i].getOrigin()-pose[i].getOrigin()).length()<.0001f,
        "A severing impact changes velocity without jumping the captured pose");
    Result result;
    for(int frame=1;frame<=int(.25f*fps+.5f);++frame) {
        body.advance(1.f/fps);result.end=body.bonePose();
        result.peak=std::max(result.peak,result.end[Hips].getOrigin().z()-pose[Hips].getOrigin().z());
    }
    result.coreTravel=(core(result.end)-core(pose)).dot(direction);
    result.partTravel=(result.end[part].getOrigin()-pose[part].getOrigin()).dot(direction);
    check(result.peak<.12f,"A severing gunshot does not launch the hips upward");
    for(const auto& t:result.end)check(std::isfinite(t.getOrigin().length2()),"Every severed impact remains finite");
    return result;
}
void initialHits(int fps) {
    for(const auto part:{Head,LeftUpperArm,LeftForearm,RightUpperArm,RightForearm,LeftThigh,LeftCalf,RightThigh,RightCalf}) {
        for(const auto direction:{btVector3(0,1,0),btVector3(0,-1,0),btVector3(1,0,0),btVector3(-1,0,0)}) {
            const auto legacy=run(part,direction,fps,false);
            const auto fixed=run(part,direction,fps,true);
            const auto continued=run(part,direction,fps,true,false,true);
            const auto shotgun=run(part,direction,fps,true,true);
            std::cout<<"fps "<<fps<<" part "<<part<<" dir "<<direction.x()<<','<<direction.y()
                <<" old core "<<legacy.coreTravel<<" new core "<<fixed.coreTravel<<" branch "<<fixed.partTravel
                <<" continued "<<continued.coreTravel<<" shotgun "<<shotgun.coreTravel<<'\n';
            check(fixed.coreTravel>.035f,"A fatal severing hit visibly moves the torso along the shot direction");
            check(fixed.coreTravel>legacy.coreTravel+.02f,"Impulse no longer disappears into the disconnected limb");
            check(continued.coreTravel>.035f,"A fresh severing shot is not swallowed by an earlier fall handoff");
            check(shotgun.coreTravel>fixed.coreTravel,"Shotguns give a stronger bounded body response");
            check(fixed.coreTravel<.8f && shotgun.coreTravel<1.1f,"Severed-shot body travel stays bounded");
        }
    }
}
void pendingAndDetached(int fps) {
    const auto pose=standing();Impact wake;wake.continuingFall=true;
    for(const auto root:severRoots) {
        // A newly cut branch of a woken corpse must share this fresh hit.
        Ragdoll deferred(pose,up,{0,0,0},wake,&tips);
        deferred.hit(root,pose[root].getOrigin(),{0,1,0},6.f,true);
        deferred.detach(cutBit(root));
        Ragdoll isolated(pose,up,{0,0,0},wake,&tips);
        isolated.detach(cutBit(root));
        isolated.hit(root,pose[root].getOrigin(),{0,1,0},6.f,true);
        Ragdoll untouched(pose,up,{0,0,0},wake,&tips);
        untouched.detach(cutBit(root));
        for(int frame=0;frame<int(.15f*fps);++frame) {
            deferred.advance(1.f/fps);isolated.advance(1.f/fps);untouched.advance(1.f/fps);
        }
        const auto d=deferred.bonePose(),i=isolated.bonePose(),u=untouched.bonePose();
        check((core(d)-core(u)).y()>.001f,"A pending cut hit reaches the torso before the joint is removed");
        check((core(i)-core(u)).length()<.001f,"Shooting existing debris cannot push its former parent remotely");
        check((i[root].getOrigin()-u[root].getOrigin()).length()>.005f,"Existing detached debris still receives its local impulse");
    }
}
void noReplay(int fps) {
    const auto pose=standing();
    Impact hit{ImpactKind::Gunshot,{0,1,0},{0,0,0},.65f,LeftUpperArm};hit.severingCuts=cutBit(LeftUpperArm);
    Ragdoll once(pose,up,{0,0,0},hit,&tips),twice(pose,up,{0,0,0},hit,&tips);
    once.detach(hit.severingCuts);twice.detach(hit.severingCuts);twice.detach(hit.severingCuts);
    for(int frame=0;frame<fps;++frame){once.advance(1.f/fps);twice.advance(1.f/fps);}
    const auto a=once.bonePose(),b=twice.bonePose();
    for(unsigned i=0;i<PartCount;++i)check((a[i].getOrigin()-b[i].getOrigin()).length()<.0001f,
        "Repeated cut commits do not replay the severing-shot impulse");
}
void existingFall(int fps) {
    const auto pose=standing();Impact wake;wake.continuingFall=true;
    const auto root=LeftUpperArm;
    Impact cutting{ImpactKind::Gunshot,{0,1,0},{0,0,0},.65f,LeftForearm};cutting.severingCuts=cutBit(root);
    Ragdoll active(pose,up,{0,0,0},wake,&tips),control(pose,up,{0,0,0},wake,&tips);
    check(active.severingShot(cutting),"A fresh killing shot can push a previously active living ragdoll");
    active.detach(cutBit(root));control.detach(cutBit(root));
    check(!active.severingShot(cutting),"A now-detached branch cannot send another killing-hit push into the torso");
    for(int i=0;i<int(.25f*fps);++i){active.advance(1.f/fps);control.advance(1.f/fps);}
    check((core(active.bonePose())-core(control.bonePose())).y()>.035f,
        "Existing falls receive the new severing-shot impulse without restarting their pose");
}
}
int main() {
    for(const int fps:{30,60,144}) {initialHits(fps);pendingAndDetached(fps);noReplay(fps);existingFall(fps);}
    std::cout<<"Severing impact checks "<<(passed ? "passed" : "FAILED")<<'\n';return passed ? 0 : 1;
}
