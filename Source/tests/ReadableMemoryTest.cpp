#include "ReadableMemory.h"
#include <cstdio>
#include <cstdlib>
#define CHECK(x) do{if(!(x)){std::printf("failed: %s, line %d\n",#x,__LINE__);return 1;}}while(0)
int main() {
    ragdoll::ReadableMemory memory; unsigned calls=0; bool gone=false;
    // 0x10000-0x14fff can be written, 0x15000-0x15fff only read, nothing after.
    const auto ask=[&](std::uintptr_t at,ragdoll::MemoryRegion& r){++calls;if(gone || at<0x10000 || at>=0x16000)return false;
        const auto page=at&~std::uintptr_t(0xfff);r=at<0x15000 ? ragdoll::MemoryRegion{page,0x15000,true,true} : ragdoll::MemoryRegion{page,0x16000,true,false};return true;};
    CHECK(memory.test(0x10010,64,true,1,ask) && calls==1);
    for(int i=0;i<100;++i)CHECK(memory.test(0x10010+i*8,64,i&1,1,ask));
    CHECK(calls==1);
    CHECK(memory.test(0x14ff0,16,true,1,ask) && !memory.test(0x14ff0,17,true,1,ask));          // to the last byte, not past it
    CHECK(memory.test(0x15004,4,false,1,ask) && !memory.test(0x15004,4,true,1,ask));
    CHECK(!memory.test(0,4,false,1,ask) && !memory.test(0x16000,1,false,1,ask) && !memory.test(0x9000,1,false,1,ask));
    CHECK(!memory.test(0x10010,static_cast<std::size_t>(-1),false,1,ask));                      // no wrap around
    unsigned before=calls;CHECK(!memory.test(0x16000,1,false,1,ask) && calls==before+1);        // a no is never remembered
    gone=true;CHECK(memory.test(0x10010,4,false,1,ask));                                        // within the tick
    CHECK(!memory.test(0x10010,4,false,2,ask));                                                 // the next one asks again
    gone=false;CHECK(memory.test(0x10010,4,false,2,ask));gone=true;memory.forget();CHECK(!memory.test(0x10010,4,false,2,ask));
    gone=false;const auto far_=0x10010+0x1000u*1024u;                                           // same slot, other page
    CHECK(memory.test(0x10010,4,false,3,ask) && !memory.test(far_,4,false,3,ask) && memory.test(0x10010,4,false,3,ask));
    std::puts("readable memory ok");
}
