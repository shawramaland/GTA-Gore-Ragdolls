#pragma once
#include "Ragdoll.h"
#include "BloodArt.h"
#include <functional>
#include <optional>
#include <utility>
namespace ragdoll {
inline constexpr unsigned worldBloodProbeBudget = 56;
struct BloodSurface {btVector3 point{0,0,0},normal{0,0,1};};
struct BloodMarkMesh {
    BloodSurface surface;
    float halfWidth=.5f,halfHeight=.5f;
    std::array<btVector3,25> points;
    std::vector<std::uint16_t> indices;
};
// A small immediate-mode batch keeps 16-bit indices well below device limits.
// Each mark retains its own projected triangles, UVs, alpha and growth.
struct BloodDrawBatch {
    static constexpr unsigned maxMarks=8,maxVertices=maxMarks*25,maxIndices=maxMarks*96;
    static_assert(maxVertices<=256 && maxIndices<=1024);
    std::array<std::uint16_t,maxIndices> indices{};
    unsigned vertexCount=0,indexCount=0;
    void clear(){vertexCount=indexCount=0;}
    bool append(const BloodMarkMesh& mesh,std::uint16_t& base) {
        if(mesh.indices.empty() || mesh.indices.size()>96 || mesh.indices.size()%3 ||
           vertexCount+25>maxVertices || indexCount+mesh.indices.size()>maxIndices)return false;
        for(auto index:mesh.indices)if(index>=25)return false;
        base=static_cast<std::uint16_t>(vertexCount);
        for(auto index:mesh.indices)indices[indexCount++]=base+index;
        vertexCount+=25;return true;
    }
};
using BloodSurfaceProbe=std::function<std::optional<BloodSurface>(const btVector3&,const btVector3&)>;
std::optional<BloodMarkMesh> projectBloodMark(const BloodSurface& surface,float halfWidth,float halfHeight,
    float angle,const BloodSurfaceProbe& probe);
bool sameBloodSurface(const BloodSurface& a,const BloodSurface& b,float radius);
// v0.62: the projectBloodMark angle that turns a mark's +u (the direction the
// spatter art throws its drops) along `direction` on that surface. Empty when
// the direction is (nearly) along the surface normal.
std::optional<float> bloodSpatterAngle(const btVector3& normal,const btVector3& direction);
// v0.63: which decal a bullet hit leaves. wall: the surface faces sideways
// rather than up; amount: hit strength (1.17 normal, 1.8 heavy weapons);
// distance: from the wound to the surface; normalZ: surface normal z.
BloodDecal chooseHitDecal(bool wall,float amount,float distance,float normalZ,std::uint32_t seed,bool liquid=true);
BloodDecal choosePoolDecal(std::uint32_t seed,bool liquid=true);
// Half width (along the travel direction) and half height of a decal mark.
std::pair<float,float> bloodDecalExtent(BloodDecal decal,float amount,std::uint32_t seed);
// v0.63: blood dripping from a moving body leaves a trail instead of a pool:
// drops under someone walking or running, a smear under a body sliding along
// the ground. Each wound is tracked by its own key.
struct BloodTrailStep {
    enum class Kind : unsigned char {Pool,Drops,Smear,Skip};
    Kind kind=Kind::Pool;
    bool fresh=false;
    btVector3 direction{1,0,0};
};
class BloodTrails {
    struct Slot {bool valid=false,marked=false;std::uint32_t key=0,time=0;btVector3 last{0,0,0},mark{0,0,0};};
    std::array<Slot,48> slots_{};
public:
    static constexpr float movingSpeed=.35f,smearHeight=.45f,dropSpacing=.50f,smearSpacing=.40f;
    static constexpr std::uint32_t window=2500;
    void clear(){slots_={};}
    // point: where the drop left the body; floor: where it lands.
    BloodTrailStep drip(std::uint32_t key,const btVector3& point,const btVector3& floor,std::uint32_t now);
};
bool alphaBloodRasterFormat(unsigned format);
float bloodPoolScale(float volume,float age,float maximumRadius);
float bloodMarkAlpha(std::uint32_t now,std::uint32_t touched,float lifetime);
struct WorldBloodEvent {
    btVector3 point{0,0,0},direction{0,0,1};
    std::uint32_t time=0,source=0;
    float amount=1;
    bool drip=false;
    int owner=-1;
    bool resting=false,burstShown=false;
    bool airborne(float height) const {
        return drip && !resting && height>BloodTrails::smearHeight;
    }
    bool needsBurst(std::uint32_t now) const {return !drip && !burstShown && now-time<=80u;}

};
inline unsigned bloodEventProbeReserve(const WorldBloodEvent& event,bool wall,bool pool) {
    return (!event.drip && wall ? 3+24 : 0)+(pool ? 1+24 : 0);
}
class WorldBloodEvents {
    struct Slot {bool valid=false;WorldBloodEvent event;};
    std::array<Slot,64> slots_{};
public:
    void clear(){slots_={};}
    bool push(WorldBloodEvent event);
    bool markBurst(std::uint32_t source,std::uint32_t now);
    std::optional<WorldBloodEvent> pop(std::uint32_t now);
    std::optional<WorldBloodEvent> popForBudget(std::uint32_t now,unsigned probes,bool wall,bool pool);
    unsigned size() const;
};
}
