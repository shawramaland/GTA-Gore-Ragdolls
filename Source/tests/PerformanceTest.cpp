#include "CollisionVertices.h"
#include "FrameWork.h"
#include "PhysicsAllocation.h"
#include <BulletCollision/CollisionDispatch/btCollisionDispatcher.h>
#include <BulletCollision/CollisionDispatch/btCollisionObject.h>
#include <BulletCollision/CollisionShapes/btSphereShape.h>
#include <LinearMath/btPoolAllocator.h>
#include <array>
#include <iostream>
#include <limits>

namespace {bool ok=true;void check(bool condition,const char* why){if(!condition){std::cerr<<"FAIL: "<<why<<'\n';ok=false;}}}
int main() {
    using ragdoll::collisionRefreshDue;using ragdoll::collisionRefreshBefore;
    check(collisionRefreshDue(false,0,0) && !collisionRefreshDue(true,399,8.9f) && collisionRefreshDue(true,400,0) && collisionRefreshDue(true,10,9),"Collision refreshes retain their movement and age triggers");
    check(collisionRefreshBefore(16,50,0,800) && !collisionRefreshBefore(0,800,16,50),"A fast moving body takes priority over a stationary expired sample");
    check(collisionRefreshBefore(0,800,0,400) && !collisionRefreshBefore(0,400,0,800),"The oldest stationary sample goes first without synchronized refresh bursts");
    ragdoll::FrameWork work;
    for(int frame=0;frame<8;++frame) {
        work.beginFrame();unsigned starts=0,refreshes=0,gore=0,wounds=0;
        for(int actor=0;actor<8;++actor){starts+=work.startRagdoll();refreshes+=work.refreshCollision();gore+=work.buildGore();wounds+=work.buildWound();}
        check(starts==1 && refreshes==1 && gore==1 && wounds==1,"A multi-kill cannot build multiple solvers/meshes or refresh several map meshes in one frame");
        check(!work.collisionAvailable(),"A new solver's collision import consumes the background refresh allowance");
    }
    work.beginFrame();check(work.collisionAvailable() && work.buildWound() && work.buildGore(),"Independent effects resume each frame after deferred work");
    struct Face {std::uint16_t v[3];std::uint16_t flags;};static_assert(sizeof(Face)==8);
    const std::array<Face,4> faces{{{{0,1,2},0},{{0,2,3},0},{{0,1,2},0},{{0,2,3},0}}};
    const auto* bytes=reinterpret_cast<const std::byte*>(faces.data());
    check(ragdoll::collisionVertexSpan(bytes,faces.size())==4,"A shared-index COL mesh has a bounded contiguous vertex span");
    check(ragdoll::collisionVertexSpan(nullptr,3)==0 && ragdoll::collisionVertexSpan(bytes,0)==0 && ragdoll::collisionVertexSpan(bytes,32769)==0,"Empty/unsupported face ranges do not dereference native data");
    ragdoll::CollisionVertices cache;cache.reset(4);unsigned decoded=0;
    const auto read=[&](std::size_t index)->std::optional<btVector3>{++decoded;return btVector3(float(index),2,3);};
    for(const auto& face:faces)for(auto index:face.v){const auto* p=cache.get(index,read);check(p && p->x()==float(index),"Cached COL vertices preserve the exact decoded point");}
    check(decoded==4,"Twelve face corners decode and validate only four unique vertices");
    check(!cache.get(4,read) && decoded==4,"Out-of-range vertex indices cannot reach the native accessor");
    cache.reset(4);check(cache.get(0,read) && decoded==5,"A new model/placement discards stale vertex values");
    cache.reset(2);unsigned failures=0;
    const auto invalid=[&](std::size_t index)->std::optional<btVector3>{++failures;if(index==0)return {};return btVector3(std::numeric_limits<float>::quiet_NaN(),0,0);};
    for(int i=0;i<5;++i){check(!cache.get(0,invalid),"Unreadable vertices are skipped");check(!cache.get(1,invalid),"Nonfinite vertices are skipped");}
    check(failures==2,"Invalid shared vertices are rejected once, without repeating unsafe reads");
    cache.reset(65536);check(cache.get(65535,read)!=nullptr,"The full 16-bit COL index range remains supported");
    auto info=ragdoll::ragdollCollisionAllocation();
    btDefaultCollisionConfiguration config(info);btCollisionDispatcher dispatcher(&config);
    auto* pool=config.getPersistentManifoldPool();
    check(pool->getMaxCount()==256 && config.getCollisionAlgorithmPool()->getMaxCount()==256,"Small per-pedestrian worlds avoid the two 4096-slot initial allocations");
    check(!(dispatcher.getDispatcherFlags() & btCollisionDispatcher::CD_DISABLE_CONTACTPOOL_DYNAMIC_ALLOCATION),"Smaller reserves retain Bullet's dynamic overflow fallback");
    btSphereShape shape(.1f);btCollisionObject a,b;a.setCollisionShape(&shape);b.setCollisionShape(&shape);
    std::array<btPersistentManifold*,300> contacts{};
    for(auto& contact:contacts){contact=dispatcher.getNewManifold(&a,&b);check(contact!=nullptr,"Contact pool overflow still allocates a real contact manifold");}
    check(dispatcher.getNumManifolds()==300 && pool->getUsedCount()==256,"Exceeding the initial reserve does not cap or drop contacts");
    for(auto* contact:contacts)if(contact)dispatcher.releaseManifold(contact);
    check(dispatcher.getNumManifolds()==0 && pool->getUsedCount()==0,"Pooled and overflow contacts both release cleanly");
    std::array<void*,300> algorithms{};
    for(auto& algorithm:algorithms){algorithm=dispatcher.allocateCollisionAlgorithm(16);check(algorithm!=nullptr,"Algorithm allocation also overflows the initial reserve safely");}
    check(config.getCollisionAlgorithmPool()->getUsedCount()==256,"Collision algorithms retain heap overflow above their initial pool");
    for(auto* algorithm:algorithms)if(algorithm)dispatcher.freeCollisionAlgorithm(algorithm);
    check(config.getCollisionAlgorithmPool()->getUsedCount()==0,"Both pooled and overflow algorithm allocations release cleanly");
    std::cout<<"Death-work scheduling, COL vertex reuse and physics allocation "<<(ok ? "passed" : "FAILED")<<'\n';return ok ? 0 : 1;
}
