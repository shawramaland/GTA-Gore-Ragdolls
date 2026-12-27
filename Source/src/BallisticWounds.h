#pragma once
#include "CutSurface.h"
#include "Gore.h"
#include "PlayerWoundSkin.h"

namespace ragdoll {
// CPU-owned attachments only: no native geometry, material or texture ownership.
struct BulletPatchVertex {
    SurfaceBinding binding;
    float x=0,y=0,u=0,v=0,lift=.002f;
    std::array<unsigned char,4> tint{255,255,255,255},fallback{100,8,14,255};
};
struct BulletPatch {
    Part part=Chest;
    std::uint32_t seed=0;
    float radius=.065f;
    SurfaceBinding centre;
    std::vector<BulletPatchVertex> vertices;
    std::vector<std::uint16_t> indices;
    // Denser concentric surface samples retain the small wound's tissue detail.
    std::vector<BulletPatchVertex> detail;
    std::vector<std::uint16_t> detailIndices;
    float snapDistance=0;
    bool onShotLine=false;
    // v0.81: how far the search had to go. 0 the strict rules, 1 and 2 the
    // relaxed ones, 3 the nearest cloth in sight of the shot. `part` is then
    // the part that cloth really belongs to.
    unsigned tier=0;
    WoundSampleRef centreRef;   // triangle of the source mesh under the hole
    PlayerWoundSkin skin;
};
// Drop only triangles crossing a cut. A wound on a detached arm/leg still draws
// when all its influences stay on that same independent branch.
bool bulletBindingVisible(const SurfaceBinding& binding,Part part,CutMask cuts);
std::vector<std::uint16_t> visibleBulletTriangles(const std::vector<BulletPatchVertex>& vertices,
    const std::vector<std::uint16_t>& indices,Part part,CutMask cuts);
struct BulletProjectionOptions {
    float maxSnap=.12f,minFacing=.2f;
    // Only a confirmed incoming weapon contact supplies this world-space line.
    btVector3 shot{0,0,0};
    // v0.72: how much of a triangle's skin weight (0..3) must belong to the
    // struck region. Low-poly clothes often share theirs with the next one.
    float minAffinity=1.2f;
    // v0.81: never give up while the mesh is readable: relax step by step and
    // finally take the nearest visible cloth, in the same call.
    bool always=false;
    // Keep the raised lip on a tracked body (NPCs, seen from farther away).
    bool raised=false;
};
std::optional<BulletPatch> projectBulletPatch(const std::vector<SurfaceBinding>& vertices,
    const std::vector<SurfaceFace>& faces,const Pose& pose,Part part,
    btVector3 point,btVector3 outward,float radius,std::uint32_t seed,CutMask cuts=0,
    BulletProjectionOptions options={},const std::vector<WoundSkinVertex>* skin=nullptr);
// Unsuccessful attempts remain pending, with a short pause and strict cap.
// FrameWork separately limits all actors to one mesh attempt per update.
struct BulletPatchAttempts {
    unsigned count=0;std::uint32_t last=0;
    // v0.81: only an unreadable mesh still needs more than one attempt; after
    // the four quick ones it is looked at again twice a second for a while.
    bool ready(std::uint32_t now) const{return count<slowLimit && (!count || now-last>=(count<limit ? 50u : 500u));}
    static constexpr unsigned slowLimit=24;
    static constexpr unsigned limit=4;
    BulletProjectionOptions begin(std::uint32_t now){last=now;++count;
        BulletProjectionOptions o;o.maxSnap=count>=4 ? .18f : count>=3 ? .16f : .12f;o.minFacing=count>=2 ? .025f : .2f;
        // Last try: the caller aims from the middle of the limb out through the hit.
        if(finalTry())o.minAffinity=.3f;
        return o;}
    bool finalTry() const{return count>=limit;}
};
std::array<unsigned char,4> bulletDetailColor(const BulletPatchVertex& vertex,float age,bool textured);
std::array<unsigned char,4> bulletPatchColor(float x,float y,float age,std::uint32_t seed);
// v0.62: the age-independent part of a stain vertex, and the colour from it.
struct BulletStainShape {bool valid=true;float rr=0,r=0,y=0,core=0,rim=0,below=0,detail=0,wick=0;std::array<float,3> across{};};
BulletStainShape bulletStainShape(float x,float y,std::uint32_t seed);
std::array<unsigned char,4> bulletStainColor(const BulletStainShape& shape,float age,bool liquid=true);
// v0.61: what a drawn wound layer keeps between frames. The colours of a
// wound change with its age (the stain spreads, runs lengthen, it dries), but
// slowly; the shape changes only when the body moves; the visible triangles
// only when a cut is made. v0.60 recomputed all three for every vertex of every
// wound on every frame, about 0.14 ms per wound on a fast PC, and a scene with
// many corpses has up to 32 x 8 wounds.
struct BulletLayerCache {
    std::array<btTransform,PartCount> pose{};
    bool posed=false,keptValid=false,textured=false,liquid=true,tracked=false,keptTracked=false;
    CutMask cuts=0;
    float colouredAge=-1.f;
    unsigned skinRevision=0;
    std::vector<std::uint16_t> kept;
    std::vector<btVector3> positions,normals;          // world space, lift applied
    std::vector<std::array<unsigned char,4>> colours;
    std::vector<BulletStainShape> shapes;   // v0.62: stain layer only
};
// True when every part is within `distance` metres and `angle` radians of
// where it was. A corpse at rest never moves; one that is still settling, or a
// living ped, does.
bool sameBulletPose(const std::array<btTransform,PartCount>& a,const Pose& b,float distance=.0005f,float angle=.002f);
// How often a wound's colours are recomputed: often while the stain is still
// visibly spreading (about the first 25 s), rarely after.
inline float bulletColourInterval(float age){return age<40.f ? .1f : 3.f;}
// Brings `cache` up to date for this layer and returns what changed:
// bit 0 shape, bit 1 colours, bit 2 visible triangles.
unsigned updateBulletLayer(BulletLayerCache& cache,const std::vector<BulletPatchVertex>& vertices,
    const std::vector<std::uint16_t>& indices,const Pose& pose,Part part,CutMask cuts,float age,
    std::uint32_t seed,bool detail,bool textured,bool liquid=true,
    const PlayerWoundSkin* skin=nullptr,float patchRadius=.065f);
// Wasted/hospital recovery can reuse the same player object and clump.
// Clear on the observed transition, even if native pointer identity is unchanged.
struct PlayerWoundLife {
    bool deathObserved=false;
    bool respawned(bool dead,bool alive) {
        if(dead)deathObserved=true;
        return deathObserved && alive;
    }
};
// Independent per-wound timing: no lifetime reset when another bullet lands.
struct BulletBleedClock {
    std::uint32_t born=0,last=0;
    float credit=0;
    unsigned advance(std::uint32_t now,float duration,float rate=2.f);
    bool drip(std::uint32_t now,float duration,unsigned percent,BleedLimiter& body);
};
}
