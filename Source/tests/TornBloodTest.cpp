// v0.85: what a torn-off piece does with its blood, flown at several frame rates.
#include "TornBlood.h"
#include "LiquidBlood.h"
#include "WorldBlood.h"
#include <cstdio>
#include <cstdlib>
#include <set>
using namespace ragdoll;
static void check(bool ok,const char* what){if(!ok){std::printf("FAILED: %s\n",what);std::exit(1);}}
struct Count {unsigned trail=0,land=0,seep=0;float landAt=0,force=0,lastSeep=0;};
static Count fly(int fps,btVector3 speed,float height,bool bounce=true) {
    TornEnd end;Count c;btVector3 p(0,0,height),v=speed;double ms=5000;
    for(int i=0;i<12*fps;++i) {
        const float dt=1.f/fps;
        v+=btVector3(0,0,-9.81f*dt);p+=v*dt;
        if(p.z()<.05f){p.setZ(.05f);v=btVector3(v.x()*.6f,v.y()*.6f,bounce && v.z()<-2.f ? -v.z()*.3f : 0.f);if(v.length()<.2f)v={0,0,0};}
        ms+=1000.0/fps;
        const auto s=end.advance(p,static_cast<std::uint32_t>(ms));const float t=float(i)/fps;
        c.trail+=s.trail;c.seep+=s.seep;if(s.seep)c.lastSeep=t;
        if(s.land){if(!c.land){c.landAt=t;c.force=s.force;}++c.land;check(s.velocity.z()<0,"A landing reports the fall, not the bounce");}
    }
    return c;
}
int main() {
    for(const int fps:{25,30,60,144}) {
        const auto c=fly(fps,{6,2,5},1.2f);
        std::printf("%3d FPS: %u drops behind it, %u landings (first at %.2f s, force %.2f), %u drips at rest until %.1f s\n",fps,c.trail,c.land,c.landAt,c.force,c.seep,c.lastSeep);
        check(c.trail>=14 && c.trail<=60,"A flying piece leaves a line of drops");
        check(c.land>=1 && c.land<=3,"It splats when it comes down, and not for ever");
        check(c.landAt>1.0f && c.landAt<1.5f,"The splat comes at the landing");
        check(c.seep>=10 && c.seep<=22,"Then it bleeds where it lies");
        check(c.lastSeep<11.f,"And runs dry");
    }
    // A limb that drops straight down from a standing body still marks the floor once.
    const auto d=fly(60,{0,0,0},1.f,false);check(d.land==1,"A dropped arm marks the floor");
    // Nothing that lies still from the start leaves drops in the air.
    {TornEnd e;unsigned n=0,s=0;for(int i=0;i<600;++i){const auto r=e.advance({1,1,1},1000u+i*16u);n+=r.trail+r.land;s+=r.seep;}check(!n && s>5,"A still piece only drips");}
    // Jumps and pauses are not movement.
    {TornEnd e;e.advance({0,0,1},1000);check(!e.advance({90,0,1},1016).trail && !e.advance({90,0,1},9000).land,"A jump of the record is not a flight");
     e.advance({NAN,0,0},9016);check(std::isfinite(e.last.length2()),"Bad numbers stay out");}
    // Every piece has a pool of its own, and none of them is a body.
    std::set<int> owners;
    for(int body:{0,1,256,35839,0xffffff})for(const auto root:severRoots){const int o=pieceOwner(body,root);check(o>=0 && pieceOwned(o) && !pieceOwned(body),"Pieces are told from bodies");check(pieceShare(o)<.5f && pieceShare(o)>.2f,"A piece holds less than a body");owners.insert(o);}
    check(owners.size()==25 && pieceOwner(-1,Head)==-1 && pieceShare(35839)==1.f,"One account for each piece");
    // The drops themselves: shed ones fall, mark their landing and are capped.
    LiquidDrops drops;drops.shed({0,0,1.5f},{5,0,1},0,1.5f,7);unsigned landed=0;btVector3 where(0,0,0);
    for(int i=0;i<120;++i){drops.advance(1/60.f);for(unsigned k=0;k<drops.landings();++k){++landed;where=drops.landing(k).point;}drops.clearLandings();}
    check(landed==1 && where.x()>1.5f && where.x()<4.5f && !drops.active(),"A shed drop follows the piece and lands once");
    for(unsigned i=0;i<1000;++i)drops.shed({0,0,1},{1,0,0},0,1,i);check(drops.active()==LiquidDrops::capacity,"Capped");
    drops.clear();drops.shed({NAN,0,1},{1,0,0},0,1,1);check(!drops.active(),"Bad numbers stay out of the air");
    std::puts("Torn blood passed");
}
