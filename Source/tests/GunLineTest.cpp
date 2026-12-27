#include "GunLine.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
using namespace ragdoll;
namespace {
void check(bool ok,const char* what){if(!ok){std::printf("FAILED: %s\n",what);std::exit(1);}}
float between(const btVector3& a,const btVector3& b){return std::acos(std::clamp(float(a.normalized().dot(b.normalized())),-1.f,1.f))*57.29578f;}
}
int main() {
    const btVector3 offset(.30f,0,.09f),target(20,3,1);
    unsigned turned=0,kept=0;
    for(int yaw=0;yaw<360;yaw+=15)for(int pitch=-90;pitch<=90;pitch+=15)for(int roll=0;roll<360;roll+=90) {
        const btTransform hand(btQuaternion(btVector3(0,0,1),yaw*.0174533f)*btQuaternion(btVector3(0,1,0),pitch*.0174533f)*btQuaternion(btVector3(1,0,0),roll*.0174533f),{2,-1,1.4f});
        auto gun=GunLine::from(hand,offset);check(gun.has_value(),"a hand gives a gun");
        check((gun->muzzle-hand*offset).length()<1e-4f,"the shot leaves the muzzle");
        const auto barrel=hand.getBasis()*btVector3(1,0,0);
        const auto aim=target-gun->muzzle;auto end=target;
        const float off=between(aim,barrel);
        const bool changed=gun->steer(gun->muzzle,end);
        check(changed==(off>14.f) || std::fabs(off-14.f)<.1f,"only a gun that is off target changes the shot");
        if(changed) {
            ++turned;
            check(between(end-gun->muzzle,barrel)<.2f,"the bullet follows the barrel");
            check(std::fabs((end-gun->muzzle).length()-aim.length())<.01f,"the range of the weapon stays");
            // Shotgun pellets: the pattern turns with the gun and keeps its size.
            auto pellet=target+btVector3(0,1.1f,.4f);const auto before=pellet-gun->muzzle;
            check(gun->steer(gun->muzzle,pellet) && std::fabs(between(before,aim)-between(pellet-gun->muzzle,end-gun->muzzle))<.2f,"scatter is kept");
        } else { ++kept;check((end-target).length()<1e-6f,"a gun on target keeps the game's aim"); }
        // Some other ray during the same shot is not his bullet.
        auto other=target;check(!gun->steer({50,50,5},other) && (other-target).length()<1e-6f,"foreign rays stay as they are");
    }
    check(turned>1000 && kept>5,"both cases happened");
    btTransform collapsed;collapsed.setIdentity();collapsed.getBasis()=btMatrix3x3(0,0,0,0,0,0,0,0,0);
    check(!GunLine::from(collapsed,offset),"a hidden hand gives no gun");
    check((GunLine::from(btTransform::getIdentity(),{900,0,0})->muzzle-btVector3(.3f,0,.05f)).length()<1e-4f,"nonsense in the weapon table is not used");
    // The record of a hand belongs to one man, for less than a tenth of a second.
    DrawnGuns guns;int people[80]{};const btTransform hand(btQuaternion::getIdentity(),{1,2,3});
    guns.remember(&people[0],7,hand,1000);
    check(guns.find(&people[0],7,1050) && !guns.find(&people[0],8,1050) && !guns.find(&people[1],7,1050) && !guns.find(&people[0],7,1200) && !guns.find(nullptr,-1,1000),"right man, right moment");
    for(int i=0;i<80;++i)guns.remember(&people[i],i,hand,2000+i);
    check(guns.find(&people[79],79,2080) && !guns.find(&people[0],0,2080),"the oldest makes room");
    std::puts("OK: shots follow the barrel, scatter and range stay, a gun on target is left alone");
}
