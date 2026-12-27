#include "StandingPose.h"
#include "WoundedFire.h"
#include "LiveReaction.h"
#include "RecoveryTiming.h"
#include "AdaptiveBudget.h"
#include "EuphoriaTuning.h"
#include <limits>
#include <string>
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
const btVector3 up{0,0,1},zero{0,0,0};

void reactionExtensions(int fps) {
    const float dt=1.f/fps;
    const auto neutral=standing();
    for (int scenario=0;scenario<4;++scenario) {
        Impact hit{ImpactKind::Gunshot,{0,-1,0},zero,.27f,Chest};
        hit.stagger=true;hit.vitality=1;hit.reflexStrength=.84f;
        hit.grip=scenario==1 ? Grip::LongGun : Grip::Sidearm;
        hit.aimDirection={0,1,0};
        if (scenario==2) {
            hit.velocity={0,-1.6f,0};hit.strength=.4f;hit.continuingFall=true;
            hit.stagger=false;hit.reflexStrength=.60f;
        }
        if (scenario==3) hit.wound=RightUpperArm;
        Ragdoll actor(neutral,up,zero,hit,&tips);
        WoundedFire attempt;attempt.playerHandle=1;attempt.initial={2,2,0,5,9,0};
        unsigned count=0;
        for (int i=1;i<=fps*3;++i) {
            actor.advance(dt);
            const auto& f=actor.fallFeedback();
            const auto pose=actor.bonePose();
            const auto shoulder=pose[RightUpperArm].getOrigin();
            const auto hand=transformPoseTips(neutral,pose,tips).rightHand;
            const auto ms=static_cast<unsigned>(i*1000/fps);
            const bool ready=returnFireAligned(f,hit.grip,shoulder,hand,{0,7,1.2f},hit.aimDirection);
            check(!returnFireAligned(f,hit.grip,shoulder,hand,{0,-7,1.2f},hit.aimDirection),
                  "A target behind the original aim never qualifies");
            if (attempt.align(ms,ms,attempt.initial,ready)) {
                check(ms>=385 && (scenario==2 ? f.behaviour==Behaviour::OnGround : f.behaviour==Behaviour::Stagger),
                      "Shot eligibility requires an uninterrupted aim after the flinch");
                ++count; attempt.cancel(); actor.weaponDischarged();
            }
        }
        check(count==(scenario==3?0u:1u),"One shot window when armed and none after a gun arm hit");
    }

    WoundedFire initial; initial.playerHandle=7; initial.initial={3,3,0,5,20,0};
    for (int field=0;field<6;++field) {
        auto next=initial.initial;
        switch (field) {
            case 0: next.slot++;break; case 1: next.kind++;break;
            case 2: next.clip=0;break; case 3: next.total--;break;
            case 4: next.state=2;break; default: next.readyAt=800;break;
        }
        auto s=initial;
        check(!s.align(650,650,next,true) && !s.active(),"Changed slots, ammo, reload or AI firing cancel the attempt");
    }
    check(!initial.align(500,500,initial.initial,true) && !initial.align(600,600,initial.initial,false) &&
          !initial.align(680,680,initial.initial,true) && initial.align(780,780,initial.initial,true) &&
          !initial.align(800,800,initial.initial,true) && !initial.align(2800,2800,initial.initial,true),
          "Require continuous aim, limit visibility probes and expire a blocked opportunity");
    check(returnFireWeapon(true,2) && returnFireWeapon(false,27) && !returnFireWeapon(true,8) &&
          !returnFireWeapon(false,28) && !returnFireWeapon(false,16),"No launchers, scoped or non-firearm slots");

    // A half-turn makes straight-line joint interpolation fold the limb to zero.
    auto turned=neutral;
    const btTransform turn(btQuaternion(up,SIMD_PI),{1,2,0});
    for (auto& joint:turned) joint=turn*joint;
    for (int i=0;i<=fps;++i) {
        const auto p=blendJointRecovery(turned,neutral,recoveryBlendSeconds*i/fps);
        for (const auto upper:{LeftUpperArm,RightUpperArm,LeftThigh,RightThigh}) {
            const float length=(p[upper].getOrigin()-p[upper+1].getOrigin()).length();
            const float baseline=(neutral[upper].getOrigin()-neutral[upper+1].getOrigin()).length();
            check(std::abs(length-baseline)<1e-4f,"A turning recovery keeps limb lengths");
        }
        check(std::abs((p[RightUpperArm].getOrigin()-p[LeftUpperArm].getOrigin()).length()-.42f)<1e-4f,
              "Shoulders maintain their width throughout recovery");
    }
    // The same high-speed landing with the new response switched on and off.
    const auto saved=euphoriaTuning();
    for (bool enabled:{false,true}) {
        euphoriaTuning().momentumRoll=enabled;
        const auto rotation=btQuaternion({1,0,0},-.35f);
        const btTransform turn(rotation,btVector3(0,0,1.55f)-quatRotate(rotation,up));
        auto flight=neutral;
        for (auto& joint:flight) joint=turn*joint;
        const PoseTips t{turn*tips.leftHand,turn*tips.rightHand,turn*tips.leftFoot,turn*tips.rightFoot};
        const btVector3 v{2,9,1};
        Impact b{ImpactKind::Vehicle,v.normalized(),v,.6f,Chest,true};
        b.vitality=1.f; b.playerFlight=true;
        Ragdoll body(flight,up,zero,b,&t);
        bool roll=false;
        for (int i=1;i<=6*fps;++i) {
            body.advance(dt);
            auto& f=body.fallFeedback();
            roll|=f.rolling;
            if (i<fps/3) check(!f.rolling && f.rollImpulse==0.f,"No ground impulse in free flight");
            if (i>4*fps) check(!f.rolling,"No permanent rolling after a landing");
        }
        check(roll==enabled && (body.fallFeedback().rollImpulse>0.f)==enabled,
              "A sliding torso contact supplies traction only in momentum mode");
        check(body.readyToGetUp() && body.bonePose()[Hips].getOrigin().z()<.7f,"A roll can settle and return to the game");
    }
    euphoriaTuning()=saved;
}

void shapes() {
    const btVector3 h(.90f,2.16f,.72f);
    check(carProportions(h) && !carProportions({.35f,1,.67f}) &&
          !carProportions({1.25f,4.5f,1.6f}) && !carProportions({.95f,2.2f,1.22f}),
          "Car profile must exclude narrow, tall and oversized vehicles");
    CarProfile car(h);
    btCollisionObject object;
    object.setCollisionShape(&car.combined);
    object.setWorldTransform(btTransform::getIdentity());
    auto sample=[&](float y) {
        const btVector3 start(0,y,2),end(0,y,-2);
        btCollisionWorld::ClosestRayResultCallback ray(start,end);
        btCollisionWorld::rayTestSingle(btTransform(btQuaternion::getIdentity(),start),
            btTransform(btQuaternion::getIdentity(),end),&object,&car.combined,object.getWorldTransform(),ray);
        check(ray.hasHit(),"Vertical car sample must meet a surface");
        return ray.hasHit()?ray.m_hitPointWorld.z():-5.f;
    };
    auto roof=sample(0),screen=sample(.61f),hood=sample(1.5f),nose=sample(2.10f);
    std::cout<<"Heights relative to car centre: "<<nose<<" "<<hood<<" "<<screen<<" "<<roof<<"\n";
    check(nose<hood && hood<.14f && screen>hood+.12f && roof>screen+.12f && roof>.64f,
          "Bumper, low hood, windscreen and roof must form different contact heights");
}
void traffic(int fps) {
    const float dt=1.f/fps;
    Impact hit{ImpactKind::Vehicle,{0,1,0},{0,1,0},.40f};
    Ragdoll body(standing(),up,zero,hit,&tips);
    VehicleCollider car{19,btTransform(btQuaternion::getIdentity(),{0,-2.48f,.74f}),{.9f,2.1f,.72f},true};
    float peak=0, height=0;
    for (int i=0; i<6*fps; ++i) {
        if (i<fps) {
            car.pose.getOrigin().setY(-2.48f+8.f*i*dt);
            body.setVehicles(&car,1);
        } else if (i==fps) body.setVehicles(nullptr,0);
        body.advance(dt);
        const auto pose=body.bonePose();
        peak=std::max(peak,body.linearVelocity().length());
        height=std::max(height,pose[Hips].getOrigin().z());
        for (const auto& bone:pose) check(std::isfinite(bone.getOrigin().length2()),"Vehicle contact stays finite");
    }
    std::cout<<fps<<" fps, peak speed "<<peak<<", highest hips "<<height<<", final height "<<body.bonePose()[Hips].getOrigin().z()<<"\n";
    check(body.hasVehicleContact() && peak>2 && peak<24 && height<4 && body.settled(),
          "Moving car transfers motion, then releases to static support");
    // Same native vehicle address can be reused for something with different bounds.
    car.profiled=false;car.halfExtents={1.3f,3.4f,1.6f};body.setVehicles(&car,1);
    car.profiled=true;car.halfExtents={.8f,2.1f,.6f};body.setVehicles(&car,1);
    body.setVehicles(nullptr,0);
}

void reactions(int fps) {
    const auto dt=1.f/fps;
    const btVector3 approach(3,1,.2f),native(-1,0,0);
    check(shotApproach(approach,native,true)==btVector3(3,1,0) &&
          shotApproach(approach,native,false)==native &&
          shotApproach({std::numeric_limits<float>::quiet_NaN(),0,0},native,true)==zero,
          "Use original grounded momentum and refuse invalid motion");
    for(bool iii:{false,true}) {
        check(combatState(22) && combatState(16) && !combatState(1) &&
              weaponGrip(iii,iii?2:17,5)==Grip::Sidearm && weaponGrip(iii,iii?4:26,7)==Grip::LongGun &&
              weaponGrip(iii,iii?2:17,0)==Grip::None && weaponGrip(iii,iii?1:10,50)==Grip::None,
              "Only armed combatants qualify");
    }
    for(auto grip:{Grip::None,Grip::Sidearm,Grip::LongGun}) {
        Impact hit{ImpactKind::Gunshot,{0,-1,0},zero,.27f,Chest};
        hit.stagger=true;hit.vitality=1;hit.reflexStrength=.84f;hit.grip=grip;
        hit.aimDirection={.30f,1,0};
        Ragdoll body(standing(),up,zero,hit,&tips);
        bool aim=false,left=false,early=false,raised=false;
        for(int i=0;i<fps;++i) {
            body.advance(dt);
            auto state=body.fallFeedback();
            if(state.control[1].action==ArmAction::Aim) {
                aim=true;
                early|=(i+1)*dt<.20f;
                left|=state.control[0].action==(grip==Grip::Sidearm ? ArmAction::Wound : ArmAction::SupportGrip);
                const auto pose=body.bonePose();
                const auto hand=transformPoseTips(standing(),pose,tips).rightHand;
                raised|=(hand-pose[RightUpperArm].getOrigin()).y()>.20f;
            }
        }
        check(!early && (grip==Grip::None ? !aim : aim && left && raised),
              "Flinch first, then raise a held firearm with the correct free-hand behaviour");
        body.hit(RightUpperArm,body.bonePose()[RightUpperArm].getOrigin(),{0,-1,0},2.f);
        for(int i=0;i<fps;++i) {
            body.advance(dt);
            check(body.fallFeedback().control[1].action!=ArmAction::Aim,"A wounded gun arm drops the aim");
        }
    }
    Impact gated{ImpactKind::Gunshot,{0,-1,0},zero,.27f,Chest};
    gated.stagger=true;gated.vitality=1;gated.reflexStrength=.84f;gated.grip=Grip::Sidearm;
    for(bool disabled:{true,false}) {
        euphoriaTuning().woundAim=!disabled;
        Ragdoll off(standing(),up,zero,gated,&tips);
        if(!disabled)off.releaseGrip();
        for(int i=0;i<fps;++i){
            off.advance(dt);
            check(off.fallFeedback().control[1].action!=ArmAction::Aim,"Disabled or disarmed actors stay out of aim");
        }
    }
    Impact injured{ImpactKind::Gunshot,{0,-1,0},{0,-1.6f,0},.4f,Chest,true};
    injured.vitality=1;injured.reflexStrength=.6f;injured.grip=Grip::Sidearm;
    Ragdoll fallen(standing(),up,zero,injured,&tips);
    bool groundAim=false;
    for(int i=0;i<fps*4;++i) {
        fallen.advance(dt);
        const auto& s=fallen.fallFeedback();
        if(s.control[1].action==ArmAction::Aim && s.behaviour==Behaviour::OnGround) {
            groundAim=true;
            fallen.setVitality(0);
            check(fallen.fallFeedback().control[1].action!=ArmAction::Aim,"Death cancels aim without another substep");
            break;
        }
    }
    check(groundAim,"A conscious armed NPC lying on its back can raise its weapon");
    for(int i=0;i<fps;++i) {
        fallen.advance(dt);
        check(fallen.fallFeedback().control[1].action!=ArmAction::Aim,"An existing aim stops on death");
    }
    Impact fatal{ImpactKind::Gunshot,{0,-1,0},zero,.35f,Chest};
    fatal.stagger=true; fatal.grip=Grip::Sidearm;
    Ragdoll dying(standing(),up,zero,fatal,&tips);
    bool reached=false,continued=false,braced=false;
    for(int i=0;i<fps*5;++i) {
        dying.advance(dt);
        const auto& state=dying.fallFeedback();
        check(state.control[1].action!=ArmAction::Aim,"No aim after fatal hit");
        reached|=state.behaviour==Behaviour::Stagger && state.reachArm>=0;
        continued|=state.behaviour==Behaviour::Falling && state.reachArm>=0;
        braced|=state.behaviour==Behaviour::Falling && state.reachArm<0;
    }
    std::cout<<fps<<" fps, clutch "<<reached<<" continued "<<continued<<" released "<<braced<<"\n";
    check(reached && continued && braced && dying.settled(),"A dying NPC releases its grip and settles");
}

void budget() {
    AdaptiveBudget b;
    b.sample(50);check(!b.reduced(),"A single spike is ignored");
    b.sample(1);b.sample(12);b.sample(12);
    check(b.reduced() && b.probeLimit()==3,"Sustained pressure reduces the background workload");
    check(b.distant(2,100,false,1500,.4f,true) && !b.distant(1,100,false,2000,0,true) &&
          !b.distant(4,30,false,2000,0,true) && !b.distant(4,120,true,2000,0,true) &&
          !b.distant(4,160,false,800,0,true) && !b.distant(4,160,false,2000,0,false) &&
          !b.distant(4,160,false,2000,9,true),"Protect nearby, active, new, unsupported and fast bodies");
    for(int i=0;i<29;++i)b.sample(3.);
    check(b.reduced(),"No quality oscillation");
    b.sample(3.);check(!b.reduced(),"Light frames restore quality");
    b.enabled=false;b.sample(15);b.sample(15);check(!b.reduced(),"Manual opt-out");
    b.lowProfile=true;check(b.reduced(),"Continuous low profile");
    std::array<unsigned,24> last{};
    for(unsigned now=1000;now<1100;now+=10) {
        OldestProbes<unsigned,8> q;
        for(auto& v:last)q.offer(v,now-v);
        for(unsigned j=0;j<b.probeLimit() && q.entries[j].actor;++j)*q.entries[j].actor=now;
    }
    for(auto t:last)check(t>=1000,"Every retained record gets a turn");
    Ragdoll background(standing(),up,zero,{},&tips);
    for(int i=0;i<5*60;++i) {
        if(i>70 && background.hasStaticSupport())background.setBackgroundSolver(true);
        background.advance(1.f/60);
    }
    check(background.settled(),"The lighter solver retains a body on static ground");
    background.disableGroundPlane();
    check(!background.hasStaticSupport() && !background.settled(),"A missing floor precludes early release");
}
}
int main(int argc,char** argv) {
    std::string name=argc>1?argv[1]:"all";
    if(name=="budget" || name=="all")budget();
    if(name=="vehicles" || name=="all")shapes();
    for(int fps:{30,60,144}) {
        if(name=="vehicles" || name=="all")traffic(fps);
        if(name=="reactions" || name=="all"){reactions(fps);reactionExtensions(fps);}
    }
    return passed?0:1;
}
