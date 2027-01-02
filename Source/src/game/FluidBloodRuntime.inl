// v0.75, v0.76. Blood on the ground as a liquid (FluidBlood). This file only connects
// it to the game: the game's own collision measures the ground, the scene pass
// draws the mesh, and the pools the game itself would stamp become liquid too.
ragdoll::FluidBlood fluidBlood;
ragdoll::FleckField bloodFlecks;
std::array<ragdoll::WallRun,96> wallRuns;
unsigned nextWallRun=0;
std::uint32_t fluidEpoch=0;
struct FluidStats {unsigned pours=0,drops=0,smears=0,walls=0,stock=0,sprays=0,bodies=0,elsewhere=0,prints=0,steppedIn=0;} fluidStats;
// v0.76: one body, one pool. Every wound, and the pool the game itself lets
// grow under a corpse, feeds the same spot.
struct BodyLoss {int owner=-1;float poured=0;std::uint32_t time=0,seen=0;bool pooled=false,wounded=false;btVector3 pool{0,0,0};};
std::array<BodyLoss,192> bodyLoss;      // v0.85: torn-off pieces have one each
std::array<ragdoll::ShoePrint,420> shoePrints;
unsigned nextShoePrint=0;

btVector3 playerPoint() {
    auto* player=address<Ped* __cdecl()>(getPlayer)();
    return player && accessible(player,0x40) ? toVector(field<Vec3>(player,0x34)) : btVector3(0,0,0);
}
btVector3 cameraPoint() {
#ifdef CLASSIC_GTA3
    constexpr std::uintptr_t cameraPosition=0x6FACF8+0x770;
#else
    constexpr std::uintptr_t cameraPosition=0x7E4688+0x7D8;
#endif
    const auto body=playerPoint();
    btVector3 eye=accessible(address<const void>(cameraPosition),sizeof(Vec3)) ? toVector(*address<const Vec3>(cameraPosition)) : body;
    if(!std::isfinite(eye.length2()) || (eye-body).length2()>60.f*60.f)eye=body+btVector3(0,0,1.f);
    return eye;
}
float fluidSeconds(std::uint32_t now){if(!fluidEpoch)fluidEpoch=now ? now : 1u;return (now-fluidEpoch)*.001f;}
bool fluidWanted(){return goreSettings.fluidBlood && goreSettings.liquidBlood && goreSettings.enabled && goreSettings.blood && goreSettings.growingPools;}
bool fluidReady(){return fluidWanted() && fragmentRendererActive;}

// The pictures are painted while the plugin loads. Doing it at the first drop of
// blood cost one frame of about 50 ms (v0.76 logs).
// The reflection never showed in the games: RenderWare gives a picture without
// transparent pixels a format this plugin turns down. The player likes the
// blood as it is, so the layer stays out and costs nothing.
constexpr bool fluidReflections=false;
struct FluidPictures {std::vector<unsigned char> grain,sheen,shoe;} fluidPictures;
void paintFluidPictures() {
    fluidPictures.grain.resize(128*128*4);ragdoll::fillGrain(fluidPictures.grain.data(),128,128*4);
    if(fluidReflections){fluidPictures.sheen.resize(128*128*4);ragdoll::fillSheen(fluidPictures.sheen.data(),128,128*4);}
    fluidPictures.shoe.resize(256*256*4);ragdoll::fillShoe(fluidPictures.shoe.data(),256,256*4);
}
template<int size> bool copyPicture(const std::vector<unsigned char>& from,unsigned char* to,unsigned stride) {
    if(from.size()!=size*size*4u)return false;
    for(unsigned y=0;y<size;++y)std::memcpy(to+y*stride,from.data()+y*size*4u,size*4u);
    return true;
}
struct FluidTextures {
    std::array<void*,3> textures{};
    bool attempted=false;
    void release(){for(auto& t:textures){if(t && goreRwLive())address<int __cdecl(void*)>(woundTextureDestroy)(t);t=nullptr;}attempted=false;}
    ~FluidTextures(){release();}
    void* raster(unsigned which) {
        if(!goreRwLive())return nullptr;
        if(!attempted) {
            attempted=true;
            textures[0]=createBloodTexture<128>([](unsigned char* p,unsigned stride){return copyPicture<128>(fluidPictures.grain,p,stride);});
            if(fluidReflections)textures[1]=createBloodTexture<128>([](unsigned char* p,unsigned stride){return copyPicture<128>(fluidPictures.sheen,p,stride);});
            textures[2]=createBloodTexture<256>([](unsigned char* p,unsigned stride){return copyPicture<256>(fluidPictures.shoe,p,stride);});
            char message[150];std::snprintf(message,sizeof(message),"Fluid blood pictures, private only: ground grain %s, shoe print %s.\r\n",textures[0] ? "ready" : "unavailable",textures[2] ? "ready" : "unavailable");log(message);
        }
        void* result=nullptr;if(textures[which] && accessible(textures[which],4))std::memcpy(&result,textures[which],4);return result;
    }
} fluidTextures;

void releaseFluidGraphics(){fluidTextures.release();}

// What the game stamps itself, waiting for the next update: a pool growing under
// a corpse, the print of a shoe, a drip.
enum class Stamp {Corpse,Shoe,Drip};
struct StockStamp {bool valid=false,left=false;Stamp kind=Stamp::Drip;void* ped=nullptr;btVector3 point{0,0,0},front{1,0,0};float size=0,strength=0;};
std::array<StockStamp,40> stockStamps;
bool stockStampsQueued=false;

void clearFluidBlood() {
    fluidBlood.clear();bloodFlecks.clear();for(auto& w:wallRuns)w.used=false;for(auto& p:shoePrints)p.used=false;
    bodyLoss={};stockStamps={};stockStampsQueued=false;fluidEpoch=0;fluidStats={};
}
std::optional<ragdoll::FluidGround> fluidProbe(const btVector3& from,const btVector3& to) {
    const auto hit=traceBloodSurface(from,to);if(!hit)return {};
    return ragdoll::FluidGround{hit->point,hit->normal};
}
BodyLoss& bodyAccount(int owner,std::uint32_t now) {
    for(auto& b:bodyLoss)if(b.owner==owner){if(now-b.seen>120000u)b={owner,0,now,now};return b;}
    auto& b=*std::max_element(bodyLoss.begin(),bodyLoss.end(),[now](const auto& a,const auto& c){
        return (a.owner<0 ? ~0u : now-a.seen)<(c.owner<0 ? ~0u : now-c.seen);});
    b={owner,0,now,now};return b;
}
// A body lying still bleeds into one pool, fast at first and slower as it runs
// dry, however many wounds it has.
void bleedBody(int owner,const btVector3& point,std::uint32_t now,bool wound,std::uint32_t seed) {
    auto& b=bodyAccount(owner,now);
    if(!wound && b.wounded && now-b.seen<30000u)return;     // the game's pool under a body that has its own
    if(wound)b.wounded=true;
    if(b.pooled && (b.pool-point).length2()>1.05f*1.05f) {
        // The other end of the same body, unless it has really been moved.
        if(now-b.time<4000u){++fluidStats.elsewhere;return;}
        b.pool=point;
    }
    const float whole=.00125f*ragdoll::pieceShare(owner)*std::clamp(goreSettings.bloodAmount/1.5f,.35f,2.2f)*(wound ? 1.f : .55f);
    const float gap=b.pooled ? std::min(1.2f,(now-b.seen)*.001f) : .45f;
    if(!b.pooled){b.pooled=true;b.pool=point;++fluidStats.bodies;}
    b.time=b.seen=now;
    const float given=std::max(0.f,whole-b.poured)*(1.f-std::exp(-gap/8.f));
    if(given<1e-7f)return;
    b.poured+=given;fluidBlood.pour(b.pool,given,1.1f,seed);++fluidStats.pours;
}
void addDrop(const btVector3& point,const btVector3& normal,const btVector3& travel,float amount,float stretch,std::uint32_t seed,float now) {
    // One drop and its crown.
    const auto part=[&](unsigned shift){return ((seed>>shift)&255u)/255.f;};
    const float width=(.017f+.016f*part(0))*std::sqrt(std::clamp(amount/.24f,.25f,2.5f));
    bloodFlecks.add(point,normal,travel,width,stretch,now,.05f,seed);
    const auto side=normal.cross(std::abs(normal.z())<.9f ? btVector3(0,0,1) : btVector3(1,0,0)).normalized(),other=normal.cross(side);
    const unsigned count=2u+((seed>>20)&3u);
    for(unsigned i=0;i<count;++i) {
        const std::uint32_t s=seed*(i*2u+3u)+0x9e3779b9u*i;
        const float a=((s>>9)&1023u)/1023.f*SIMD_2_PI,d=width*(.75f+1.7f*((s>>19)&255u)/255.f);
        const auto out=side*std::cos(a)+other*std::sin(a);
        bloodFlecks.add(point+out*d,normal,out,.0032f+.0058f*((s>>3)&63u)/63.f,1.2f+.6f*((s>>13)&63u)/63.f,now,.2f,s);
    }
    ++fluidStats.drops;
}
// Which squares of a 5 x 5 patch have both their triangles.
void usablePatch(const std::vector<std::uint16_t>& index,std::array<unsigned char,16>& usable) {
    for(std::size_t i=0;i+2<index.size();i+=3) {
        // (a, a+1, a+5) and (a+1, a+6, a+5): the second one starts one further on.
        const bool second=index[i+1]==index[i]+5;
        const unsigned a=index[i]-(second ? 1u : 0u),x=a%5,y=a/5;if(x<4 && y<4)++usable[y*4+x];
    }
}
// The spray of a hit on a floor or a wall. One measured patch, many real drops.
void addSpray(const ragdoll::BloodSurface& surface,ragdoll::BloodDecal decal,float amount,const btVector3* direction,std::uint32_t seed,std::uint32_t now) {
    using ragdoll::BloodDecal;
    const bool wall=std::abs(surface.normal.z())<.72f,mist=decal==BloodDecal::Mist;
    const float heavy=std::clamp(amount/1.2f,.45f,1.6f)*std::sqrt(goreSettings.bloodAmount/1.5f);
    const float half=std::clamp((wall ? .42f : .52f)+.16f*heavy,.3f,.85f),high=wall ? std::min(.95f,half*1.35f) : half*.72f;
    const auto facing=direction && !wall ? ragdoll::bloodSpatterAngle(surface.normal,*direction) : std::nullopt;
    const float angle=wall ? 0.f : facing.value_or((seed&1023u)/1023.f*SIMD_2_PI);
    const auto patch=ragdoll::projectBloodMark(surface,half,high,angle,traceBloodSurface);
    if(!patch){++worldBloodStats.clipped;return;}
    // The patch is a 5 x 5 grid; a square is usable when both triangles survived.
    std::array<unsigned char,16> usable{};
    usablePatch(patch->indices,usable);
    const auto locate=[&](float u,float v)->std::optional<btVector3> {     // -1..1 each
        const float x=(u+1)*2,y=(v+1)*2;if(!(x>0 && y>0 && x<4 && y<4))return {};
        const unsigned i=static_cast<unsigned>(x),j=static_cast<unsigned>(y);if(usable[j*4+i]<2)return {};
        const float a=x-i,b=y-j;const auto& p=patch->points;const unsigned q=j*5+i;
        return (p[q]*(1-a)+p[q+1]*a)*(1-b)+(p[q+5]*(1-a)+p[q+6]*a)*b-patch->surface.normal*.0025f;
    };
    const auto right=(patch->points[14]-patch->points[10]).normalized(),up=(patch->points[22]-patch->points[2]).normalized();
    const float clock=fluidSeconds(now);
    std::uint32_t s=seed|1u;const auto roll=[&]{s^=s<<13;s^=s>>17;s^=s<<5;return (s&0xffffffu)/16777215.f;};
    const unsigned count=static_cast<unsigned>((mist ? 40.f : 58.f)*heavy);
    for(unsigned i=0;i<count;++i) {
        // Dense near the impact, thinning out along the way it flew.
        float u,v;
        const float a=roll()*SIMD_2_PI,d=roll();
        if(wall){const float q=d*std::sqrt(d);u=std::cos(a)*q*.95f;v=std::sin(a)*q*.80f+.10f;}
        else {u=-.82f+1.75f*std::pow(d,.85f);v=(roll()+roll()+roll()-1.5f)*(.30f+.62f*(u+1)*.5f);}
        const auto point=locate(u,v);if(!point)continue;
        const float big=roll();const float size=(mist ? .0050f+.0090f*big*big : .0070f+.034f*big*big*big*big+.011f*big)*std::sqrt(heavy);
        const auto travel=wall ? right*u+up*(v-.10f)-btVector3(0,0,.12f) : right+up*(v*.55f);
        const float distance=wall ? d : (u+1)*.5f;
        bloodFlecks.add(*point,patch->surface.normal,travel,size,1.12f+(wall ? 1.3f : 1.7f)*distance*(.6f+.6f*roll()),clock+.02f+.16f*distance,mist || size<.004f ? .45f : .08f,s);
    }
    if(wall && !mist && std::abs(surface.normal.z())<.45f) {
        // The heavy part of it cannot hold on to a wall.
        const unsigned runs=decal==BloodDecal::WallRun ? 3u+static_cast<unsigned>(3.f*heavy) : amount>1.f ? 2u : 1u;
        for(unsigned i=0;i<runs;++i) {
            const float u=(roll()+roll()-1.f)*.34f,v=.14f+(roll()-.5f)*.30f;
            const auto top=locate(u,v);if(!top)continue;
            const float want=.10f+.42f*roll()*std::min(1.3f,heavy);float reach=0;
            while(reach<want && locate(u,v-(reach+.03f)/high))reach+=.03f;
            if(reach<.05f)continue;
            auto& run=wallRuns[nextWallRun++%wallRuns.size()];
            run={true,*top,patch->surface.normal,-up,reach,.0055f+.0060f*roll(),clock+.10f+.5f*roll(),.05f+.09f*roll(),s};
            bloodFlecks.add(*top,patch->surface.normal,-up,run.width*2.3f,1.25f,clock+.03f,.05f,s);
        }
        ++fluidStats.walls;
    }
}
// What a bullet throws on the ground: most of it away behind the victim, a few
// heavy splashes close by, and finer drops back and to all sides.
void splashFloor(const ragdoll::BloodSurface& surface,const btVector3& victim,const btVector3& flat,float limit,float amount,std::uint32_t seed,std::uint32_t now) {
    static std::uint32_t lastHit=0;static float busy=0;
    busy=busy*std::exp(-.0009f*float(std::min(5000u,now-lastHit)))+1.f;lastHit=now;
    // Automatic fire: each further hit adds less.
    const float heavy=std::clamp(amount/1.3f,.5f,1.5f)*std::sqrt(goreSettings.bloodAmount/1.5f)*std::sqrt(std::clamp(goreSettings.hitSprayPercent/200.f,.1f,1.5f)),share=heavy/std::sqrt(busy);
    const auto facing=ragdoll::bloodSpatterAngle(surface.normal,flat);
    constexpr float half=1.40f,high=1.10f;
    const auto patch=ragdoll::projectBloodMark(surface,half,high,facing.value_or(0.f),traceBloodSurface);
    if(!patch){++worldBloodStats.clipped;return;}
    std::array<unsigned char,16> usable{};
    usablePatch(patch->indices,usable);
    const auto n=patch->surface.normal;
    auto along=flat-n*n.dot(flat);along.normalize();const auto across=n.cross(along);
    const auto locate=[&](const btVector3& p)->std::optional<btVector3> {
        const auto d=p-surface.point;const float x=(d.dot(along)/half+1)*2,y=(d.dot(across)/high+1)*2;
        if(!(x>0 && y>0 && x<4 && y<4))return {};
        const unsigned i=static_cast<unsigned>(x),j=static_cast<unsigned>(y);if(usable[j*4+i]<2)return {};
        const float a=x-i,b=y-j;const auto& q=patch->points;const unsigned k=j*5+i;
        return (q[k]*(1-a)+q[k+1]*a)*(1-b)+(q[k+5]*(1-a)+q[k+6]*a)*b-n*.0025f;
    };
    std::uint32_t s=seed|1u;const auto roll=[&]{s^=s<<13;s^=s>>17;s^=s<<5;return (s&0xffffffu)/16777215.f;};
    const float clock=fluidSeconds(now);
    const auto foot=victim-n*n.dot(victim-surface.point);
    const auto fling=[&](float angle,float distance,float size,float stretch,float thin) {
        const auto way=along*std::cos(angle)+across*std::sin(angle);
        if(angle>-1.2f && angle<1.2f && distance*std::cos(angle)>limit)return;
        const auto at=locate(foot+way*distance);if(!at)return;
        bloodFlecks.add(*at,n,way,size,stretch,clock+.05f+distance*.26f,thin,s);
    };
    // One jet is not enough: the spray leaves in a few ragged directions.
    const std::array<float,3> jets{(roll()-.5f)*.35f,(roll()-.5f)*1.1f,(roll()-.5f)*1.5f};
    const unsigned out=static_cast<unsigned>(62.f*share),back=static_cast<unsigned>(34.f*share),big=2u+static_cast<unsigned>(3.f*share*roll()+.5f);
    for(unsigned i=0;i<out;++i) {
        const float pick=roll(),d=.18f+1.62f*std::pow(roll(),.80f),r=roll();
        const float angle=jets[pick<.55f ? 0 : pick<.80f ? 1 : 2]+(roll()+roll()-1.f)*.32f;
        fling(angle,d,(.0085f+.0150f*r+.046f*r*r*r*r*r)*std::sqrt(heavy),1.15f+2.1f*d/1.8f*(.5f+.8f*roll()),.08f);
    }
    for(unsigned i=0;i<back;++i) {
        const float d=.12f+.85f*roll()*std::sqrt(roll()),r=roll();
        fling(roll()*SIMD_2_PI,d,(.0070f+.0110f*r+.022f*r*r*r*r)*std::sqrt(heavy),1.05f+.5f*roll(),.15f);
    }
    for(unsigned i=0;i<big;++i) {
        const float angle=jets[0]+(roll()+roll()-1.f)*.9f,d=.20f+.75f*roll(),size=(.060f+.050f*roll())*std::sqrt(heavy);
        // A splash is several lobes that run into each other, with a ragged crown.
        const auto way=along*std::cos(angle)+across*std::sin(angle),wide=n.cross(way),middle=foot+way*d;
        if(d*std::cos(angle)>limit)continue;
        const unsigned lobes=3u+static_cast<unsigned>(3.f*roll());
        for(unsigned k=0;k<lobes;++k) {
            const auto shift=way*((roll()-.35f)*size*1.3f)+wide*((roll()-.5f)*size*1.1f);
            if(const auto at=locate(middle+shift))bloodFlecks.add(*at,n,way+wide*((roll()-.5f)*1.2f),size*(.45f+.55f*roll()),1.1f+1.1f*roll(),clock+.05f+d*.26f,.05f,s);
        }
        const unsigned crown=7u+static_cast<unsigned>(7.f*roll());
        for(unsigned k=0;k<crown;++k) {
            const float a=(roll()+roll()-1.f)*2.6f,q=size*(.75f+1.9f*roll());const auto ray=way*std::cos(a)+wide*std::sin(a);
            if(const auto at=locate(middle+ray*q))bloodFlecks.add(*at,n,ray,.0070f+.018f*roll()*roll(),1.3f+2.f*roll(),clock+.07f+d*.26f,.12f,s);
        }
    }
    ++fluidStats.sprays;
}
void storeFluidBlood(const ragdoll::BloodSurface& surface,ragdoll::BloodDecal decal,float amount,std::uint32_t now,const btVector3* direction,int owner) {
    using ragdoll::BloodDecal;
    static std::uint32_t seed=0x2545f491u;seed=seed*1664525u+1013904223u;const std::uint32_t s=seed^(seed>>15);
    if(ragdoll::bloodDecalIsPool(decal)) {
        if(owner>=0)bleedBody(owner,surface.point,now,true,s);
        else {fluidBlood.pour(surface.point,amount*.10e-3f,1.5f,s);++fluidStats.pours;}
        return;
    }
    if(decal==BloodDecal::Drops) {
        if(surface.normal.z()>.6f && fluidBlood.depth(surface.point)>.0003f){fluidBlood.pour(surface.point,amount*.05e-3f,.15f,s);return;}
        addDrop(surface.point,surface.normal,direction ? *direction : btVector3(1,0,0),amount,1.05f+.5f*((s>>7)&255u)/255.f,s,fluidSeconds(now));
        return;
    }
    if(decal==BloodDecal::Smear && direction) {
        auto along=*direction-surface.normal*surface.normal.dot(*direction);
        if(along.length2()<1e-5f)return;
        along.normalize();
        if(surface.normal.z()>.65f) {
            fluidBlood.smear(surface.point-along*.23f,surface.point+along*.25f,.17f+.10f*((s>>9)&255u)/255.f,.00085f*std::sqrt(goreSettings.bloodAmount/1.5f),s);
            ++fluidStats.smears;
        } else for(unsigned i=0;i<6;++i) {       // a hand on a wall: fingers
            const auto side=surface.normal.cross(along);
            bloodFlecks.add(surface.point+side*((i-2.5f)*.019f)+along*(.03f*((s>>(i*4))&15u)/15.f),surface.normal,along,.017f,3.6f,fluidSeconds(now),.35f,s+i*77u);
        }
        return;
    }
    addSpray(surface,decal,amount,direction,s,now);
}

// --- the game's own pools ------------------------------------------------------
#ifdef CLASSIC_GTA3
constexpr std::uintptr_t addPermanentShadow=0x512FD0,storeStaticShadow=0x5130A0,bloodPoolTexture=0x9415F8;
#else
constexpr std::uintptr_t addPermanentShadow=0x56EC50,storeStaticShadow=0x56E780,bloodPoolTexture=0xA0DAC8;
#endif
using PermanentShadow=void (__cdecl*)(unsigned,void*,const Vec3*,float,float,float,float,int,unsigned,unsigned,unsigned,float,unsigned,float);
using StaticShadow=bool (__cdecl*)(unsigned,unsigned,void*,const Vec3*,float,float,float,float,int,unsigned,unsigned,unsigned,float,float,float,unsigned,float);
PermanentShadow originalPermanentShadow=nullptr;
StaticShadow originalStaticShadow=nullptr;
// Offsets and return addresses read from the two retail executables.
#ifdef CLASSIC_GTA3
constexpr std::uintptr_t shoeFlag=0x158,shoeCount=0x4EC,shoeStamps[2]{0x4CC937,0x4CCB21},corpseStamp=0x4C8D05,dripStamp=0x4CB911;
#else
constexpr std::uintptr_t shoeFlag=0x150,shoeCount=0x55C,shoeStamps[4]{0x503C14,0x503EE9,0x5042EF,0x504548},corpseStamp=0x505BE6,dripStamp=0x509148;
#endif
constexpr unsigned corpseStampTag=0x11,shoeFull=340;           // the game takes 20 off at every step
// Who has blood on the soles right now.
struct WetShoes {void* ped=nullptr;btVector3 point{0,0,0},side{1,0,0};std::uint32_t time=0;};
std::array<WetShoes,48> wetShoes;
bool stampsTaken() {
    return fluidWanted() && !(fragmentRendererTried && !fragmentRendererActive) && runtimeLifecycle.accepting() && !customReactionsBlocked();
}
bool queueStamp(const StockStamp& stamp) {
    for(auto& p:stockStamps)if(p.valid && stamp.kind==Stamp::Corpse && p.kind==Stamp::Corpse && p.ped==stamp.ped){p=stamp;return true;}
    for(auto& p:stockStamps)if(!p.valid){p=stamp;return stockStampsQueued=true;}
    return true;
}
bool takePermanentStamp(std::uintptr_t from,void* texture,const Vec3* point,float fx,float fy,float sx,float sy) {
    if(!texture || !point || texture!=*address<void* const>(bloodPoolTexture) || !stampsTaken())return false;
    if(from==corpseStamp)return true;                          // the end of a pool that already grew here
    const btVector3 at=toVector(*point);if(!std::isfinite(at.length2()))return false;
    for(const auto stamp:shoeStamps)if(from==stamp) {
        // Blood comes off a shoe only if it was in the blood that is really there.
        const WetShoes* who=nullptr;float nearest=1.5f*1.5f;
        for(const auto& w:wetShoes)if(w.ped){auto d=w.point-at;d.setZ(d.z()*.4f);if(d.length2()<nearest){nearest=d.length2();who=&w;}}
        if(!who || !accessible(who->ped,shoeCount+4))return true;
        const float left=std::min(1.f,field<unsigned>(static_cast<Ped*>(who->ped),shoeCount)/float(shoeFull));
        StockStamp p;p.valid=true;p.kind=Stamp::Shoe;p.point=at;p.front=btVector3(fx,fy,0);p.strength=left;
        p.left=(at-toVector(field<Vec3>(static_cast<Ped*>(who->ped),0x34))).dot(who->side)<0;
        return queueStamp(p);
    }
    if(from==dripStamp || std::max(std::sqrt(fx*fx+fy*fy),std::sqrt(sx*sx+sy*sy))<.34f) {
        StockStamp p;p.valid=true;p.kind=Stamp::Drip;p.point=at;p.front=btVector3(fx,fy,0);p.size=std::clamp(std::sqrt(sx*sx+sy*sy),.05f,.2f);
        return queueStamp(p);
    }
    return true;
}
bool takeStaticStamp(unsigned id,void* texture,const Vec3* point) {
    if(!texture || !point || texture!=*address<void* const>(bloodPoolTexture) || !stampsTaken())return false;
    StockStamp p;p.valid=true;p.kind=Stamp::Corpse;p.point=toVector(*point);p.ped=reinterpret_cast<void*>(static_cast<std::uintptr_t>(id-corpseStampTag));
    if(!std::isfinite(p.point.length2()))return false;
    return queueStamp(p);
}
void __cdecl permanentShadowHook(unsigned type,void* texture,const Vec3* point,float fx,float fy,float sx,float sy,int intensity,unsigned r,unsigned g,unsigned b,float z,unsigned time,float up) {
    if(takePermanentStamp(reinterpret_cast<std::uintptr_t>(__builtin_return_address(0)),texture,point,fx,fy,sx,sy))return;
    originalPermanentShadow(type,texture,point,fx,fy,sx,sy,intensity,r,g,b,z,time,up);
}
bool __cdecl staticShadowHook(unsigned id,unsigned type,void* texture,const Vec3* point,float fx,float fy,float sx,float sy,int intensity,unsigned r,unsigned g,unsigned b,float z,float scale,float draw,unsigned temporary,float up) {
    if(takeStaticStamp(id,texture,point))return true;
    return originalStaticShadow(id,type,texture,point,fx,fy,sx,sy,intensity,r,g,b,z,scale,draw,temporary,up);
}
void installFluidBloodHooks() {
    if(!fluidWanted())return;
    paintFluidPictures();
    const auto attach=[](std::uintptr_t at,const unsigned char* head,void* hook,auto& original) {
        // Only the exact retail routine.
        void* trampoline=nullptr;if(!imageCode(at,8) || std::memcmp(address<const void>(at),head,8) || MH_CreateHook(address<void>(at),hook,&trampoline)!=MH_OK)return false;
        original=reinterpret_cast<std::decay_t<decltype(original)>>(trampoline);
        if(enableHook(address<void>(at))==MH_OK)return true;MH_RemoveHook(address<void>(at));original=nullptr;return false;
    };
    constexpr unsigned char permanent[8]={0x31,0xC0,0x31,0xC9,0x53,0x8B,0x5C,0x24};
    constexpr unsigned char fixed[8]={0x53,0x56,0x57,0x55,0x83,0xEC,0x10,0x8B};
    const bool a=attach(addPermanentShadow,permanent,reinterpret_cast<void*>(&permanentShadowHook),originalPermanentShadow);
    const bool b=attach(storeStaticShadow,fixed,reinterpret_cast<void*>(&staticShadowHook),originalStaticShadow);
    char message[190];std::snprintf(message,sizeof(message),"Fluid blood enabled: the game's own pools, drops and footprints become liquid too (%u/2 hooks); FluidBlood=0 brings the old artwork back.\r\n",unsigned(a)+unsigned(b));log(message);
}
void updateStockStamps(std::uint32_t now) {
    if(!stockStampsQueued)return;
    stockStampsQueued=false;
    unsigned handled=0;
    for(auto& p:stockStamps)if(p.valid) {
        if(handled>=3 || worldBloodQueries<4){stockStampsQueued=true;break;}
        p.valid=false;
        const auto seed=static_cast<std::uint32_t>(static_cast<int>(p.point.x()*733.f))*31u^static_cast<std::uint32_t>(static_cast<int>(p.point.y()*811.f))*17u^now;
        int owner=-1;
        if(p.kind==Stamp::Corpse) {
            auto* ped=static_cast<Ped*>(p.ped);
            if(!*address<void*>(pedPool) || !accessible(ped,0x40))continue;
            owner=address<int __cdecl(Ped*)>(getPedHandle)(ped);
            if(owner<0 || address<Ped* __cdecl(int)>(getPedByHandle)(owner)!=ped)continue;
            const auto& body=bodyAccount(owner,now);
            // Called every frame; a body with a wound of its own needs nothing here.
            if((body.wounded && now-body.seen<30000u) || (body.pooled && now-body.time<400u))continue;
        }
        ++handled;
        const auto floor=traceBloodSurface(p.point+btVector3(0,0,.5f),p.point-btVector3(0,0,1.6f));
        if(!floor || floor->normal.z()<.6f)continue;
        ++fluidStats.stock;
        if(p.kind==Stamp::Corpse)bleedBody(owner,floor->point,now,false,seed);
        else if(p.kind==Stamp::Drip)addDrop(floor->point,floor->normal,p.front,p.size*1.6f,1.1f,seed,fluidSeconds(now));
        else {
            auto along=p.front-floor->normal*floor->normal.dot(p.front);
            // Standing in it leaves no print, only the walk away from it does.
            if(along.length2()<1e-6f || fluidBlood.depth(floor->point)>.0004f)continue;
            shoePrints[nextShoePrint++%shoePrints.size()]={true,p.left,floor->point,floor->normal,along.normalized(),p.strength,fluidSeconds(now)};++fluidStats.prints;
        }
    }
}
// Anybody walking through wet blood takes some along. The game then leaves the
// prints itself, in step with its own footfalls.
void wetSoles(std::uint32_t now) {
    static std::uint32_t last=0;if(now-last<90u && now>=last)return;last=now;
    for(auto& w:wetShoes)if(w.ped && now-w.time>25000u)w.ped=nullptr;
    struct Pool {void* entries;std::uint8_t* flags;int size;int first;};
    const auto* pool=*address<const Pool* const>(pedPool);
    if(!pool || !pool->flags || pool->size<=0 || pool->size>1024)return;
    for(int i=0;i<pool->size;++i) {
        if(pool->flags[i]&0x80u)continue;
        auto* ped=address<Ped* __cdecl(int)>(getPedByHandle)((i<<8)|pool->flags[i]);
        if(!ped || !accessible(ped,shoeCount+4,true))continue;
        WetShoes* known=nullptr;for(auto& w:wetShoes)if(w.ped==ped){known=&w;break;}
        const auto at=toVector(field<Vec3>(ped,0x34));auto side=toVector(field<Vec3>(ped,0x04));side.setZ(0);
        if(!std::isfinite(at.length2()) || side.length2()<.25f || dyingOrDead(ped) || field<bool>(ped,pedInVehicle)){if(known)known->ped=nullptr;continue;}
        side.normalize();
        if(known){known->point=at;known->side=side;}
        if(!fluidBlood.tiles())continue;
        const auto sole=at-btVector3(0,0,1.f);float deep=0;
        for(const float s:{-.11f,.11f})deep=std::max(deep,fluidBlood.wetDepth(sole+side*s,float(goreSettings.bloodDrySeconds)));
        if(deep<.0005f)continue;
        if(!known){for(auto& w:wetShoes)if(!w.ped){known=&w;break;}if(!known)continue;*known={ped,at,side,now};++fluidStats.steppedIn;}
        known->time=now;
        auto* raw=reinterpret_cast<unsigned char*>(ped);raw[shoeFlag]|=0x40u;std::memcpy(raw+shoeCount,&shoeFull,4);
    }
}
void updateFluidBlood(std::uint32_t now,std::uint32_t elapsed) {
    if(!fluidReady())return;
    updateStockStamps(now);
    wetSoles(now);
    fluidBlood.survey(fluidProbe,worldBloodQueries,playerPoint());
    if(elapsed && elapsed<=250u){const auto eye=cameraPoint();fluidBlood.advance(elapsed*.001f,float(goreSettings.bloodDrySeconds),float(goreSettings.bloodDecalSeconds),&eye);}
    fluidBlood.rebuild(5,float(goreSettings.bloodDrySeconds),playerPoint());
}
void reportFluidBlood() {
    const auto& s=fluidStats;
    if(s.pours+s.drops+s.smears+s.walls+s.stock+s.sprays+s.prints+s.steppedIn){char message[420];std::snprintf(message,sizeof(message),
        "Fluid blood 5s: %.2f litres on the ground in %u tiles (%u flowing); %u new body pools, %u pours, %u from a second wound kept out, %u floor splashes, %u wall hits, %u drops, %u smears, %u game stamps used, %u shoe prints (%u stepped in it), %u marks.\r\n",
        fluidBlood.volume()*1000.f,fluidBlood.tiles(),fluidBlood.moving(),s.bodies,s.pours,s.elsewhere,s.sprays,s.walls,s.drops,s.smears,s.stock,s.prints,s.steppedIn,bloodFlecks.count());log(message);}
    fluidStats={};
}
int gameHourNow() {
#ifdef CLASSIC_GTA3
    constexpr std::uintptr_t hour=0x95CDA6;
#else
    constexpr std::uintptr_t hour=0xA10B6B;
#endif
    return accessible(address<const void>(hour),1) ? *address<const unsigned char>(hour) : 12;
}
// Whether a ball can show up in the picture. The game's own projection.
// The camera is looked up once per frame: this runs for every drop of blood.
btVector3 pictureEye(0,0,0);
bool inPicture(const btVector3& point,float radius) {
#ifdef CLASSIC_GTA3
    constexpr std::uintptr_t project=0x51C3A0,screen=0x8F4360;
#else
    constexpr std::uintptr_t project=0x5778B0,screen=0x9B48D8;
#endif
    const auto at=toRwVector(point);Vec3 out{};float w=0,h=0;
    // It refuses what lies behind the near plane; a pool can still reach past it.
    if(!address<bool __cdecl(const Vec3&,Vec3*,float*,float*,bool)>(project)(at,&out,&w,&h,false))return (point-pictureEye).length2()<(radius+4.f)*(radius+4.f);   // it already refuses two metres away
    if(!std::isfinite(out.x+out.y+w+h))return true;
    const float wide=static_cast<float>(address<const int>(screen)[1]),high=static_cast<float>(address<const int>(screen)[2]);
    const float rx=std::abs(w)*radius*1.3f+4.f,ry=std::abs(h)*radius*1.3f+4.f;
    return !(wide>100.f && high>100.f) || (out.x>-rx && out.y>-ry && out.x<wide+rx && out.y<high+ry);
}
void drawFluidBlood() {
    if(!fluidReady() || !goreRwLive() || customReactionsBlocked())return;
    const auto now=*address<const std::uint32_t>(gameTime);
    const auto eye=cameraPoint();pictureEye=eye;
    float light=ragdoll::streetLight(gameHourNow());
#ifndef CLASSIC_GTA3
    if(accessible(address<const void>(0x978810),4) && *address<const int>(0x978810)!=0)light=.82f;   // indoors
#endif
    PerformanceScope cost(PerfArea::Blood);
    static BloodSink soak,film,mirror,soles;soak.clear();film.clear();mirror.clear();soles.clear();
    // In places the visible floor lies a centimetre above the collision the
    // game measures. Moving a point along the line of sight leaves it where
    // it is on screen, so lift the depth only, by 13 mm and more far away.
    const auto lifted=[&](const btVector3& at,const btVector3& normal) {
        const auto view=eye-at;const float d=std::max(.01f,float(view.length()));
        const float facing=std::max(.10f,std::abs(float(view.dot(normal)))/d);
        return at+view*(std::min(d*.4f,(.013f+.0004f*std::min(d,50.f))/facing)/d);
    };
    const auto shaded=[](const ragdoll::FluidVertex& q,float shade,unsigned alpha) {
        const auto byte=[&](unsigned c){return static_cast<std::uint32_t>(q.color[c]*shade);};
        return (alpha<<24)|(byte(0)<<16)|(byte(1)<<8)|byte(2);
    };
    // One mesh into the three layers. The position is worked out once.
    const auto gather=[&](const ragdoll::FluidVertex* v,unsigned count,const std::uint16_t* index,unsigned indices,float shade,bool stain,bool shine) {
        const auto a=stain ? soak.open(count) : std::uint16_t(0),b=film.open(count);
        static std::vector<BulletImVertex> reflections;reflections.clear();float strongest=0;
        float baseU=0,baseV=0;
        for(unsigned i=0;i<count;++i) {
            const auto& q=v[i];BulletImVertex o{};o.position=toRwVector(lifted(q.position,q.normal));o.normal=toRwVector(q.normal);
            o.color=shaded(q,shade,q.color[3]);film.vertices.push_back(o);
            if(stain) {
                float tu=float(q.position.x())/ragdoll::grainMetres,tv=float(q.position.y()+q.position.z())/ragdoll::grainMetres;
                // Texture coordinates stay small: the whole part of them means nothing.
                if(!i){baseU=std::floor(tu);baseV=std::floor(tv);}
                o.color=shaded(q,shade,static_cast<unsigned>(std::clamp(q.soak,0.f,1.f)*255.f));o.u=tu-baseU;o.v=tv-baseV;soak.vertices.push_back(o);
            }
            if(shine) {
                const auto s=ragdoll::sheenAt(q.position,q.normal,eye,q.wet,light);strongest=std::max(strongest,s.strength);
                o.color=(static_cast<std::uint32_t>(s.strength*255.f)<<24)|0xffffffu;o.u=s.u;o.v=s.v;reflections.push_back(o);
            }
        }
        for(unsigned i=0;i<indices;++i)film.indices.push_back(static_cast<std::uint16_t>(b+index[i]));
        // A stain under liquid that hides it, or a reflection too weak to see: leave it out.
        if(stain)for(unsigned i=0;i+2<indices;i+=3) {
            const auto x=index[i],y=index[i+1],z=index[i+2];
            if(std::min({v[x].color[3],v[y].color[3],v[z].color[3]})>=232 || std::max({v[x].soak,v[y].soak,v[z].soak})<.008f)continue;
            for(const auto q:{x,y,z})soak.indices.push_back(static_cast<std::uint16_t>(a+q));
        }
        if(shine && strongest>=.012f) {
            const auto c=mirror.open(count);mirror.vertices.insert(mirror.vertices.end(),reflections.begin(),reflections.end());
            for(unsigned i=0;i+2<indices;i+=3) {
                const auto x=index[i],y=index[i+1],z=index[i+2];
                if(std::max({reflections[x].color>>24,reflections[y].color>>24,reflections[z].color>>24})<3u)continue;
                for(const auto q:{x,y,z})mirror.indices.push_back(static_cast<std::uint16_t>(c+q));
            }
        }
    };
    for(unsigned i=0;i<ragdoll::FluidBlood::capacity;++i)if(const auto* m=fluidBlood.mesh(i)) {
        const float d2=(m->center-eye).length2();
        if(d2<60.f*60.f && inPicture(m->center,.42f))
            gather(m->vertices.data(),static_cast<unsigned>(m->vertices.size()),m->indices.data(),static_cast<unsigned>(m->indices.size()),light,d2<42.f*42.f,fluidReflections && d2<34.5f*34.5f);
    }
    static std::vector<ragdoll::FluidVertex> marks,farMarks,runMarks;static std::vector<std::uint16_t> fleckPattern,farPattern,runPattern;marks.clear();farMarks.clear();
    const float clock=fluidSeconds(now),dry=float(goreSettings.bloodDrySeconds),life=float(goreSettings.bloodDecalSeconds);
    const auto flecks=bloodFlecks.build(eye,inPicture,clock,dry,life,light,marks,fleckPattern,farMarks,farPattern);
    const auto repeat=[&](const std::vector<ragdoll::FluidVertex>& from,unsigned count,unsigned points,const std::vector<std::uint16_t>& pattern) {
        for(unsigned k=0;k<count;++k) {
            const auto first=film.open(points);
            for(unsigned i=k*points;i<(k+1)*points;++i) {
                const auto& q=from[i];BulletImVertex o{};o.position=toRwVector(lifted(q.position,q.normal));o.normal=toRwVector(q.normal);o.color=shaded(q,1.f,q.color[3]);film.vertices.push_back(o);
            }
            for(const auto i:pattern)film.indices.push_back(static_cast<std::uint16_t>(first+i));
        }
    };
    repeat(farMarks,flecks.far_,ragdoll::Fleck::farVertices,farPattern);
    repeat(marks,flecks.near_,ragdoll::Fleck::vertices,fleckPattern);
    if(goreSettings.wallSplatter)for(auto& run:wallRuns)if(run.used) {
        if(clock-run.born>life){run.used=false;continue;}
        runMarks.clear();
        if((run.top-eye).length2()<36.f*36.f && inPicture(run.top,run.length+.1f) && run.build(clock,dry,light,runMarks,runPattern))
            gather(runMarks.data(),ragdoll::WallRun::vertices,runPattern.data(),static_cast<unsigned>(runPattern.size()),1.f,true,fluidReflections);
    }
    for(auto& print:shoePrints)if(print.used) {
        std::array<ragdoll::FluidVertex,4> corner;std::array<float,8> uv;
        if(clock-print.born>life){print.used=false;continue;}
        const float d=std::sqrt((eye-print.center).length2());if(d>32.f || !inPicture(print.center,.2f) || !print.build(clock,dry,life,light,corner,uv))continue;
        const auto view=eye-print.center;const float facing=std::max(.10f,std::abs(float(view.dot(print.normal)))/std::max(.01f,d));
        const float lift=std::min(d*.4f,(.014f+.0004f*d)/facing)/std::max(.01f,d),near_=std::min(1.f,(32.f-d)/8.f);
        const auto first=soles.open(4);
        for(unsigned k=0;k<4;++k) {
            const auto& q=corner[k];BulletImVertex o{};o.position=toRwVector(q.position+view*lift);o.normal=toRwVector(q.normal);o.u=uv[k*2];o.v=uv[k*2+1];
            o.color=(static_cast<std::uint32_t>(q.soak*near_*255.f)<<24)|(static_cast<std::uint32_t>(q.color[0])<<16)|(static_cast<std::uint32_t>(q.color[1])<<8)|q.color[2];
            soles.vertices.push_back(o);
        }
        for(const unsigned i:{0u,1u,2u,0u,2u,3u})soles.indices.push_back(static_cast<std::uint16_t>(first+i));
    }
    if(film.vertices.empty() && soles.vertices.empty())return;
    NativePhase phase("fluid blood draw");
    const auto get=[](unsigned s,void* p){return address<int __cdecl(unsigned,void*)>(bulletStateGet)(s,p);};
    const auto set=[](unsigned s,void* p){return address<int __cdecl(unsigned,void*)>(bulletStateSet)(s,p);};
    constexpr std::array<unsigned,12> states{1,3,4,6,7,8,9,10,11,12,14,20};ragdoll::RenderStateScope restore(states,get,set);
    set(6,reinterpret_cast<void*>(1));set(8,nullptr);set(12,reinterpret_cast<void*>(1));set(10,reinterpret_cast<void*>(5));set(11,reinterpret_cast<void*>(6));
    set(7,reinterpret_cast<void*>(2));set(20,reinterpret_cast<void*>(1));set(4,reinterpret_cast<void*>(3));set(9,reinterpret_cast<void*>(2));
    if(!soles.vertices.empty())if(void* raster=fluidTextures.raster(2)){set(1,raster);set(3,reinterpret_cast<void*>(3));soles.send(25u);}
    if(!soak.vertices.empty())if(void* raster=fluidTextures.raster(0)){set(1,raster);set(3,reinterpret_cast<void*>(1));soak.send(25u);}
    set(1,nullptr);set(3,reinterpret_cast<void*>(1));film.send(24u);
    // Clamp the reflection and add it on top of the liquid.
    if(!mirror.vertices.empty())if(void* raster=fluidTextures.raster(1)){set(1,raster);set(3,reinterpret_cast<void*>(3));set(11,reinterpret_cast<void*>(2));set(14,nullptr);mirror.send(25u);}
}
