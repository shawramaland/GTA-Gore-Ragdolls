// Only fresh, plugin-owned raster allocations reach the upload step.
template<int size,class Fill>
void* createBloodTexture(Fill fill) {
    for(auto api:{woundImageCreate,woundImageDestroy,woundImagePixels,woundImageFormat,woundRasterCreate,woundRasterDestroy,woundRasterImage,woundTextureCreate,woundTextureDestroy})if(!imageCode(api,1))return nullptr;
    auto* image=address<WoundRwImage* __cdecl(int,int,int)>(woundImageCreate)(size,size,32);if(!image)return nullptr;
    struct ReleaseImage {WoundRwImage* p;~ReleaseImage(){address<int __cdecl(WoundRwImage*)>(woundImageDestroy)(p);}} release{image};
    if(address<WoundRwImage* __cdecl(WoundRwImage*)>(woundImagePixels)(image)!=image || !accessible(image,sizeof(*image)) ||
       image->width!=size || image->height!=size || image->depth!=32 || image->stride<size*4 || image->stride>size*4+4096 || !accessible(image->pixels,image->stride*size,true))return nullptr;
    if(!fill(image->pixels,static_cast<unsigned>(image->stride)))return nullptr;
    int w=0,h=0,depth=0,format=0;
    if(!address<WoundRwImage* __cdecl(WoundRwImage*,int,int*,int*,int*,int*)>(woundImageFormat)(image,4,&w,&h,&depth,&format) ||
       w!=size || h!=size || (depth!=16 && depth!=32) || !ragdoll::alphaBloodRasterFormat(static_cast<unsigned>(format)))return nullptr;
    auto* raster=address<void* __cdecl(int,int,int,int)>(woundRasterCreate)(w,h,depth,format);if(!raster)return nullptr;
    if(!address<void* __cdecl(void*,WoundRwImage*)>(woundRasterImage)(raster,image)){address<int __cdecl(void*)>(woundRasterDestroy)(raster);return nullptr;}
    auto* texture=address<void* __cdecl(void*)>(woundTextureCreate)(raster);
    if(!texture){address<int __cdecl(void*)>(woundRasterDestroy)(raster);return nullptr;}
    if(accessible(texture,0x58,true)){auto* field=static_cast<std::byte*>(texture)+0x50;unsigned flags=0;std::memcpy(&flags,field,4);flags=(flags&0xffff0000u)|0x3302u;std::memcpy(field,&flags,4);}
    return texture;
}

// Projected meshes use the game's collision samples. Each decal kind has
// one lazily created private texture released before graphics shutdown.
struct WorldBloodTextures {
    std::array<void*,ragdoll::BloodDecalCount> textures{};
    std::array<bool,ragdoll::BloodDecalCount> attempted{};
    void release(){for(auto& t:textures){if(t && goreRwLive())address<int __cdecl(void*)>(woundTextureDestroy)(t);t=nullptr;}attempted={};}
    ~WorldBloodTextures(){release();}
    bool ready(ragdoll::BloodDecal decal) const {return textures[static_cast<unsigned>(decal)]!=nullptr;}
    void* raster(ragdoll::BloodDecal decal) {
        const unsigned index=static_cast<unsigned>(decal);
        if(index>=ragdoll::BloodDecalCount || !goreRwLive())return nullptr;
        if(!attempted[index]) {
            attempted[index]=true;
            textures[index]=createBloodTexture<ragdoll::BloodDecalSize>([&](unsigned char* pixels,unsigned stride) {
                if(!ragdoll::decodeBloodDecal(decal,pixels,stride,goreSettings.liquidBlood))return false;
                if(goreSettings.liquidBlood && ragdoll::bloodDecalIsPool(decal))ragdoll::gradeWetPool(pixels,stride);
                return true;
            });
            char message[160];
            std::snprintf(message,sizeof(message),textures[index] ? "World blood art ready: %s, 256px RGBA, private texture only.\r\n" : "World blood art unavailable: %s; another kind is used.\r\n",ragdoll::bloodDecalName(decal));
            log(message);
        }
        void* result=nullptr;if(textures[index] && accessible(textures[index],4))std::memcpy(&result,textures[index],4);return result;
    }
} worldBloodTextures;
void releaseFluidGraphics();
void clearFluidBlood();
void releaseWorldBloodGraphics(){worldBloodTextures.release();releaseFluidGraphics();}
struct WorldBloodMark {
    bool valid=false,pool=false,mirror=false;
    ragdoll::BloodDecal decal=ragdoll::BloodDecal::PoolRound;
    ragdoll::BloodMarkMesh mesh;
    std::uint32_t born=0,touched=0;
    ragdoll::BloodFeed feed;
    std::uint32_t seed=0;
    int owner=-1;
    ragdoll::WetFront front{};
    btVector3 axis{1,0,0};
};
std::array<WorldBloodMark,256> worldBloodMarks;
ragdoll::WorldBloodEvents worldBloodEvents;
ragdoll::BloodTrails worldBloodTrails;
unsigned worldBloodQueries=0;
struct WorldBloodStats {
    unsigned hits=0,drips=0,pools=0,merged=0,walls=0,trails=0,trailSkipped=0,noWall=0,noFloor=0,clipped=0;
    unsigned absorbed=0,singleBurst=0;
    std::array<unsigned,ragdoll::BloodDecalCount> kinds{};
    std::uint32_t since=0;
} worldBloodStats;
// v0.73: a drop marks the floor when it lands, not when it leaves the body.
struct PendingBlood {
    bool valid=false,directed=false,fleck=false;
    ragdoll::BloodSurface surface;
    ragdoll::BloodDecal decal=ragdoll::BloodDecal::Drops;
    float amount=0;btVector3 direction{1,0,0};int owner=-1;std::uint32_t due=0;
};
std::array<PendingBlood,48> pendingBlood;
void clearWorldBlood(){for(auto& m:worldBloodMarks)m={};worldBloodEvents.clear();worldBloodTrails.clear();worldBloodQueries=0;worldBloodStats={};for(auto& d:pendingBlood)d.valid=false;liquidDrops.clear();liquidStats={};clearFluidBlood();}
// Defer the airborne decision until the existing floor ray has measured
// clearance. Retained bodies cannot produce floating drops on a missed trace.
void bleedAtWound(const btVector3& point,std::uint32_t now,std::uint32_t trail,int owner,bool resting) {
    if(!runtimeLifecycle.accepting() || !goreSettings.enabled || !goreSettings.blood || customReactionsBlocked())return;
    if(goreSettings.growingPools && (fragmentRendererActive || !fragmentRendererTried) &&
       worldBloodEvents.push({point,{0,0,-1},now,trail,.16f,true,owner,resting}))return;
    if(!resting)emitGoreBlood(point,{0,0,-1},1,true);
}
void queueWorldBloodHit(const btVector3& point,const btVector3& direction,std::uint32_t now,std::uint32_t source,float strength,bool burstShown) {
    if(!runtimeLifecycle.accepting() || !goreSettings.enabled || !goreSettings.blood || (!goreSettings.wallSplatter && !goreSettings.growingPools))return;
    worldBloodEvents.push({point,direction,now,source,std::clamp(strength,.2f,1.f)*1.8f,false,-1,false,burstShown});
}
std::optional<ragdoll::BloodSurface> traceBloodSurface(const btVector3& from,const btVector3& to) {
    if(!worldBloodQueries || !std::isfinite(from.length2()) || !std::isfinite(to.length2()) || !onMap(from) || !onMap(to))return {};
    --worldBloodQueries;
    const auto trace=originalCorpseSight ? originalCorpseSight : reinterpret_cast<CorpseSight>(corpseSightEntry);
    if(!trace || !imageCode(corpseSightEntry,1))return {};
    ColPoint contact{};Ped* entity=nullptr;
#ifdef CLASSIC_GTA3
    const bool hit=trace(toRwVector(from),toRwVector(to),contact,entity,true,false,false,false,true,false,false);
#else
    const bool hit=trace(toRwVector(from),toRwVector(to),contact,entity,true,false,false,false,true,false,false,false);
#endif
    if(!hit || !entity)return {};
    auto p=toVector(contact.point),n=toVector(contact.normal);
    const auto delta=to-from;const auto length2=delta.length2();
    if(!std::isfinite(p.length2()) || !std::isfinite(n.length2()) || n.length2()<.01f || length2<.000001f)return {};
    const float along=(p-from).dot(delta)/length2;
    if(along<-.001f || along>1.001f)return {};
    n.normalize();if(n.dot(delta)>0)n=-n;
    return ragdoll::BloodSurface{p,n};
}
#include "FluidBloodRuntime.inl"
WorldBloodMark* mergingBloodPool(const ragdoll::BloodSurface& surface,int owner,std::uint32_t now) {
    WorldBloodMark* best=nullptr;
    float nearest=1.f;
    for(unsigned i=0;i<goreSettings.maxBloodDecals;++i) {
        auto& m=worldBloodMarks[i];
        if(!m.valid || !m.pool)continue;
        const bool same=goreSettings.liquidBlood && owner>=0 && m.owner==owner && now-m.touched<=6500u;
        const float d2=(m.mesh.surface.point-surface.point).length2();
        if(d2>=nearest || !ragdoll::sameBloodSurface(m.mesh.surface,surface,same ? .49f : .34f))continue;
        // A second source must fit within the sampled patch even on narrow pools.
        const auto side=m.mesh.surface.normal.cross(m.axis);
        if(std::abs((surface.point-m.mesh.surface.point).dot(side))>.76f*m.mesh.halfHeight)continue;
        nearest=d2;best=&m;
    }
    return best;
}
// direction: the way the blood was travelling. The art throws its drops
// along +u, so the mark is turned to face it. A wall run keeps its runs
// pointing down the wall and is mirrored instead of turned.
void storeWorldBlood(const ragdoll::BloodSurface& surface,ragdoll::BloodDecal decal,float amount,std::uint32_t now,const btVector3* direction=nullptr,int owner=-1) {
    using ragdoll::BloodDecal;
    if(fluidReady()){storeFluidBlood(surface,decal,amount,now,direction,owner);return;}
    bool pool=ragdoll::bloodDecalIsPool(decal);
    if(pool) {
        if(auto* m=mergingBloodPool(surface,owner,now)) {
            if(goreSettings.liquidBlood) {
                const auto& floor=m->mesh.surface;
                const auto offset=surface.point-floor.point;
                m->front.deposit(m->feed,offset.dot(m->axis),offset.dot(floor.normal.cross(m->axis)),
                    floor.normal.z(),amount,now,m->touched,m->seed);
            } else m->feed.add(amount,now-m->touched);
            m->touched=now;
            ++worldBloodStats.merged;
            return;
        }
    }
    if(worldBloodQueries<24)return;
    // A kind whose texture cannot be made falls back to the first pool or spatter.
    if(!worldBloodTextures.raster(decal)) {
        decal=pool ? BloodDecal::PoolRound : BloodDecal::Spatter;
        if(!worldBloodTextures.raster(decal))return;
    }
    static std::uint32_t seed=0;seed+=0x9e3779b9u;
    float angle=(seed&65535u)/65535.f*SIMD_2_PI;
    if(pool && goreSettings.liquidBlood)angle=ragdoll::poolHeading(surface.normal,angle);
    bool mirror=false;
    const auto extent=ragdoll::bloodDecalExtent(decal,amount,seed);
    const auto facing=direction && !pool ? ragdoll::bloodSpatterAngle(surface.normal,*direction) : std::nullopt;
    if(decal==BloodDecal::WallRun){angle=0;mirror=facing && std::cos(*facing)<0;}
    else if(facing)angle=*facing+((static_cast<int>((seed>>8)&63u)-32)/32.f)*(decal==BloodDecal::Smear ? .05f : .12f);
    const auto mesh=ragdoll::projectBloodMark(surface,extent.first,extent.second,angle,traceBloodSurface);
    if(!mesh){++worldBloodStats.clipped;return;}
    if(pool)++worldBloodStats.pools;else if(decal==BloodDecal::Drops || decal==BloodDecal::Smear)++worldBloodStats.trails;else ++worldBloodStats.walls;
    ++worldBloodStats.kinds[static_cast<unsigned>(decal)];
    WorldBloodMark* target=nullptr;
    for(unsigned i=0;i<goreSettings.maxBloodDecals;++i)if(!worldBloodMarks[i].valid){target=&worldBloodMarks[i];break;}
    if(!target)target=&*std::max_element(worldBloodMarks.begin(),worldBloodMarks.begin()+goreSettings.maxBloodDecals,[now](const auto& a,const auto& b){return now-a.touched<now-b.touched;});
    const float volume=std::clamp(amount,.05f,12.f);
    *target={true,pool,mirror,decal,*mesh,now,now,{volume,volume},seed};
    if(pool) {
        target->owner=owner;
        const auto& n=mesh->surface.normal;
        auto v=btVector3(0,0,1)-n*n.z();
        if(v.length2()<.01f)v=btVector3(0,1,0)-n*n.y();
        v.normalize();
        target->axis=v.cross(n)*std::cos(angle)+v*std::sin(angle);
    }
    static unsigned reported=0;
    if(reported<12){char message[170];std::snprintf(message,sizeof(message),"World blood %s projected: %u surface triangles; %u marks maximum, %u second lifetime.\r\n",ragdoll::bloodDecalName(decal),unsigned(mesh->indices.size()/3),goreSettings.maxBloodDecals,goreSettings.bloodDecalSeconds);log(message);++reported;}
}
bool landLater(PendingBlood blood) {
    for(auto& slot:pendingBlood)if(!slot.valid){blood.valid=true;slot=blood;return true;}
    return false;
}
std::uint32_t fluidElapsed=0;
void updateLiquidDrops(std::uint32_t now) {
    static std::uint32_t last=0;
    const auto elapsed=now-last;last=now;
    fluidElapsed=elapsed;
    if(!elapsed || elapsed>250u)return;
    liquidDrops.advance(elapsed*.001f);
    liquidStats.peak=std::max(liquidStats.peak,liquidDrops.active());
    // The front drop of a spurt leaves a fleck where it comes down. Falling
    // drips already have their own deposit waiting.
    static unsigned skip=0;
    for(unsigned i=0;i<liquidDrops.landings();++i) {
        const auto& l=liquidDrops.landing(i);
        auto flat=l.velocity;flat.setZ(0);
        if(flat.length2()<.35f*.35f || ++skip%2)continue;
        PendingBlood fleck;fleck.fleck=fleck.directed=true;fleck.surface.point=l.point;fleck.direction=flat.normalized();fleck.amount=.16f*goreSettings.bloodAmount;fleck.due=now;
        landLater(fleck);
    }
    liquidDrops.clearLandings();
}
void reportTornBlood(std::uint32_t now);
void updateWorldBlood(std::uint32_t now) {
    if(customReactionsBlocked() || !goreRwLive() || !goreSettings.enabled)return;
#ifdef CLASSIC_GTA3
    if(ragdoll::needScenePass(goreSettings.lazyScene,fragmentRendererActive,fragmentRendererTried,worldBloodEvents.size()!=0 || stockStampsQueued,false))
        installFragmentRenderer();
#endif
    if(!fragmentRendererActive)return;
    PerformanceScope cost(PerfArea::BloodUpdate);
    if(!worldBloodStats.since)worldBloodStats.since=now;
    for(auto& m:worldBloodMarks)if(m.valid && ragdoll::bloodMarkAlpha(now,m.touched,goreSettings.bloodDecalSeconds)<=0)m={};
    const bool fluid=fluidReady();
    if(worldBloodEvents.size() && !fluid) {
        if(goreSettings.growingPools)worldBloodTextures.raster(ragdoll::BloodDecal::PoolRound);
        if(goreSettings.wallSplatter)worldBloodTextures.raster(ragdoll::BloodDecal::Spatter);
    }
    const bool canWall=goreSettings.wallSplatter && (fluid || worldBloodTextures.ready(ragdoll::BloodDecal::Spatter));
    const bool canPool=goreSettings.growingPools && (fluid || worldBloodTextures.ready(ragdoll::BloodDecal::PoolRound));
    static std::uint32_t choice=0;
    // v0.62: 56 (was 72). One hit (wall + floor spatter) per update; the
    // v0.61 log showed 23 ms updates when several hits were traced at once.
    // The liquid measures its own ground with what is left at the end.
    worldBloodQueries=ragdoll::worldBloodProbeBudget+(fluid ? 16u : 0u);
    updateLiquidDrops(now);
    if(canPool)for(auto& blood:pendingBlood)if(blood.valid && static_cast<std::int32_t>(now-blood.due)>=0 && worldBloodQueries>=26) {
        blood.valid=false;
        if(blood.fleck) {
            const auto floor=traceBloodSurface(blood.surface.point+btVector3(0,0,.5f),blood.surface.point-btVector3(0,0,.8f));
            if(!floor || floor->normal.z()<.65f)continue;
            blood.surface=*floor;
        }
        storeWorldBlood(blood.surface,blood.decal,blood.amount,now,blood.directed ? &blood.direction : nullptr,blood.owner);
        break;   // one a frame: the drops land spread out anyway
    }
    for(unsigned processed=0;processed<4;++processed) {
        // Keep the event queued unless BOTH enabled effects can complete. A
        // partial frame used to lose the floor/pool after spending on a wall.
        const auto event=worldBloodEvents.popForBudget(now,worldBloodQueries,canWall,canPool && !fluid);if(!event)break;
        const auto& e=*event;
        if(e.drip)++worldBloodStats.drips;else ++worldBloodStats.hits;
        if(!e.drip) {
            auto direction=e.direction;if(direction.length2()<.0001f || !std::isfinite(direction.length2()))direction={0,1,0};else direction.normalize();
            if(e.needsBurst(now))emitGoreBlood(e.point,direction,7u);
            else ++worldBloodStats.singleBurst;
            float wallDistance=1e9f,burstFloor=e.point.z()-1.6f;
            const bool throwDrops=goreSettings.liquidDrops && now-e.time<=150u;
            if(canWall) {
                bool found=false;
                const auto right=direction.cross(btVector3(0,0,1));
                for(unsigned ray=0;ray<3;++ray) {
                    auto aim=direction+right*(ray==1 ? .14f : ray==2 ? -.14f : 0.f);aim.normalize();
                    const auto wall=traceBloodSurface(e.point+aim*.035f,e.point+aim*(fluid ? 4.2f : 3.f));
                    if(wall && std::abs(wall->normal.z())<.72f) {
                        found=true;wallDistance=(wall->point-e.point).length();choice+=0x9e3779b9u;
                        storeWorldBlood(*wall,ragdoll::chooseHitDecal(true,e.amount,wallDistance,wall->normal.z(),choice,goreSettings.liquidBlood),e.amount,now,&aim);break;
                    }
                }
                if(!found)++worldBloodStats.noWall;
            }
            // v0.62: the exit spray lands on the floor behind the victim, half
            // a metre to two metres along the shot, as a directional spatter.
            // Through v0.61 every hit put a pool under the hit point instead,
            // even under a standing NPC; pools now come only from bleeding.
            if(fluid && worldBloodQueries>=26) {
                auto flat=btVector3(direction.x(),direction.y(),0);
                if(flat.length2()<.01f)flat=btVector3(std::cos(float(now%628u)*.01f),std::sin(float(now%628u)*.01f),0);
                flat.normalize();choice+=0x9e3779b9u;
                // Centred a step behind the victim: it reaches round him and well past him.
                const auto above=e.point+flat*std::min(.45f,std::max(.05f,wallDistance-.2f));
                const auto floor=traceBloodSurface(above+btVector3(0,0,.10f),above-btVector3(0,0,3.f));
                if(floor)burstFloor=floor->point.z();
                if(floor && floor->normal.z()>.65f)splashFloor(*floor,e.point,flat,wallDistance-.06f,e.amount,choice^now,now);else ++worldBloodStats.noFloor;
            } else if(canWall && worldBloodQueries>=25) {
                auto flat=btVector3(direction.x(),direction.y(),0);
                if(flat.length2()>.01f) {
                    flat.normalize();
                    static std::uint32_t landing=0;landing+=0x9e3779b9u;
                    const float reach=.55f+(.75f+.45f*((landing>>16)&255u)/255.f)*std::clamp(e.amount*.6f,.3f,1.f);
                    const auto above=e.point+flat*std::max(.25f,std::min(reach,wallDistance-.15f));
                    const auto floor=traceBloodSurface(above+btVector3(0,0,.10f),above-btVector3(0,0,3.f));
                    if(floor)burstFloor=floor->point.z();
                    if(floor && floor->normal.z()>.65f){choice+=0x9e3779b9u;storeWorldBlood(*floor,ragdoll::chooseHitDecal(false,e.amount,reach,floor->normal.z(),choice,goreSettings.liquidBlood),e.amount*.85f,now,&flat);}
                    else ++worldBloodStats.noFloor;
                }
            }
            if(throwDrops)liquidDrops.burst(e.point,direction,burstFloor,e.amount,goreSettings.bloodAmount*goreSettings.hitSprayPercent*.005f,now^(e.source*2654435761u));
            continue;
        }
        if(canPool) {
            const auto floor=traceBloodSurface(e.point+btVector3(0,0,.10f),e.point-btVector3(0,0,3.5f));
            if(floor && floor->normal.z()>.65f) {
                // v0.63: a still body pools; a moving one leaves drops or a smear.
                const bool airborne=e.airborne(e.point.z()-floor->point.z());
                const float height=e.point.z()-floor->point.z();
                const bool falls=airborne && goreSettings.liquidDrops;
                if(falls){liquidDrops.drip(e.point,floor->point.z(),std::sqrt(goreSettings.bloodAmount),e.source^now);++liquidStats.drips;}
                else if(airborne)emitGoreBlood(e.point,{0,0,-1},1,true);
                else ++worldBloodStats.absorbed;
                auto step=e.resting ? ragdoll::BloodTrailStep{} : worldBloodTrails.drip(e.source,e.point,floor->point,now);
                using Kind=ragdoll::BloodTrailStep::Kind;
                // A first drop from waist height should leave a fleck. It has
                // no motion history yet to justify a stationary pool.
                if(goreSettings.liquidBlood && airborne && step.fresh)step.kind=Kind::Drops;
                choice+=0x9e3779b9u;
                const float amount=e.amount*goreSettings.bloodAmount;
                if(step.kind==Kind::Skip)++worldBloodStats.trailSkipped;
                else {
                    const bool poolHere=step.kind==Kind::Pool;
                    const auto decal=poolHere ? ragdoll::choosePoolDecal(choice,goreSettings.liquidBlood) : step.kind==Kind::Smear ? ragdoll::BloodDecal::Smear : ragdoll::BloodDecal::Drops;
                    PendingBlood blood;blood.surface=*floor;blood.decal=decal;blood.amount=amount;blood.directed=!poolHere;blood.direction=step.direction;blood.owner=poolHere ? e.owner : -1;
                    blood.due=now+170u+static_cast<std::uint32_t>(1000.f*std::sqrt(std::max(0.f,height)/4.905f));
                    if(!falls || !landLater(blood))storeWorldBlood(*floor,decal,amount,now,poolHere ? nullptr : &step.direction,poolHere ? e.owner : -1);
                }
            }
            else {
                ++worldBloodStats.noFloor;
                if(!e.resting)emitGoreBlood(e.point,{0,0,-1},1,true);
            }
        } else if(!e.resting)emitGoreBlood(e.point,{0,0,-1},1,true);
    }
    if(fluid)updateFluidBlood(now,fluidElapsed);
    reportTornBlood(now);
    if(now-worldBloodStats.since>=5000u) {
        if(fluid)reportFluidBlood();
        const auto& s=worldBloodStats;
        if(s.hits || s.drips){char message[560];int n=std::snprintf(message,sizeof(message),
            "World blood 5s: %u hits / %u drips, %u new pools / %u merges, %u spatters on walls and floors, %u trail marks (%u drips between them); no nearby wall %u, no floor %u, clipped surface %u, pending %u. Ground-only %u, duplicate bursts skipped %u.",
            s.hits,s.drips,s.pools,s.merged,s.walls,s.trails,s.trailSkipped,s.noWall,s.noFloor,s.clipped,worldBloodEvents.size(),s.absorbed,s.singleBurst);
            bool first=true;
            for(unsigned k=0;k<ragdoll::BloodDecalCount && n>0 && n<static_cast<int>(sizeof(message))-48;++k)if(s.kinds[k]) {
                n+=std::snprintf(message+n,sizeof(message)-n,"%s%s %u",first ? " Kinds: " : ", ",ragdoll::bloodDecalName(static_cast<ragdoll::BloodDecal>(k)),s.kinds[k]);first=false;
            }
            if(n>0 && n<static_cast<int>(sizeof(message))-3)std::snprintf(message+n,sizeof(message)-n,"%s\r\n",first ? "" : ".");
            log(message);}
        const auto& q=liquidStats;
        if(q.streams || q.beats || q.drips || q.peak){char message[360];std::snprintf(message,sizeof(message),
            "Moving blood 5s: %u streams on clothes (%u after the body turned, %u found no way down), %u pulsing wounds / %u beats, %u falling drips (%u from a stream's end), %u drops in the air at most.\r\n",
            q.streams,q.redirected,q.noStream,q.pulsing,q.beats,q.drips,q.fromTip,q.peak);log(message);}
        liquidStats={};
        worldBloodStats={};worldBloodStats.since=now;
    }
}
void drawWorldBlood() {
    if(!goreRwLive() || customReactionsBlocked() || !goreSettings.enabled || !goreSettings.blood)return;
    PerformanceScope cost(PerfArea::Blood);
    auto* player=address<Ped* __cdecl()>(getPlayer)();if(!player || !accessible(player,0x40))return;
    const auto eye=toVector(field<Vec3>(player,0x34));const auto now=*address<const std::uint32_t>(gameTime);
    bool visible=false;
    const auto distanceLimit=55.f*55.f;
    for(unsigned i=0;i<goreSettings.maxBloodDecals;++i) {
        const auto& mark=worldBloodMarks[i];
        if(mark.valid && (mark.mesh.surface.point-eye).length2()<=distanceLimit) {visible=true;break;}
    }
    if(!visible)return;
    NativePhase phase("world blood draw");
    const auto get=[](unsigned s,void* p){return address<int __cdecl(unsigned,void*)>(bulletStateGet)(s,p);};
    const auto set=[](unsigned s,void* p){return address<int __cdecl(unsigned,void*)>(bulletStateSet)(s,p);};
    constexpr std::array<unsigned,12> states{1,3,4,6,7,8,9,10,11,12,14,20};ragdoll::RenderStateScope restore(states,get,set);
    set(6,reinterpret_cast<void*>(1));set(8,nullptr);set(12,reinterpret_cast<void*>(1));set(10,reinterpret_cast<void*>(5));set(11,reinterpret_cast<void*>(6));
    set(7,reinterpret_cast<void*>(2));set(20,reinterpret_cast<void*>(1));set(3,reinterpret_cast<void*>(3));set(4,reinterpret_cast<void*>(3));set(9,reinterpret_cast<void*>(2));
    std::array<BulletImVertex,ragdoll::BloodDrawBatch::maxVertices> vertices;
    ragdoll::BloodDrawBatch batch;
    const auto flush=[&] {
        if(batch.indexCount && address<void* __cdecl(BulletImVertex*,unsigned,RwMatrix*,unsigned)>(bulletImTransform)(vertices.data(),batch.vertexCount,nullptr,25u)) {
            address<int __cdecl(unsigned,const std::uint16_t*,int)>(bulletImRender)(3u,batch.indices.data(),static_cast<int>(batch.indexCount));address<int __cdecl()>(bulletImEnd)();
        }
        batch.clear();
    };
    for(unsigned kind=0;kind<ragdoll::BloodDecalCount;++kind) {
        const auto decal=static_cast<ragdoll::BloodDecal>(kind);
        const bool pool=ragdoll::bloodDecalIsPool(decal);
        const bool trail=decal==ragdoll::BloodDecal::Drops || decal==ragdoll::BloodDecal::Smear;
        if((pool || trail) ? !goreSettings.growingPools : !goreSettings.wallSplatter)continue;
        // Do not create an unused texture in the scene pass.
        if(!worldBloodTextures.ready(decal))continue;
        void* raster=worldBloodTextures.raster(decal);if(!raster)continue;set(1,raster);
        for(unsigned index=0;index<goreSettings.maxBloodDecals;++index) {
            const auto& mark=worldBloodMarks[index];if(!mark.valid || mark.decal!=decal)continue;
            if((mark.mesh.surface.point-eye).length2()>55.f*55.f)continue;
            const float alpha=ragdoll::bloodMarkAlpha(now,mark.touched,goreSettings.bloodDecalSeconds);if(alpha<=0)continue;
            std::uint16_t base=0;
            if(!batch.append(mark.mesh,base)){flush();if(!batch.append(mark.mesh,base))continue;}
            const auto film=ragdoll::bloodFilm(decal,mark.feed,mark.mesh.halfWidth,
                mark.mesh.surface.normal.z(),mark.seed,mark.mirror,now-mark.born,
                now-mark.touched,alpha,float(goreSettings.bloodDrySeconds),goreSettings.liquidBlood);
            for(unsigned i=0;i<25;++i) {
                const auto uv=film.vertex(i);
                vertices[base+i]={toRwVector(mark.mesh.points[i]),toRwVector(mark.mesh.surface.normal),
                                  film.argb,uv.u,uv.v};
            }
            // Reuse the same collision-clipped triangles and the current
            // texture batch. The front has independent growth and drying.
            if(pool && mark.front.active()) {
                if(!batch.append(mark.mesh,base)){flush();if(!batch.append(mark.mesh,base))continue;}
                const auto& edge=mark.front;
                const float fade=std::min(1.f,(now-edge.born)/520.f);
                const auto second=ragdoll::bloodFilm(decal,edge.feed,mark.mesh.halfWidth,
                    mark.mesh.surface.normal.z(),mark.seed^0xd1b54a35u,true,now-edge.born,
                    now-edge.touched,alpha*fade,float(goreSettings.bloodDrySeconds),true);
                for(unsigned i=0;i<25;++i) {
                    const auto uv=edge.vertex(second,i,mark.mesh.halfWidth,mark.mesh.halfHeight);
                    vertices[base+i]={toRwVector(mark.mesh.points[i]),toRwVector(mark.mesh.surface.normal),
                        second.argb,uv.u,uv.v};
                }
            }
        }
        flush();
    }
}

// v0.73: untextured, vertex-coloured drops that face the camera. Same state
// handling as the wound layers; nothing native is created or kept.
void drawLiquidDrops() {
    if(!goreSettings.liquidDrops || !goreRwLive() || customReactionsBlocked() || !goreSettings.enabled || !goreSettings.blood || !liquidDrops.active())return;
    PerformanceScope cost(PerfArea::Blood);
    auto* player=address<Ped* __cdecl()>(getPlayer)();if(!player || !accessible(player,0x40))return;
#ifdef CLASSIC_GTA3
    constexpr std::uintptr_t cameraPosition=0x6FACF8+0x770;
#else
    constexpr std::uintptr_t cameraPosition=0x7E4688+0x7D8;
#endif
    const auto body=toVector(field<Vec3>(player,0x34));
    btVector3 eye=accessible(address<const void>(cameraPosition),sizeof(Vec3)) ? toVector(*address<const Vec3>(cameraPosition)) : body;
    if(!std::isfinite(eye.length2()) || (eye-body).length2()>60.f*60.f)eye=body+btVector3(0,0,1.f);
    static std::vector<ragdoll::BloodStreamVertex> shape;static std::vector<std::uint16_t> indices;static std::vector<BulletImVertex> vertices;
    shape.clear();indices.clear();
    const unsigned count=liquidDrops.build(eye,45.f,shape,indices);if(!count)return;
    NativePhase phase("liquid drop draw");
    const auto get=[](unsigned s,void* p){return address<int __cdecl(unsigned,void*)>(bulletStateGet)(s,p);};
    const auto set=[](unsigned s,void* p){return address<int __cdecl(unsigned,void*)>(bulletStateSet)(s,p);};
    constexpr std::array<unsigned,12> states{1,3,4,6,7,8,9,10,11,12,14,20};ragdoll::RenderStateScope restore(states,get,set);
    set(1,nullptr);set(6,reinterpret_cast<void*>(1));set(8,nullptr);set(12,reinterpret_cast<void*>(1));
    set(10,reinterpret_cast<void*>(5));set(11,reinterpret_cast<void*>(6));set(7,reinterpret_cast<void*>(2));set(20,reinterpret_cast<void*>(1));
    constexpr unsigned perBatch=36,points=ragdoll::LiquidDrops::dropVertices,corners=ragdoll::LiquidDrops::dropIndices;
    for(unsigned first=0;first<count;first+=perBatch) {
        const unsigned n=std::min(perBatch,count-first);
        vertices.clear();
        for(unsigned i=first*points;i<(first+n)*points;++i) {
            const auto& v=shape[i];
            vertices.push_back({toRwVector(v.position),toRwVector(v.normal),
                (static_cast<std::uint32_t>(v.color[3])<<24)|(static_cast<std::uint32_t>(v.color[0])<<16)|(static_cast<std::uint32_t>(v.color[1])<<8)|v.color[2]});
        }
        // Every batch starts at vertex 0, and all drops share one index pattern.
        if(address<void* __cdecl(BulletImVertex*,unsigned,RwMatrix*,unsigned)>(bulletImTransform)(vertices.data(),n*points,nullptr,24u)) {
            address<int __cdecl(unsigned,const std::uint16_t*,int)>(bulletImRender)(3u,indices.data(),static_cast<int>(n*corners));
            address<int __cdecl()>(bulletImEnd)();
        }
    }
}
