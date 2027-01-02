// v0.85. Blood from explosions and from torn-off pieces (TornBlood.h decides,
// this draws and lands it). Through v0.84 a blast never told the world blood that
// it had hit anybody: no splash on the floor or the walls in either game.
struct TornStats {unsigned blasts=0,cuts=0,trails=0,landings=0,seeps=0,beats=0;std::uint32_t since=0;} tornStats;

// Somebody was killed by a blast. It throws him outward, and his blood with him.
void blastBlood(const btVector3& chest,btVector3 outward,bool torn,std::uint32_t now,int handle) {
    if(!goreSettings.tornBlood || !std::isfinite(chest.length2()))return;
    outward.setZ(0);
    if(!std::isfinite(outward.length2()) || outward.length2()<.0025f)outward=btVector3(std::cos(float(now%628u)*.01f),std::sin(float(now%628u)*.01f),0);
    outward.normalize();
    const auto source=static_cast<std::uint32_t>(handle);
    queueWorldBloodHit(chest,outward+btVector3(0,0,.12f),now,source,1.f,true);
    if(torn) {
        // Torn apart, it goes round him as well, but less far back to the blast.
        const btVector3 side(-outward.y(),outward.x(),0);
        queueWorldBloodHit(chest,outward*-.25f+side+btVector3(0,0,.25f),now,source+1u,.8f,true);
        queueWorldBloodHit(chest-btVector3(0,0,.35f),outward*-.15f-side+btVector3(0,0,.15f),now,source+2u,.8f,true);
    }
    ++tornStats.blasts;
}

// The cut has just been made. Each end lets go of a handful at once.
void beginTornBlood(ActivePed& target,ragdoll::CutMask added,std::uint32_t now) {
    if(!goreSettings.tornBlood || !goreSettings.blood)return;
    if(target.tornId<0)target.tornId=target.handle;
    const bool blast=target.impact.kind==ragdoll::ImpactKind::Explosion;
    for(const auto root:ragdoll::severRoots)if(added&ragdoll::cutBit(root)) {
        target.tornPieces[root]={};++tornStats.cuts;
        // One stump of the body pumps until the pressure is gone.
        if(goreSettings.spurts && !target.tornPulse.active) {
            target.tornPulse={};target.tornPulse.active=true;target.tornPulse.next=now+90u;target.tornStump=root;
        }
        if(!goreSettings.liquidDrops)continue;
        for(const bool fragment:{false,true}) {
            const auto source=woundBloodSource(target,root,fragment);
            auto away=source.normal;
            if(!std::isfinite(away.length2()) || away.length2()<.0001f)away=btVector3(0,0,1);
            liquidDrops.burst(source.point,away.normalized()+btVector3(0,0,.3f),source.point.z()-1.5f,blast ? .75f : .5f,
                goreSettings.bloodAmount*goreSettings.hitSprayPercent*.005f,now^(static_cast<std::uint32_t>(root)*40503u+fragment));
        }
    }
}

// Ground under the flying pieces, for the drops. One question per body now and then.
float tornFloor(ActivePed& target,const btVector3& point,std::uint32_t now) {
    static std::uint32_t frame=0;static unsigned asked=0;
    if(frame!=now){frame=now;asked=0;}
    if((!target.tornFloorAt || now-target.tornFloorAt>140u) && asked<4u) {
        ++asked;target.tornFloorAt=now ? now : 1u;
        const auto kept=worldBloodQueries;worldBloodQueries=1;
        const auto floor=traceBloodSurface(point+btVector3(0,0,.15f),point-btVector3(0,0,14.f));
        worldBloodQueries=kept;
        target.tornFloor=floor ? floor->point.z() : point.z()-14.f;
    }
    return std::min(target.tornFloor,point.z()+.05f);
}

void tickTornBlood(ActivePed& target,std::uint32_t now) {
    if(!goreSettings.tornBlood || !goreSettings.blood || !target.cuts || customReactionsBlocked())return;
    const auto key=static_cast<std::uint32_t>(target.tornId)*2654435761u;
    for(const auto root:ragdoll::severRoots)if(target.cuts&ragdoll::cutBit(root)) {
        auto& end=target.tornPieces[root];
        const auto source=woundBloodSource(target,root,true);
        const auto step=end.advance(source.point,now);
        if(step.trail && goreSettings.liquidDrops) {
            auto away=source.normal;if(!std::isfinite(away.length2()) || away.length2()>4.f)away=btVector3(0,0,0);
            // It leaves with most of the speed of the piece, so it falls in behind.
            liquidDrops.shed(source.point,step.velocity*.72f+away*.6f,tornFloor(target,source.point,now),goreSettings.bloodAmount,key^(now*31u+root));
            ++tornStats.trails;
        }
        if(step.land) {
            auto way=step.velocity;way.setZ(0);
            if(way.length2()<.04f)way=btVector3(source.normal.x(),source.normal.y(),0);
            queueWorldBloodHit(source.point+btVector3(0,0,.12f),way,now,key^root,step.force*.75f,true);
            ++tornStats.landings;
        }
        if(step.seep) {
            bleedAtWound(source.point,now,(key^((root+1u)*0x9e3779b9u))|1u,ragdoll::pieceOwner(target.tornId,root),true);
            ++tornStats.seeps;
        }
    }
    if(target.orphan)target.tornPulse.active=false;
    if(target.tornPulse.active && goreSettings.liquidDrops)
        if(const float strength=target.tornPulse.beat(now,key);strength>0.f) {
            const auto source=woundBloodSource(target,target.tornStump,false);
            if(std::isfinite(source.normal.length2()) && source.normal.length2()>.0001f) {
                liquidDrops.spurt(source.point,source.normal,btVector3(0,0,0),tornFloor(target,source.point,now),strength,goreSettings.bloodAmount*1.3f,key^now);
                ++tornStats.beats;
            }
        }
}
void reportTornBlood(std::uint32_t now) {
    if(!tornStats.since)tornStats.since=now;
    if(now-tornStats.since<5000u)return;
    const auto& s=tornStats;
    if(s.blasts || s.cuts || s.trails || s.landings){char message[230];std::snprintf(message,sizeof(message),
        "Torn blood 5s: %u killed by a blast, %u pieces came off, %u drops left behind in the air, %u splats where pieces landed, %u drips into pools of their own, %u beats from stumps.\r\n",
        s.blasts,s.cuts,s.trails,s.landings,s.seeps,s.beats);log(message);}
    tornStats={};tornStats.since=now;
}
