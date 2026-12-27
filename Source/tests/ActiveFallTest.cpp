#include "StandingPose.h"
#include "LiveReaction.h"
#include "Gore.h"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iostream>

namespace {
using namespace ragdoll;
const btVector3 up(0,0,1);
bool passed=true;
void check(bool value,const char* message) {
    if (!value) { passed=false; std::cerr<<"FAIL: "<<message<<'\n'; }
}
using ragdoll::fixture::standing;
using ragdoll::fixture::tips;

struct Result {
    bool brace=false,protect=false,absorb=false,feet=false;
    float firstBrace=2.f,minBraceHeight=10.f,handHeightAtThree=10.f;
    float lateEffort=0.f,drift=0.f,largestFrame=0.f;
    Pose last;
};
Result fall(int fps,float direction,float yaw=0.f,bool platform=false,std::ostream* out=nullptr,int scenario=0) {
    auto initial=standing();
    const btQuaternion turn(up,yaw), pitch({1,0,0},-.58f*std::cos(direction));
    const btQuaternion roll({0,1,0},.58f*std::sin(direction));
    const btQuaternion orientation=turn*pitch*roll;
    const btTransform place(orientation,btVector3(7,-4,1)-quatRotate(orientation,{0,0,1}));
    for (auto& bone:initial) bone=place*bone;
    const PoseTips placed{place*tips.leftHand,place*tips.rightHand,place*tips.leftFoot,place*tips.rightFoot};
    const auto travel=quatRotate(turn*btQuaternion(up,-direction),{0,1,0});
    Impact hit{ImpactKind::Gunshot,travel,travel*1.1f-up*.45f,.35f,Chest,true};
    hit.reflexStrength=.75f;
    Ragdoll body(initial,up,{7,-4,0},hit,&placed);
    if (platform) {
        const btTransform ground(turn,{7,-4,0});
        const btVector3 a=ground*btVector3(-1,.15f,.44f), b=ground*btVector3(1,.15f,.44f),
            c=ground*btVector3(1,1.6f,.44f), d=ground*btVector3(-1,1.6f,.44f);
        body.setWorldGeometry({{a,b,c},{a,c,d}});
    }
    Result result;
    Pose previous=initial,atFour;
    for (int frame=1;frame<=5*fps;++frame) {
        const float age=float(frame)/fps;
        body.advance(1.f/fps);
        const auto pose=body.bonePose();
        const auto t=transformPoseTips(initial,pose,placed);
        const auto& f=body.fallFeedback();
        for (const auto& c:f.control) {
            result.brace|=c.action==ArmAction::Brace;
            result.protect|=c.action==ArmAction::Protect;
            result.absorb|=c.action==ArmAction::Absorb;
            if(c.action==ArmAction::Brace) {
                result.firstBrace=std::min(result.firstBrace,age);
                result.minBraceHeight=std::min(result.minBraceHeight,float(c.target.z()));
            }
            if(age>1.25f) result.lateEffort=std::max(result.lateEffort,c.effort);
        }
        result.feet|=f.feet[0] || f.feet[1];
        if(age>=.30f && result.handHeightAtThree==10.f)
            result.handHeightAtThree=std::min(t.leftHand.z(),t.rightHand.z());
        for(const auto& hand:{t.leftHand,t.rightHand}) check(hand.z()>-.09f,"Hand targets cannot pull wrists through the floor");
        for(unsigned i=0;i<PartCount;++i) {
            check(std::isfinite(pose[i].getOrigin().length2()),"Feedback-driven falls remain finite");
            result.largestFrame=std::max(result.largestFrame,(pose[i].getOrigin()-previous[i].getOrigin()).length());
            check(pose[i].getOrigin().z()>-.18f,"Controller must not drive bones through the floor");
        }
        if(out && age<1.6f) {
            *out<<scenario<<','<<age;
            for(const auto& bone:pose) for(int i=0;i<3;++i) *out<<','<<bone.getOrigin()[i];
            for(const auto& tip:{t.leftHand,t.rightHand,t.leftFoot,t.rightFoot})
                for(int i=0;i<3;++i) *out<<','<<tip[i];
            for(const auto& c:f.control) *out<<','<<int(c.action)<<','<<c.effort<<','
                <<c.target.x()<<','<<c.target.y()<<','<<c.target.z();
            *out<<'\n';
        }
        previous=pose;
        if(frame==4*fps) atFour=pose;
    }
    result.last=body.bonePose();
    for(unsigned i=0;i<PartCount;++i)
        result.drift=std::max(result.drift,(result.last[i].getOrigin()-atFour[i].getOrigin()).length());
    check(result.lateEffort==0.f,"Arm control must release rather than restart after landing");
    check(result.drift<.16f,"Body must settle after the active response");
    check(result.last[Chest].getOrigin().z()<(platform ? .95f : .60f),"Active response must allow a completed fall");
    check(result.largestFrame<.38f,"Arm targeting cannot introduce a pose snap");
    std::cout<<"fps "<<fps<<" direction "<<direction<<" yaw "<<yaw<<" platform "<<platform
        <<" brace "<<result.brace<<" protect "<<result.protect<<" absorb "<<result.absorb
        <<" first brace "<<result.firstBrace<<" lowest target "<<result.minBraceHeight
        <<" wrist at .3 "<<result.handHeightAtThree<<" drift "<<result.drift<<'\n';
    return result;
}

void controlHandoff() {
    auto pose=standing();
    Impact shot{ImpactKind::Gunshot,{0,1,0},{0,0,0},.35f,LeftForearm};
    BalanceRecovery r;
    beginShotStagger(r,pose,tips,shot,{0,0,1},{0,0,0},up);
    const float injuredStrength=r.shot.armStrength[0];
    shot.wound=Chest; addBalancePush(r,shot);
    for(int i=0;i<90 && !r.fallRequested;++i) advanceBalance(r,{0,0,1},i/120.f,1.f/120.f);
    check(r.shot.armStrength[0]==injuredStrength,"A later torso hit cannot restore an injured arm");
    check(r.shot.support<.75f,"Fatal stagger must consume control reserve before handoff");
    carryReactionControl(shot,r);
    check(shot.armStrength[0]<shot.armStrength[1],"Per-arm weakness crosses the pose handoff");
    shot.continuingFall=true;
    Ragdoll body(pose,up,{0,0,0},shot,&tips);
    body.advance(.025f);
    const auto& arms=body.fallFeedback().control;
    check(arms[0].effort<arms[1].effort*.75f,"Physical fall must retain the weak arm");
    check(arms[1].effort<=r.shot.support+.001f,"Physical handoff cannot restore full muscle strength");
    BalanceRecovery restarted;
    beginShotStagger(restarted,pose,tips,shot,{0,0,1},{0,0,0},up);
    check(restarted.shot.armStrength[0]==r.shot.armStrength[0],
        "A new fatal stage seeded from a living reaction must retain the earlier arm injury");
    for(int i=0;i<12;++i) advanceBalance(restarted,{0,0,1},i/120.f,1.f/120.f);
    check(restarted.shot.support<=shot.reflexStrength,
        "A carried fatal reaction cannot refill its control reserve on the next update");

    shot.wound=Head; shot.reflexStrength=1.f;
    Ragdoll head(pose,up,{0,0,0},shot,&tips);
    for(int i=0;i<100;++i) {
        head.advance(1.f/120.f);
        for(const auto& c:head.fallFeedback().control)
            check(c.effort==0.f,"Immediate headshot cannot start a protective arm reaction");
    }
    shot.wound=Chest;
    Ragdoll cut(pose,up,{0,0,0},shot,&tips); cut.detach(cutBit(Head),false);
    cut.advance(.025f);
    for(const auto& c:cut.fallFeedback().control) check(c.effort==0.f,"Head separation suppresses the active reflex");
    Ragdoll restored(pose,up,{0,0,0},{ImpactKind::Collapse,{0,1,0},{0,0,0},0.f,Chest,true},&tips);
    restored.advance(.025f);
    for(const auto& c:restored.fallFeedback().control) check(c.effort==0.f,"Restored corpses remain passive");

    for(auto& bone:pose) bone.getOrigin()+=up*2.f;
    const PoseTips raised{tips.leftHand+up*2,tips.rightHand+up*2,tips.leftFoot+up*2,tips.rightFoot+up*2};
    Ragdoll airborne(pose,up,{0,0,0},shot,&raised);
    for(int i=0;i<24;++i) {
        airborne.advance(1.f/120.f);
        const auto& f=airborne.fallFeedback();
        check(!f.feet[0] && !f.feet[1],"An airborne foot cannot count as supporting contact");
        for(const auto& c:f.control) check(c.action!=ArmAction::Brace,"A distant floor is outside hand-bracing reach");
    }
}
}

int main(int argc,char** argv) {
    std::ofstream out;
    if(argc>1) out.open(argv[1]);
    controlHandoff();
    for(int fps:{30,60,144}) {
        const auto front=fall(fps,0.f,0.f,false,fps==60 && out ? &out : nullptr,0);
        const auto back=fall(fps,SIMD_PI,0.f,false,fps==60 && out ? &out : nullptr,1);
        const auto side=fall(fps,SIMD_HALF_PI);
        const auto turned=fall(fps,0.f,1.1f);
        const auto platform=fall(fps,0.f,0.f,true,fps==60 && out ? &out : nullptr,2);
        check(front.brace,"Forward fall must attempt a reachable hand brace");
        check(back.protect,"Backward fall must use a protective arm posture");
        check(platform.minBraceHeight-front.minBraceHeight>.30f,"Hand targets must adapt to raised scenery");
        check(platform.firstBrace<front.firstBrace-.10f,"A nearer surface must trigger bracing sooner");
        check(platform.handHeightAtThree<front.handHeightAtThree-.10f,
            "Surface anticipation must change the physical arm motion before landing");
        check(front.absorb || platform.absorb,"Contact must yield instead of driving the arm into scenery");
        const btTransform undo(btQuaternion(up,-1.1f),btVector3(7,-4,0)-quatRotate(btQuaternion(up,-1.1f),{7,-4,0}));
        check((undo*turned.last[Chest].getOrigin()-front.last[Chest].getOrigin()).length()<.22f,
            "Body-state control follows character orientation rather than map axes");
    }
    std::cout<<"Active fall checks "<<(passed ? "passed" : "FAILED")<<'\n';
    return passed ? 0 : 1;
}
