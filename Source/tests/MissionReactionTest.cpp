#include "StandingPose.h"
#include "LiveReaction.h"
#include "MissionCorpse.h"
#include <cmath>
#include <iostream>

namespace {
using namespace ragdoll;
bool passed=true;
void check(bool value,const char* message) {
    if(!value){passed=false;std::cerr<<"FAIL: "<<message<<'\n';}
}
using ragdoll::fixture::standing;
using ragdoll::fixture::tips;
bool equal(const btTransform& a,const btTransform& b) {
    if((a.getOrigin()-b.getOrigin()).length()>1e-6f)return false;
    for(unsigned i=0;i<3;++i)if((a.getBasis().getRow(i)-b.getBasis().getRow(i)).length()>1e-6f)return false;
    return true;
}
void overlay(int fps,float yaw,bool occupied) {
    const btTransform place(btQuaternion({0,0,1},yaw),{7,-4,0});
    auto input=standing();for(auto& bone:input)bone=place*bone;
    const PoseTips placed{place*tips.leftHand,place*tips.rightHand,place*tips.leftFoot,place*tips.rightFoot};
    const Impact hit{ImpactKind::Gunshot,quatRotate(place.getRotation(),{0,1,0}),{0,0,0},.35f,Chest};
    float peak=0.f,frameJump=0.f;
    auto previous=input;
    for(int frame=0;frame<=fps;++frame) {
        const float age=float(frame)/fps;
        // Native locomotion can continue while the visual upper-body reaction
        // plays. The pelvis/leg matrices must match that moving native input.
        const auto shift=quatRotate(place.getRotation(),{age*.4f,age*.8f,0});
        auto native=input;for(auto& bone:native)bone.getOrigin()+=shift;
        const PoseTips feet{placed.leftHand+shift,placed.rightHand+shift,placed.leftFoot+shift,placed.rightFoot+shift};
        const auto before=native;
        const auto pose=missionHitPose(native,feet,hit,age,occupied,true);
        for(auto part:{Hips,LeftThigh,LeftCalf,RightThigh,RightCalf})check(equal(pose[part],native[part]),
            "Visual mission hits preserve the native pelvis and every leg matrix during movement");
        check((pose[Chest].getOrigin()-native[Chest].getOrigin()).length()<1e-6f,
            "Mission upper-body recoil stays anchored to the native chest");
        if(occupied)for(auto part:{RightUpperArm,RightForearm})
            check(equal(pose[part],native[part]),"The occupied native weapon arm remains unchanged");
        const auto again=missionHitPose(native,feet,hit,age,occupied,true);
        for(unsigned i=0;i<PartCount;++i) {
            check(equal(native[i],before[i]),"Visual hit generation cannot mutate native input matrices");
            check(equal(pose[i],again[i]),"Repeated rendering cannot advance mission reaction state");
            check(std::isfinite(pose[i].getOrigin().length2()),"Mission reaction matrices remain finite");
            frameJump=std::max(frameJump,float((pose[i].getOrigin()-previous[i].getOrigin()).length()));
            if(age>=.5f)check(equal(pose[i],native[i]),"The overlay fades completely back to native movement");
        }
        peak=std::max(peak,float(pose[Chest].getRotation().angleShortestPath(native[Chest].getRotation())));
        previous=pose;
    }
    check(peak>.05f,"Nonfatal mission hits must have a visible upper-body response");
    check(frameJump<.16f,"Mission visual hit recovery cannot snap between rendered frames");
}
void idleLegs(int fps) {
    const auto base=standing();
    for(auto region:{Chest,LeftThigh,RightCalf}) {
        const Impact hit{ImpactKind::Gunshot,{0,1,0},{0,0,0},.55f,region};
        float kneeMotion=0,hipDrop=0,largestJump=0;auto previous=base;
        for(int frame=0;frame<=fps;++frame) {
            const float age=float(frame)/fps;
            const auto out=missionHitPose(base,tips,hit,age,true,false);
            hipDrop=std::max(hipDrop,base[Hips].getOrigin().z()-out[Hips].getOrigin().z());
            for(auto part:{LeftThigh,LeftCalf,RightThigh,RightCalf})kneeMotion=std::max(kneeMotion,float(out[part].getRotation().angleShortestPath(base[part].getRotation())));
            for(unsigned i=0;i<PartCount;++i) {
                largestJump=std::max(largestJump,float((out[i].getOrigin()-previous[i].getOrigin()).length()));
                check(std::isfinite(out[i].getOrigin().length2()),"Idle mission hit bones remain finite");
                if(age>=.65f)check(equal(out[i],base[i]),"Idle mission legs fade exactly back to the native pose");
            }
            check((out[Hips].getOrigin()-base[Hips].getOrigin()).length()<.07f,"Idle hit shifts the displayed pelvis only within a small bound");
            for(auto part:{RightUpperArm,RightForearm})check(equal(out[part],base[part]),"Scripted shooting retains the occupied native arm");
            const auto left=out[LeftCalf]*(base[LeftCalf].inverse()*tips.leftFoot),right=out[RightCalf]*(base[RightCalf].inverse()*tips.rightFoot);
            check((left-tips.leftFoot).length()<.055f && (right-tips.rightFoot).length()<.055f,"Idle foot recoil stays local instead of creating a fake walking cycle");
            check(equal(base[Hips],standing()[Hips]),"Render-only knee load cannot move native script coordinates");
            previous=out;
        }
        check(kneeMotion>.025f && hipDrop>.018f,"Standing script NPCs visibly load their knees instead of retaining idle legs");
        check(largestJump<.18f,"Scripted leg reaction blends without large frame discontinuities");
    }
}
void proneLegs() {
    auto pose=standing();const btTransform prone(btQuaternion({1,0,0},SIMD_HALF_PI),{0,0,1});
    for(auto& p:pose)p=prone*p;
    const PoseTips feet{prone*tips.leftHand,prone*tips.rightHand,prone*tips.leftFoot,prone*tips.rightFoot};
    const Impact hit{ImpactKind::Gunshot,{0,1,0},{0,0,0},.6f,LeftThigh};
    const auto out=missionHitPose(pose,feet,hit,.12f,true,false);
    for(auto part:{Hips,LeftThigh,LeftCalf,RightThigh,RightCalf})check(equal(out[part],pose[part]),"Prone script actors keep native lower-body handling instead of receiving a standing knee load");
}
void earlyFall(int fps) {
    const auto pose=standing();const btVector3 root(0,0,1);
    const Impact hit{ImpactKind::Gunshot,{0,1,0},{0,0,0},.35f,Chest};
    MissionCorpseGuard guard{1000,root};
    PlayerDeathSnapshot native;native.now=1000;native.phase=PlayerPhase::Dying;native.nativeRoot=root;native.health=0;
    Ragdoll body(pose,{0,0,1},{0,0,0},hit,&tips);
    // Observe the initial impulse at the first fixed physics tick. A displayed
    // 30 FPS frame already includes four contact/controller steps, which may
    // counter the chest motion; it is not an initial-momentum observation.
    body.advance(1.f/120.f);
    check(body.fallFeedback().velocity.y()>.05f,
        "A native fatal hit retains directional momentum at the start of DYING physics");
    for(int frame=1;frame<=fps*5;++frame) {
        native.now=1000+frame*1000/fps;
        native.phase=frame<fps ? PlayerPhase::Dying : PlayerPhase::Dead;
        body.advance(1.f/fps);const auto current=body.bonePose();native.body=&current;
        check(keepMissionCorpsePose(guard,native),"Confirmed DYING physics continues into native DEAD without restarting");
        check(native.nativeRoot==root && native.health==0,"The physical visual path cannot change script root or health");
    }
    const auto settled=body.bonePose();native.body=&settled;
    native.now=121001;
    check(keepMissionCorpsePose(guard,native),"A valid settled mission body remains after the old 12-second deadline");
    native.phase=PlayerPhase::Alive;native.health=100;
    check(!keepMissionCorpsePose(guard,native),"Native revival immediately takes rendering back");
    native.health=0;native.phase=PlayerPhase::Dying;native.body=nullptr;
    for(int i=0;i<12;++i) {
        native.nativeRoot+=btVector3(.10f,0,0);
        check(keepMissionCorpsePose(guard,native),"Gradual native dying movement is observed without cancelling the fall");
    }
    native.nativeRoot+=btVector3(2,0,0);
    check(!keepMissionCorpsePose(guard,native),"Abrupt native script movement takes priority over the visual simulation");
}
}
int main() {
    proneLegs();
    for(int fps:{30,60,144}) {
        for(float yaw:{0.f,1.2f})for(bool occupied:{false,true})overlay(fps,yaw,occupied);
        idleLegs(fps);
        earlyFall(fps);
    }
    std::cout<<"Mission reaction checks "<<(passed ? "passed" : "FAILED")<<'\n';
    return passed ? 0 : 1;
}
