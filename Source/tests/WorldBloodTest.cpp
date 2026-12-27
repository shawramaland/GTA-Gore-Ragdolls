#include "WorldBlood.h"
#include <iostream>
#include <limits>
#include <cmath>
using namespace ragdoll;
namespace {bool ok=true;void check(bool x,const char* why){if(!x){std::cerr<<"FAIL: "<<why<<'\n';ok=false;}}
std::optional<BloodSurface> wall(const btVector3& from,const btVector3& to) {
    const float dy=to.y()-from.y();if(std::abs(dy)<1e-6f)return {};
    const float t=-from.y()/dy;if(t<0 || t>1)return {};return BloodSurface{from.lerp(to,t),{0,-1,0}};
}
}
int main() {
    check(alphaBloodRasterFormat(0x104) && alphaBloodRasterFormat(0x304) && alphaBloodRasterFormat(0x8504) && !alphaBloodRasterFormat(0x204) && !alphaBloodRasterFormat(0x604),"World blood textures require a real alpha format rather than an opaque RGB rectangle");
    unsigned queries=0;
    const auto probe=[&](const auto& from,const auto& to){++queries;return wall(from,to);};
    const BloodSurface centre{{0,0,1},{0,-1,0}};
    const auto mark=projectBloodMark(centre,.6f,.5f,.2f,probe);
    check(mark && mark->indices.size()==96 && queries==24,"A decal uses 25 bounded surface points and exactly 24 extra probes");
    if(mark)for(auto i:mark->indices){check(i<25,"World mark indices remain in bounds");check(std::abs(mark->points[i].y()+.0025f)<1e-6f,"A wall splatter lies just outside the actual wall plane");}
    if(mark) {
        BloodDrawBatch batch;std::uint16_t base=0;
        for(unsigned m=0;m<BloodDrawBatch::maxMarks;++m){check(batch.append(*mark,base) && base==m*25,"Each batched mark gets its own bounded vertex range");for(unsigned i=0;i<mark->indices.size();++i)check(batch.indices[m*96+i]==base+mark->indices[i],"Batching preserves the exact projected triangles without crossing marks");}
        check(batch.vertexCount==200 && batch.indexCount==768 && !batch.append(*mark,base),"The ninth mark flushes a full batch without overflowing its arrays");
        batch.clear();check(batch.append(*mark,base) && base==0 && batch.vertexCount==25,"A new batch restarts indices at zero");
        auto invalid=*mark;invalid.indices.push_back(25);batch.clear();check(!batch.append(invalid,base) && !batch.vertexCount && !batch.indexCount,"Invalid mesh indices cannot partially mutate a batch");
        auto badIndex=*mark;badIndex.indices[0]=25;check(!batch.append(badIndex,base),"Out-of-range local indices are rejected");
    }
    const auto hole=[&](const btVector3& from,const btVector3& to)->std::optional<BloodSurface> {
        auto hit=wall(from,to);if(hit && hit->point.x()>.12f && hit->point.z()>.6f && hit->point.z()<1.4f)return {};return hit;
    };
    const auto cut=projectBloodMark(centre,.6f,.5f,0,hole);
    check(cut && !cut->indices.empty() && cut->indices.size()<96,"A missing wall region clips surrounding decal cells");
    if(cut)for(auto i:cut->indices)check(!(cut->points[i].x()>.12f && cut->points[i].z()>.6f && cut->points[i].z()<1.4f),"Missing doorway samples are never submitted as blood triangles");
    const auto corner=[&](const btVector3& from,const btVector3& to)->std::optional<BloodSurface>{auto hit=wall(from,to);if(hit && hit->point.x()>.2f)hit->normal={1,0,0};return hit;};
    const auto cornerMark=projectBloodMark(centre,.6f,.5f,0,corner);
    check(cornerMark && cornerMark->indices.size()<96,"Decals do not continue over an incompatible wall normal");
    const auto far=[&](const btVector3& from,const btVector3& to)->std::optional<BloodSurface>{auto hit=wall(from,to);if(hit)hit->point+=btVector3(0,-.2f,0);return hit;};
    check(!projectBloodMark(centre,.6f,.5f,0,far),"A detached plane too far behind/in front cannot receive a floating rectangle");
    check(!projectBloodMark({{0,0,1},{0,0,0}},.6f,.5f,0,probe),"Invalid surface normals are rejected before probing");
    check(sameBloodSurface({{0,0,0},{0,0,1}},{{.1f,0,0},{0,0,1}},.3f),"Nearby drips on the same floor merge into a growing pool");
    check(!sameBloodSurface({{0,0,0},{0,0,1}},{{.1f,0,.15f},{0,0,1}},.3f),"Pools never merge through an upper floor/step");
    check(!sameBloodSurface(centre,{{.1f,0,1},{1,0,0}},.3f),"Pools cannot merge across a corner");
    const float fresh=bloodPoolScale(1,0,.9f),spread=bloodPoolScale(1,15,.9f),heavy=bloodPoolScale(10,15,.9f);
    check(fresh<spread && spread<heavy && heavy<=1,"Blood pools spread with time and accumulated bleeding while staying bounded");
    check(bloodMarkAlpha(1000,1000,180)==1 && bloodMarkAlpha(180000,1000,180)<.1f && bloodMarkAlpha(181000,1000,180)==0,"Surface marks fade and expire instead of accumulating forever");
    check(bloodMarkAlpha(100,0xffffff00u,180)==1,"Unsigned timer wrap cannot erase a fresh pool");
    // v0.62: spatter is turned to face the way the blood flew.
    {
        const auto planar=[](const BloodSurface& surface,const btVector3& direction,float angle){
            const BloodSurfaceProbe flatProbe=[&](const btVector3& from,const btVector3& to)->std::optional<BloodSurface>{
                const auto n=surface.normal;const float a=n.dot(from-surface.point),b=n.dot(to-surface.point);
                if(a*b>0)return {};const float t=a/(a-b);return BloodSurface{from+(to-from)*t,n};};
            const auto mark=projectBloodMark(surface,.5f,.3f,angle,flatProbe);
            if(!mark)return -2.f;
            const auto right=(mark->points[14]-mark->points[10]).normalized();   // +u across the middle row
            auto along=direction-surface.normal*direction.dot(surface.normal);along.normalize();
            return static_cast<float>(right.dot(along));
        };
        bool all=true;
        for(const BloodSurface surface:{BloodSurface{{0,0,0},{0,0,1}},BloodSurface{{2,0,1},{-1,0,0}},BloodSurface{{0,3,1},{0,-1,0}},BloodSurface{{0,0,0},{.3f,0,.95f}}})
            for(const btVector3 direction:{btVector3(1,0,0),btVector3(0,1,0),btVector3(-.6f,.8f,0),btVector3(.5f,-.5f,-.7f),btVector3(0,0,-1)}) {
                const auto angle=bloodSpatterAngle(surface.normal,direction);
                const auto along=direction-surface.normal.normalized()*direction.dot(surface.normal.normalized());
                if(along.length2()<.0004f){all&=!angle.has_value();continue;}
                all&=angle.has_value() && planar(surface,direction,*angle)>.999f;
            }
        check(all,"A spatter's streaks point the way the blood flew, on floors, walls and slopes");
        check(!bloodSpatterAngle({0,0,1},{0,0,-1}),"Blood falling straight onto a floor has no direction to face");
    }
    // v0.63: kinds of blood.
    {
        bool mistFar=true,runSeen=false,splashSeen=false,runOnFloor=false,runOnCeiling=false,lightRun=false,floorMist=false;
        for(std::uint32_t seed=1;seed<4000;seed+=7) {
            mistFar&=chooseHitDecal(true,1.17f,2.4f,0,seed)==BloodDecal::Mist;
            const auto close=chooseHitDecal(true,1.8f,.6f,0,seed);runSeen|=close==BloodDecal::WallRun;splashSeen|=close==BloodDecal::Splash;
            runOnFloor|=chooseHitDecal(false,1.8f,.6f,1,seed)==BloodDecal::WallRun;
            runOnCeiling|=chooseHitDecal(true,1.8f,.6f,-.9f,seed)==BloodDecal::WallRun || chooseHitDecal(true,1.8f,.6f,.5f,seed)==BloodDecal::WallRun;
            lightRun|=chooseHitDecal(true,1.17f,1.5f,0,seed)==BloodDecal::WallRun;
            floorMist|=chooseHitDecal(false,1.17f,.8f,1,seed)==BloodDecal::Mist;
            check(!bloodDecalIsPool(chooseHitDecal(seed&1,1.17f+(seed%3)*.3f,(seed%30)*.1f,0,seed)),"Hits never make pools");
            check(bloodDecalIsPool(choosePoolDecal(seed)),"Bleeding makes a pool kind");
        }
        check(mistFar,"A wall farther than 1.8 m only catches mist");
        check(runSeen && splashSeen,"A heavy hit close to a wall leaves a splash or blood running down");
        check(!runOnFloor && !runOnCeiling && !lightRun,"Runs only on upright walls close to the victim");
        check(floorMist,"Light hits sometimes only mist the floor");
        bool sizes=true;
        for(unsigned k=0;k<BloodDecalCount;++k)for(float amount:{0.f,1.17f,1.8f,99.f,std::numeric_limits<float>::quiet_NaN()}) {
            const auto e=bloodDecalExtent(static_cast<BloodDecal>(k),amount,k*77u);
            sizes&=e.first>=.05f && e.second>=.05f && e.first<=1.4f && e.second<=1.4f;
        }
        check(sizes,"Every decal size fits the projector's limits");
        const auto run=bloodDecalExtent(BloodDecal::WallRun,1.8f,3);check(run.second>run.first,"A wall run is taller than wide");
        const auto drops=bloodDecalExtent(BloodDecal::Drops,1,3),pool=bloodDecalExtent(BloodDecal::PoolRound,1,3);
        check(drops.first<.3f && pool.first>.8f,"Trail drops are small; pools have room to grow");
        // Texture row 0 is the lower edge of a wall mark drawn at angle 0 (the
        // wall run is packed with its runs toward row 0).
        const BloodSurface upright{{0,0,1.2f},{0,-1,0}};
        const auto hang=projectBloodMark(upright,.4f,.5f,0,wall);
        check(hang && hang->points[2].z()<hang->points[22].z()-.5f,"Row 0 of a wall mark is at the bottom, so runs drip down");
    }
    {
        BloodTrails trails;
        using Kind=BloodTrailStep::Kind;
        check(trails.drip(0,{0,0,1},{0,0,0},100).kind==Kind::Pool,"A drip with no wound key pools");
        bool still=true;for(std::uint32_t t=0;t<8000;t+=600)still&=trails.drip(7,{.01f*(t%2),0,.3f},{0,0,0},1000+t).kind==Kind::Pool;
        check(still,"A body lying still pools");
        unsigned drops=0,smears=0,skipped=0,pools=0;bool forward=true;
        for(unsigned i=0;i<12;++i) {          // walking at 1.4 m/s, drip every 0.6 s from the chest
            const float x=1.4f*.6f*i;const auto s=trails.drip(9,{x,2,1.3f},{x,2,0},20000+600*i);
            drops+=s.kind==Kind::Drops;pools+=s.kind==Kind::Pool;if(s.kind==Kind::Drops)forward&=s.direction.x()>.99f;
        }
        check(drops==11 && pools==1 && forward,"Someone walking away bleeding leaves drops along the way, pointing where they went");
        for(unsigned i=0;i<20;++i) {          // body sliding along the ground at 0.7 m/s, drip every 0.3 s
            const float y=.7f*.3f*i;const auto s=trails.drip(11,{5,y,.15f},{5,y,0},40000+300*i);
            smears+=s.kind==Kind::Smear;skipped+=s.kind==Kind::Skip;
        }
        check(smears>=8 && smears<=11 && skipped>=8,"A sliding body leaves a smear every 40 cm or so, not a mark per drip");
        check(trails.drip(9,{30,2,1.3f},{30,2,0},20000+600*11+3000).kind==Kind::Pool,"After a pause of more than 2.5 s it starts over");
        for(std::uint32_t key=100;key<140;++key)trails.drip(key,{0,0,1},{0,0,0},50000);
        check(trails.drip(101,{1,0,1},{1,0,0},50500).kind==Kind::Drops,"Forty bleeding wounds at once are all tracked");
        for(std::uint32_t key=200;key<300;++key)trails.drip(key,{0,0,1},{0,0,0},60000);
        check(trails.drip(299,{1,0,1},{1,0,0},60500).kind==Kind::Drops && trails.drip(150,{1,0,1},{1,0,0},60500).kind==Kind::Pool,"Beyond 48 the oldest wounds are forgotten, never a crash or a wrong trail");
    }
    WorldBloodEvents q;
    check(q.push({{0,0,1},{0,0,-1},100,0,.16f,true}) && q.push({{.03f,0,1},{0,0,-1},110,0,.16f,true}) && q.size()==1,"Adjacent drips coalesce before expensive surface traces");
    q.push({{1,0,1},{0,1,0},110,55,.7f,false});
    auto hit=q.pop(120);check(hit && !hit->drip,"A fresh bullet hit is handled before queued drips");
    const auto drip=q.pop(120);check(drip && drip->drip && std::abs(drip->amount-.32f)<1e-5f,"Coalescing preserves the amount of blood");
    q.clear();q.push({{1,0,1},{0,1,0},100,1,1,false});
    check(bloodEventProbeReserve({{0,0,0},{0,1,0},0,0,1,false},true,true)==52,"A hit reserves all wall-search, wall-grid and floor-grid probes");
    check(!q.popForBudget(110,44,true,true) && q.size()==1,"A partial query budget cannot consume a hit and silently lose its pool");
    check(q.popForBudget(120,52,true,true).has_value() && !q.size(),"A deferred hit completes when its full query allowance is available");
    q.push({{1,0,1},{0,1,0},100,1,1,false});q.push({{2,0,1},{0,0,-1},100,2,.1f,true});
    const auto small=q.popForBudget(120,25,true,true);check(small && small->drip && q.size()==1,"A cheap drip may use remaining work without removing an unaffordable hit");
    check(!q.popForBudget(120,24,true,true) && q.size()==1,"Insufficient work preserves pending events");
    check(q.popForBudget(130,27,true,false).has_value(),"Wall-only hits reserve only the enabled effect");
    q.push({{1,0,1},{0,1,0},100,1,1,false});check(q.popForBudget(130,25,false,true).has_value(),"Pool-only hits retain the original floor projection cost");
    q.clear();for(unsigned i=0;i<64;++i)q.push({{float(i)*2,0,1},{0,0,-1},100,i,.1f,true});
    check(q.size()==64 && !q.push({{500,0,1},{0,0,-1},100,0,.1f,true}),"The pending event pool has a strict 64-entry bound");
    check(q.push({{501,0,1},{0,1,0},110,99,1,false}) && q.size()==64,"A bullet hit can replace an excess drip without increasing memory use");
    auto priority=q.pop(120);check(priority && !priority->drip,"Saturated bleeding cannot starve wall impacts");
    check(!q.pop(1000) && q.size()==0,"Stale deferred events are discarded after a long frame/pause");
    check(!q.push({{std::numeric_limits<float>::quiet_NaN(),0,0},{0,1,0},0,0,1,false}),"Invalid world positions cannot enter the ray queue");
    q.clear();check(q.size()==0,"World reset/F10 can discard all pending events");
    std::cout<<"World blood projection, gaps, pool growth, lifetime and event budgets "<<(ok ? "passed" : "FAILED")<<'\n';return ok ? 0 : 1;
}
