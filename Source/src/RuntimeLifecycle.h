#pragma once
namespace ragdoll {
// Stop callbacks before releasing resources. The drain itself still needs live
// graphics; only after it completes may native RenderWare tear down its plugins.
class RuntimeLifecycle {
    bool accepting_=true, graphicsLive_=true, draining_=false;
public:
    bool accepting() const {return accepting_ && !draining_;}
    bool graphicsLive() const {return graphicsLive_;}
    template<class Drain> void suspend(bool graphicsStop,Drain drain) {
        accepting_=false;
        if(draining_)return;
        draining_=true;
        if(graphicsLive_)drain();
        if(graphicsStop)graphicsLive_=false;
        draining_=false;
    }
    void resumeWorld(){if(!draining_ && graphicsLive_)accepting_=true;}
    void graphicsStarted(){if(!draining_)graphicsLive_=true;}
};
}
