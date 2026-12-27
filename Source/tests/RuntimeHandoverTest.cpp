#include "RuntimeLifecycle.h"
#include "RiderHandover.h"
#include "PrivateSurface.h"
#include <iostream>
#include <limits>
#include <vector>
struct FakeGeometry {int refs=1,frees=0;bool invalid=false;
    void release(){if(refs<=0)invalid=true;else if(--refs==0)++frees;}
    void add(){if(refs<=0)invalid=true;++refs;}
};
struct FakeAtomic {FakeGeometry* geometry;};
struct FakeFrame {};
struct FakeAPI {
    void detach(FakeAtomic*){}
    void destroyAtomic(FakeAtomic* a){a->geometry->release();}
    void destroyFrame(FakeFrame*){}
    void destroyGeometry(FakeGeometry* g){g->release();}
};
int main(){
    using namespace ragdoll;
    bool ok=true;const auto check=[&](bool yes,const char* why){if(!yes){std::cerr<<why<<'\n';ok=false;}};
    // Regression: a wound atomic was the sole reference, and draw re-bound the
    // same pointer using a release-before-add implementation. Keep the owner's
    // creation reference throughout updates, then release it with the atomic.
    FakeGeometry old;old.add();old.release();old.release();old.add();
    check(old.invalid && old.frees==1,"The old borrowed wound reference must reproduce the freed-geometry hazard");
    FakeGeometry g;FakeAtomic a{&g};FakeFrame fr;
    auto* atomic=&a;auto* frame=&fr;auto* geometry=&g;g.add();
    for(unsigned i=0;i<2000;++i){g.release();g.add();}
    check(!g.invalid && g.frees==0 && g.refs==2,"Repeated surface updates must not destroy live geometry");
    releasePrivateSurface(atomic,frame,geometry,FakeAPI{});
    check(!g.invalid && g.refs==0 && g.frees==1 && !atomic && !frame && !geometry,"Atomic and owned geometry must be released exactly once");
    releasePrivateSurface(atomic,frame,geometry,FakeAPI{});
    check(g.frees==1 && !g.invalid,"Repeated teardown must not free a private surface twice");
    RuntimeLifecycle life;std::vector<int> order;int resources=5;
    auto drain=[&]{check(!life.accepting(),"Callbacks must stop before any resource release");
        check(life.graphicsLive(),"Native graphics must remain live throughout the drain");
        life.suspend(false,[&]{check(false,"Nested teardown must not double-release");});
        resources=0;order.push_back(1);};
    life.suspend(false,drain);order.push_back(2);
    check(resources==0 && order==std::vector<int>({1,2}),"Drain must precede native world destruction");
    check(!life.accepting() && life.graphicsLive(),"Restart suspends effects but retains graphics context");
    life.resumeWorld();check(life.accepting(),"Native restart completion re-enables effects");
    resources=2;life.suspend(true,drain);order.push_back(3);
    check(resources==0 && !life.graphicsLive(),"Graphics stop must release resources before plugin teardown");
    life.suspend(true,[&]{check(false,"Closed graphics must never call native release again");});
    life.resumeWorld();check(!life.accepting(),"World callbacks cannot resume into closed graphics");
    life.graphicsStarted();life.resumeWorld();check(life.accepting(),"A new graphics context and world can resume");
    RiderSnapshot f;f.sameIdentity=f.capacity=true;f.health=100;f.nativeFalling=true;f.speedSquared=625;
    check(riderAction(f)==RiderAction::LivingFall,"Native crash survivors must ragdoll without losing health");
    f.health=0;f.nativeDead=true;check(riderAction(f)==RiderAction::Death,"Fatal ejected rider continues as corpse");
    f.inVehicle=f.bike=f.sameSeat=true;check(riderAction(f)==RiderAction::EjectBike,"Lethal seated bike rider needs native seat cleanup first");
    f.scriptProtected=true;check(riderAction(f)==RiderAction::Discard,"Never forcibly detach scripted seated riders");f.scriptProtected=false;
    f.bike=false;check(riderAction(f)==RiderAction::Discard,"Seated car occupants keep native cabin handling");f.bike=true;
    f.sameSeat=false;check(riderAction(f)==RiderAction::Discard,"Recycled or changed vehicle seat must not be detached");f.sameSeat=true;
    f.health=100;f.nativeDead=false;check(riderAction(f)==RiderAction::Discard,"Ordinary riding is never a ragdoll trigger");
    f.inVehicle=false;f.nativeFalling=false;check(riderAction(f)==RiderAction::Discard,"Ordinary exits/jacking must not force a fall");
    f.nativeFalling=true;f.capacity=false;check(riderAction(f)==RiderAction::Wait,"Solver saturation postpones handover");f.capacity=true;
    for(int reason=0;reason<6;++reason){auto bad=f;
        switch(reason){case 0:bad.age=751;break;case 1:bad.sameIdentity=false;break;case 2:bad.player=true;break;
        case 3:bad.blocked=true;break;case 4:bad.health=std::numeric_limits<float>::quiet_NaN();break;
        case 5:bad.speedSquared=std::numeric_limits<float>::infinity();break;}
        check(riderAction(bad)==RiderAction::Discard,"Stale/reused/blocked/player/nonfinite rider must not enter physics");}
    return ok ? 0 : 1;
}
