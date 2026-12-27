#include "StandingPose.h"
#include "LiveReaction.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>

namespace {
using namespace ragdoll;
const btVector3 up(0,0,1);

using ragdoll::fixture::standing;
PoseTips tips() { return ragdoll::fixture::tips; }
bool near(const btVector3& a,const btVector3& b,float epsilon=.0001f) { return (a-b).length()<epsilon; }

bool geometry() {
    const btVector3 c(2,3,1), v(1,0,0);
    if (!near(capturePoint(c,v,1.f),btVector3(2+btSqrt(1.f/9.81f),3,0)) ||
        !near(capturePoint(c,btVector3(0,0,0),1.f),btVector3(2,3,0))) return false;
    const btVector3 l(-.1f,0,.1f),r(.1f,0,.1f),across(1,0,0);
    const auto both=supportRegion(btVector3(0,0,0),l,r,across,true,true);
    const auto single=supportRegion(btVector3(0,0,0),l,r,across,true,false);
    const auto air=supportRegion(c,l,r,across,false,false);
    if (!both.valid || both.error.length()>.0001f || both.margin<.1f ||
        !single.valid || single.error.length()<.02f || air.valid) return false;
    const btQuaternion q(up,.83f);
    const btVector3 offset(48,-32,0), point(.23f,.26f,0);
    const auto original=supportRegion(point,l,r,across,true,true);
    const auto rotated=supportRegion(quatRotate(q,point)+offset,quatRotate(q,l)+offset,
        quatRotate(q,r)+offset,quatRotate(q,across),true,true);
    if (!near(rotated.error,quatRotate(q,original.error),.0001f)) return false;
    auto pose=standing(); const auto feet=tips();
    const auto center=poseCenterOfMass(pose,feet);
    if (!(center.z()>.9f && center.z()<1.3f) || btFabs(center.x())>.001f) return false;
    Pose moved;
    const btTransform t(q,offset+btVector3(0,0,3));
    for (unsigned i=0;i<PartCount;++i) moved[i]=t*pose[i];
    const PoseTips movedTips{t*feet.leftHand,t*feet.rightHand,t*feet.leftFoot,t*feet.rightFoot};
    if (!near(poseCenterOfMass(moved,movedTips),t*center)) return false;
    pose[LeftUpperArm].getOrigin().setX(pose[LeftUpperArm].getOrigin().x()-.4f);
    pose[LeftForearm].getOrigin().setX(pose[LeftForearm].getOrigin().x()-.4f);
    auto movedArmTips=feet; movedArmTips.leftHand.setX(movedArmTips.leftHand.x()-.4f);
    const float expectedShift=-.4f*(2.7f+1.9f)/75.4f;
    if (btFabs(poseCenterOfMass(pose,movedArmTips).x()-center.x()-expectedShift)>=.0001f) return false;
    // Different world heights on a cross-slope are not a gait-phase signal.
    const btQuaternion tilt(btVector3(1,0,0),.25f);
    const btTransform tilted(tilt*q,btVector3(0,0,0));
    const auto straight=standing();
    for (unsigned i=0;i<PartCount;++i) moved[i]=tilted*straight[i];
    const PoseTips tiltedTips{tilted*feet.leftHand,tilted*feet.rightHand,tilted*feet.leftFoot,tilted*feet.rightFoot};
    const auto normal=quatRotate(tilt,up), root=tilted*btVector3(0,0,1);
    const Impact hit{ImpactKind::Shove,{0,1,0},{0,0,0},.45f};
    BalanceRecovery r2;
    beginBalance(r2,moved,tiltedTips,hit,root,{0,0,0},normal);
    enablePredictiveBalance(r2,moved,tiltedTips,hit,root,{0,0,0},normal);
    return !r2.predictive.havePreferredFoot;
}

struct Result {
    bool valid=true, fell=false, recovered=false, leftFirst=false;
    float fallTime=0, travel=0, shotTravel=0, highestFoot=0, lowestFoot=100.f, worstLength=0;
    unsigned steps=0, landed=0;
    Pose finalPose;
    PoseTips finalTips;
    PoseMotion motion;
    btVector3 momentum{0,0,0};
    Impact impact;
};

Result simulate(Impact impact,int fps, bool running=false, int repeats=0,bool blocked=false,float yaw=0.f,
                float repeatInterval=1.f/6.f,float slope=0.f,bool shotCollapse=false) {
    const auto base=standing(); const auto feet=tips();
    const btQuaternion slopeTurn(btVector3(1,0,0),slope);
    const auto normal=quatRotate(slopeTurn,up);
    const btQuaternion turn=slopeTurn*btQuaternion(up,yaw);
    btVector3 root(40,-30,1), ground(40,-30,0);
    const btTransform placement(turn,btVector3(root.x(),root.y(),0));
    root=placement*btVector3(0,0,1);
    Pose native;
    for (unsigned i=0;i<PartCount;++i) native[i]=placement*base[i];
    PoseTips nativeTips{placement*feet.leftHand,placement*feet.rightHand,placement*feet.leftFoot,placement*feet.rightFoot};
    impact.direction=quatRotate(turn,impact.direction);
    BalanceRecovery balance;
    if (shotCollapse) {
        beginShotStagger(balance,native,nativeTips,impact,root,ground,normal);
    } else {
        beginBalance(balance,native,nativeTips,impact,root,ground,normal);
        enablePredictiveBalance(balance,native,nativeTips,impact,root,ground,normal);
    }
    const auto initialRoot=root;
    Result result;
    result.impact=impact;
    int nextPush=1;
    for (int frame=1;frame<=int(2.05f*fps);++frame) {
        const float age=float(frame)/fps,dt=1.f/fps;
        if (repeats>0 && age+1e-5f>=repeatInterval*nextPush) { addBalancePush(balance,impact); --repeats; ++nextPush; }
        if (running) root+=quatRotate(turn,btVector3(0,2.f*dt,0));
        const auto before=balance.steps;
        root+=advanceBalance(balance,root,age,dt,running);
        auto horizontal=root-ground; horizontal.setZ(0);
        root.setZ(ground.z()-normal.dot(horizontal)/normal.z()+1.f/normal.z());
        if (balance.steps>before && balance.steps==1) result.leftFirst=balance.swing.left;
        if (blocked && balance.swing.active()) blockBalanceCatch(balance);
        if (balance.fallRequested) { result.fell=true; result.fallTime=age; break; }
        const auto delta=root-initialRoot;
        for (unsigned i=0;i<PartCount;++i) { native[i]=placement*base[i]; native[i].getOrigin()+=delta; }
        nativeTips={placement*feet.leftHand+delta,placement*feet.rightHand+delta,
                    placement*feet.leftFoot+delta,placement*feet.rightFoot+delta};
        const auto pose=liveReactionPose(native,nativeTips,impact,age,false,&balance);
        const auto adjusted=transformPoseTips(native,pose,nativeTips);
        observePredictiveBalance(balance,pose,adjusted,root,dt);
        for (const auto calf : {LeftCalf,RightCalf}) {
            const auto thigh=static_cast<Part>(calf-1);
            result.worstLength=std::max(result.worstLength,btFabs((pose[calf].getOrigin()-pose[thigh].getOrigin()).length()-
                (native[calf].getOrigin()-native[thigh].getOrigin()).length()));
        }
        result.highestFoot=std::max({result.highestFoot,normal.dot(adjusted.leftFoot-ground),
                                     normal.dot(adjusted.rightFoot-ground)});
        result.lowestFoot=std::min({result.lowestFoot,normal.dot(adjusted.leftFoot-ground),
                                    normal.dot(adjusted.rightFoot-ground)});
        result.valid &= (balance.right-balance.left).dot(balance.across)>.065f;
        for (const auto& bone : pose) {
            const auto p=bone.getOrigin(); result.valid &= std::isfinite(p.x()) && std::isfinite(p.y()) && std::isfinite(p.z());
        }
        if (frame>1) result.motion=estimatePoseMotion(result.finalPose,pose,dt);
        result.finalPose=pose; result.finalTips=adjusted;
    }
    result.recovered=balance.returningToGait && balance.gaitBlend>.99f;
    result.steps=balance.steps; result.landed=balance.landedSteps;
    result.momentum=balance.momentum;
    result.travel=(root-initialRoot).length();
    result.shotTravel=(root-initialRoot).dot(impact.direction.normalized());
    std::cout<<"power "<<impact.strength<<", wound "<<impact.wound<<", fps "<<fps<<", running "<<running
        <<": steps "<<result.steps<<", landed "<<result.landed<<", fall "<<result.fell<<" at "<<result.fallTime
        <<", recovered "<<result.recovered<<", feet "<<result.lowestFoot<<".."<<result.highestFoot<<", length error "<<result.worstLength
        <<", left first "<<result.leftFirst<<", valid "<<result.valid
        <<", travel "<<result.travel<<", along hit "<<result.shotTravel<<'\n';
    return result;
}

bool observationSafety() {
    const auto pose=standing(); const auto feet=tips();
    BalanceRecovery r;
    const Impact hit{ImpactKind::Shove,{0,1,0},{0,0,0},.45f};
    beginBalance(r,pose,feet,hit,{0,0,1},{0,0,0},up);
    enablePredictiveBalance(r,pose,feet,hit,{0,0,1},{0,0,0},up);
    auto invalid=pose; invalid[Chest].getOrigin().setX(std::numeric_limits<float>::quiet_NaN());
    const auto before=r.predictive.centerOffset;
    observePredictiveBalance(r,invalid,feet,{0,0,1},.016f);
    if (!near(before,r.predictive.centerOffset)) return false;
    observePredictiveBalance(r,pose,feet,{0,0,1},1.f);
    return r.predictive.shapeVelocity.length2()==0.f;
}

bool physicalHandover(const Result& fall) {
    auto impact=fall.impact;
    impact.continuingFall=true;
    const bool shot=impact.kind==ImpactKind::Gunshot;
    if (shot) impact.velocity=fall.motion.valid ? fall.motion.translation : fall.momentum;
    Ragdoll physical(fall.finalPose,up,{0,0,0},impact,&fall.finalTips,shot ? &fall.motion : nullptr);
    const auto initial=physical.bonePose();
    for (unsigned i=0;i<PartCount;++i)
        if (!near(initial[i].getOrigin(),fall.finalPose[i].getOrigin())) return false;
    for (int frame=0;frame<180;++frame) physical.advance(1.f/60.f);
    const auto settled=physical.bonePose();
    for (const auto& bone : settled) {
        const auto p=bone.getOrigin();
        if (!std::isfinite(p.x()) || !std::isfinite(p.y()) || !std::isfinite(p.z()) || p.z()<-.18f) return false;
    }
    return settled[Chest].getOrigin().z()<(shot ? .45f : .65f) &&
        (!shot || settled[Head].getOrigin().z()<.55f);
}
}

int main() {
    const bool g=geometry(), o=observationSafety();
    std::cout<<"Geometry: "<<g<<", observation safety: "<<o<<'\n';
    bool passed=g && o;
    for (int fps : {30,60,144}) {
        const auto weak=simulate({ImpactKind::Shove,{0,1,0},{0,0,0},.18f},fps);
        const auto medium=simulate({ImpactKind::Shove,{0,1,0},{0,0,0},.45f},fps);
        const auto sprint=simulate({ImpactKind::Shove,{0,1,0},{0,0,0},1.f},fps);
        const auto running=simulate({ImpactKind::Gunshot,{0,1,0},{0,0,0},.65f,Chest},fps,true);
        const auto injured=simulate({ImpactKind::Gunshot,{0,1,0},{0,0,0},.65f,LeftThigh},fps);
        const auto wall=simulate({ImpactKind::Shove,{0,1,0},{0,0,0},.8f},fps,false,0,true);
        const auto repeated=simulate({ImpactKind::Shove,{0,1,0},{0,0,0},.18f},fps,false,4);
        const auto repeatedMedium=simulate({ImpactKind::Shove,{0,1,0},{0,0,0},.45f},fps,false,2);
        const auto rapid=simulate({ImpactKind::Shove,{0,1,0},{0,0,0},.45f},fps,false,2,false,0.f,.10f);
        const auto side=simulate({ImpactKind::Shove,{-1,0,0},{0,0,0},.45f},fps);
        for (const auto& r : {weak,medium,sprint,running,injured,wall,repeated,repeatedMedium,rapid,side})
            passed &= r.valid && r.highestFoot<.30f && r.lowestFoot>.035f && r.worstLength<.001f;
        passed &= weak.recovered && !weak.fell && medium.steps>=1 && !medium.fell && medium.recovered;
        passed &= sprint.fell && sprint.fallTime>=.14f && sprint.steps>=1;
        passed &= running.steps>=1 && wall.fell && wall.fallTime>=.16f;
        passed &= injured.leftFirst && (injured.steps>=running.steps || injured.fell);
        passed &= (repeated.fell || repeated.steps>weak.steps) && rapid.fell && rapid.steps>=1;
        // An impact at a foot plant can legitimately recover or fail as the
        // support phase changes. Require a complete outcome, not a forced fall.
        passed &= repeatedMedium.steps>=1 && (repeatedMedium.fell || repeatedMedium.recovered);
        passed &= side.leftFirst && side.steps>=1;
        const bool handover=physicalHandover(sprint);
        std::cout<<"Physical handover "<<fps<<" FPS: "<<handover<<'\n';
        passed &= handover;
        const Impact shot{ImpactKind::Gunshot,{0,1,0},{0,0,0},.35f,Chest};
        const auto lethal=simulate(shot,fps,false,0,false,0.f,1.f/6.f,0.f,true);
        const auto blockedShot=simulate(shot,fps,false,0,true,0.f,1.f/6.f,0.f,true);
        const Impact shotgun{ImpactKind::Gunshot,{-1,0,0},{0,1.8f,0},.85f,Chest,false,true};
        const auto lateral=simulate(shotgun,fps,false,0,false,1.2f,1.f/6.f,0.f,true);
        const bool shotHandover=physicalHandover(lethal);
        std::cout<<"Gunshot handover "<<fps<<" FPS: "<<shotHandover<<'\n';
        // Reserve loss can happen after one planted step; an exact step count
        // or fixed shove distance would reproduce the old canned stagger.
        passed &= lethal.valid && lethal.steps>=1 && lethal.landed>=1 && !lethal.recovered &&
            lethal.fell && lethal.fallTime>=.70f && lethal.fallTime<=shotStaggerLimit+1.f/fps &&
            lethal.shotTravel>.15f && lethal.shotTravel<.85f &&
            lethal.highestFoot<.32f && lethal.lowestFoot>.035f && lethal.worstLength<.001f &&
            shotHandover;
        passed &= blockedShot.fell && blockedShot.fallTime<.35f && blockedShot.travel<.15f;
        passed &= lateral.valid && lateral.fell && lateral.landed>=1 && lateral.leftFirst &&
            lateral.shotTravel>.20f && lateral.travel<1.10f && physicalHandover(lateral);
    }
    const auto rotated=simulate({ImpactKind::Shove,{0,1,0},{0,0,0},.45f},60,false,0,false,1.2f);
    const auto slope=simulate({ImpactKind::Shove,{0,1,0},{0,0,0},.45f},60,false,0,false,0.f,1.f/6.f,.14f);
    passed &= rotated.valid && rotated.recovered && !rotated.fell;
    passed &= slope.valid && slope.recovered && !slope.fell && slope.highestFoot<.30f &&
              slope.lowestFoot>.035f && slope.worstLength<.001f;
    std::cout<<"Predictive balance passed: "<<passed<<'\n';
    return passed ? 0 : 1;
}
