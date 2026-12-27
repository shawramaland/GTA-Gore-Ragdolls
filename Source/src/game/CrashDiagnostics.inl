// Observe first-chance faults during plugin work; never swallow exceptions or
// replace the game's/crash reporter's handlers. One exception since v0.74:
// recoverWaterLookup in MotionGuardRuntime.inl. No model memory is read here.
struct NativeTraceContext {const char* phase=nullptr;void* entity=nullptr;int handle=-1;bool player=false;};
thread_local NativeTraceContext nativeTrace;
struct NativeGraphicsTrace {void* geometry=nullptr;void* clump=nullptr;const char* role=nullptr;};
thread_local NativeGraphicsTrace nativeGraphicsTrace;
struct NativePhase {
    NativeTraceContext previous;
    NativePhase(const char* phase,void* entity=nullptr,int handle=-1,bool player=false):previous(nativeTrace){nativeTrace={phase,entity,handle,player};}
    ~NativePhase(){nativeTrace=previous;}
    void set(const char* phase){nativeTrace.phase=phase;}
};
void* exceptionObserver=nullptr;
#ifndef CLASSIC_GTA3
bool recoverWaterLookup(CONTEXT& cpu);
void guardMotion(bool remember);
#endif
LONG CALLBACK observeNativeException(EXCEPTION_POINTERS* fault) {
    if(!fault || !fault->ExceptionRecord || !fault->ContextRecord)return EXCEPTION_CONTINUE_SEARCH;
    const auto code=fault->ExceptionRecord->ExceptionCode;
    if(code!=EXCEPTION_ACCESS_VIOLATION && code!=EXCEPTION_ILLEGAL_INSTRUCTION && code!=EXCEPTION_INT_DIVIDE_BY_ZERO)return EXCEPTION_CONTINUE_SEARCH;
    static thread_local bool reporting=false;
#ifndef CLASSIC_GTA3
    if(code==EXCEPTION_ACCESS_VIOLATION && !reporting && recoverWaterLookup(*fault->ContextRecord)) {
        reporting=true;
        static unsigned saves=0;
        if(++saves<=20)log("Motion guard: water lookup with invalid coordinates stopped a crash.\r\n");
        guardMotion(false);
        reporting=false;
        return EXCEPTION_CONTINUE_EXECUTION;
    }
#endif
    static thread_local DWORD lastAt=0,lastInstruction=0;
    const auto instruction=fault->ContextRecord->Eip,now=GetTickCount();
    if(reporting || (instruction==lastInstruction && now-lastAt<1000u))return EXCEPTION_CONTINUE_SEARCH;
    reporting=true;lastAt=now;lastInstruction=instruction;
    MEMORY_BASIC_INFORMATION region{};VirtualQuery(reinterpret_cast<void*>(instruction),&region,sizeof(region));
    const auto base=reinterpret_cast<std::uintptr_t>(region.AllocationBase);
    const auto operation=fault->ExceptionRecord->NumberParameters>=2 ? fault->ExceptionRecord->ExceptionInformation[0] : 0xFFu;
    const auto accessed=fault->ExceptionRecord->NumberParameters>=2 ? fault->ExceptionRecord->ExceptionInformation[1] : 0u;
    char message[520];std::snprintf(message,sizeof(message),
        "Observed exception 0x%08lX at EIP 0x%08lX (module 0x%08lX +0x%lX), phase %s, actor %p handle %d player %d; access %lu address 0x%08lX.\r\n",
        static_cast<unsigned long>(code),static_cast<unsigned long>(instruction),static_cast<unsigned long>(base),static_cast<unsigned long>(instruction-base),
        nativeTrace.phase ? nativeTrace.phase : "outside ragdoll hook",nativeTrace.entity,nativeTrace.handle,nativeTrace.player ? 1 : 0,static_cast<unsigned long>(operation),static_cast<unsigned long>(accessed));
    log(message);
    char faultPath[MAX_PATH]{};
    if(base && GetModuleFileNameA(reinterpret_cast<HMODULE>(base),faultPath,MAX_PATH-1)) {
        log("Faulting instruction module: ");log(faultPath);log("\r\n");
    }
    std::snprintf(message,sizeof(message),"Exception lifecycle: callbacks %d graphics %d teardown boundary %s.\r\n",runtimeLifecycle.accepting(),runtimeLifecycle.graphicsLive(),nativeTeardownBoundary);log(message);
    if(nativeGraphicsTrace.geometry || nativeGraphicsTrace.clump) {
        std::snprintf(message,sizeof(message),"Graphics release at exception: geometry %p clump %p; owner candidate %s.\r\n",
            nativeGraphicsTrace.geometry,nativeGraphicsTrace.clump,nativeGraphicsTrace.role ? nativeGraphicsTrace.role : "native/untracked");log(message);
    }
    const auto& cpu=*fault->ContextRecord;
    std::snprintf(message,sizeof(message),"Exception registers: EAX %08lX EBX %08lX ECX %08lX EDX %08lX ESI %08lX EDI %08lX EBP %08lX ESP %08lX.\r\n",
        static_cast<unsigned long>(cpu.Eax),static_cast<unsigned long>(cpu.Ebx),static_cast<unsigned long>(cpu.Ecx),static_cast<unsigned long>(cpu.Edx),
        static_cast<unsigned long>(cpu.Esi),static_cast<unsigned long>(cpu.Edi),static_cast<unsigned long>(cpu.Ebp),static_cast<unsigned long>(cpu.Esp));log(message);
    const auto* codeBytes=reinterpret_cast<const unsigned char*>(instruction);
    if(accessibleNow(codeBytes,16)) {
        char bytes[70]{};for(unsigned i=0;i<16;++i)std::snprintf(bytes+i*3,sizeof(bytes)-i*3,"%02X ",codeBytes[i]);
        log("Exception instruction bytes: ");log(bytes);log("\r\n");
    }
    const auto* stack=reinterpret_cast<const std::uint32_t*>(cpu.Esp);
    if(accessibleNow(stack,32u*sizeof(std::uint32_t))) {
        for(unsigned row=0;row<4;++row) {
            std::snprintf(message,sizeof(message),"Exception raw stack +%u: %08lX %08lX %08lX %08lX.\r\n",row*16u,
                static_cast<unsigned long>(stack[row*4]),static_cast<unsigned long>(stack[row*4+1]),
                static_cast<unsigned long>(stack[row*4+2]),static_cast<unsigned long>(stack[row*4+3]));log(message);
        }
        unsigned emitted=0;
        for(unsigned i=0;i<32 && emitted<8;++i) {
            MEMORY_BASIC_INFORMATION candidate{};const auto value=stack[i];
            if(!VirtualQuery(reinterpret_cast<const void*>(value),&candidate,sizeof(candidate)) || candidate.State!=MEM_COMMIT ||
               (candidate.Protect&(PAGE_GUARD|PAGE_NOACCESS)) || !(candidate.Protect&(PAGE_EXECUTE|PAGE_EXECUTE_READ|PAGE_EXECUTE_READWRITE|PAGE_EXECUTE_WRITECOPY)))continue;
            const auto module=reinterpret_cast<std::uintptr_t>(candidate.AllocationBase);
            std::snprintf(message,sizeof(message),"Exception stack code candidate +%u: %08lX (module %08lX +%lX).\r\n",i*4,
                static_cast<unsigned long>(value),static_cast<unsigned long>(module),static_cast<unsigned long>(value-module));log(message);
            char modulePath[MAX_PATH]{};if(GetModuleFileNameA(reinterpret_cast<HMODULE>(module),modulePath,MAX_PATH)){log("Exception candidate module: ");log(modulePath);log("\r\n");}
            ++emitted;
        }
    }
    reporting=false;return EXCEPTION_CONTINUE_SEARCH;
}
void installExceptionObserver(){exceptionObserver=AddVectoredExceptionHandler(0,observeNativeException);if(exceptionObserver)log("Exception diagnostics ready; existing handlers preserved.\r\n");}
