#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
// Answers "may this address be read?" from memory. Asking Windows costs about
// 5 microseconds in a 32-bit game, and drawing one body asks dozens of times.
// An answer holds for one clock tick (at most 16 ms) or until forget().
namespace ragdoll {
struct MemoryRegion {std::uintptr_t begin=0,end=0;bool read=false,write=false;};
class ReadableMemory {
public:
    // ask(address, region) fills the region from the page of the address on.
    template<class Ask>
    bool test(std::uintptr_t at,std::size_t bytes,bool write,std::uint32_t tick,Ask&& ask) {
        if(!at)return false;
        auto& slot=slots_[(at>>12)&(size-1)];
        if(slot.page!=(at>>12) || slot.tick!=tick || slot.epoch!=epoch_ || !slot.region.read) {
            slot.page=at>>12;slot.tick=tick;slot.epoch=epoch_;slot.region={};++asked_;
            if(!ask(at,slot.region))slot.region={};
        }
        const auto& r=slot.region;
        return (write ? r.write : r.read) && at>=r.begin && at<=r.end && bytes<=r.end-at;
    }
    void forget(){++epoch_;}
    unsigned takeAsked(){const auto n=asked_;asked_=0;return n;}
private:
    static constexpr std::size_t size=1024;
    struct Slot {std::uintptr_t page=0;std::uint32_t tick=0,epoch=0;MemoryRegion region;};
    std::array<Slot,size> slots_{};
    std::uint32_t epoch_=1;
    unsigned asked_=0;
};
}
