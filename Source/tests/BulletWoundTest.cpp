#include "BallisticWounds.h"
#include <iostream>
#include <limits>
#include <fstream>
using namespace ragdoll;
namespace {bool ok=true;void check(bool value,const char* why){if(!value){std::cerr<<"FAIL: "<<why<<'\n';ok=false;}}
SurfaceBinding bind(btVector3 p,Part part=Chest,btVector3 n={0,0,1}){SurfaceBinding b;b.anchors[0]={part,1,p,n};return b;}
}
int main(int argc,char** argv) {
    Pose pose;for(auto& p:pose)p.setIdentity();
    std::vector<SurfaceBinding> source{bind({-.3f,-.3f,0}),bind({.3f,-.3f,0}),bind({.3f,.3f,0}),bind({-.3f,.3f,0})};
    std::vector<SurfaceFace> faces{{{0,1,2},{}},{{0,2,3},{}}};
    auto patch=projectBulletPatch(source,faces,pose,Chest,{0,0,.04f},{0,0,1},.065f,51);
    check(patch.has_value(),"A real surface receives a projected bullet wound");
    if(patch) {
        check(patch->vertices.size()<=493 && patch->indices.size()<=16*28*6,"Per-wound memory and submission are bounded");
        check(patch->detail.size()>=200 && patch->detail.size()<=225 && patch->detailIndices.size()<=416*3,"Tissue detail has a separate dense but bounded surface mesh");
        for(auto index:patch->detailIndices)check(index<patch->detail.size(),"Every tissue triangle has a valid attachment");
        float low=1,high=0;unsigned transparent=0;
        for(const auto& v:patch->detail) {
            check(v.u>.001f && v.u<.74f && v.v>=0 && v.v<=1,"Bullet tissue UVs stay entirely inside the existing flesh atlas");
            low=std::min(low,v.lift);high=std::max(high,v.lift);transparent+=v.tint[3]==0;
        }
        check(high-low>.002f && high<.0041f && low>0,"A shallow raised lip surrounds a lower dark wound bed without cutting native skin");
        check(transparent==32,"The tissue edge fades around the whole wound");
        const auto dark=bulletDetailColor(patch->detail[50],120,true),freshDetail=bulletDetailColor(patch->detail[50],0,true);
        check(dark[0]<freshDetail[0] && dark[3]==freshDetail[3],"Tissue gradually darkens without losing the entry wound");
        for(auto index:patch->indices)check(index<patch->vertices.size(),"All wound indices belong to the plan");
        const btTransform moved(btQuaternion(btVector3(1,1,0).normalized(),1.1f),{13,-7,4});
        Pose next=pose;next[Chest]=moved;
        auto all=patch->vertices;all.insert(all.end(),patch->detail.begin(),patch->detail.end());
        for(const auto& v:all) {
            const auto p=surfacePosition(v.binding,pose),q=surfacePosition(v.binding,next);
            check(std::abs(p.z())<1e-5f && std::isfinite(q.length2()),"Wound points lie on the actual skin surface");
            check((moved*p-q).length()<.00002f,"Blood remains attached through rotation and ragdoll translation");
        }
    }
    check(!projectBulletPatch(source,faces,pose,Chest,{0,0,.04f},{0,0,-1},.065f,51),"A wound never projects through to a back-facing surface");
    check(!projectBulletPatch(source,faces,pose,Chest,{0,0,.4f},{0,0,1},.065f,51),"Remote surfaces do not receive floating marks");
    check(!projectBulletPatch(source,faces,pose,Head,{0,0,0},{0,0,1},.065f,51),"A reported head wound cannot paint nearby torso geometry");
    BulletPatchAttempts attempts;
    check(attempts.ready(1000),"A new wound can attempt a surface immediately");
    const auto firstProjection=attempts.begin(1000);
    check(!attempts.ready(1049) && attempts.ready(1050),"Failed wound projection waits briefly before retrying");
    const btVector3 grazingNormal=btVector3(1,0,.08f).normalized();
    check(!projectBulletPatch(source,faces,pose,Chest,{0,0,.03f},grazingNormal,.065f,51,0,firstProjection),"The first attempt retains the original facing gate");
    const auto secondProjection=attempts.begin(1050);
    check(projectBulletPatch(source,faces,pose,Chest,{0,0,.03f},grazingNormal,.065f,51,0,secondProjection).has_value(),"A retry recovers a real grazing surface with a positive facing normal");
    check(!projectBulletPatch(source,faces,pose,Chest,{0,0,.14f},{0,0,1},.065f,51,0,secondProjection),"The grazing retry does not expand the search distance");
    const auto thirdProjection=attempts.begin(1100);
    const auto thick=projectBulletPatch(source,faces,pose,Chest,{0,0,.14f},{0,0,1},.065f,51,0,thirdProjection);
    check(thick && thick->snapDistance>.139f && thick->snapDistance<.141f,"The last bounded retry accommodates a collision volume outside thick clothing");
    // v0.72: a fourth try for low-poly cloth that mostly follows the next bone.
    {
        auto shared=source;
        for(auto& v:shared){auto& n=v.anchors[1];n=v.anchors[0];n.part=LeftUpperArm;n.weight=.8f;v.anchors[0].weight=.2f;}
        check(!projectBulletPatch(shared,faces,pose,Chest,{0,0,.03f},{0,0,1},.065f,51,0,thirdProjection),"Three tries need the struck region to own the cloth");
        const auto fourth=attempts.begin(1150);
        check(projectBulletPatch(shared,faces,pose,Chest,{0,0,.03f},{0,0,1},.065f,51,0,fourth).has_value(),"The fourth accepts cloth shared with the next region");
        check(!projectBulletPatch(source,faces,pose,Head,{0,0,.03f},{0,0,1},.065f,51,0,fourth),"but never cloth that has nothing to do with the struck region");
        check(!projectBulletPatch(shared,faces,pose,Chest,{0,0,.03f},{0,0,-1},.065f,51,0,fourth) &&
              !projectBulletPatch(shared,faces,pose,Chest,{0,0,.19f},{0,0,1},.065f,51,0,fourth),"nor the far side of the body or a distant surface");
    }
    check(!attempts.ready(1600) && attempts.ready(1650),"After four tries an unreadable mesh is looked at only twice a second");
    for(unsigned t=1700;t<60000;t+=100)if(attempts.ready(t))attempts.begin(t);
    check(!attempts.ready(100000),"A permanently unsupported wound cannot rebuild forever");
    {
        // v0.81: never a shot without a hole while there is cloth to put it on.
        BulletProjectionOptions keep;keep.always=true;
        const auto strict=projectBulletPatch(source,faces,pose,Chest,{0,0,.04f},{0,0,1},.065f,51,0,keep);
        check(strict && strict->tier==0 && patch && strict->vertices.size()==patch->vertices.size(),"An ordinary hit is placed as before");
        const auto distant=projectBulletPatch(source,faces,pose,Chest,{0,0,.4f},{0,0,1},.065f,51,0,keep);
        check(distant && distant->tier==3 && std::abs(surfacePosition(distant->centre,pose).z())<1e-5f,"A contact 40 cm proud of the clothes still lands on them");
        const auto beside=projectBulletPatch(source,faces,pose,Chest,{.5f,.5f,.02f},{1,1,0},.065f,51,0,keep);
        check(beside && surfacePosition(beside->centre,pose).x()<.3f && !beside->detailIndices.empty(),"A shot past the edge gives a hole on the edge");
        const auto rolled=projectBulletPatch(source,faces,pose,Chest,{.9f,0,.5f},{0,1,0},.065f,51,0,keep);
        check(rolled && std::abs(surfacePosition(rolled->centre,pose).z())<1e-5f && !rolled->detailIndices.empty(),"A body that rolled a metre away before the hole was made still gets it");
        auto sleeve=source;for(auto& v:sleeve)v.anchors[0].part=LeftUpperArm;
        const auto other=projectBulletPatch(sleeve,faces,pose,Chest,{0,0,.05f},{0,0,1},.065f,51,0,keep);
        check(other && other->part==LeftUpperArm,"A chest hit that only finds the sleeve belongs to the arm");
        check(!projectBulletPatch(sleeve,faces,pose,Chest,{0,0,.05f},{0,0,1},.065f,51,cutBit(LeftUpperArm),keep),"but never to an arm that was cut off");
        keep.shot={0,1,-1};
        const auto line=projectBulletPatch(source,faces,pose,Chest,{0,-.2f,.2f},{0,0,1},.065f,51,0,keep);
        check(line && line->onShotLine && surfacePosition(line->centre,pose).length()<.02f,"The hole is where the bullet's line enters the cloth");
        check(!projectBulletPatch(source,faces,pose,Chest,{0,0,3},{0,0,1},.065f,51,0,keep),"Cloth metres away is somebody else's");
    }
    check(!projectBulletPatch(source,faces,pose,Chest,{0,0,.19f},{0,0,1},.065f,51,0,thirdProjection),"Fallback still rejects remote surfaces beyond 16 cm");
    check(!projectBulletPatch(source,faces,pose,Chest,{0,0,.03f},{0,0,-1},.065f,51,0,thirdProjection),"Every retry preserves back-face rejection");
    check(!projectBulletPatch(source,faces,pose,Head,{0,0,.03f},{0,0,1},.065f,51,0,thirdProjection),"Every retry preserves anatomical region separation");
    check(!projectBulletPatch(source,faces,pose,Chest,{0,0,.03f},{0,0,1},.065f,51,0,{.5f,.025f}) &&
          !projectBulletPatch(source,faces,pose,Chest,{0,0,.03f},{0,0,1},.065f,51,0,{.12f,-1.f}),"Unsafe projection policy values cannot disable distance or facing guards");
    BulletPatchAttempts wrapAttempts;wrapAttempts.begin(0xfffffff0u);check(wrapAttempts.ready(40u),"Retry delays tolerate unsigned clock wrap");
    const auto grazing=projectBulletPatch(source,faces,pose,Chest,{.31f,0,.03f},{0,0,1},.065f,52);
    check(grazing && grazing->snapDistance>.03f && grazing->snapDistance<.04f,"A grazing collision point just beyond a triangle snaps onto nearby visible skin");
    if(grazing)check(std::abs(surfacePosition(grazing->centre,pose).x()-.3f)<.00002f,"Corrected hits stay on the closest actual edge");
    auto bad=faces;bad[0].vertices[1]=65535;
    check(!projectBulletPatch(source,bad,pose,Chest,{0,0,0},{0,0,1},.065f,51),"Invalid native triangle indices are rejected before reading");
    auto malformed=source;malformed[0].anchors[0].part=static_cast<Part>(255);
    check(!projectBulletPatch(malformed,faces,pose,Chest,{0,0,0},{0,0,1},.065f,51),"Invalid skin parts cannot index the pose");
    malformed=source;malformed[0].anchors[0].weight=std::numeric_limits<float>::quiet_NaN();
    check(!projectBulletPatch(malformed,faces,pose,Chest,{0,0,0},{0,0,1},.065f,51),"Nonfinite skin influences are rejected");
    auto arm=source;for(auto& v:arm)v.anchors[0].part=LeftUpperArm;
    check(projectBulletPatch(arm,faces,pose,LeftForearm,{0,0,0},{0,0,1},.065f,51).has_value(),"Adjacent forearm and upper-arm skin can share a wound");
    const auto detached=projectBulletPatch(arm,faces,pose,LeftForearm,{0,0,0},{0,0,1},.065f,52,cutBit(LeftUpperArm));
    check(detached && visibleBulletTriangles(detached->vertices,detached->indices,LeftForearm,cutBit(LeftUpperArm))==detached->indices,"An intact wound remains visible on its own detached arm");
    std::vector<BulletPatchVertex> clipping(4);for(auto& v:clipping)v.binding=source[0];
    clipping[0].binding.anchors[0].weight=.5f;clipping[0].binding.anchors[1]={LeftUpperArm,.5f,{0,0,0},{0,0,1}};
    const auto clipped=visibleBulletTriangles(clipping,{0,1,2,1,3,2},Chest,cutBit(LeftUpperArm));
    check(clipped==std::vector<std::uint16_t>({1,3,2}),"A severed joint drops only crossing triangles rather than the whole wound");
    check(!bulletBindingVisible(clipping[0].binding,LeftUpperArm,cutBit(LeftUpperArm)),"Mixed detached/torso influences never bridge the gap");
    auto cross=arm;cross[0]=source[0];cross[0].anchors[0].weight=.5f;cross[0].anchors[1]={LeftUpperArm,.5f,{-.3f,-.3f,0},{0,0,1}};
    check(!projectBulletPatch(cross,faces,pose,LeftForearm,{0,0,0},{0,0,1},.065f,51,cutBit(LeftUpperArm)),"Cross-cut wounds do not bridge a detached arm");
    check(!projectBulletPatch(cross,faces,pose,LeftForearm,{0,0,0},{0,0,1},.065f,51,cutBit(LeftUpperArm),thirdProjection),"Relaxed retries still cannot cross detached branch boundaries");
    const auto hole=bulletPatchColor(0,0,0,51),fresh=bulletPatchColor(.65f,0,0,51),soaked=bulletPatchColor(.65f,0,18,51);
    check(hole[3]>240 && hole[0]<50,"A dark bloody entry hole is visible immediately");
    check(soaked[3]>fresh[3],"A bloodstain spreads gradually beyond the entry wound");
    unsigned earlyRun=0,lateRun=0;
    for(int y=1;y<27;++y)for(int x=-40;x<=40;++x){earlyRun+=bulletPatchColor(x*.01f,-y*.1f,0,51)[3];lateRun+=bulletPatchColor(x*.01f,-y*.1f,18,51)[3];}
    check(lateRun>earlyRun*2,"Narrow surface runs develop below the wound over time");
    for(float t:{0.f,2.f,18.f,120.f})for(float x:{-1.f,1.f})check(bulletPatchColor(x,1,t,51)[3]==0,"The patch boundary is transparent rather than a square sticker");
    check(bulletPatchColor(0,0,120,51)[3]>230,"The wound remains after active bleeding ends");
    {
        PlayerWoundLife player;
        check(!player.respawned(false,true),"Living player wounds survive ordinary positive health updates");
        check(!player.respawned(true,false),"Dying player wounds remain through the native death sequence");
        check(!player.respawned(true,false),"The Wasted phase does not prematurely clear the player's wound marks");
        check(player.respawned(false,true),"Hospital respawn clears wounds even when the player pointer and clump are reused");
        PlayerWoundLife healed;
        check(!healed.respawned(false,true) && !healed.respawned(false,true),"A living health pickup does not masquerade as a respawn");
    }
    BulletBleedClock first{1000,1000,0},second{15000,15000,0};unsigned drops=0;
    for(unsigned now=1050;now<21000;now+=50)drops+=first.advance(now,18);
    check(drops>=18 && drops<=28,"Slow bleeding emits individual drops for a bounded lifetime");
    check(first.advance(22000,18)==0 && second.advance(15250,18)==0,"A newer shot cannot reset an older wound's lifetime");
    BulletBleedClock hidden{1000,1000,0};check(hidden.advance(10000,18)<=1,"Returning on-screen never produces a catch-up blood burst");
    BulletBleedClock wrap{0xffffff00u,0xffffff00u,0};check(wrap.advance(100u,18)<=1,"Wound timing tolerates the game's unsigned clock wrap");
    {
        BleedLimiter player,npc;
        check(player.admit(0xffffff00u,50) && !player.admit(143,50) && player.admit(144,50),
              "A body's 400 ms drop interval survives clock wrap");
        check(npc.admit(144,50) && !npc.admit(144,50),"Two bodies can drip in one frame, but one body cannot double emit");
        check(!npc.admit(2000,0),"Zero rate suppresses continued flow");
        for(unsigned fps:{25u,30u,60u,144u}) {
            BleedLimiter single,staggered,group,off;
            BulletBleedClock solo{},offset{0,0,.20f},dry{};
            std::array<BulletBleedClock,8> wounds{};
            for(unsigned i=0;i<wounds.size();++i) {
                const auto birth=i*90u;
                wounds[i]={birth,birth,.03f*i};
            }
            GoreBloodClock cuts;
            unsigned total=0,shifted=0,early=0,late=0,combined=0,previous=0;
            for(unsigned frame=0;frame<=20*fps;++frame) {
                const auto now=frame*1000u/fps;
                shifted+=offset.drip(now,18,50,staggered);
                if(solo.drip(now,18,50,single)) {
                    ++total;
                    if(now<6000)++early;
                    if(now>=12000)++late;
                    check(now<18000,"No drop after expiry");
                }
                check(!dry.drip(now,18,0,off),"Zero rate leaves the body dry");
                unsigned due=cuts.advance(1.f/fps,4,4,8,.5f) && group.admit(now,50);
                for(auto& wound:wounds)if(now>=wound.born)due+=wound.drip(now,18,50,group);
                if(due) {
                    check(due==1 && (!combined || now-previous>=400),"Cuts and gunshots share one interval");
                    previous=now;
                    ++combined;
                }
            }
            check(total==9 && shifted==10 && early>late,"Staggered shots taper to nine or ten drops over 18 seconds");
            check(combined>total && combined<=47,"Accumulated wounds are bounded without starving all extra drops");
        }
    }
    if(argc>1) {
        std::ofstream out(argv[1],std::ios::binary);constexpr int w=720,h=360;out<<"P6\n"<<w<<' '<<h<<"\n255\n";
        for(int y=0;y<h;++y)for(int x=0;x<w;++x){const float t=std::array<float,4>{0,2,8,18}[x/180];const auto c=bulletPatchColor(((x%180)/180.f*2-1),(1-y/360.f*4),t,51);unsigned char rgb[3];for(int k=0;k<3;++k)rgb[k]=static_cast<unsigned char>(c[k]*(c[3]/255.f)+190*(1-c[3]/255.f));out.write(reinterpret_cast<char*>(rgb),3);}
    }
    if(argc>2 && patch) {
        std::ofstream out(argv[2]);out<<"{\"seed\":"<<patch->seed<<",\"layers\":[";
        const auto layer=[&](const auto& vertices,const auto& indices,bool detail){
            out<<"{\"detail\":"<<(detail ? "true" : "false")<<",\"vertices\":[";
            for(unsigned i=0;i<vertices.size();++i){if(i)out<<',';const auto& v=vertices[i];out<<"["<<v.x<<','<<v.y<<','<<v.u<<','<<v.v<<','<<v.lift;
                for(auto c:v.tint)out<<','<<static_cast<unsigned>(c);const auto color=detail ? bulletDetailColor(v,8,true) : bulletPatchColor(v.x,v.y,8,patch->seed);for(auto c:color)out<<','<<static_cast<unsigned>(c);out<<']';}
            out<<"],\"indices\":[";for(unsigned i=0;i<indices.size();++i){if(i)out<<',';out<<indices[i];}out<<"]}";
        };
        layer(patch->vertices,patch->indices,false);out<<',';layer(patch->detail,patch->detailIndices,true);out<<"]}";
    }
    std::cout<<"Bullet surface attachment, spreading and bleed timing "<<(ok ? "passed" : "FAILED")<<'\n';return ok ? 0 : 1;
}
