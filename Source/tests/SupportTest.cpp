#include "StandingPose.h"
#include "Ragdoll.h"
#include <iostream>
#include <cmath>

namespace {
using namespace ragdoll;
bool passed=true;
void check(bool ok,const char* message){if(!ok){std::cerr<<"FAIL: "<<message<<'\n';passed=false;}}
void removableSupport(int fps) {
    Ragdoll body(fixture::standingAtHeight(3.f),{0,0,1},{0,0,0},{});
    VehicleCollider car{1,btTransform(btQuaternion::getIdentity(),{0,0,2}),{6,6,1}};
    body.setVehicles(&car,1);
    for(int frame=0;frame<6*fps;++frame)body.advance(1.f/fps);
    const float before=body.bonePose()[Hips].getOrigin().z();
    check(before>3.f && before<3.65f,"Fixture rests on the raised vehicle, above the actual ground");
    check(!body.settled(),"A vehicle-supported corpse must keep physics instead of becoming a permanent retained pose");
    body.setVehicles(nullptr,0);
    for(int frame=0;frame<5*fps;++frame)body.advance(1.f/fps);
    const float after=body.bonePose()[Hips].getOrigin().z();
    std::cout<<fps<<" FPS removable vehicle support: hips "<<before<<" -> "<<after<<'\n';
    check(after<.65f && before-after>2.5f,"Removing a sleeping body's vehicle support makes it fall to real ground");
    check(body.settled(),"A body that has landed on static ground can release its physics slot");
}
void changingFloor(int fps) {
    Ragdoll body(fixture::standingAtHeight(3.f),{0,0,1},{0,0,3},{});
    for(int frame=0;frame<6*fps;++frame)body.advance(1.f/fps);
    const float before=body.bonePose()[Hips].getOrigin().z();
    check(body.settled() && before>3.f,"Fixture settles on its initial elevated floor sample");
    check(body.setGroundPlane({0,0,1},{0,0,0}),"A lower current floor replaces the old impact-height plane");
    check(!body.settled(),"Replacing a floor invalidates old resting contact immediately");
    for(int frame=0;frame<5*fps;++frame)body.advance(1.f/fps);
    const float after=body.bonePose()[Hips].getOrigin().z();
    std::cout<<fps<<" FPS refreshed floor: hips "<<before<<" -> "<<after<<'\n';
    check(after<.65f && before-after>2.5f && body.settled(),"The corpse falls to the refreshed floor and can settle there");
    body.disableGroundPlane();
    for(int frame=0;frame<fps;++frame)body.advance(1.f/fps);
    check(!body.settled() && body.bonePose()[Hips].getOrigin().z()<-2.f,
          "A missing floor probe cannot leave an invisible supporting plane or a retained mid-air corpse");
}
void missingInitialFloor(int fps) {
    auto pose=fixture::standingAtHeight(20.f);Impact impact;impact.kind=ImpactKind::Gunshot;impact.continuingFall=true;
    Ragdoll body(pose,{0,0,1},{0,0,17},impact);
    body.disableGroundPlane();
    // No sampled floor at startup, but nearby static scenery is available.
    body.setWorldGeometry({{{-10,-10,0},{10,-10,0},{10,10,0}},{{-10,-10,0},{10,10,0},{-10,10,0}}});
    for(int frame=0;frame<6*fps;++frame) {
        body.advance(1.f/fps);
        if(frame<fps)check(!body.settled(),"An unsupported initial NPC fall cannot release its solver while airborne");
    }
    const float height=body.bonePose()[Hips].getOrigin().z();
    const auto centre=body.bonePose()[Hips].getOrigin();
    std::cout<<fps<<" FPS missing initial floor: hips "<<centre.x()<<", "<<centre.y()<<", "<<height<<", settled "<<body.settled()<<'\n';
    check(height<.7f && height>0.f,"A corpse with no initial floor sample falls onto real scenery instead of keeping its death animation");
    check(body.setGroundPlane({0,0,1},{0,0,0}),"A later successful probe restores support at the actual scenery height");
    for(int frame=0;frame<3*fps;++frame)body.advance(1.f/fps);
    check(body.bonePose()[Hips].getOrigin().z()<.7f && body.settled(),"Reacquired floor support lets the landed corpse settle and release its solver");
}
}
int main(){for(int fps:{30,60,144}){removableSupport(fps);changingFloor(fps);missingInitialFloor(fps);}return passed ? 0 : 1;}
