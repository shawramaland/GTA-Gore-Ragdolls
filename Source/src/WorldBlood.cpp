#include "WorldBlood.h"
#include <algorithm>
#include <cmath>
namespace ragdoll {
namespace {bool finite(const btVector3& v){return std::isfinite(v.length2());}}
std::optional<BloodMarkMesh> projectBloodMark(const BloodSurface& input,float width,float height,float angle,const BloodSurfaceProbe& probe) {
    if(!finite(input.point) || !finite(input.normal) || input.normal.length2()<.0001f || !std::isfinite(width) || !std::isfinite(height) ||
       width<.02f || height<.02f || width>1.5f || height>1.5f || !std::isfinite(angle) || !probe)return {};
    BloodMarkMesh mesh;mesh.surface={input.point,input.normal.normalized()};mesh.halfWidth=width;mesh.halfHeight=height;
    const auto n=mesh.surface.normal;
    auto v=btVector3(0,0,1)-n*n.z();if(v.length2()<.01f)v=btVector3(0,1,0)-n*n.y();
    v.normalize();auto u=v.cross(n).normalized();
    const auto right=u*std::cos(angle)+v*std::sin(angle),up=v*std::cos(angle)-u*std::sin(angle);
    std::array<bool,25> valid{};
    for(unsigned y=0;y<5;++y)for(unsigned x=0;x<5;++x) {
        const unsigned i=y*5+x;const auto plane=input.point+right*((x*.5f-1)*width)+up*((y*.5f-1)*height);
        const auto hit=(x==2 && y==2) ? std::optional<BloodSurface>{mesh.surface} : probe(plane+n*.045f,plane-n*.075f);
        mesh.points[i]=plane;
        if(!hit || !finite(hit->point) || !finite(hit->normal) || hit->normal.length2()<.0001f ||
           hit->normal.normalized().dot(n)<.92f || (hit->point-plane).length2()>.085f*.085f)continue;
        valid[i]=true;mesh.points[i]=hit->point+n*.0025f;
    }
    const float edge2=std::pow(std::sqrt(width*width+height*height)*.65f,2);
    const auto face=[&](unsigned a,unsigned b,unsigned c){
        if(!valid[a] || !valid[b] || !valid[c])return;
        if((mesh.points[a]-mesh.points[b]).length2()>edge2 || (mesh.points[a]-mesh.points[c]).length2()>edge2 || (mesh.points[b]-mesh.points[c]).length2()>edge2)return;
        mesh.indices.insert(mesh.indices.end(),{static_cast<std::uint16_t>(a),static_cast<std::uint16_t>(b),static_cast<std::uint16_t>(c)});
    };
    for(unsigned y=0;y<4;++y)for(unsigned x=0;x<4;++x){const unsigned a=y*5+x;face(a,a+1,a+5);face(a+1,a+6,a+5);}
    if(mesh.indices.empty())return {};return mesh;
}
bool sameBloodSurface(const BloodSurface& a,const BloodSurface& b,float radius) {
    if(!finite(a.point) || !finite(b.point) || !finite(a.normal) || !finite(b.normal) || a.normal.length2()<.0001f || b.normal.length2()<.0001f)return false;
    return (a.point-b.point).length2()<radius*radius && a.normal.normalized().dot(b.normal.normalized())>.96f &&
        std::abs((a.point-b.point).dot(a.normal.normalized()))<.035f;
}
std::optional<float> bloodSpatterAngle(const btVector3& normal,const btVector3& direction) {
    if(!finite(normal) || !finite(direction) || normal.length2()<.0001f)return {};
    const auto n=normal.normalized();
    auto v=btVector3(0,0,1)-n*n.z();if(v.length2()<.01f)v=btVector3(0,1,0)-n*n.y();
    v.normalize();const auto u=v.cross(n).normalized();
    const auto along=direction-n*direction.dot(n);
    if(along.length2()<.0004f)return {};
    return std::atan2(along.dot(v),along.dot(u));
}
namespace {float unit(std::uint32_t seed,unsigned shift){seed^=seed>>15;seed*=0x2c1b3c6du;seed^=seed>>12;return ((seed>>shift)&1023u)/1023.f;}}
BloodDecal chooseHitDecal(bool wall,float amount,float distance,float normalZ,std::uint32_t seed,bool liquid) {
    const float r=unit(seed,0),r2=unit(seed,10);
    const bool heavy=std::isfinite(amount) && amount>=1.5f;
    if(wall) {
        // A farther wall only catches the fine part of the spray.
        if(!(distance<=1.8f))return BloodDecal::Mist;
        const bool vertical=std::abs(normalZ)<.30f;
        if(liquid && vertical && distance<1.45f) {
            const float chance=(heavy?.75f:.56f)*(1.f-.43f*distance);
            if(r<chance)return BloodDecal::WallRun;
            if(heavy)return BloodDecal::Splash;
        }
        if(heavy && distance<1.2f)return vertical && r<.45f ? BloodDecal::WallRun : BloodDecal::Splash;
        if(vertical && distance<.9f && r<.25f)return BloodDecal::WallRun;
        return r2<.5f ? BloodDecal::Spatter : BloodDecal::SpatterWide;
    }
    if(heavy)return r<.5f ? BloodDecal::Splash : r<.75f ? BloodDecal::Spatter : BloodDecal::SpatterWide;
    return r<.4f ? BloodDecal::Spatter : r<.8f ? BloodDecal::SpatterWide : BloodDecal::Mist;
}
BloodDecal choosePoolDecal(std::uint32_t seed,bool liquid) {
    const float r=unit(seed,3);
    if(liquid) {
        constexpr BloodDecal kinds[]{BloodDecal::PoolFlowing,BloodDecal::PoolChannel,
            BloodDecal::PoolLobed,BloodDecal::PoolFork,BloodDecal::PoolRound,BloodDecal::PoolFan};
        return kinds[std::min(5u,static_cast<unsigned>(r*6.f))];
    }
    // v0.63c blood pass: favor non-circular grounded pools. The earlier mix
    // picked PoolRound/PoolLobed too often, which made repeated bleeds look
    // like red blobs or petals. Keep a little variety, but strongly bias the
    // more believable flowing silhouette.
    return r<.08f ? BloodDecal::PoolRound : r<.22f ? BloodDecal::PoolLobed : BloodDecal::PoolFlowing;
}
std::pair<float,float> bloodDecalExtent(BloodDecal decal,float amount,std::uint32_t seed) {
    const float a=std::isfinite(amount) ? std::clamp(amount,0.f,3.f) : 1.f,r=unit(seed,5),r2=unit(seed,15);
    float w=.30f+.14f*a,h=w*(.52f+.12f*r);
    switch(decal) {
        case BloodDecal::PoolRound:
            // Rare fallback: still a pool, but not an oversized near-circle.
            w=.78f+.08f*r;h=w*(.82f+.06f*r2);break;
        case BloodDecal::PoolLobed:
            // Less flower-like by making it flatter and more stretched.
            w=.84f+.08f*r;h=w*(.68f+.10f*r2);break;
        case BloodDecal::PoolFlowing:
            // Main grounded pool: wider than tall, with enough variation that
            // repeated drips do not stamp the same silhouette.
            w=.88f+.08f*a+.08f*r;h=w*(.56f+.12f*r2);break;
        case BloodDecal::PoolFork:w=.93f+.09f*r;h=w*(.64f+.14f*r2);break;
        case BloodDecal::PoolChannel:w=1.f+.06f*r;h=w*(.49f+.16f*r2);break;
        case BloodDecal::PoolFan:w=.89f+.1f*r;h=w*(.74f+.10f*r2);break;
        case BloodDecal::Spatter:break;
        case BloodDecal::SpatterWide:w=.32f+.14f*a;h=w*(.70f+.12f*r);break;
        case BloodDecal::Splash:w=.36f+.14f*a;h=w*(.68f+.10f*r);break;
        case BloodDecal::Mist:w=.50f+.10f*a;h=w*(.60f+.10f*r);break;
        case BloodDecal::WallRun:w=.34f+.10f*a;h=w*(1.05f+.15f*r);break;
        case BloodDecal::Drops:w=.20f+.04f*r;h=w*.60f;break;
        case BloodDecal::Smear:w=.45f+.10f*r;h=w*.55f;break;
        default:break;
    }
    return {std::clamp(w,.05f,1.4f),std::clamp(h,.05f,1.4f)};
}
BloodTrailStep BloodTrails::drip(std::uint32_t key,const btVector3& point,const btVector3& floor,std::uint32_t now) {
    BloodTrailStep step;
    if(!key || !finite(point) || !finite(floor))return step;
    Slot* slot=nullptr;
    for(auto& s:slots_)if(s.valid && s.key==key){slot=&s;break;}
    step.fresh=!slot || now-slot->time>window;
    if(!slot) {
        for(auto& s:slots_)if(!s.valid){slot=&s;break;}
        if(!slot)slot=&*std::max_element(slots_.begin(),slots_.end(),[now](const Slot& a,const Slot& b){return now-a.time<now-b.time;});
        *slot={};
    } else {
        const auto dt=now-slot->time;
        auto flat=point-slot->last;flat.setZ(0);
        if(dt>0 && dt<=window && flat.length()>=movingSpeed*dt*.001f && flat.length2()>.0001f) {
            step.direction=flat.normalized();
            step.kind=point.z()-floor.z()<smearHeight ? BloodTrailStep::Kind::Smear : BloodTrailStep::Kind::Drops;
            const float spacing=step.kind==BloodTrailStep::Kind::Smear ? smearSpacing : dropSpacing;
            auto gap=floor-slot->mark;gap.setZ(0);
            if(slot->marked && gap.length2()<spacing*spacing)step.kind=BloodTrailStep::Kind::Skip;
            else {slot->mark=floor;slot->marked=true;}
        }
    }
    slot->valid=true;slot->key=key;slot->last=point;slot->time=now;
    return step;
}
bool alphaBloodRasterFormat(unsigned format){const unsigned pixel=(format>>8)&15u;return pixel==1u || pixel==3u || pixel==5u;}
float bloodPoolScale(float volume,float age,float maximum) {
    if(!std::isfinite(volume) || !std::isfinite(age) || !std::isfinite(maximum) || maximum<=0)return .14f;
    // A slightly smaller initial footprint with a steadier creep outward looks
    // less like a stamped decal and more like a puddle soaking into the ground.
    const float radius=.080f+.225f*std::sqrt(std::clamp(volume,0.f,12.f))*(.16f+.84f*(1-std::exp(-std::max(0.f,age)*.095f)));
    return std::clamp(radius/maximum,.10f,1.f);
}
float bloodMarkAlpha(std::uint32_t now,std::uint32_t touched,float lifetime) {
    if(!std::isfinite(lifetime) || lifetime<=0)return 0;
    const float age=(now-touched)*.001f;const float fade=std::min(25.f,lifetime*.25f);
    return std::clamp((lifetime-age)/fade,0.f,1.f);
}
bool WorldBloodEvents::push(WorldBloodEvent e) {
    if(!finite(e.point) || !finite(e.direction) || !std::isfinite(e.amount) || e.amount<=0)return false;
    e.amount=std::clamp(e.amount,.05f,3.f);
    const float radius=e.drip ? .15f : .055f;
    for(auto& slot:slots_)if(slot.valid && slot.event.drip==e.drip && e.time-slot.event.time<70u &&
       (e.drip ? e.owner==slot.event.owner : e.source==slot.event.source) && (e.point-slot.event.point).length2()<radius*radius) {
        slot.event.amount=std::min(3.f,slot.event.amount+e.amount);
        slot.event.burstShown|=e.burstShown;
        slot.event.resting|=e.resting;
        return true;
    }
    for(auto& slot:slots_)if(!slot.valid){slot={true,e};return true;}
    if(!e.drip)for(auto& slot:slots_)if(slot.event.drip){slot={true,e};return true;}
    return false;
}
bool WorldBloodEvents::markBurst(std::uint32_t source,std::uint32_t now) {
    // A real hit and its deferred decal may arrive through different hooks.
    // Cover merged shotgun pellets without silencing other actors.
    bool marked=false;
    for(auto& slot:slots_)if(slot.valid && !slot.event.drip && !slot.event.burstShown &&
        slot.event.source==source && now-slot.event.time<70u) {
        slot.event.burstShown=true;
        marked=true;
    }
    return marked;
}
std::optional<WorldBloodEvent> WorldBloodEvents::pop(std::uint32_t now) {
    return popForBudget(now,~0u,true,true);
}
std::optional<WorldBloodEvent> WorldBloodEvents::popForBudget(std::uint32_t now,unsigned probes,bool wall,bool pool) {
    Slot* best=nullptr;
    for(auto& slot:slots_)if(slot.valid) {
        if(now-slot.event.time>800u){slot.valid=false;continue;}
        if(bloodEventProbeReserve(slot.event,wall,pool)>probes)continue;
        if(!best || (best->event.drip && !slot.event.drip) || (best->event.drip==slot.event.drip && now-slot.event.time>now-best->event.time))best=&slot;
    }
    if(!best)return {};best->valid=false;return best->event;
}
unsigned WorldBloodEvents::size() const {unsigned n=0;for(const auto& slot:slots_)n+=slot.valid;return n;}
}
