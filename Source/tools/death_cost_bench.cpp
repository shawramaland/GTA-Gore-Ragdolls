#include "StandingPose.h"
#include "Ragdoll.h"
#include <LinearMath/btAlignedAllocator.h>
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <vector>
using namespace ragdoll;
std::size_t allocatedBytes=0,allocationCalls=0;
void* countedAllocate(std::size_t bytes){allocatedBytes+=bytes;++allocationCalls;return std::malloc(bytes);}
void countedFree(void* ptr){std::free(ptr);}
using ragdoll::fixture::standing;
int main() {
    btAlignedAllocSetCustom(countedAllocate,countedFree);
    const auto pose=standing();std::vector<double> milliseconds;
    std::size_t bytes=0,calls=0;
    for(int i=0;i<100;++i) {
        allocatedBytes=allocationCalls=0;
        const auto start=std::chrono::steady_clock::now();
        {Ragdoll body(pose,{0,0,1},{0,0,0},{});if(!std::isfinite(body.bonePose()[Hips].getOrigin().length2()))return 1;}
        const auto elapsed=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
        if(i>=10){milliseconds.push_back(elapsed);bytes+=allocatedBytes;calls+=allocationCalls;}
    }
    std::sort(milliseconds.begin(),milliseconds.end());
    std::cout<<"Ragdoll construct+destroy, 90 measured / 10 warmup: median "<<milliseconds[milliseconds.size()/2]<<" ms, p95 "<<milliseconds[milliseconds.size()*95/100]<<" ms; Bullet aligned allocation requests/body "<<bytes/milliseconds.size()<<" bytes in "<<calls/milliseconds.size()<<" calls. Host-only benchmark, excludes the game and native graphics/collision.\n";
    btAlignedAllocSetCustom(nullptr,nullptr);
}
