#include "StandingPose.h"
#include "Gore.h"
#include <cmath>
#include <iostream>
#include <limits>

using namespace ragdoll;
namespace {
bool passed=true;
void check(bool ok,const char* message) {
    if (!ok) { std::cerr<<"FAIL: "<<message<<'\n'; passed=false; }
}
using ragdoll::fixture::standing;
void meshRules() {
    const auto cuts=cutBit(LeftUpperArm)|cutBit(RightThigh);
    check(goreIsland(LeftForearm,cuts)==goreIsland(LeftUpperArm,cuts),"Hand stays with the detached arm");
    check(goreIsland(RightCalf,cuts)==goreIsland(RightThigh,cuts),"Foot stays with the detached leg");
    check(goreIsland(Head,cuts)==0 && goreIsland(Chest,cuts)==0,"Uncut parts stay with the torso");
    check(goreIsland(LeftUpperArm,cuts)!=goreIsland(RightThigh,cuts),"Separate limbs have separate mesh islands");
    const Part parts[]{Chest,LeftUpperArm,LeftForearm,RightThigh,RightCalf};
    const std::array<std::uint8_t,4> indices{1,2,0,0};
    const std::array<float,4> weights{.6f,.4f,0,0};
    check(vertexIsland(indices,weights,parts,5,cuts)==static_cast<int>(LeftUpperArm)+1,"Weights within one fragment are retained");
    check(vertexIsland({0,1,0,0},weights,parts,5,cuts)==-1,"Weights across a cut cannot form stretched bridges");
    check(vertexIsland({1,255,0,0},{1,0,0,0},parts,5,cuts)>0,"Unused weight indices are ignored");
    check(vertexIsland({1,255,0,0},weights,parts,5,cuts)==-1,"Used out-of-range indices are rejected");
    check(vertexIsland(indices,{1,-.1f,0,0},parts,5,cuts)==-1,"Negative weights are rejected");
    check(vertexIsland(indices,{std::numeric_limits<float>::quiet_NaN(),0,0,0},parts,5,cuts)==-1,"Nonfinite weights are rejected");
    check(vertexIsland(indices,{0,0,0,0},parts,5,cuts)==-1,"Empty skin maps are rejected");
    const std::vector<int> islands{0,0,0,4,4,4,-1};
    check(keepGoreTriangle({0,1,2},islands) && keepGoreTriangle({3,4,5},islands),"Both sides of a cut keep their faces");
    check(!keepGoreTriangle({0,1,3},islands) && !keepGoreTriangle({0,1,6},islands),"Seam triangles are omitted");
    check(!keepGoreTriangle({0,0,2},islands) && !keepGoreTriangle({0,1,99},islands),"Invalid triangles are rejected");
    check(chooseCuts(LeftForearm,false,true,false,1,12)==0,"Surviving NPCs do not lose limbs");
    check(chooseCuts(LeftForearm,true,false,false,1,12)==0,"Ordinary fatal limb shots do not dismember");
    check(chooseCuts(LeftForearm,true,true,false,.8f,12)==cutBit(LeftUpperArm),"Fatal heavy limb hits select the correct branch");
    check(chooseCuts(LeftCalf,true,true,false,.2f,12)==cutBit(LeftThigh),"A small killing shotgun pellet still permits a heavy-weapon cut");
    check(chooseCuts(Head,true,false,false,.4f,12)==cutBit(Head),"Fatal headshots can detach the head");
    check(chooseCuts(Chest,true,true,false,1,12)==0,"No unsupported torso split is requested");
    for (unsigned seed=0;seed<100;++seed) {
        const auto explosive=chooseCuts(Chest,true,true,true,1,seed);
        unsigned count=0; for (auto root:severRoots) count+=(explosive&cutBit(root))!=0;
        check(count==3 && !(explosive&~allowedCuts),"Strong explosions select three distinct supported branches");
    }
}
void effectsRules() {
    for (auto weapon:{4u,5u,6u,7u,13u}) {
        const auto rule=goreWeapon(true,weapon);
        check(rule.heavy && chooseCuts(LeftUpperArm,true,rule.heavy,rule.explosive,.3f,1)==cutBit(LeftUpperArm),
              "GTA III shotguns, rifles, sniper and heavy guns permit fatal limb cuts");
    }
    for (auto weapon:{19u,20u,21u,26u,27u,28u,29u,32u,33u,35u})
        check(goreWeapon(false,weapon).heavy,"Vice City shotguns, rifles, snipers and heavy guns are included");
    for(auto weapon:{8u,11u,18u}) check(goreWeapon(true,weapon).explosive,"GTA III rockets/grenades/explosions are recognized");
    for(auto weapon:{12u,13u,16u,30u,41u}) check(goreWeapon(false,weapon).explosive,"Vice City grenades/rockets/explosions are recognized");
    for(auto weapon:{0u,17u,18u,22u,23u,24u,25u,31u,39u,40u})
        check(!goreWeapon(false,weapon).heavy && !goreWeapon(false,weapon).explosive,"Ordinary contact, light guns and flames do not gain heavy-weapon rules");
    check(validGoreInverse({100,0,0,0,100,0,0,0,100,0,0,0}),"Scaled inverse-bind matrices need not be rigid unit transforms");
    check(validGoreInverse({-1,0,0,0,1,0,0,0,1,0,0,0}),"Mirrored inverse-bind matrices are supported");
    check(!validGoreInverse({0,0,0,0,0,0,0,0,0,0,0,0}),"Singular used inverse-bind matrices are rejected");
    float minimum=1.f,maximum=0.f;
    for(unsigned seed=0;seed<1000;++seed) for(bool drip:{false,true}) {
        const auto drop=bloodDroplet(seed,seed%24,btVector3(0,1,0),drip);
        minimum=std::min(minimum,drop.size);maximum=std::max(maximum,drop.size);
        check(drop.size>=.0025f && drop.size<=.0181f && drop.lifetime>=450 && drop.lifetime<=1450 &&
              std::isfinite(drop.velocity.length2()) && drop.velocity.length()<.08f && drop.offset.length()<.012f,"Blood droplets stay small with bounded speed, source area and lifetime");
        check(drop.color[0]>drop.color[1]*4 && drop.color[3]>=160 && drop.color[3]<=244,"Blood colour and opacity stay within the darker droplet palette");
        if(drip)check(drop.velocity.z()<0,"Drips start downward instead of jumping upward from wounds");
        const auto repeated=bloodDroplet(seed,seed%24,btVector3(0,1,0),drip);
        check(drop.size==repeated.size && drop.velocity==repeated.velocity,"Blood variation is reproducible");
    }
    check(minimum<.0035f && maximum>.016f,"Blood mixes fine spray with sparse larger drops");
    for(const btVector3 direction:{btVector3(1,0,0),btVector3(0,1,0),btVector3(0,0,1),btVector3(0,0,-1)}) {
        btVector3 average(0,0,0);unsigned fine=0,coarse=0;
        // v0.62: a small share puffs back out of the entry wound (GTA IV
        // shows one); those must be small and slow. The rest follows the shot.
        unsigned back=0;
        for(unsigned i=0;i<1000;++i){const auto drop=bloodDroplet(227,i,direction,false);average+=drop.velocity;fine+=drop.size<.006f;coarse+=drop.size>=.012f;
            if(drop.velocity.dot(direction)<=0){++back;check(drop.size<=.005f && drop.velocity.length()<.015f,"Droplets thrown back toward the shooter are a fine, slow puff");}}
        check(back>60 && back<160,"Most spray follows the shot; about a tenth puffs back from the entry");
        average/=1000.f;const auto sideways=average-direction*average.dot(direction);
        check(average.dot(direction)>.025f && sideways.length()<.002f,"A spray cone has no fixed world-axis bias");
        check(fine>500 && coarse>40 && coarse<150,"Fine spray dominates while larger drops remain sparse");
    }
    const auto bad=bloodDroplet(1,0,btVector3(0,0,0),false,std::numeric_limits<float>::quiet_NaN());
    check(std::isfinite(bad.size) && std::isfinite(bad.velocity.length2()),"Invalid size/direction inputs cannot create giant or nonfinite particles");
}
unsigned bleeding(int fps) {
    GoreBloodClock clock; unsigned count=0;
    for (int i=0;i<8*fps;++i) count+=clock.advance(1.f/fps,5,6);
    check(clock.advance(.01f,5,6)==0,"Wounds stop bleeding after the configured lifetime");
    return count;
}
void lateCut() {
    Ragdoll body(standing(),btVector3(0,0,1),btVector3(0,0,0),{});
    for (int i=0;i<360;++i) body.advance(1.f/60);
    const auto before=body.bonePose();
    body.detach(cutBit(Head));
    float travel=0;
    for (int i=0;i<90;++i) {
        body.advance(1.f/60);
        travel=std::max(travel,(body.bonePose()[Head].getOrigin()-before[Head].getOrigin()).length());
    }
    std::cout<<"Late head cut travel: "<<travel<<" m.\n";
    check(travel>.005f,"Cutting a sleeping fragment wakes it for the impulse");
}
void physics(int fps,CutMask cuts) {
    const auto pose=standing();
    const PoseTips tips{btVector3(-.25f,0,.99f),btVector3(.25f,0,.99f),btVector3(-.1f,0,.12f),btVector3(.1f,0,.12f)};
    Ragdoll body(pose,btVector3(0,0,1),btVector3(0,0,0),
        {ImpactKind::Gunshot,btVector3(0,1,0),btVector3(0,0,0),.7f,Chest},&tips);
    const auto calibration=body.calibration();
    body.detach(cuts);
    const auto first=body.bonePose();
    body.detach(cuts); // A repeated damage notification must not add another impulse.
    for (unsigned i=0;i<PartCount;++i) check((first[i].getOrigin()-pose[i].getOrigin()).length()<.0001f,"Cutting preserves the captured pose");
    std::array<float,PartCount> gap{};
    for (int i=0;i<4*fps;++i) {
        body.advance(1.f/fps); const auto current=body.bonePose();
        for (auto root:severRoots) {
            const auto parent=boneParents[root];
            const auto expected=current[parent]*(pose[parent].inverse()*pose[root].getOrigin());
            gap[root]=std::max(gap[root],(expected-current[root].getOrigin()).length());
            check(body.detached(root)==((cuts&cutBit(root))!=0),"Physical detach mask matches mesh topology");
        }
        for (const auto& bone:current) {
            const auto p=bone.getOrigin();
            check(std::isfinite(p.x()) && std::isfinite(p.y()) && std::isfinite(p.z()) && p.z()>-.22f && p.length()<30.f,
                  "Detached parts remain finite and collide with the floor");
        }
        for (auto child:{LeftForearm,RightForearm,LeftCalf,RightCalf}) {
            const auto parent=boneParents[child];
            const auto expected=current[parent]*(pose[parent].inverse()*pose[child].getOrigin());
            check((expected-current[child].getOrigin()).length()<.18f,"Elbows and knees stay attached to their own fragment");
        }
    }
    for (auto root:severRoots) if (cuts&cutBit(root)) check(gap[root]>.15f,"A detached branch actually separates from its socket");
    const auto settled=body.bonePose();
    Impact wake; wake.continuingFall=true;
    Ragdoll resumed(settled,btVector3(0,0,1),btVector3(0,0,0),wake,nullptr,nullptr,&calibration);
    resumed.detach(cuts,false);
    const auto copied=resumed.bonePose();
    for (unsigned i=0;i<PartCount;++i)
        check((copied[i].getOrigin()-settled[i].getOrigin()).length()<.0001f,"Waking a corpse preserves each separated fragment's pose");
    for (int i=0;i<fps;++i) resumed.advance(1.f/fps);
    const auto after=resumed.bonePose();
    for (unsigned i=0;i<PartCount;++i) check((after[i].getOrigin()-settled[i].getOrigin()).length()<1.5f,"Wake does not pull fragments back toward their former sockets");
}
}
int main() {
    meshRules();
    effectsRules();
    lateCut();
    const auto a=bleeding(30),b=bleeding(60),c=bleeding(144);
    check(std::abs(static_cast<int>(a)-static_cast<int>(b))<=2 && std::abs(static_cast<int>(b)-static_cast<int>(c))<=2,
          "Blood emission is stable across frame rates");
    GoreBloodClock clock;
    check(clock.advance(100,5,6)==0 && clock.advance(.1f,0,6)==0,"Pauses and missing wounds cannot emit bursts");
    for (int fps:{30,60,144}) {
        for (auto root:severRoots) physics(fps,cutBit(root));
        physics(fps,allowedCuts);
    }
    std::cout<<"Gore checks "<<(passed ? "passed" : "FAILED")<<"; blood totals at 30/60/144 FPS: "<<a<<'/'<<b<<'/'<<c<<'\n';
    return passed ? 0 : 1;
}
