#include "BloodFlow.h"
#include "BallisticWounds.h"
#include <cmath>
#include <iostream>
#include <limits>
#include <set>
#include <vector>

using namespace ragdoll;
int main() {
    bool ok=true;
    auto check=[&](bool condition,const char* what) {
        if(!condition){ok=false;std::cerr<<"FAIL "<<what<<'\n';}
    };
    {
        WorldBloodEvents queue;
        WorldBloodEvent shot{{0,0,.23f},{1,0,0},100,17,1.f,false};
        check(shot.needsBurst(100) && !shot.needsBurst(181),"Late decals cannot replay an old hit");
        queue.push(shot);
        check(!queue.markBurst(18,105) && queue.markBurst(17,105) && !queue.markBurst(17,106),"Claim a matching impact only once");
        check(!queue.pop(112)->needsBurst(112),"The immediate burst covers the later floor projection");
        queue.push(shot);shot.burstShown=true;queue.push(shot);
        const auto merged=queue.pop(110);
        check(merged && !merged->needsBurst(110) && !queue.size(),"Merging hit callbacks cannot replay a burst");
        WorldBloodEvent drip{{0,0,.12f},{0,0,-1},120,11,.16f,true,17};
        check(!drip.airborne(.12f) && drip.airborne(.8f) && !drip.needsBurst(120),"Ground feed bypasses particles");
        drip.resting=true;
        check(!drip.airborne(1.f),"Retained bodies cannot puff even on a missed floor");
        queue.push(drip);drip.owner=18;queue.push(drip);
        check(queue.size()==2,"Different bodies keep their own clearance decisions");
        BloodTrails trails;
        check(trails.drip(9,{0,0,1},{0,0,0},10).fresh && !trails.drip(9,{0,0,1},{0,0,0},910).fresh &&
              trails.drip(9,{0,0,1},{0,0,0},5500).fresh,"First and resumed airborne drops start as flecks");
        for(unsigned seed=0;seed<120;++seed) {
            WetFront edge; BloodFeed body{.16f,.16f};
            unsigned t=0xffffff00u;
            for(unsigned j=1;j<=90;++j) {
                const auto v=body.volume(500);
                edge.deposit(body,0,0,.93f,.16f,t+500u,t,seed*0x9e3779b9u);
                t+=500;
                check(std::abs(body.volume(0)-v)<.0001f,"Deposits cannot make the main pool jump");
                check(std::abs(body.target+edge.feed.target-std::min(12.f,.16f*(j+1)))<.0001f,"Both fronts share one finite volume");
                if(j<3)check(!edge.active(),"One small deposit cannot stamp a secondary shape");
            }
            check(edge.active() && edge.x>0 && std::abs(edge.y)<.08f,"The secondary front follows the downhill direction");
            for(unsigned k=0;k<25;++k) {
                auto uv=edge.vertex(BloodFilm{},k,.88f,.67f);
                check(std::isfinite(uv.u+uv.v),"Secondary film stays on the projected mesh");
            }
        }
        WetFront edge;BloodFeed body{.16f,.16f};
        edge.deposit(body,.23f,-.12f,1.f,.16f,1000,800,0);
        check(edge.active() && edge.x==.23f && edge.y==-.12f,"A neighbouring wound anchors the second front");
        edge.deposit(body,-.04f,.17f,1.f,.16f,1400,1000,0);
        check(edge.x==.23f && edge.y==-.12f && edge.born==1000,"Later wetting cannot drag the original stain");
    }
    BloodFeed feed{.16f,.16f};
    feed.add(1.f,400);
    check(feed.volume(0)==.16f && feed.volume(600)>.16f && feed.volume(600)<feed.target,"merge advances smoothly");
    const float middle=feed.volume(600);
    feed.add(2.f,600);
    check(std::abs(feed.volume(0)-middle)<1e-5f,"interrupted merge starts at previous volume");
    feed.add(99.f,1800);
    check(feed.volume(1700)==12 && feed.target==12,"bounded volume");
    auto frame=[&](BloodDecal d,unsigned age,bool liquid=true,bool mirror=false) {
        return bloodFilm(d,feed,.9f,.9f,1719341,mirror,age,age,1,75,liquid);
    };
    const auto young=frame(BloodDecal::PoolFlowing,200),old=frame(BloodDecal::PoolFlowing,120000);
    check(old.right<young.right && old.left>old.right && old.above!=old.below,"asymmetric downhill growth");
    check((young.argb&0xffffff)>(old.argb&0xffffff) && (old.argb>>24)>150,"dry colour persists until fade");
    check(std::abs(young.vertex(12).u-.5f)<1e-6f && old.vertex(12).v==.5f,"feed stays anchored");
    check(std::abs(poolHeading({0,0,1},2.f)-2.f)<1e-6f,"flat ground has no preferred heading");
    const btVector3 n=btVector3(.23f,0,1).normalized();
    const auto downhill=bloodSpatterAngle(n,{0,0,-1});
    check(downhill && std::abs(poolHeading(n,2.f)-*downhill)<.14f,"positive U runs downhill");
    const auto start=frame(BloodDecal::WallRun,0),late=frame(BloodDecal::WallRun,9500);
    check(start.vertex(12).v==late.vertex(12).v && start.vertex(17).v==late.vertex(17).v,"wall impact and top spray stay fixed");
    check(start.vertex(7).v<0 && late.vertex(7).v>0 && late.vertex(2).v<0,"wall streak grows downward");
    check(frame(BloodDecal::WallRun,9500,true,true).vertex(7).v==late.vertex(7).v,"mirror preserves gravity");
    check(frame(BloodDecal::WallRun,9500,false).vertex(7).v==.25f,"classic wall mapping");
    auto invalid=bloodFilm(BloodDecal::PoolRound,feed,0,1,0,false,0,0,1,75,true);
    check(!invalid.argb,"invalid dimensions rejected");
    std::set<BloodDecal> pools,legacy;
    for(unsigned i=1;i<1001;++i) {
        pools.insert(choosePoolDecal(i));legacy.insert(choosePoolDecal(i,false));
        for(auto d:{BloodDecal::WallRun,BloodDecal::SpatterWide,BloodDecal::PoolChannel}) {
            const auto film=bloodFilm(d,feed,.82f,1,i*0x9e3779b9u,false,i*33,i*33,.9f,80,true);
            for(int a=0;a<25;++a){
                auto uv=film.vertex(a);
                check(std::isfinite(uv.u+uv.v),"finite coordinates");
                if(a<20 && a%5!=4) {
                    auto x=film.vertex(a+1),y=film.vertex(a+5);
                    float det=(x.u-uv.u)*(y.v-uv.v)-(x.v-uv.v)*(y.u-uv.u);
                    check((film.mirrorU!=film.mirrorV?-det:det)>0,"no folded material triangles");
                }
            }
        }
    }
    check(pools.size()==6 && legacy.size()==3,"all six styles plus legacy mode");
    constexpr unsigned size=BloodDecalSize*BloodDecalSize*4;
    std::vector<unsigned char> pixels(size);
    for(auto d:legacy)check(decodeBloodDecal(d,pixels.data(),BloodDecalSize*4,false),"classic palette decodes");
    check(decodeBloodDecal(BloodDecal::PoolFlowing,pixels.data(),BloodDecalSize*4,true),"Liquid pool decodes");
    const auto raw=pixels;
    gradeWetPool(pixels.data(),BloodDecalSize*4);
    bool preserved=true;
    for(unsigned i=0;i<pixels.size();i+=4)preserved&=pixels[i+3]==raw[i+3] && pixels[i]<=raw[i];
    check(preserved && raw!=pixels,"Pool highlights soften without expanding the silhouette");
    auto shape=bulletStainShape(.32f,0,114);
    check(bulletStainColor(shape,4,true)[0]>bulletStainColor(shape,4,false)[0],"wet wound colour");
    check(bulletStainColor(shape,145,true)[0]<bulletStainColor(shape,4,true)[0],"dry wound darkens");
    return ok?0:1;
}
