#include "StandingPose.h"
#include "Ragdoll.h"
#include <algorithm>
#include <cmath>
#include <iostream>

namespace {
using namespace ragdoll;
bool passed = true;
void check(bool value, const char* message) {
    if (!value) { passed = false; std::cerr << "FAIL: " << message << '\n'; }
}
using ragdoll::fixture::standing;
using ragdoll::fixture::tips;
float kneeFlex(const Pose& p, const PoseTips& t, bool left) {
    const auto thigh = left ? LeftThigh : RightThigh, calf = left ? LeftCalf : RightCalf;
    const auto foot = left ? t.leftFoot : t.rightFoot;
    const auto a = (p[calf].getOrigin()-p[thigh].getOrigin()).normalized();
    const auto b = (foot-p[calf].getOrigin()).normalized();
    return btAcos(std::clamp(a.dot(b),-1.f,1.f));
}
struct Result { float earlyLeft=0, earlyRight=0, drop=0, chest=0, peak=0, drift=0; };
Result simulate(int fps, Part wound, float yaw=0.f, float hitYaw=0.f, float slope=0.f) {
    const btQuaternion rotate = btQuaternion({0,0,1},yaw)*btQuaternion({1,0,0},slope);
    const btTransform place(rotate,{7,-3,0});
    const auto normal = quatRotate(rotate,{0,0,1});
    const auto floor = place.getOrigin();
    auto pose = standing(); for(auto& bone:pose) bone=place*bone;
    const PoseTips placed{place*tips.leftHand,place*tips.rightHand,place*tips.leftFoot,place*tips.rightFoot};
    const auto direction = quatRotate(rotate*btQuaternion({0,0,1},hitYaw),{0,1,0});
    Ragdoll body(pose,normal,floor,{ImpactKind::Gunshot,direction,{0,0,0},.35f,wound},&placed);
    auto previous=body.bonePose();
    for(unsigned i=0;i<PartCount;++i) check((previous[i].getOrigin()-pose[i].getOrigin()).length()<.0001f,
        "Death response must preserve the initial displayed pose");
    Result result;
    Pose atFour;
    for(int frame=1;frame<=5*fps;++frame) {
        body.advance(1.f/fps);
        const auto p=body.bonePose();
        const auto t=transformPoseTips(pose,p,placed);
        const float age=float(frame)/fps;
        for(const auto& bone:p) check(std::isfinite(bone.getOrigin().length2()),"Fall remains finite");
        if(age<=.15f+1e-5f) {
            result.earlyLeft=kneeFlex(p,t,true);result.earlyRight=kneeFlex(p,t,false);
        }
        if(age<=.25f) {
            const float left=normal.dot(t.leftFoot-floor),right=normal.dot(t.rightFoot-floor);
            check(left<.25f && right<.25f,"Early support loss must not kick the feet upward");
        }
        result.peak=std::max(result.peak,normal.dot(p[Hips].getOrigin()-pose[Hips].getOrigin()));
        if(age<=.8f+1e-5f) result.drop=normal.dot(pose[Hips].getOrigin()-p[Hips].getOrigin());
        if(age<=1.f+1e-5f) result.chest=normal.dot(p[Chest].getOrigin()-floor);
        for(unsigned i=0;i<PartCount;++i) {
            check((p[i].getOrigin()-previous[i].getOrigin()).length()<.38f,
                "Loss of support must not cause a frame-sized pose jump");
            check(normal.dot(p[i].getOrigin()-floor)>-.18f,"Body joints stay above the floor");
        }
        previous=p;
        if(frame==4*fps) atFour=p;
    }
    const auto end=body.bonePose();
    for(unsigned i=0;i<PartCount;++i)
        result.drift=std::max(result.drift,(end[i].getOrigin()-atFour[i].getOrigin()).length());
    check(normal.dot(end[Chest].getOrigin()-floor)<.6f,"A death must finish on the floor");
    check(result.peak<.09f,"Knee flexion cannot launch the pelvis upward");
    check(result.drift<.15f,"Reflexes must release after landing instead of continuing to fight the floor");
    std::cout<<"fps "<<fps<<" wound "<<wound<<" yaw "<<yaw<<" hit "<<hitYaw<<" slope "<<slope
        <<" knees "<<result.earlyLeft<<','<<result.earlyRight<<" drop at .8 "<<result.drop
        <<" chest at 1 "<<result.chest<<" late drift "<<result.drift<<'\n';
    return result;
}
}
int main() {
    for(int fps:{30,60,144}) {
        const auto chest=simulate(fps,Chest);
        const auto left=simulate(fps,LeftCalf),right=simulate(fps,RightCalf);
        const auto head=simulate(fps,Head);
        check(chest.earlyLeft-chest.earlyRight>.12f,"Torso hits must release one knee before the other");
        check(chest.drop>.14f && chest.chest<1.f,"Torso death must buckle rather than remain on two straight legs");
        check(head.drop>.14f,"Immediate headshot falls must also lose leg support");
        check(left.earlyLeft>left.earlyRight+.12f && right.earlyRight>right.earlyLeft+.12f,
            "A leg hit must release the struck support first");
        const auto turned=simulate(fps,Chest,1.2f);
        check(std::abs(turned.drop-chest.drop)<.12f,"Knee collapse follows body orientation in world space");
        simulate(fps,Chest,0.f,SIMD_HALF_PI);
        simulate(fps,Chest,0.f,SIMD_PI);
        simulate(fps,Chest,0.f,0.f,.14f);
    }
    std::cout<<"Death fall checks "<<(passed?"passed":"FAILED")<<'\n';
    return passed ? 0 : 1;
}
