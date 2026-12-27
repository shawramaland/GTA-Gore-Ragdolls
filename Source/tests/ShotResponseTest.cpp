#include "StandingPose.h"
#include "LiveReaction.h"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iostream>

namespace {
using namespace ragdoll;
const btVector3 up(0,0,1);
using ragdoll::fixture::standing;
const PoseTips feet{{-.25f,0,.99f},{.25f,0,.99f},{-.1f,0,.12f},{.1f,0,.12f}};
float angle(const btQuaternion& a,const btQuaternion& b) { return a.angleShortestPath(b); }
struct Result {
    bool valid=true;
    float fall=0,travel=0,drop=0,articulation=0,neckLag=0,plantError=0,lengthError=0,largestFrame=0;
    unsigned planted=0;
    Pose finalPose; PoseTips finalTips;
};
void write(std::ostream* out,int scenario,float t,const Pose& pose,const PoseTips& tips) {
    if(!out)return;
    *out<<scenario<<','<<t;
    for(const auto& bone:pose) for(int i=0;i<3;++i)*out<<','<<bone.getOrigin()[i];
    for(const auto& tip:{tips.leftHand,tips.rightHand,tips.leftFoot,tips.rightFoot})
        for(int i=0;i<3;++i)*out<<','<<tip[i];
    *out<<'\n';
}
Result simulate(Part wound,bool fatal,int fps,float yaw=0.f,bool armed=false,bool repeat=false,
                std::ostream* out=nullptr,int scenario=0,float hitYaw=0.f) {
    const auto base=standing(); const btQuaternion rotate(up,yaw);
    const btTransform placement(rotate,{7,-5,0});
    const btVector3 ground(7,-5,0);
    btVector3 root(7,-5,1);
    Pose native; for(unsigned i=0;i<PartCount;++i) native[i]=placement*base[i];
    const PoseTips tips{placement*feet.leftHand,placement*feet.rightHand,placement*feet.leftFoot,placement*feet.rightFoot};
    Impact hit{ImpactKind::Gunshot,quatRotate(rotate*btQuaternion(up,hitYaw),{0,1,0}),{0,0,0},.35f,wound};
    BalanceRecovery r;
    if(fatal)beginShotStagger(r,native,tips,hit,root,ground,up);
    else {beginBalance(r,native,tips,hit,root,ground,up); enablePredictiveBalance(r,native,tips,hit,root,ground,up);}
    auto previous=native; auto previousTips=tips; PoseMotion motion;
    const auto initialRoot=root;
    Result result; bool repeated=false;
    for(int frame=1;frame<=int(2.05f*fps);++frame) {
        const float age=float(frame)/fps,dt=1.f/fps;
        if(repeat && !repeated && age>=.30f) {addBalancePush(r,hit);repeated=true;}
        root+=advanceBalance(r,root,age,dt);
        if(r.fallRequested) {result.fall=age;break;}
        const auto offset=root-initialRoot;
        Pose input; for(unsigned i=0;i<PartCount;++i){input[i]=native[i];input[i].getOrigin()+=offset;}
        const PoseTips inputTips{tips.leftHand+offset,tips.rightHand+offset,tips.leftFoot+offset,tips.rightFoot+offset};
        const auto pose=liveReactionPose(input,inputTips,hit,age,armed,&r);
        const auto adjusted=transformPoseTips(input,pose,inputTips);
        observePredictiveBalance(r,pose,adjusted,root,dt);
        result.articulation=std::max(result.articulation,angle(pose[Hips].getRotation(),pose[Chest].getRotation()));
        result.neckLag=std::max(result.neckLag,angle(pose[Chest].getRotation(),pose[Head].getRotation()));
        result.drop=std::max(result.drop,1.f-pose[Hips].getOrigin().z());
        for(const auto part:{LeftCalf,RightCalf}) {
            const bool left=part==LeftCalf;
            const auto foot=left ? adjusted.leftFoot : adjusted.rightFoot;
            const auto anchor=left ? r.left : r.right;
            // The first 75 ms blend out the native gait; then a stance foot
            // must remain planted even while the pelvis and spine move.
            if(age>.10f && !r.returningToGait && (!r.swing.active() || r.swing.left!=left))
                result.plantError=std::max(result.plantError,(anchor-foot).length());
            if(!(foot.z()>.035f && foot.z()<.34f)) std::cout<<"Foot clearance failed at "<<age<<": "<<foot.z()<<'\n';
            result.valid &= foot.z()>.035f && foot.z()<.34f;
        }
        const std::pair<Part,Part> links[]{{Hips,Chest},{Chest,Head},{Chest,LeftUpperArm},{Chest,RightUpperArm},
            {LeftUpperArm,LeftForearm},{RightUpperArm,RightForearm},{Hips,LeftThigh},{Hips,RightThigh},
            {LeftThigh,LeftCalf},{RightThigh,RightCalf}};
        for(const auto& link:links)
            result.lengthError=std::max(result.lengthError,btFabs(
                (pose[link.first].getOrigin()-pose[link.second].getOrigin()).length()-
                (input[link.first].getOrigin()-input[link.second].getOrigin()).length()));
        for(unsigned i=0;i<PartCount;++i) {
            const auto p=pose[i].getOrigin(); result.valid &= std::isfinite(p.x()) && std::isfinite(p.y()) && std::isfinite(p.z());
            result.largestFrame=std::max(result.largestFrame,(p-previous[i].getOrigin()).length());
        }
        // Rendering a second pass must not change state or the returned pose.
        const auto again=liveReactionPose(input,inputTips,hit,age,armed,&r);
        for(unsigned i=0;i<PartCount;++i) result.valid &= (again[i].getOrigin()-pose[i].getOrigin()).length()<1e-7f;
        motion=estimatePoseMotion(previous,pose,dt);
        previous=pose; previousTips=adjusted;
        write(out,scenario,age,pose,adjusted);
    }
    result.planted=r.landedSteps; result.travel=(root-initialRoot).length();
    result.finalPose=previous; result.finalTips=previousTips;
    if(result.fall>0) {
        hit.continuingFall=true;hit.velocity=motion.valid ? motion.translation : r.momentum;
        carryReactionControl(hit,r);
        Ragdoll falling(previous,up,ground,hit,&previousTips,&motion);
        const auto initial=falling.bonePose();
        for(unsigned i=0;i<PartCount;++i)result.valid &= (initial[i].getOrigin()-previous[i].getOrigin()).length()<.0001f;
        for(int frame=1;frame<=4*fps;++frame) {
            falling.advance(1.f/fps);const auto pose=falling.bonePose();
            previousTips=transformPoseTips(previous,pose,previousTips);previous=pose;
            write(out,scenario,result.fall+float(frame)/fps,pose,previousTips);
        }
        if(previous[Chest].getOrigin().z()>=.55f)std::cout<<"Physical fall failed: chest still at "<<previous[Chest].getOrigin().z()<<'\n';
        result.valid &= previous[Chest].getOrigin().z()<.55f;
    }
    std::cout<<"wound "<<wound<<" fatal "<<fatal<<" fps "<<fps<<" armed "<<armed<<" repeated "<<repeat
        <<" fall "<<result.fall<<" planted "<<result.planted<<" travel "<<result.travel<<" drop "<<result.drop
        <<" torso separation "<<result.articulation<<" neck lag "<<result.neckLag<<" plant error "<<result.plantError
        <<" length error "<<result.lengthError<<" frame max "<<result.largestFrame<<" valid "<<result.valid<<'\n';
    return result;
}
}
int main(int argc,char** argv) {
    bool passed=true;
    std::ofstream output;
    if(argc>1) output.open(argv[1]);
    for(int fps:{30,60,144}) {
        const auto body=simulate(Chest,true,fps,0.f,false,false,output.is_open() && fps==60 ? &output : nullptr,0);
        const auto leg=simulate(LeftThigh,true,fps,0.f,false,false,output.is_open() && fps==60 ? &output : nullptr,1);
        const auto arm=simulate(LeftUpperArm,false,fps,0.f,false,false,output.is_open() && fps==60 ? &output : nullptr,2);
        const auto armed=simulate(Chest,true,fps,0.f,true);
        const auto again=simulate(Chest,true,fps,0.f,false,true,output.is_open() && fps==60 ? &output : nullptr,3);
        const auto turned=simulate(Chest,true,fps,1.3f);
        const auto side=simulate(Chest,true,fps,0.f,false,false,nullptr,0,SIMD_HALF_PI);
        const auto back=simulate(Chest,true,fps,0.f,false,false,nullptr,0,SIMD_PI);
        for(const auto& r:{body,leg,arm,armed,again,turned,side,back})
            passed &= r.valid && r.articulation>.07f && r.neckLag>.035f && r.lengthError<.001f && r.largestFrame<.16f;
        passed &= body.fall>.55f && body.fall<1.35f && body.planted>=1 && body.drop>.18f && body.plantError<.015f;
        passed &= leg.fall<body.fall-.06f && leg.drop>.18f && leg.plantError<.015f;
        passed &= arm.fall==0 && arm.drop<.18f && again.fall<body.fall && again.fall>.3f;
        passed &= btFabs(turned.fall-body.fall)<.025f && btFabs(turned.travel-body.travel)<.025f;
    }
    std::cout<<"Articulated shot response passed: "<<passed<<'\n';
    return passed ? 0 : 1;
}
