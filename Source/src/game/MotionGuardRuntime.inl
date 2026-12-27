// v0.74, Vice City. Two logs (v0.58, v0.73) end in the same fault at 005C2D01,
// the water height lookup, called with X and Y that are not numbers. The v0.73
// stack holds one invalid value as X and its negative as Y with a good Z,
// which is what an invalid facing angle turns into. The source is still not
// known: it can be the game, this plugin or another one. So put back the last
// good state, and log which character and which field it was.
#ifndef CLASSIC_GTA3
constexpr std::uintptr_t waterLookupRead = 0x5C2D01, vehiclePoolAddress = 0xA0FDE4;
constexpr std::uintptr_t getVehicleByHandle = 0x4BFFC0;
constexpr std::size_t pedHeading = 0x374, pedHeadingGoal = 0x378; // Plugin-SDK CPed, m_fHeadingCurrent and Goal
struct GuardPool { void* objects; const unsigned char* flags; int size; };
struct GuardMemory { const void* entity=nullptr; int handle=-1; ragdoll::GuardState state{}; };
std::array<GuardMemory,160> guardedPeds{};
std::array<GuardMemory,128> guardedVehicles{};
unsigned guardReports=0;

ragdoll::GuardVec guardRead(const Ped* e,std::size_t offset) {
    ragdoll::GuardVec v; std::memcpy(&v,reinterpret_cast<const std::byte*>(e)+offset,sizeof(v)); return v;
}
void guardWrite(Ped* e,std::size_t offset,const ragdoll::GuardVec& v) {
    std::memcpy(reinterpret_cast<std::byte*>(e)+offset,&v,sizeof(v));
}
template<std::size_t N>
void guardEntities(std::uintptr_t poolAddress,std::uintptr_t lookup,std::array<GuardMemory,N>& memory,bool people,bool remember) {
    const auto* pool=*address<const GuardPool* const>(poolAddress);
    if(!pool || !pool->flags || pool->size<=0 || pool->size>1024) return;
    for(int i=0;i<pool->size && i<static_cast<int>(N);++i) {
        auto& known=memory[i];
        if(pool->flags[i]&0x80u) { known.entity=nullptr; continue; }
        const int handle=(i<<8)|pool->flags[i];
        auto* e=address<Ped* __cdecl(int)>(lookup)(handle);
        if(!e) { known.entity=nullptr; continue; }
        ragdoll::GuardState now;
        now.right=guardRead(e,0x04); now.forward=guardRead(e,0x14); now.up=guardRead(e,0x24);
        now.position=guardRead(e,0x34); now.speed=guardRead(e,moveSpeed);
        now.hasHeading=people;
        if(people) { now.heading=field<float>(e,pedHeading); now.goal=field<float>(e,pedHeadingGoal); }
        const auto faults=ragdoll::guardFaults(now);
        const bool same=known.entity==e && known.handle==handle;
        if(!faults) { if(remember) known={e,handle,now}; continue; }
        const auto bad=now;
        const bool repaired=ragdoll::guardRepair(now,faults,same ? &known.state : nullptr);
        if(repaired) {
            if(faults&(ragdoll::GuardSpeed|ragdoll::GuardPosition)) guardWrite(e,moveSpeed,now.speed);
            if(faults&ragdoll::GuardPosition) guardWrite(e,0x34,now.position);
            if(faults&ragdoll::GuardMatrix) { guardWrite(e,0x04,now.right); guardWrite(e,0x14,now.forward); guardWrite(e,0x24,now.up); }
            if(faults&ragdoll::GuardHeading) {
                std::memcpy(reinterpret_cast<std::byte*>(e)+pedHeading,&now.heading,4);
                std::memcpy(reinterpret_cast<std::byte*>(e)+pedHeadingGoal,&now.goal,4);
            }
        }
        if(guardReports<40) {
            ++guardReports;
            unsigned raw[4]; std::memcpy(raw,&bad.position,8); std::memcpy(raw+2,&bad.heading,4); std::memcpy(raw+3,&bad.goal,4);
            char message[420];
            std::snprintf(message,sizeof(message),
                "Motion guard: %s model %d handle %d had invalid%s%s%s%s%s. State %u objective %u created by %u, raw x %08X y %08X heading %08X goal %08X, last good %.1f %.1f %.1f.\r\n",
                people?"character":"vehicle",field<short>(e,0x5C),handle,
                faults&ragdoll::GuardPosition?" position":"",faults&ragdoll::GuardSpeed?" speed":"",
                faults&ragdoll::GuardMatrix?" orientation":"",faults&ragdoll::GuardHeading?" heading":"",
                repaired?", restored":", nothing to restore from",
                people?field<unsigned>(e,pedState):0u,people?field<unsigned>(e,0x164):0u,people?field<unsigned char>(e,0x160):0u,
                raw[0],raw[1],raw[2],raw[3],known.state.position.x,known.state.position.y,known.state.position.z);
            log(message);
        }
    }
}
void guardMotion(bool remember) {
    if(!runtimeLifecycle.accepting()) return;
    guardEntities(pedPool,getPedByHandle,guardedPeds,true,remember);
    guardEntities(vehiclePoolAddress,getVehicleByHandle,guardedVehicles,false,remember);
}
// The value can turn bad and be used within one game tick, before the next
// scan. Only for this one instruction, only when its table index is outside
// the table: answer "no water here" the way the function itself does for a
// dry tile (AL = 0x80), and repair the character before the tick goes on.
bool recoverWaterLookup(CONTEXT& cpu) {
    constexpr unsigned char expected[16]={0x8A,0x80,0x70,0x4C,0x86,0x00,0x3C,0x80,0x75,0x09,0xDE,0xD9,0x30,0xC0,0x83,0xC4};
    if(cpu.Eip!=waterLookupRead || cpu.Eax<0x10000u || std::memcmp(reinterpret_cast<const void*>(waterLookupRead),expected,sizeof(expected))) return false;
    cpu.Eax=(cpu.Eax&~0xFFu)|0x80u;
    cpu.Eip+=6;
    return true;
}
#endif
