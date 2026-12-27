#include "StandingPose.h"
#include "PlayerStunts.h"
#include "EuphoriaTuning.h"
#include <cmath>
#include <iostream>
#include <limits>

namespace {
using namespace ragdoll;
bool passed=true;
void check(bool ok,const char* message){if(!ok){std::cerr<<"FAIL: "<<message<<'\n';passed=false;}}
PlayerStuntFrame foot(std::uint32_t now=1000) {
    PlayerStuntFrame f;f.now=now;f.player=1;f.valid=true;f.health=100;f.canFall=true;
    f.floorKnown=true;f.clearance=12;f.position={0,0,12};f.velocity={1,0,-4};return f;
}
PlayerStuntFrame driver(StuntVehicle kind=StuntVehicle::Car) {
    auto f=foot();f.position={0,0,1};f.inVehicle=f.driver=true;f.kind=kind;f.vehicle=42;
    f.vehicleVelocity={0,kind==StuntVehicle::Car ? 32.f : 24.f,0};return f;
}
void detection() {
    PlayerStuntTuning tune;
    for(int fps:{30,60,144}) {
        PlayerStuntDetector detector;PlayerStuntEvent event;
        unsigned count=0;float height=21.f,down=0;
        for(int frame=0;frame<2*fps;++frame){
            const float dt=1.f/fps;down+=9.81f*dt;height-=down*dt;
            auto f=foot(1000+frame*1000/fps);f.position.setZ(std::max(1.04f,height));f.clearance=f.position.z();f.velocity.setZ(-down);
            f.standing=height<=1.04f;event=detector.update(f,tune);count+=event.kind==PlayerStunt::HighFall;
        }
        check(count==1,"A sustained high descent triggers once at 30/60/144 FPS");
    }
    // Regression: a jump can have large floor clearance without a meaningful
    // fall from its apex. v0.45 triggered from clearance and 80 ms alone.
    for(int fps:{30,60,144})for(float drop:{.5f,1.5f,3.f,5.f}) {
        PlayerStuntDetector d;unsigned triggered=0;float height=1.04f+drop,down=0;
        for(int frame=0;frame<2*fps;++frame) {
            const float dt=1.f/fps;down+=9.81f*dt;height-=down*dt;
            auto f=foot(1000+frame*1000/fps);f.position.setZ(std::max(height,1.04f));f.clearance=f.position.z();f.velocity.setZ(-down);f.standing=height<=1.04f;
            triggered+=d.update(f,tune).kind!=PlayerStunt::None;
        }
        check(triggered==0,"Short drops and late small landings stay native at 30/60/144 FPS");
    }
    {
        PlayerStuntDetector d;for(unsigned now=1000;now<1600;now+=16){auto f=foot(now);f.velocity.setZ(-6);
            check(d.update(f,tune).kind==PlayerStunt::None,"Floor clearance alone cannot trigger ragdoll without observed height loss");}
    }
    for(auto reason:{0,1,2,3,4,5}) {
        PlayerStuntDetector detector;
        for(unsigned now=1000;now<1500;now+=16) {
            auto f=foot(now);
            switch(reason){case 0:f.clearance=1.5f;break;case 1:f.velocity.setZ(3);break;case 2:f.standing=true;break;
            case 3:f.blocked=true;break;case 4:f.health=0;break;case 5:f.floorKnown=false;break;}
            check(detector.update(f,tune).kind==PlayerStunt::None,"Short jumps, ascent, standing, blocked/dead or unknown-floor observations do not start high-fall physics");
        }
    }
    for(const auto kind:{StuntVehicle::Car,StuntVehicle::Bike}) {
        PlayerStuntDetector detector;auto a=driver(kind);detector.update(a,tune);
        auto b=a;b.now+=16;b.vehicleVelocity={0,2,0};b.collision=true;
        const auto event=detector.update(b,tune);
        check(event.kind==(kind==StuntVehicle::Bike ? PlayerStunt::BikeCrash : PlayerStunt::CarCrash),"A fast collision with a sharp loss of forward speed requests native ejection");
        check(event.velocity.y()>15 && event.velocity.z()>1.5f && event.velocity.length()<40.01f,"Ejection carries bounded pre-impact momentum and a small upward launch");
        b.now+=16;check(detector.update(b,tune).kind==PlayerStunt::None,"One crash cannot repeatedly eject the same player");
    }
    for(int reason=0;reason<7;++reason) {
        PlayerStuntDetector detector;auto a=driver();
        if(reason==0)a.vehicleVelocity={0,8,0};
        detector.update(a,tune);auto b=a;b.now+=16;b.collision=true;b.vehicleVelocity={0,1,0};
        switch(reason){case 1:b.collision=false;break;case 2:b.driver=false;break;case 3:b.vehicle=99;break;
        case 4:b.now+=500;break;case 5:b.vehicleVelocity={0,23,0};break;case 6:b.kind=StuntVehicle::Other;break;}
        check(detector.update(b,tune).kind==PlayerStunt::None,"Slow bumps, braking without impact, passengers, changed vehicles, stale samples and small speed losses cannot eject");
    }
    struct CarImpact {float before,after;bool eject;};
    for(int fps:{30,60,144})for(const CarImpact impact:{
        CarImpact{40,0,false},{60,0,false},{80,0,false},{90,65,false},
        {110,75,false},{120,65,false},{100,40,true},{120,30,true},
        {90,40,true},{90,0,true},{160,0,true}}) {
        PlayerStuntDetector d;auto a=driver();a.vehicleVelocity={0,impact.before/3.6f,0};d.update(a,tune);
        auto b=a;b.now+=1000/fps;b.collision=true;b.vehicleVelocity={0,impact.after/3.6f,0};
        const auto result=d.update(b,tune);
        check((result.kind==PlayerStunt::CarCrash)==impact.eject,"Car ejection requires high speed, a large real loss and a severe loss percentage at 30/60/144 FPS");
        check(result.carDecision==(impact.eject ? CarCrashDecision::Eject :
              impact.before<90 ? CarCrashDecision::TooSlow : CarCrashDecision::InsufficientLoss),
              "Impact diagnostics distinguish speed and severity rejections from ejection");
        check(std::abs(result.speedBefore*3.6f-impact.before)<.001f && std::abs(result.speedAfter*3.6f-impact.after)<.001f,
              "Car diagnostics retain the measured speeds before and after impact");
    }
    for(const btVector3 after:{btVector3(26,15,0),btVector3(0,-30,0)}) {
        PlayerStuntDetector d;auto a=driver();a.vehicleVelocity={0,30,0};d.update(a,tune);
        auto b=a;b.now+=16;b.collision=true;b.vehicleVelocity=after;
        check(d.update(b,tune).kind==PlayerStunt::None,"A glancing direction change or reversal without real speed loss cannot eject from a car");
    }
    {
        auto custom=tune;custom.carSpeed=120.f/3.6f;custom.carCrashDelta=70.f/3.6f;custom.carLossRatio=.70f;
        for(const CarImpact impact:{CarImpact{100,0,false},{130,50,false},{130,20,true}}) {
            PlayerStuntDetector d;auto a=driver();a.vehicleVelocity={0,impact.before/3.6f,0};d.update(a,custom);
            auto b=a;b.now+=16;b.collision=true;b.vehicleVelocity={0,impact.after/3.6f,0};
            check((d.update(b,custom).kind==PlayerStunt::CarCrash)==impact.eject,"Car severity tuning changes the ejection boundary");
        }
    }
    {
        PlayerStuntDetector d;auto a=driver(StuntVehicle::Bike);a.vehicleVelocity={0,12,0};d.update(a,tune);
        auto b=a;b.now+=16;b.collision=true;b.vehicleVelocity={0,2,0};
        check(d.update(b,tune).kind==PlayerStunt::BikeCrash,"Bike ejection retains its previous lower speed and impact thresholds");
    }
    {
        PlayerStuntDetector d;auto a=driver(StuntVehicle::Bike);d.update(a,tune);auto b=foot(1016);b.position=a.position+btVector3(0,0,.3f);b.falling=true;
        check(d.update(b,tune).kind==PlayerStunt::NativeBailout,"A native bike knock-off enters ragdoll without ejecting the player a second time");
    }
    {
        PlayerStuntDetector d;auto a=driver(StuntVehicle::Bike);a.vehicleVelocity={0,6,0};d.update(a,tune);
        auto b=foot(1016);b.position=a.position;b.falling=true;
        check(d.update(b,tune).kind==PlayerStunt::None,"A slow native bike dismount/fall does not start a high-flight ragdoll");
    }
    for(bool bike:{false,true}) {
        PlayerStuntDetector d;auto t=tune;t.carCrashes=t.bikeCrashes=false;
        auto a=driver(bike ? StuntVehicle::Bike : StuntVehicle::Car);d.update(a,t);auto b=a;b.now+=16;b.collision=true;b.vehicleVelocity={0,0,0};
        check(d.update(b,t).kind==PlayerStunt::None,"Individual crash switches leave native handling in control");
    }
    {
        PlayerStuntDetector d;auto f=foot();f.velocity.setX(std::numeric_limits<float>::quiet_NaN());
        check(d.update(f,tune).kind==PlayerStunt::None,"Nonfinite native motion cannot enter player stunt physics");
    }
}
void guards() {
    PlayerStuntGuard guard{1000,{0,0,10}};PlayerDeathSnapshot s;s.phase=PlayerPhase::Alive;s.health=100;s.now=1016;s.nativeRoot={0,0,9.9f};
    check(inspectPlayerStunt(guard,s)==StuntHandover::Continue,"A living airborne player keeps ragdoll physics");
    s.now=8000;s.nativeRoot={0,0,9.8f};check(inspectPlayerStunt(guard,s)==StuntHandover::Continue,"A long fall is not ended by the death path's six-second timeout");
    s.phase=PlayerPhase::Dying;s.health=0;check(inspectPlayerStunt(guard,s)==StuntHandover::Death,"A native fatal landing hands the existing body into death handling");
    s.phase=PlayerPhase::Dead;check(inspectPlayerStunt(guard,s)==StuntHandover::Native,"Native DEAD/Wasted and hospital handling take priority");
    for(int reason=0;reason<4;++reason){auto copy=s;copy.phase=PlayerPhase::Alive;copy.health=100;
        if(reason==0)copy.cutscene=true;if(reason==1)copy.inVehicle=true;if(reason==2)copy.sameIdentity=false;if(reason==3)copy.nativeRoot={20,0,0};
        check(inspectPlayerStunt(guard,copy)==StuntHandover::Native,"Cutscene, vehicle, identity and teleport changes release living player physics");}
    auto pose=fixture::standingAtHeight();const btVector3 root(2,3,4),anchor(0,0,-.14f);const auto before=pose;
    const auto ground=playerRootMotion(pose,anchor,root,{2,1,-8},btVector3(0,0,0),1.04f,true);
    check(ground && std::abs(ground->position.x())<.00001f && std::abs(ground->position.y())<.00001f &&
          ground->position.z()>=1.039f,"The native player moves to the body's X/Y while keeping collision foot clearance");
    for(unsigned i=0;i<PartCount;++i)check((pose[i].getOrigin()-before[i].getOrigin()).length2()==0,"Synchronizing the native root cannot drag the physical body back to idle");
    check(!playerRootMotion(pose,anchor,{100,0,0},{0,0,0},std::nullopt,1.04f,false),"A teleport-sized correction releases the native position path");
    auto prone=fixture::standingAtHeight(-.8f);
    const auto firstLanding=playerRootMotion(prone,anchor,{0,0,1.2f},{3,0,-10},btVector3(0,0,0),1.04f,false);
    const auto grounded=playerRootMotion(prone,anchor,{0,0,1.04f},{3,0,-10},btVector3(0,0,0),1.04f,true);
    check(firstLanding && firstLanding->velocity.z()==-10 && grounded && grounded->velocity.z()==0,
          "First native landing sees the downward impact; accepted ground support cannot replay the damage velocity");
    check(!playerStuntCanRecover(12000,1000,0,false,true),"A long airborne fall cannot trigger a mid-air get-up, even after the ordinary timeout");
    check(!playerStuntCanRecover(12000,1000,11900,true,false),"The first native ground contact does not instantly cancel the visible fall");
    check(playerStuntCanRecover(13000,1000,11900,true,true),"A grounded body ready to recover can hand over to native get-up");
    check(playerStuntCanRecover(17000,1000,11900,true,false),"A grounded timeout can recover a player resting on a vehicle or awkward obstacle");
}
void physicalFlight(int fps) {
    auto initial=fixture::standingAtHeight(150);btVector3 root(0,0,151),velocity(8,0,-4);
    const auto anchor=root-initial[Hips].getOrigin().lerp(initial[Chest].getOrigin(),.4f);
    Impact impact;impact.kind=ImpactKind::Collapse;impact.velocity=velocity;impact.continuingFall=true;impact.vitality=1;impact.playerFlight=true;
    Ragdoll body(initial,{0,0,1},{0,0,0},impact);bool longFlail=false;
    for(int frame=0;frame<10*fps;++frame) {
        const float dt=1.f/fps;body.advance(dt);
        const auto pose=body.bonePose();const auto motion=playerRootMotion(pose,anchor,root,body.linearVelocity(),btVector3(0,0,0),1.04f,root.z()<1.05f);
        check(motion.has_value(),"An independently moving ragdoll can drive native player position without a corrective teleport");
        if(motion)root=motion->position;
        const auto shown=body.bonePose();for(const auto& bone:shown)check(std::isfinite(bone.getOrigin().length2()),"Player flight poses remain finite");
        const auto centre=shown[Hips].getOrigin().lerp(shown[Chest].getOrigin(),.4f)+anchor;
        check(btFabs(root.x()-centre.x())<.0001f && btFabs(root.y()-centre.y())<.0001f,
              "Player/camera coordinates travel with the body in flight and during ground rolling");
        if(frame>4.4f*fps && frame<4.8f*fps)longFlail|=body.fallFeedback().behaviour==Behaviour::Airborne;
    }
    check(longFlail,"A conscious high fall keeps airborne reflexes after the NPC controller's normal 4.2-second performance");
    const float height=body.bonePose()[Hips].getOrigin().z();
    std::cout<<fps<<" FPS physical player travel: X "<<root.x()<<", hip height "<<height<<", get-up ready "<<body.readyToGetUp()<<'\n';
    check(root.x()>5.f,"The player actually travels with the fall instead of tumbling at a stationary idle location");
    check(height<.7f && body.readyToGetUp(),"A surviving player body reaches the floor and becomes ready for native get-up");
    check(!body.translate({10,0,0}),"Physics translation refuses a teleport-sized displacement");
}
}
int main(){detection();guards();for(int fps:{30,60,144})physicalFlight(fps);return passed ? 0 : 1;}
