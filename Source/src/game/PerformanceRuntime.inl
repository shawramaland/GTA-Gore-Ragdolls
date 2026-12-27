ragdoll::FrameWork frameWork;
ragdoll::AdaptiveBudget workBudget;
double updateMs=0, bloodDrawMs=0, budgetPeak=0;
unsigned backgroundSteps=0, reducedFrames=0;
enum class PerfArea : unsigned {Update,Collision,Gore,Wound,Physics,Blood,BloodUpdate,Count};
std::array<double,static_cast<unsigned>(PerfArea::Count)> performancePeaks{};
double performanceSecondsPerTick() {
    static const double value=[] {LARGE_INTEGER frequency{};return QueryPerformanceFrequency(&frequency) && frequency.QuadPart>0 ? 1.0/frequency.QuadPart : 0.0;}();
    return value;
}
struct PerformanceScope {
    PerfArea area;LARGE_INTEGER began{};
    explicit PerformanceScope(PerfArea category):area(category){QueryPerformanceCounter(&began);}
    ~PerformanceScope(){
        LARGE_INTEGER ended{}; QueryPerformanceCounter(&ended);
        const double ms=(ended.QuadPart-began.QuadPart)*performanceSecondsPerTick()*1000.0;
        auto& peak=performancePeaks[static_cast<unsigned>(area)]; peak=std::max(peak,ms);
        if(area==PerfArea::Update)updateMs=ms;
        if(area==PerfArea::Blood)bloodDrawMs+=ms;
    }
};
// v0.61: costs that happen many times a frame (once per drawn ped), summed
// over the frame; the largest frame of each 5 s window is reported. The
// update-side scopes above miss these: wound and pose drawing run in the
// game's ped render, after the update.
enum class FrameCost : unsigned {WoundDraw,PoseDraw,Count};
std::array<double,static_cast<unsigned>(FrameCost::Count)> frameCostNow{},frameCostPeak{};
unsigned framePedsDrawn=0,framePedsPeak=0;
extern unsigned woundLayersDrawn;
extern bool woundDrawBusy;
unsigned woundLayersPeak=0;
struct FrameCostScope {
    FrameCost area;LARGE_INTEGER began{};
    explicit FrameCostScope(FrameCost category):area(category){QueryPerformanceCounter(&began);}
    ~FrameCostScope(){LARGE_INTEGER ended{};QueryPerformanceCounter(&ended);frameCostNow[static_cast<unsigned>(area)]+=(ended.QuadPart-began.QuadPart)*performanceSecondsPerTick()*1000.0;}
};
// v0.78: what the player feels. The time from one frame to the next, and the
// part of it spent in this plugin, both on average and at worst.
struct FrameClock {
    LARGE_INTEGER last{};double sum=0,worst=0,mine=0,minePeak=0,blood=0,wounds=0,bodies=0;unsigned frames=0,slow=0;
    void tick(double cost,double bloodMs,double woundMs,double bodyMs) {
        LARGE_INTEGER now{};QueryPerformanceCounter(&now);
        const double ms=last.QuadPart ? (now.QuadPart-last.QuadPart)*performanceSecondsPerTick()*1000.0 : 0;last=now;
        if(ms<=0 || ms>1000)return;           // a menu or a loading screen
        ++frames;sum+=ms;worst=std::max(worst,ms);slow+=ms>40;mine+=cost;minePeak=std::max(minePeak,cost);blood+=bloodMs;wounds+=woundMs;bodies+=bodyMs;
    }
} frameClock;
// Called once per update: the previous frame's draws are complete.
void closeFrameCosts() {
    // A custom pose draw includes its wounds. Use the larger counter to
    // avoid charging them twice. Both may include native RenderWare work.
    const double ms=updateMs+bloodDrawMs+std::max(frameCostNow[0],frameCostNow[1]);
    workBudget.sample(ms);
    budgetPeak=std::max(budgetPeak,ms);
    reducedFrames+=workBudget.reduced();
    frameClock.tick(ms,bloodDrawMs,frameCostNow[0],frameCostNow[1]);
    updateMs=bloodDrawMs=0;
    // Close to the budget with wounds alone: keep the fine work for the near ones.
    const double wounds=frameCostNow[static_cast<unsigned>(FrameCost::WoundDraw)];
    woundDrawBusy=wounds>(woundDrawBusy ? 1.6 : 2.6);
    for(unsigned i=0;i<frameCostNow.size();++i){frameCostPeak[i]=std::max(frameCostPeak[i],frameCostNow[i]);frameCostNow[i]=0;}
    framePedsPeak=std::max(framePedsPeak,framePedsDrawn);framePedsDrawn=0;
    woundLayersPeak=std::max(woundLayersPeak,woundLayersDrawn);woundLayersDrawn=0;
}
unsigned activeRecordCount();
unsigned simulatedRecordCount();
void reportPerformance(std::uint32_t now) {
    static std::uint32_t reportedAt=now;
    if(now-reportedAt<5000u)return;reportedAt=now;
    if(reducedFrames || backgroundSteps) {
        char message[220];
        std::snprintf(message,sizeof(message),
            "Adaptive budget: %u ms target, %.2f ms peak, %u reduced frames, %u background body updates in 5s.\r\n",
            workBudget.targetMs,budgetPeak,reducedFrames,backgroundSteps);
        log(message);
    }
    budgetPeak=0; reducedFrames=backgroundSteps=0;
    // Busy windows, and a quiet one now and then to compare with.
    static unsigned quiet=0;
    const unsigned asked=readableMemory.takeAsked();
    if(auto& f=frameClock;f.frames && (f.minePeak>=2.0 || activeRecordCount() || ++quiet%6==1)) {
        char message[330];std::snprintf(message,sizeof(message),
            "Frame time 5s: %.1f ms on average (%.0f FPS), slowest %.1f ms, %u of %u frames over 40 ms. This plugin: %.2f ms on average, %.2f ms at most (ground blood %.2f, wounds %.2f, bodies with the game's own drawing %.2f); %u ragdoll records, %.0f memory questions a frame.\r\n",
            f.sum/f.frames,1000.0*f.frames/std::max(1.0,f.sum),f.worst,f.slow,f.frames,f.mine/f.frames,f.minePeak,f.blood/f.frames,f.wounds/f.frames,f.bodies/f.frames,activeRecordCount(),double(asked)/f.frames);log(message);
    }
    {const auto last=frameClock.last;frameClock={};frameClock.last=last;}
    if(*std::max_element(performancePeaks.begin(),performancePeaks.end())>=8.0 ||
       *std::max_element(frameCostPeak.begin(),frameCostPeak.end())>=4.0) {
        char message[360];std::snprintf(message,sizeof(message),
            "Performance peaks over 5s: mod update %.2f ms, static collision %.2f ms, gore build %.2f ms, wound build %.2f ms, one body step %.2f ms, world blood draw %.2f ms, blood surface update %.2f ms; builds/refreshes spread across frames.\r\n",
            performancePeaks[0],performancePeaks[1],performancePeaks[2],performancePeaks[3],performancePeaks[4],performancePeaks[5],performancePeaks[6]);log(message);
    }
    if(*std::max_element(frameCostPeak.begin(),frameCostPeak.end())>=4.0 || framePedsPeak>=12u) {
        char message[320];std::snprintf(message,sizeof(message),
            "Draw cost peaks over 5s: bullet wounds %.2f ms per frame (%u layers); ragdoll bodies %.2f ms per frame (%u drawn; includes the game's own drawing of them, their gore and their wounds); %u ragdoll records, %u simulated.\r\n",
            frameCostPeak[0],woundLayersPeak,frameCostPeak[1],framePedsPeak,activeRecordCount(),simulatedRecordCount());log(message);
    }
    frameCostPeak.fill(0);framePedsPeak=0;woundLayersPeak=0;
    performancePeaks.fill(0);
}
