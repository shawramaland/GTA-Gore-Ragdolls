#include "Ragdoll.h"
#include "MapBounds.h"
#include "EuphoriaTuning.h"
#include "LiveReaction.h"
#include "SkinPose.h"
#include "RagdollPool.h"
#include "Gore.h"
#include "RwGeometry.h"
#include "CorpseHits.h"
#include "WoundSurface.h"
#include "BallisticWounds.h"
#include "LiquidBlood.h"
#include "TornBlood.h"
#include "FluidBlood.h"
#include "TriangleParts.h"
#include "BloodArt.h"
#include "WorldBlood.h"
#include "BloodFlow.h"
#include "CutSurface.h"
#include "WoundAtlas.h"
#include "PlayerDeath.h"
#include "PlayerStunts.h"
#include "RenderStateScope.h"
#include "GraphicsPolicy.h"
#ifdef CLASSIC_GTA3
#include "PrivateBlood.h"
#endif
#include "StoryProtection.h"
#include "MissionCorpse.h"
#include "DeathCapture.h"
#include "RuntimeLifecycle.h"
#include "RiderHandover.h"
#include "MotionGuard.h"
#include "PrivateSurface.h"
#include "CollisionVertices.h"
#include "CollisionCache.h"
#include "FrameWork.h"
#include "ReadableMemory.h"
#include "AdaptiveBudget.h"
#include "WoundedFire.h"
#include "GunLine.h"

#include <windows.h>
#include <MinHook.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <optional>
#include <type_traits>

// English 1.0 PC ABIs checked against Plugin-SDK and the RenderWare headers.
namespace {

struct Ped;
struct Clump;
struct Atomic;
struct Frame;

struct Vec3 { float x, y, z; };
struct RwMatrix {
    Vec3 right;
    std::uint32_t flags;
    Vec3 up;
    std::uint32_t pad1;
    Vec3 at;
    std::uint32_t pad2;
    Vec3 pos;
    std::uint32_t pad3;
};
#ifdef CLASSIC_GTA3
struct Frame {
    std::byte header[4];
    Frame* parent;
    std::byte dirtyLink[8];
    RwMatrix modelling;
    RwMatrix ltm;
    std::byte objectList[8];
    Frame* child;
    Frame* next;
    Frame* root;
};
static_assert(offsetof(Frame, modelling) == 0x10);
static_assert(offsetof(Frame, child) == 0x98);
#endif
using HAnimNode = ragdoll::SkinNode;
struct HAnimHierarchy { int flags, count; };
static_assert(sizeof(HAnimNode) == 16);
struct ColPoint {
    Vec3 point;
    float pad1;
    Vec3 normal;
    float pad2;
    std::byte properties[8];
};
static_assert(sizeof(RwMatrix) == 64);
static_assert(sizeof(ColPoint) == 0x28);

constexpr std::uintptr_t preferredImageBase = 0x400000;
#ifdef CLASSIC_GTA3
constexpr char gameName[] = "GTA III";
constexpr char pluginName[] = "GTAIIIRagdoll";
constexpr std::uintptr_t versionSignature = 0x5C1E70;
constexpr std::uintptr_t inputCall = 0x48E49B;  // CGame::Process in Idle
constexpr std::uintptr_t originalInput = 0x48C850;
constexpr std::uintptr_t newKeyState = 0x6E60D0;
constexpr std::uintptr_t pedRenderEntry = 0x4D03F0;
constexpr std::uintptr_t pedPool = 0x8F2C60;
constexpr std::uintptr_t gameTime = 0x885B48;
constexpr std::uintptr_t userPause = 0x95CD7C;
constexpr std::uintptr_t codePause = 0x95CDB1;
constexpr std::uintptr_t cutsceneRunning = 0x95CCF5;
constexpr std::uintptr_t isPlayerOnMission = 0x439410; // CTheScripts, Plugin-SDK English 1.0.
constexpr std::uintptr_t findNearby = 0x4B2200, playerCentre = 0x4A11C0;
constexpr std::uintptr_t findCollisionModels = 0x4B2A30, getColVertex = 0x411C70;
constexpr std::uintptr_t setMoveState = 0x4C5A30, setMoveAnim = 0x4C5A40;
constexpr std::size_t colSpheresCount = 0x30, colBoxesCount = 0x34, colTrianglesCount = 0x36;
constexpr std::size_t colSpheres = 0x40, colBoxes = 0x48, colVertices = 0x4C, colTriangles = 0x50;
constexpr std::uintptr_t getPedHandle = 0x4A1A80, getPedByHandle = 0x4A1AA0;
constexpr std::uintptr_t isOnScreen = 0x474CC0, getPlayer = 0x4A1150;
constexpr std::uintptr_t setDead = 0x4D3970, verticalLine = 0x4B0DE0;
constexpr std::uintptr_t inflictDamage = 0x4EA420, triggerExplosion = 0x4B1140;
constexpr std::uintptr_t reindexPhysical = 0x495540, updateMatrix = 0x4B8EC0, updateFrame = 0x474330;
constexpr std::uintptr_t clearSight = 0x4AEAA0, worldSphere = 0x4B4710, collidingEntity = 0x34C;
constexpr std::uintptr_t modelInfoTableOperand = 0x40A597;
constexpr std::size_t colBounds = 0x14;
constexpr std::size_t sectorEntries = 0xE4;
constexpr float worldMinX = -2000.f, worldMaxX = 2000.f;
constexpr std::size_t pedState = 0x224, pedHealth = 0x2C0, pedInVehicle = 0x314;
constexpr std::size_t pedArmour = 0x2C4;
constexpr std::size_t pedMoveState = 0x22C;
constexpr unsigned runMoveState = 3;
constexpr std::uintptr_t mainAssociation = 0x4056D0;
constexpr std::uintptr_t firstAssociation = 0x4031B0;
constexpr std::size_t associationFlags = 0x30;
using AnimationFlags = unsigned;
constexpr std::size_t moveSpeed = 0x78, lastWeapon = 0x51E;
constexpr std::size_t collisionEntity = 0x110;
constexpr unsigned dyingState = 48, deadState = 49;
constexpr unsigned airborneState = 35, fallingState = 36;
constexpr unsigned getUpState = 37;
constexpr std::uintptr_t setFall = 0x4D09B0, setGetUp = 0x4D0F20;
constexpr std::size_t pedStandingFlags=0x154;
constexpr std::size_t pedGetUpTimer=0x4C8;
constexpr unsigned firstGun = 2, lastGun = 7, driveBy = 19, rammed = 16, runOver = 17;
constexpr unsigned explosionWeapon = 18, rocketWeapon = 8;
constexpr unsigned shotgun = 4, lastShotgun = 4;
#else
constexpr char gameName[] = "Vice City";
constexpr char pluginName[] = "ViceCityRagdoll";
constexpr std::uintptr_t versionSignature = 0x667BF0;
// The call to CPad::UpdatePads inside CGame::Process. Hook it directly so
// plugins wrapping CGame::Process at its outer call site can still run.
constexpr std::uintptr_t inputCall = 0x4A4412;
constexpr std::uintptr_t originalInput = 0x4AB6C0;
constexpr std::uintptr_t newKeyState = 0x7D15A8;
constexpr std::uintptr_t renderCall = 0x4FE216;
constexpr std::uintptr_t pedPool = 0x97F2AC;
constexpr std::uintptr_t gameTime = 0x974B2C;
constexpr std::uintptr_t userPause = 0xA10B36;
constexpr std::uintptr_t codePause = 0xA10B76;
constexpr std::uintptr_t cutsceneRunning = 0xA10AB2;
constexpr std::uintptr_t isPlayerOnMission = 0x44FE30; // CTheScripts, Plugin-SDK English 1.0.
constexpr std::uintptr_t findNearby = 0x4D6B90, playerCentre = 0x4BC020;
constexpr std::uintptr_t findCollisionModels = 0x4D6370, getColVertex = 0x416B40;
constexpr std::uintptr_t setMoveState = 0x50D110, setMoveAnim = 0x50CD50;
constexpr std::size_t colSpheresCount = 0x28, colBoxesCount = 0x2A, colTrianglesCount = 0x2C;
constexpr std::size_t colSpheres = 0x34, colBoxes = 0x3C, colVertices = 0x40, colTriangles = 0x44;
constexpr std::uintptr_t getPedHandle = 0x4C0020, getPedByHandle = 0x4C0000;
constexpr std::uintptr_t isOnScreen = 0x4885D0, getPlayer = 0x4BC120;
constexpr std::uintptr_t setDead = 0x4F6430, verticalLine = 0x4D8B00;
constexpr std::uintptr_t inflictDamage = 0x525B20, triggerExplosion = 0x4D82D0;
constexpr std::uintptr_t worldProcess = 0x4D7500;
constexpr std::uintptr_t reindexPhysical = 0x4BAEE0, updateMatrix = 0x4DF8F0, updateFrame = 0x489360;
constexpr std::uintptr_t clearSight = 0x4DA560, worldSphere = 0x4D3F40, collidingEntity = 0x3F8, removeWeaponModel = 0x4FFD80;
constexpr std::uintptr_t modelInfoTableOperand = 0x40B824;
constexpr std::size_t colBounds = 0x10;
constexpr std::size_t sectorEntries = 0xDC;
constexpr float worldMinX = -2400.f, worldMaxX = 1600.f;
constexpr std::size_t pedState = 0x244, pedHealth = 0x354, pedInVehicle = 0x3AC;
constexpr std::size_t pedArmour = 0x358;
constexpr std::size_t pedMoveState = 0x24C;
constexpr unsigned runMoveState = 4;
constexpr std::uintptr_t mainAssociation = 0x407660;
constexpr std::uintptr_t firstAssociation = 0x402E20;
constexpr std::size_t associationFlags = 0x2E;
using AnimationFlags = unsigned short;
constexpr std::size_t moveSpeed = 0x70, lastWeapon = 0x598;
constexpr std::size_t collisionEntity = 0x108;
constexpr unsigned dyingState = 54, deadState = 55;
constexpr unsigned airborneState = 41, fallingState = 42;
constexpr unsigned getUpState = 43;
constexpr std::uintptr_t setFall = 0x4FD9F0, setGetUp = 0x4FCF60;
constexpr std::size_t pedStandingFlags=0x14C;
constexpr std::size_t pedGetUpTimer=0x538;
constexpr std::size_t pedVehicle=0x3A8,vehicleDriver=0x1A8,vehicleDamageImpulse=0x104;
constexpr std::uintptr_t vehicleAppearance=0x5BAA80,knockOutCar=0x585F20,knockOffBike=0x613920;
constexpr unsigned firstGun = 17, lastGun = 29, driveBy = 42, rammed = 39, runOver = 40;
constexpr unsigned explosionWeapon = 41, rocketWeapon = 16;
constexpr unsigned shotgun = 19, lastShotgun = 21;
#endif
constexpr std::uintptr_t standardKeys = newKeyState + 0x18;
constexpr std::size_t maxNearbyPeds = 64;
constexpr float nearbyRadius = 20.f;
constexpr int maxBones = 64;
constexpr int maxSimulations = 16;   // v0.73: 12 still cut short 12 of 42 last moments in one gang war
constexpr int maxTrackedPeds = 256;
constexpr int maxDamageRecords = 64;
constexpr unsigned hitRecordLifetime = 2400u;
constexpr int localSpaceMatrices = 0x4000;
static_assert(maxBones == ragdoll::MaxSkinBones);

using Render = void (__thiscall*)(Ped*);
using Damage = bool (__thiscall*)(Ped*, Ped*, unsigned, float, unsigned, unsigned char);
using Explosion = void (__cdecl*)(const Vec3&, float, float, Ped*, bool);
using AtomicVisitor = Atomic* (__cdecl*)(Atomic*, void*);
Render originalRender = nullptr;
#ifdef CLASSIC_GTA3
bool rigidRendererHooked = false;
bool installRigidRenderer();
#endif
Damage originalDamage = nullptr;
Explosion originalExplosion = nullptr;
#ifndef CLASSIC_GTA3
void (__cdecl* originalWorldProcess)() = nullptr;
bool worldSyncActive = false;
Render originalPedRender = nullptr;
bool weaponScopeActive = false;
#endif
HMODULE gameModule = nullptr;
char pluginPath[MAX_PATH]{};
char logPath[MAX_PATH]{};
bool pluginInstalled=false;
ragdoll::RuntimeLifecycle runtimeLifecycle;
thread_local const char* nativeTeardownBoundary="none";
struct NativeTeardownScope {const char* previous;explicit NativeTeardownScope(const char* name):previous(nativeTeardownBoundary){nativeTeardownBoundary=name;}~NativeTeardownScope(){nativeTeardownBoundary=previous;}};
void installLifecycleHooks();
void installRiderHooks();
void noteSeatedRiderDamage(Ped* ped,Ped* source,unsigned weapon,float amount,unsigned piece,unsigned char direction);

template<class T>
const T& field(const Ped* ped, std::size_t offset) {
    return *reinterpret_cast<const T*>(reinterpret_cast<const std::byte*>(ped) + offset);
}

bool imageCode(std::uintptr_t location, std::size_t size);
bool customReactionsBlocked();
bool customPedAllowed(Ped* ped);
bool dyingOrDead(Ped* ped);
bool customPoseAllowed(Ped* ped);

template<class T>
T* address(std::uintptr_t location) {
    return reinterpret_cast<T*>(location);
}

btVector3 toVector(Vec3 v) { return {v.x, v.y, v.z}; }
Vec3 toRwVector(const btVector3& v) { return {v.x(), v.y(), v.z()}; }

bool readTransform(const RwMatrix& m, btTransform& result) {
    const btMatrix3x3 basis(m.right.x, m.up.x, m.at.x,
                            m.right.y, m.up.y, m.at.y,
                            m.right.z, m.up.z, m.at.z);
    const auto determinant = basis.determinant();
    if (!(determinant > .1f && determinant < 8.f) ||
        !std::isfinite(m.pos.x) || !std::isfinite(m.pos.y) || !std::isfinite(m.pos.z)) return false;
    btQuaternion rotation;
    basis.getRotation(rotation);
    const auto length = rotation.length2();
    if (!(length > .1f && length < 8.f)) return false;
    result = btTransform(rotation.normalized(), toVector(m.pos));
    return true;
}

void writeTransform(RwMatrix& matrix, const btTransform& pose) {
    matrix.right = toRwVector(pose.getBasis().getColumn(0));
    matrix.up = toRwVector(pose.getBasis().getColumn(1));
    matrix.at = toRwVector(pose.getBasis().getColumn(2));
    matrix.pos = toRwVector(pose.getOrigin());
    // rwMATRIXTYPEORTHONORMAL. Clear the internal identity bit for the new pose.
    matrix.flags = 3;
}

void log(const char* message) {
    if (!logPath[0]) return;
    // Opened once. Opening and closing it for every line, over 300 lines in five
    // seconds of a big fight, cost far more than writing. What WriteFile takes
    // is safe with Windows even if the game crashes right after.
    static HANDLE file = INVALID_HANDLE_VALUE;
    if (file == INVALID_HANDLE_VALUE)
        file = CreateFileA(logPath, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return;
    DWORD written = 0;
    WriteFile(file, message, static_cast<DWORD>(std::strlen(message)), &written, nullptr);
}

bool readRegion(std::uintptr_t at, ragdoll::MemoryRegion& out) {
    MEMORY_BASIC_INFORMATION region{};
    if (!VirtualQuery(address<const void>(at), &region, sizeof(region)) || region.State != MEM_COMMIT ||
        (region.Protect & (PAGE_GUARD | PAGE_NOACCESS))) return false;
    constexpr DWORD writable = PAGE_READWRITE | PAGE_WRITECOPY |
                               PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
    out.begin = reinterpret_cast<std::uintptr_t>(region.BaseAddress);
    out.end = out.begin + region.RegionSize;
    out.write = (region.Protect & writable) != 0;
    out.read = (region.Protect & (writable | PAGE_READONLY | PAGE_EXECUTE_READ)) != 0;
    return out.end > out.begin;
}
// Always asks Windows: for the crash handler.
bool accessibleNow(const void* pointer, std::size_t bytes) {
    const auto at = reinterpret_cast<std::uintptr_t>(pointer); ragdoll::MemoryRegion region;
    return pointer && readRegion(at, region) && region.read && at <= region.end && bytes <= region.end - at;
}
ragdoll::ReadableMemory readableMemory;
bool accessible(const void* pointer, std::size_t bytes, bool write = false) {
    // One thread, the game's own. Any other thread gets an answer of its own.
    static const DWORD home = GetCurrentThreadId();
    if (GetCurrentThreadId() != home) {
        ragdoll::MemoryRegion region; const auto at = reinterpret_cast<std::uintptr_t>(pointer);
        return pointer && readRegion(at, region) && (write ? region.write : region.read) && at <= region.end && bytes <= region.end - at;
    }
    return readableMemory.test(reinterpret_cast<std::uintptr_t>(pointer), bytes, write, GetTickCount(), readRegion);
}

// v0.84: switching a hook on stops every thread of the game, and finding them
// means asking Windows for the threads of every running program. Two dozen of
// those in a row were a pause of 1.5 s at the start. They go on in one step now.
bool hooksTogether=false;unsigned hooksWaiting=0;
MH_STATUS enableHook(void* at) {
    if(!hooksTogether)return MH_EnableHook(at);
    const auto status=MH_QueueEnableHook(at);if(status==MH_OK)++hooksWaiting;return status;
}
void enableWaitingHooks() {
    hooksTogether=false;if(!hooksWaiting)return;
    const auto status=MH_ApplyQueued();
    if(status!=MH_OK){char line[120];std::snprintf(line,sizeof(line),"Hooks could not be switched on together: %s.\r\n",MH_StatusToString(status));log(line);}
}

#include "game/CrashDiagnostics.inl"
#include "game/PerformanceRuntime.inl"

bool imageCode(std::uintptr_t location, std::size_t size);
#include "game/Skeleton.inl"

#include "game/GoreRender.inl"

using Stage = ragdoll::RagdollStage;

struct ShotStaggerPose {
    ragdoll::Pose pose;
    ragdoll::PoseTips tips;
    btVector3 root;
};

struct HitNotice {
    Ped* ped = nullptr;
    Clump* clump = nullptr;
    int handle = -1;
    std::uint32_t time = 0;
    ragdoll::Impact impact{};
    bool fatal = false;
    bool groundedAtImpact = false;
    bool queued = false;
    // v0.58: the pose captured in the instant before a fatal bullet. The
    // death is only noticed at the next render, a frame into the game's own
    // death animation; the ragdoll starts from this instead.
    std::optional<ShotStaggerPose> deathSeed;
    std::uint32_t deathSeedAt = 0;
    bool drawn = false;
    bool feetCaptured = false;
    bool floorChecked = false;
    bool loggedRaisedFoot = false;
    bool loggedNativeLayer = false;
    bool loggedRunInterruption = false;
    std::uint32_t balanceTime = 0;
    std::uint32_t lastPushTime = 0;
    ragdoll::BalanceRecovery balance;
    std::optional<ragdoll::Pose> lastPose;
    ragdoll::PoseMotion lastMotion;
    std::uint32_t lastPoseAt = 0;
    ragdoll::PoseTips lastTips;
    btVector3 poseRoot{0, 0, 0};
    ragdoll::CutMask goreCuts=0;
    std::optional<btTransform> goreHead;
    btVector3 goreHeadRoot{0,0,0};
    std::optional<ShotStaggerPose> shotStagger;

    bool staggering(std::uint32_t now) const {
        return shotStagger && !balance.fallRequested && (now - time) * .001f < ragdoll::shotStaggerLimit;
    }

    void cancelStagger() {
        shotStagger.reset();
        feetCaptured = false;
        balance.shotCollapse = false;
    }
};
std::array<HitNotice, maxDamageRecords> hits;
std::size_t nextHit = 0;

struct BumpContact {
    Ped* ped = nullptr;
    Clump* clump = nullptr;
    int handle = -1;
    std::uint32_t seenAt = 0;
    ragdoll::ShoulderContact contact;
};
std::array<BumpContact, maxDamageRecords> bumpContacts;

BumpContact& contactFor(Ped* ped, int handle, std::uint32_t now) {
    auto* clump = field<Clump*>(ped, 0x4C);
    auto slot = std::find_if(bumpContacts.begin(), bumpContacts.end(), [&](const auto& item) {
        return item.ped == ped && item.clump == clump && item.handle == handle;
    });
    if (slot == bumpContacts.end()) {
        slot = std::max_element(bumpContacts.begin(), bumpContacts.end(), [&](const auto& a, const auto& b) {
            return now - a.seenAt < now - b.seenAt;
        });
        *slot = {ped, clump, handle, now};
    } else if (now - slot->seenAt > 250u) {
        slot->contact = {};
    }
    return *slot;
}

HitNotice* recentHit(Ped* ped, std::uint32_t now) {
    const auto clump = field<Clump*>(ped, 0x4C);
    for (auto& hit : hits) {
        if (hit.ped == ped && hit.clump == clump && now - hit.time < hitRecordLifetime) return &hit;
    }
    return nullptr;
}

void rememberHit(Ped* ped, int handle, std::uint32_t time, const ragdoll::Impact& impact,
                 bool fatal, bool groundedAtImpact) {
    if (!customPedAllowed(ped)) return;
    auto* slot = recentHit(ped, time);
    if (slot && slot->handle == handle && !slot->queued && impact.buckshot && slot->impact.buckshot &&
        time - slot->lastPushTime < 60u) {
        const float before = slot->impact.strength;
        slot->impact.strength = std::min(1.f, before + impact.strength * .35f);
        slot->fatal |= fatal;
        slot->groundedAtImpact |= groundedAtImpact;
        if (slot->feetCaptured && !slot->balance.fallRequested) {
            const float extra = slot->impact.strength - before;
            if (impact.direction.length2() > .001f) slot->balance.momentum += impact.direction.normalized() * extra;
            slot->balance.strain = std::min(2.f, slot->balance.strain + extra);
        }
        return;
    }
    if (slot && slot->handle == handle && !slot->queued && slot->staggering(time) &&
        impact.kind == ragdoll::ImpactKind::Gunshot) {
        ragdoll::addBalancePush(slot->balance, impact);
        slot->impact = impact;
        slot->fatal |= fatal;
        slot->lastPushTime = time;
        return;
    }
    const bool balanceHit = impact.kind == ragdoll::ImpactKind::Shove || impact.kind == ragdoll::ImpactKind::Gunshot;
    if (slot && slot->handle == handle && !fatal && !slot->fatal && !slot->queued &&
        groundedAtImpact && balanceHit && slot->feetCaptured && !slot->balance.returningToGait &&
        (!slot->balance.stopped || slot->balance.catchBlocked) &&
        time - slot->time < ragdoll::liveReactionDuration(slot->impact.kind, &slot->balance) * 1000.f) {
        ragdoll::addBalancePush(slot->balance, impact);
        slot->impact = impact;
        slot->time = time - 80u;
        slot->lastPushTime = time;
        log("Additional push added to the current balance recovery.\r\n");
        return;
    }
    std::optional<ragdoll::Pose> carriedPose;
    ragdoll::PoseTips carriedTips;
    ragdoll::PoseMotion carriedMotion;
    btVector3 carriedRoot(0, 0, 0);
    std::uint32_t carriedAt = 0;
    auto carriedImpact=impact;
    if (slot && slot->handle == handle && !slot->fatal && !slot->queued && balanceHit &&
        groundedAtImpact && slot->lastPose && time - slot->lastPoseAt <= 120u) {
        carriedPose = slot->lastPose;
        carriedTips = slot->lastTips;
        carriedMotion = slot->lastMotion;
        carriedRoot = slot->poseRoot;
        carriedAt = slot->lastPoseAt;
        ragdoll::carryReactionControl(carriedImpact,slot->balance);
    }
    if (!slot) {
        slot = &hits[nextHit];
        nextHit = (nextHit + 1) % hits.size();
    }
    *slot = {ped, field<Clump*>(ped, 0x4C), handle, time, carriedImpact, fatal, groundedAtImpact};
    slot->lastPushTime = time;
    if (carriedPose) {
        slot->lastPose = carriedPose;
        slot->lastTips = carriedTips;
        slot->lastMotion = carriedMotion;
        slot->poseRoot = carriedRoot;
        slot->lastPoseAt = carriedAt;
    }
    if (!fatal && impact.kind == ragdoll::ImpactKind::Shove) {
        char message[80];
        std::snprintf(message, sizeof(message), "New push strength %.2f: starting balance recovery.\r\n", impact.strength);
        log(message);
    }
}

struct ActivePed {
    int handle;
    Ped* ped;
    Clump* clump;
#ifdef CLASSIC_GTA3
    std::array<RigidNode, maxBones> frames;
#endif
    HAnimHierarchy* hierarchy = nullptr;
    ragdoll::SkinBindings bindings;
    int count;
    std::unique_ptr<ragdoll::Ragdoll> physics;
    ragdoll::Pose pose;
    ragdoll::PoseTips tips;
    ragdoll::Impact impact;
    btVector3 nativeAnchor;
    std::uint32_t queuedAt;
    std::uint32_t captureReadyAt = 0;
    std::uint32_t stillSince = 0;
    std::uint32_t wakeCheckAt = 0, solverAt=0, vehicleSampleAt=0;
    bool background=false, vehicleNearby=false, vehicleSampled=false;
    bool simulationStarted = false;
    bool manual;
    bool player = false;
    ragdoll::PlayerDeathGuard playerDeath;
    bool riderFlight=false;
    bool playerStunt=false;
    ragdoll::PlayerStuntGuard playerStuntGuard;
    std::uint32_t playerGroundedAt=0;
    bool playerSyncFailed=false;
    bool missionCorpse=false;
    ragdoll::MissionCorpseGuard missionCorpseGuard;
    bool living = false;
    bool loggedStagger = false, loggedStaggerEnd = false, loggedGround = false, loggedFlail = false;
    bool loggedDying = false, loggedDyingEnd = false, dyingCut = false, poseRetried = false;   // v0.72
    bool loggedKnees = false;unsigned bracesSeen = 0;   // v0.73
    float dyingSeen = 0.f, dyingCrawled = 0.f;
    bool loggedRoll = false;
    bool loggedEdge = false, loggedSceneryRefused = false;
    // v0.58 living stagger: simulated while the game still has the ped in its
    // ordinary standing state (standingPhase). Only if the body goes down is
    // the native fall state set, and from there it is the old living fall.
    bool livingStagger = false, standingPhase = false, loggedLivingShot = false, loggedStaggerStart = false;
    std::uint32_t lastLivingShot = 0, standingEndedAt = 0;
    unsigned staggerSteps = 0;
    ragdoll::WoundedFire returnShot;
    bool nativeFallen = false;
    float standingHeight = 1.f;
    std::uint32_t recoveryAt = 0;
    ragdoll::Pose recoveryFrom;
    ragdoll::Pose fallSeed;
    ragdoll::PoseTips seedTips;
    ragdoll::PoseMotion initialMotion;
    bool useTransitionPose = false;
    std::uint32_t transitionPoseAt = 0;
    bool groundedAtImpact = false;
    bool drawCapturedPose = false;
    Stage stage = Stage::WaitingForSlot;
    bool drewPose = false;
    bool loggedVehicleContact = false, loggedGrip=false, loggedCarProfile=false;
    bool loggedWorldContact = false;
    bool loggedWorldMesh = false;
    std::uint32_t worldSampleAt = 0;
    bool worldSampled=false;
    std::uint32_t groundSampleAt = 0;
    bool groundSampled=false,groundMissing=false,loggedGroundRefresh=false;
    ragdoll::LostBody lost;
    btVector3 worldSampleCentre{0, 0, 0};
    bool partialWorld = false;   // v0.60: first import used a smaller radius; full one due soon
    bool loggedAnchor = false;
    ragdoll::CutMask requestedCuts=0,cuts=0,pendingCutKick=0;
    std::optional<btTransform> goreHead;
    btVector3 goreHeadRoot{0,0,0};
    std::unique_ptr<GoreGraphics> goreGraphics;
    ragdoll::BodyCalibration bodyCalibration;
    bool hasCalibration=false;
    ragdoll::BleedLimiter dripLimiter;
    ragdoll::GoreBloodClock bleedClock;
    std::uint32_t bleedAt=0;
    unsigned nextCutDrip=0;
    // v0.85: torn ends. Kept apart from `handle`, which ends with the native corpse.
    int tornId=-1;
    std::array<ragdoll::TornEnd,ragdoll::PartCount> tornPieces;
    ragdoll::ArterialPulse tornPulse;ragdoll::Part tornStump=ragdoll::Chest;
    float tornFloor=-1e9f;std::uint32_t tornFloorAt=0;
    std::array<btVector3,ragdoll::PartCount> cutSockets,cutBodyNormals,cutLimbNormals;
    struct ShotWound { bool valid=false; ragdoll::Part part=ragdoll::Chest; btVector3 local{0,0,0}; ragdoll::BulletBleedClock bleed; };
    std::array<ShotWound,4> shotWounds;
    unsigned nextShotWound=0;
    std::uint32_t lastCorpseShot=0;
    struct PendingShot { bool valid=false; ragdoll::Part part=ragdoll::Chest; btVector3 point{0,0,0},direction{0,1,0};float impulse=0;bool severing=false; } pendingShot;
    std::optional<ragdoll::Impact> pendingSeveringShot;
    bool orphan=false;
    std::uint32_t fragmentTouched=0;
};
ragdoll::RagdollPool<ActivePed, maxTrackedPeds, maxSimulations> activePeds;
unsigned activeRecordCount(){unsigned n=0;for(const auto& a:activePeds)n+=a!=nullptr;return n;}
unsigned simulatedRecordCount(){return static_cast<unsigned>(activePeds.simulationCount());}
ragdoll::DeathCaptureHistory<maxTrackedPeds> renderedDeaths;

// v0.73: blood in the air, shared by wounds and impacts.
ragdoll::LiquidDrops liquidDrops;
struct LiquidStats { unsigned streams=0,noStream=0,redirected=0,pulsing=0,beats=0,drips=0,fromTip=0,peak=0; } liquidStats;
void bleedAtWound(const btVector3& point,std::uint32_t now,std::uint32_t trail,int owner,bool resting);
void queueWorldBloodHit(const btVector3& point,const btVector3& direction,std::uint32_t now,std::uint32_t source,float strength,bool burstShown=false);
struct ActivePed;
void beginTornBlood(ActivePed& target,ragdoll::CutMask added,std::uint32_t now);
void tickTornBlood(ActivePed& target,std::uint32_t now);
bool nativeSmallBloodArtReady=false,nativeLargeBloodArtReady=false;
#define CLASSIC_PLUGIN_VERSION "v0.85"
// v0.83: the hand of everybody drawn in one of our poses, for the shots he fires.
ragdoll::DrawnGuns drawnGuns;
struct GunLineStats {unsigned shots=0,turned=0;float degrees=0;std::uint32_t since=0;} gunLineStats;
#include "game/GoreSettings.inl"

ragdoll::StoryProtection storyProtection;
struct MissionCorpseVisit { Ped* ped=nullptr; Clump* clump=nullptr; int handle=-1; };
std::array<MissionCorpseVisit,maxTrackedPeds> missionCorpseVisits{};
std::size_t missionCorpseVisitCount=0;
struct MissionHitNotice {
    Ped* ped=nullptr; Clump* clump=nullptr; int handle=-1;
    std::uint32_t time=0;
    ragdoll::Impact impact;
    std::optional<ShotStaggerPose> seed;
    bool fatal=false,drawn=false;
    std::uint32_t seedAt=0;
};
std::array<MissionHitNotice,maxDamageRecords> missionHits{};
std::size_t nextMissionHit=0;

ragdoll::StorySnapshot nativeStorySnapshot() {
    ragdoll::StorySnapshot state;
    state.worldReady=accessible(address<const void>(pedPool),sizeof(void*)) && *address<void*>(pedPool);
    if (!state.worldReady) return state;
    state.cutscene=!accessible(address<const void>(cutsceneRunning),1) || *address<const bool>(cutsceneRunning);
    if (!state.cutscene || (goreSettings.fullMissionEffects && goreSettings.missionRagdolls)) {
        static const bool available=imageCode(isPlayerOnMission,1);
        state.missionKnown=available;
        if (available) state.onMission=address<bool __cdecl()>(isPlayerOnMission)();
    }
    return state;
}

bool customReactionsBlocked() {
    if(!runtimeLifecycle.accepting())return true;
    return storyProtection.observe(nativeStorySnapshot(),goreSettings.missionProtection,goreSettings.missionRagdolls,
        goreSettings.fullMissionEffects);
}

bool customPedAllowed(Ped* ped) {
    if (!ped || customReactionsBlocked() || !accessible(ped,0x161)) return false;
    return storyProtection.allowsActor(field<unsigned char>(ped,0x160),
        ped==address<Ped* __cdecl()>(getPlayer)(),goreSettings.missionProtection);
}

bool scriptPedProtected(Ped* ped) {
    return ped && accessible(ped,0x161) && storyProtection.protectsNativeControl(field<unsigned char>(ped,0x160),
        ped==address<Ped* __cdecl()>(getPlayer)(),goreSettings.missionProtection);
}

bool missionVisualActorAllowed(Ped* ped) {
    if(!ped || customReactionsBlocked() || !accessible(ped,pedInVehicle+1))return false;
    return storyProtection.allowsMissionVisual(field<unsigned char>(ped,0x160),
        ped==address<Ped* __cdecl()>(getPlayer)(),goreSettings.missionProtection) &&
        !field<bool>(ped,pedInVehicle);
}
bool missionCorpseAllowed(Ped* ped) {
    if (!missionVisualActorAllowed(ped)) return false;
    const auto health=field<float>(ped,pedHealth);
    return storyProtection.allowsMissionCorpse(field<unsigned char>(ped,0x160),
        ped==address<Ped* __cdecl()>(getPlayer)(),dyingOrDead(ped),
        goreSettings.missionProtection) && std::isfinite(health) && health<=0.f &&
        !field<bool>(ped,pedInVehicle);
}
bool customPoseAllowed(Ped* ped) { return customPedAllowed(ped) || missionVisualActorAllowed(ped); }

MissionHitNotice* recentMissionHit(Ped* ped,std::uint32_t now) {
    for(auto& hit:missionHits) if(hit.ped==ped && now-hit.time<800u &&
        hit.clump==field<Clump*>(ped,0x4C) &&
        address<Ped* __cdecl(int)>(getPedByHandle)(hit.handle)==ped)return &hit;
    return nullptr;
}

bool ownsNativePed(const ActivePed& target) {
    return target.ped && *address<void*>(pedPool) && address<Ped* __cdecl(int)>(getPedByHandle)(target.handle)==target.ped &&
        accessible(target.ped,0x50) && field<Clump*>(target.ped,0x4C)==target.clump;
}

bool retainFragments(ActivePed& target,std::uint32_t now) {
    if(target.missionCorpse || !fragmentRendererActive || !target.goreGraphics || !target.goreGraphics->visibleParts() || !target.simulationStarted ||
       target.living || target.player || !*address<void*>(pedPool))return false;
    target.orphan=true;target.ped=nullptr;target.clump=nullptr;target.handle=-1;
    target.fragmentTouched=now; // Give debris its full lifetime after native cleanup.
    target.stage=target.physics ? Stage::Running : Stage::Retained;
    log("Native corpse removed: detached pieces retained independently.\r\n");return true;
}

bool queueLivingFall(HitNotice& hit);
bool queueLivingStagger(HitNotice& hit, const ShotStaggerPose& seed, const btVector3& approach, std::uint32_t now, const ragdoll::WoundedFire& shot);
// v0.58: what a living body has left in its legs, from its health. About a
// third of full health is where it stops being able to catch itself.
float livingStrength(Ped* ped) {
    const float health = field<float>(ped, pedHealth);
    return .05f + .85f * (std::isfinite(health) ? std::clamp(health / 100.f, 0.f, 1.f) : 1.f);
}

void releaseLivingFall(ActivePed& target) {
    if (!target.living || !target.nativeFallen || !*address<void*>(pedPool)) return;
    const auto getPed = address<Ped* __cdecl(int)>(getPedByHandle);
    if (getPed(target.handle) == target.ped && !scriptPedProtected(target.ped) &&
        (!target.playerStunt || (field<unsigned char>(target.ped,pedStandingFlags)&1u)) && field<Clump*>(target.ped, 0x4C) == target.clump &&
        field<unsigned>(target.ped, pedState) == fallingState && imageCode(setGetUp, 1)) {
        address<void __thiscall(Ped*)>(setGetUp)(target.ped);
    }
}

void translateReactionPose(ragdoll::Pose& pose, ragdoll::PoseTips& tips, const btVector3& displacement) {
    for (auto& bone : pose) bone.getOrigin() += displacement;
    tips.leftHand += displacement;
    tips.rightHand += displacement;
    tips.leftFoot += displacement;
    tips.rightFoot += displacement;
}

bool seedRecentReaction(ActivePed& target, const HitNotice& hit) {
    if (!customPedAllowed(target.ped)) return false;
    if (!hit.lastPose || target.queuedAt - hit.lastPoseAt > 120u) return false;
    const auto displacement = toVector(field<Vec3>(target.ped, 0x34)) - hit.poseRoot;
    if (!(displacement.length2() < 2.f * 2.f)) return false;
    target.fallSeed = *hit.lastPose;
    target.seedTips = hit.lastTips;
    target.initialMotion = hit.lastMotion;
    target.transitionPoseAt = hit.lastPoseAt;
    translateReactionPose(target.fallSeed, target.seedTips, displacement);
    target.useTransitionPose = true;
    ragdoll::carryReactionControl(target.impact, hit.balance);
    return true;
}

#include "game/PoseRender.inl"

#include "game/GoreRuntime.inl"
#include "game/BulletWoundsRuntime.inl"
#include "game/NativeBloodRuntime.inl"

#include "game/MotionGuardRuntime.inl"
#include "game/MotionSync.inl"

bool firearmWeapon(unsigned weapon) {
    const bool common = (weapon >= firstGun && weapon <= lastGun) || weapon == driveBy;
#ifdef CLASSIC_GTA3
    return common || weapon == 13;
#else
    return common || weapon == 32 || weapon == 33 || weapon == 35;
#endif
}

// The weapon remains entirely game-owned, including ammo and rate of fire.
#ifdef CLASSIC_GTA3
constexpr bool iiiGuns=true;
constexpr unsigned gunSlots=13, gunInventory=0x35C, gunCurrent=0x498;
#else
constexpr bool iiiGuns=false;
constexpr unsigned gunSlots=10, gunInventory=0x408, gunCurrent=0x504;
#endif
std::optional<ragdoll::EquippedGun> readEquippedGun(Ped* ped) {
    if (!accessible(ped,gunCurrent+1)) return {};
    const auto slot=field<unsigned char>(ped,gunCurrent);
    if (slot>=gunSlots) return {};
    const auto offset=gunInventory+slot*0x18;
    return ragdoll::EquippedGun{slot,field<unsigned>(ped,offset),field<unsigned>(ped,offset+4),
        field<unsigned>(ped,offset+8),field<unsigned>(ped,offset+12),field<unsigned>(ped,offset+16)};
}
ragdoll::Grip equippedGrip(Ped* ped) {
    const auto gun=readEquippedGun(ped);
    return gun ? ragdoll::weaponGrip(iiiGuns,gun->kind,gun->total) : ragdoll::Grip::None;
}

ragdoll::Part woundPart(unsigned piece) {
    using namespace ragdoll;
    constexpr std::array<Part, 7> parts{Chest, Hips, LeftUpperArm, RightUpperArm, LeftThigh, RightThigh, Head};
    return piece < parts.size() ? parts[piece] : Chest;
}

ragdoll::Impact blastImpact(btVector3 direction, float strength) {
    direction.setZ(0);
    direction = direction.length2() > .001f ? direction.normalized() : btVector3(0, 1, 0);
    return {ragdoll::ImpactKind::Explosion, direction,
            direction * (2.f + 5.5f * strength) + btVector3(0, 0, 1.4f + 4.5f * strength), strength};
}

ragdoll::Impact readImpact(Ped* ped, const btVector3& origin, bool manual) {
    using Kind = ragdoll::ImpactKind;
    const auto away = toVector(field<Vec3>(ped, 0x34)) - origin;
    auto velocity = toVector(field<Vec3>(ped, moveSpeed)) * 50.f;
    if (!(velocity.length2() < 6400.f)) velocity.setZero();
    auto direction = btVector3(away.x(), away.y(), 0.f);
    const btVector3 travel(velocity.x(), velocity.y(), 0.f);
    const auto speed = travel.length();
    if (manual) return {Kind::Shove, direction, btVector3(0, 0, 0), .45f};

    const auto weapon = field<unsigned char>(ped, lastWeapon);
    if (goreExplosiveWeapon(weapon)) {
        return blastImpact(speed > .3f ? travel : direction, .52f);
    }
    const bool vehicle = weapon == rammed || weapon == runOver;
    if (speed > (vehicle ? .30f : .85f)) direction = travel;
    if (vehicle) {
        float impactSpeed = speed;
        const auto* source = field<Ped*>(ped, collisionEntity);
        if (accessible(source, moveSpeed + sizeof(Vec3)) && (field<unsigned char>(source, 0x50) & 7u) == 2u) {
            auto sourceVelocity = toVector(field<Vec3>(source, moveSpeed)) * 50.f;
            sourceVelocity.setZ(0);
            const auto speedSquared = sourceVelocity.length2();
            if (speedSquared > impactSpeed * impactSpeed && speedSquared < 6400.f) {
                impactSpeed = sourceVelocity.length();
                if (speed < .30f) direction = sourceVelocity;
            }
        }
        const float strength = std::clamp(impactSpeed * .18f, .30f, 1.f);
        if (speed < .30f && direction.length2() > .01f) {
            velocity = direction.normalized() * std::min(impactSpeed, 7.f);
        }
        return {Kind::Vehicle, direction, velocity * .48f, strength};
    }
    const auto limited = speed > 1.4f ? velocity * (1.4f / speed) : velocity;
    const bool heavy = weapon >= shotgun && weapon <= lastShotgun;
    auto result = ragdoll::Impact{firearmWeapon(weapon) ? Kind::Gunshot : Kind::Collapse,
                                 direction, limited, heavy ? .85f : .35f};
    result.buckshot = heavy;
    return result;
}

struct BlastContext {
    btVector3 centre{0, 0, 0};
    bool active = false;
};
thread_local BlastContext blastContext;

void __cdecl explosionHook(const Vec3& point, float radius, float power, Ped* creator, bool processBomb) {
    const auto previous = blastContext;
    blastContext = {toVector(point), true};
    originalExplosion(point, radius, power, creator, processBomb);
    blastContext = previous;
}

#include "game/CorpseWeapons.inl"
#include "game/WoundedFire.inl"
#include "game/WorldBloodRuntime.inl"
#include "game/TornBloodRuntime.inl"
#ifdef CLASSIC_GTA3
#include "game/PrivateBloodIII.inl"
#endif

#include "game/Damage.inl"
#include "game/NativeGraphicsRelease.inl"

void installHitHooks() {
#ifdef CLASSIC_GTA3
    goreNativeReady=false;
#endif
    const auto initialized = MH_Initialize();
    if (initialized != MH_OK && initialized != MH_ERROR_ALREADY_INITIALIZED) {
        log("Damage hook could not initialize; using observed deaths.\r\n");
        return;
    }
    // Keep native callbacks valid for the game's lifetime, including under ASI loaders
    // that support unloading plugins while the game is running.
    HMODULE module = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                           reinterpret_cast<LPCWSTR>(&damageHook), &module)) return;
    void* trampoline = nullptr;
#ifdef CLASSIC_GTA3
    if (goreSettings.enabled && goreSettings.dismember && imageCode(0x4EAEE0,5) &&
        MH_CreateHook(address<void>(0x4EAEE0),reinterpret_cast<void*>(&removePartHook),&trampoline)==MH_OK) {
        originalRemovePart=reinterpret_cast<RemovePart>(trampoline);
        goreNativeReady=enableHook(address<void>(0x4EAEE0))==MH_OK;
    }
    if(goreSettings.enabled && goreSettings.dismember)log(goreNativeReady ? "Native dismemberment handover hook is running.\r\n" :
                          "Native dismemberment handover unavailable; custom cuts disabled.\r\n");
#endif
    if (imageCode(inflictDamage, 5) &&
        MH_CreateHook(address<void>(inflictDamage), reinterpret_cast<void*>(&damageHook), &trampoline) == MH_OK) {
        originalDamage = reinterpret_cast<Damage>(trampoline);
        if (enableHook(address<void>(inflictDamage)) == MH_OK) {
            log("Native damage hook is running.\r\n");
        } else {
            log("Native damage hook could not be enabled.\r\n");
        }
    } else {
        log("Native damage hook unavailable; using observed deaths.\r\n");
    }
    if (imageCode(triggerExplosion, 5) &&
        MH_CreateHook(address<void>(triggerExplosion), reinterpret_cast<void*>(&explosionHook), &trampoline) == MH_OK) {
        originalExplosion = reinterpret_cast<Explosion>(trampoline);
        if (enableHook(address<void>(triggerExplosion)) == MH_OK) log("Native blast origin hook is running.\r\n");
    }
#ifndef CLASSIC_GTA3
    if (imageCode(worldProcess, 5) &&
        MH_CreateHook(address<void>(worldProcess), reinterpret_cast<void*>(&worldProcessHook), &trampoline) == MH_OK) {
        originalWorldProcess = reinterpret_cast<void (__cdecl*)()>(trampoline);
        worldSyncActive = enableHook(address<void>(worldProcess)) == MH_OK;
    }
#endif
    installLifecycleHooks();
    installRiderHooks();
    if(!goreSettings.enabled)return;
    bulletWoundReady=imageCode(bulletImTransform,1) && imageCode(bulletImEnd,1) && imageCode(bulletImRender,1);
    log(bulletWoundReady ? "Visible bullet wounds enabled: layered tissue detail, surface snapping and independent slow bleeding.\r\n" : "Visible bullet wounds unavailable: immediate renderer ABI missing.\r\n");
    installGraphicsReleaseObservers();
    installCorpseHooks();
    installNativeBloodHooks();
    installFluidBloodHooks();
#ifdef CLASSIC_GTA3
    if(goreSettings.privateBlood && goreGraphicsAPIEnabled)installPrivateBloodIII();
#endif
    if(!goreSettings.lazyScene)installFragmentRenderer();
    if(goreSettings.wallSplatter || goreSettings.growingPools) {
        char message[200];std::snprintf(message,sizeof(message),"World blood %s: wall splatter %d, growing pools %d, max %u marks, %u seconds; %u surface probes/update.\r\n",fragmentRendererActive ? "enabled" : (fragmentRendererTried ? "scene pass unavailable" : "waiting for the first effect"),goreSettings.wallSplatter,goreSettings.growingPools,goreSettings.maxBloodDecals,goreSettings.bloodDecalSeconds,ragdoll::worldBloodProbeBudget);log(message);
    }
}

#include "game/SimulationStart.inl"
#include "game/Scenery.inl"
bool beginSimulation(ActivePed& target) {
    if (customReactionsBlocked() || (!target.orphan && !(target.missionCorpse ?
        missionCorpseAllowed(target.ped) : customPedAllowed(target.ped))) ||
        !keepMissionCorpse(target,*address<const std::uint32_t>(gameTime))) return false;
    NativePhase phase("ragdoll initialization",target.ped,target.handle,target.player);
    if(target.player && !keepPlayerRagdoll(target,*address<const std::uint32_t>(gameTime)))return false;
    const auto hips = target.pose[ragdoll::Hips].getOrigin();
    if (!target.orphan && !((hips - toVector(field<Vec3>(target.ped, 0x34))).length2() < 9.f)) {
        log("Ragdoll skipped: skeleton is outside the pedestrian's position.\r\n");
        return false;
    }
    btVector3 groundPoint, groundNormal;
    const bool hasGround=sampleGround(hips,groundPoint,groundNormal,512.f);
    if (!hasGround && (target.player || target.living)) {
        log("Ragdoll skipped: no suitable ground under the selected pedestrian.\r\n");
        return false;
    }
    if(!hasGround) {
        // Constructor requires a plane frame, but this placeholder is removed
        // before any step. Real scenery and gravity remain active; no invented
        // floor can suspend the body where it was shot.
        groundNormal={0,0,1};groundPoint=hips-btVector3(0,0,4);
        log("NPC death floor unavailable: starting unsupported ragdoll with gravity and scenery collision.\r\n");
    }
    auto initialImpact=target.impact;
    if(!hasGround)initialImpact.continuingFall=true;
    initialImpact.severingCuts=0;
    if (!target.simulationStarted && initialImpact.kind==ragdoll::ImpactKind::Gunshot)
        initialImpact.severingCuts=target.cuts;
    if(target.pendingSeveringShot) {initialImpact.continuingFall=true;initialImpact.severingCuts=0;}
    // v0.42 behaviour layer. A living fall stays conscious; a fresh fatal hit on
    // a grounded body, including a script NPC, can stagger inside physics.
    // Full mission effects protects the native root separately from animation.
    initialImpact.vitality = target.living ? 1.f : 0.f;
    initialImpact.stagger = hasGround && !target.simulationStarted && !target.orphan && !target.missionCorpse &&
        (!target.living || target.livingStagger) && target.groundedAtImpact && !initialImpact.continuingFall && !target.cuts &&
        (initialImpact.kind == ragdoll::ImpactKind::Gunshot || initialImpact.kind == ragdoll::ImpactKind::Shove);
    if (target.living && target.livingStagger) initialImpact.reflexStrength = livingStrength(target.ped);
    if (!target.living && !target.simulationStarted && !target.orphan && !target.missionCorpse && !initialImpact.stagger &&
        (initialImpact.kind == ragdoll::ImpactKind::Gunshot || initialImpact.kind == ragdoll::ImpactKind::Shove)) {
        // v0.58: say why a fatal hit goes straight to the fall.
        log(!hasGround ? "Stagger not requested: no floor under the body.\r\n" :
            target.cuts ? "Stagger not requested: the hit severed a limb.\r\n" :
            initialImpact.continuingFall ? "Stagger not requested: the body was already falling.\r\n" :
            !target.groundedAtImpact ? "Stagger not requested: the ped was not on its feet when hit.\r\n" :
                                       "Stagger not requested.\r\n");
    }
    target.physics = std::make_unique<ragdoll::Ragdoll>(target.pose, groundNormal, groundPoint, initialImpact,
                                                     &target.tips, &target.initialMotion,
                                                     target.hasCalibration ? &target.bodyCalibration : nullptr);
    if(!hasGround)target.physics->disableGroundPlane();
    target.groundSampled=false;
    syncGroundSupport(target,true);
    target.bodyCalibration=target.physics->calibration(); target.hasCalibration=true;
    target.physics->detach(target.cuts&~target.pendingCutKick,!target.simulationStarted);
    if(target.pendingSeveringShot) {
        target.physics->severingShot(*target.pendingSeveringShot);
        target.pendingSeveringShot.reset();
    }
    if (initialImpact.severingCuts) log("Severing gunshot momentum shared with torso and detached branch.\r\n");
    if(target.pendingShot.valid) {
        target.physics->hit(target.pendingShot.part,target.pendingShot.point,target.pendingShot.direction,target.pendingShot.impulse,
                            target.pendingShot.severing);
        target.pendingShot.valid=false;
    }
    // Restore old islands first, deliver the pending hit while its new branch
    // is still attached, then sever that branch. Retained debris stays isolated.
    target.physics->detach(target.pendingCutKick,true);target.pendingCutKick=0;
    if (target.initialMotion.valid) log("Animation limb motion carried into ragdoll.\r\n");
    // v0.60: 5 m now (the body's feet, the floor, a wall it may hit, an edge
    // within reach); the full 10 m on a later frame.
    syncWorldColliders(target, true, 5.f);
    target.nativeAnchor = target.orphan ? btVector3(0,0,0) : toVector(field<Vec3>(target.ped, 0x34)) - bodyCentre(target.pose);
    if (!(target.nativeAnchor.length2() < .64f)) target.nativeAnchor.setZero();
    if (target.living) {
        if(!target.playerStunt && !target.riderFlight)target.standingHeight = std::clamp(toVector(field<Vec3>(target.ped, 0x34)).z() - groundPoint.z(), .65f, 1.30f);
        // v0.58: a living stagger that the physics accepted keeps the ped in
        // its ordinary native state. In the native fall state the game tests
        // bullets against a lying collision model, and a standing, stumbling
        // body could then not be shot again.
        target.standingPhase = target.livingStagger && field<unsigned>(target.ped,pedState) < airborneState &&
            target.physics->fallFeedback().behaviour == ragdoll::Behaviour::Stagger;
        if (target.standingPhase) {
            target.nativeFallen = false;
            char message[160];
            std::snprintf(message, sizeof(message),
                          "Living stagger started: surviving hit simulated on the body (strength %.2f, moving %.1f m/s).\r\n",
                          initialImpact.reflexStrength, target.physics->fallFeedback().startSpeed);
            log(message);
        } else {
        if (!scriptPedProtected(target.ped) && ((!target.playerStunt && !target.riderFlight) || field<unsigned>(target.ped,pedState)!=fallingState))
            address<void __thiscall(Ped*, int, int, unsigned char)>(setFall)(target.ped, 2000, 27, 1);
        target.nativeFallen = field<unsigned>(target.ped, pedState) == fallingState;
        if (!target.nativeFallen) {
            log("Living ragdoll skipped: native fall state was unavailable.\r\n");
            return false;
        }
        log(target.livingStagger ? "Living stagger could not start standing: living fall started with health preserved.\r\n" :
                                   "Living ragdoll started with health preserved.\r\n");
        }
    }
    if (!target.orphan && !target.player && !target.missionCorpse && !scriptPedProtected(target.ped) && target.manual && !dyingOrDead(target.ped)) {
        address<void __thiscall(Ped*)>(setDead)(target.ped);
    }
#ifndef CLASSIC_GTA3
    if(!target.orphan && !target.missionCorpse)ensureWeaponScope(target.ped);
    if (!target.orphan && !target.player && !target.missionCorpse && !scriptPedProtected(target.ped) && !target.living && !weaponScopeActive && field<Atomic*>(target.ped, 0x1F0) && imageCode(removeWeaponModel, 1)) {
        // Retail SetDead still handles pickups from inventory. This removes
        // the held model early when another renderer prevents scope hooking.
        address<void __thiscall(Ped*, int)>(removeWeaponModel)(target.ped, -1);
    }
#endif
    target.stage = Stage::Running;
    target.solverAt=*address<const std::uint32_t>(gameTime);
    target.vehicleSampled=target.vehicleNearby=target.background=false;
    target.simulationStarted = true;
    target.stillSince = 0;
    switch (target.impact.kind) {
        case ragdoll::ImpactKind::Gunshot:
            log("Ragdoll started: gunshot reaction.\r\n");
            log("Shot fall: carried muscle reserve, contact support and per-arm landing targets.\r\n");
            break;
        case ragdoll::ImpactKind::Vehicle: log("Ragdoll started: vehicle reaction.\r\n"); break;
        case ragdoll::ImpactKind::Shove: log("Ragdoll started: shove reaction.\r\n"); break;
        case ragdoll::ImpactKind::Collapse: log("Ragdoll started: collapse.\r\n"); break;
        case ragdoll::ImpactKind::Explosion: log("Ragdoll started: blast launch.\r\n"); break;
    }
    if (target.player) log(target.playerStunt ? "Living player ragdoll started; physical travel drives the native player position.\r\n" : "Player death ragdoll started.\r\n");
    return true;
}

struct ObservedPeds {
    std::array<int, maxNearbyPeds> alive{};
    std::size_t count = 0;
};
ObservedPeds previousPeds;
int previousPlayer = -1;
bool playerWasAlive = false;

bool updateStoryProtection() {
    customReactionsBlocked();
    if (storyProtection.resetPending()) {
        // Do not teleport, resurrect, force an animation or write objectives.
        // A native fall already requested in free roam can finish natively.
        for (auto& active:activePeds) active.reset();
        hits.fill({}); bumpContacts.fill({}); previousPeds.count=0;
        previousPlayer=-1; playerWasAlive=false;
        renderedDeaths.clear();
        missionCorpseVisits.fill({});missionCorpseVisitCount=0;
        missionHits.fill({});
        storyProtection.recordsCleared();
    }
    static std::optional<ragdoll::StoryBlock> reported;
    static bool reportedMission=false;
    if (!reported || *reported!=storyProtection.reason() || reportedMission!=storyProtection.onMission()) {
        reported=storyProtection.reason();
        reportedMission=storyProtection.onMission();
        log(storyProtection.blocked() ? "Story protection: custom reactions suspended (" :
                                     "Story protection: custom reactions enabled (");
        log(*reported==ragdoll::StoryBlock::None && reportedMission ?
            (goreSettings.fullMissionEffects ? "full mission effects" : "guarded mission mode") :
            ragdoll::storyBlockName(*reported)); log(").\r\n");
    }
    if (storyProtection.blocked()) return true;
    renderedDeaths.prune([](const ragdoll::DeathCaptureKey& key) {
        auto* ped=reinterpret_cast<Ped*>(key.actor);
        return *address<void*>(pedPool) && address<Ped* __cdecl(int)>(getPedByHandle)(key.handle)==ped &&
            accessible(ped,pedInVehicle+1) && field<Clump*>(ped,0x4C)==reinterpret_cast<Clump*>(key.clump) &&
            dyingOrDead(ped) && std::isfinite(field<float>(ped,pedHealth)) && field<float>(ped,pedHealth)<=0.f;
    });
    // Reuse visit capacity after native deletion/revival instead of exhausting
    // a once-per-mission table during long story sessions.
    std::size_t retained=0;
    for(std::size_t i=0;i<missionCorpseVisitCount;++i) {
        const auto& visit=missionCorpseVisits[i];
        if(!visit.ped)continue;
        if(address<Ped* __cdecl(int)>(getPedByHandle)(visit.handle)==visit.ped &&
           accessible(visit.ped,pedInVehicle+1) && field<Clump*>(visit.ped,0x4C)==visit.clump &&
           dyingOrDead(visit.ped) && std::isfinite(field<float>(visit.ped,pedHealth)) &&
           field<float>(visit.ped,pedHealth)<=0.f)missionCorpseVisits[retained++]=visit;
    }
    missionCorpseVisitCount=retained;
    const auto now=*address<const std::uint32_t>(gameTime);
    for(auto& hit:missionHits) if(hit.ped && (now-hit.time>=800u ||
        address<Ped* __cdecl(int)>(getPedByHandle)(hit.handle)!=hit.ped ||
        !missionVisualActorAllowed(hit.ped) || field<Clump*>(hit.ped,0x4C)!=hit.clump))hit={};
    // A script may claim an ambient character without setting the global
    // mission flag. Draw/damage hooks skip it immediately; retire its records.
    for (auto& active:activePeds)
        if (active && !active->orphan && ownsNativePed(*active) &&
            ((active->missionCorpse && !keepMissionCorpse(*active,*address<const std::uint32_t>(gameTime))) ||
             (!active->missionCorpse && !customPedAllowed(active->ped)))) active.reset();
    for (auto& hit:hits) if (hit.ped && !customPedAllowed(hit.ped)) hit={};
    for (auto& bump:bumpContacts) if (bump.ped && !customPedAllowed(bump.ped)) bump={};
    return false;
}

bool queueRecordedDeath(HitNotice& hit, Ped* player, std::uint32_t now,bool rendered=false) {
    if (!customPedAllowed(hit.ped)) return false;
    const auto handoffLimit = hit.shotStagger ? static_cast<unsigned>(ragdoll::shotStaggerLimit * 1000.f) + 400u : 800u;
    if (!player || !hit.ped || !hit.fatal || hit.queued || hit.staggering(now) || now - hit.time >= handoffLimit) return false;
    const auto getPed = address<Ped* __cdecl(int)>(getPedByHandle);
    if (getPed(hit.handle) != hit.ped || field<Clump*>(hit.ped, 0x4C) != hit.clump ||
        field<bool>(hit.ped, pedInVehicle)) {
        hit.queued = true;
        return false;
    }
    if (!dyingOrDead(hit.ped)) return false;
    const auto origin = toVector(field<Vec3>(player, 0x34));
    if (hit.ped != player && !ragdoll::deathCaptureInRange(rendered,
        (toVector(field<Vec3>(hit.ped,0x34))-origin).length2())) {
        return false;
    }
    hit.queued=queueRagdoll(hit.ped,hit.handle,origin,false,hit.ped==player);
    return hit.queued;
}

void queueRecordedDeaths(Ped* player, std::uint32_t now) {
    if (!*address<void*>(pedPool)) return;
    for (auto& hit : hits) queueRecordedDeath(hit, player, now);
}

#include "game/Vehicles.inl"

// Spread idle car lookups over many updates. Handle pending shots and
// newly detached pieces before traffic, even if a recent probe was empty.
void pollRetained(std::uint32_t now) {
    ragdoll::OldestProbes<ActivePed,8> probes;
    if(!activePeds.hasSimulationSlot()) return;
    for(auto& a:activePeds) {
        if(!a || a->stage!=Stage::Retained || a->player || a->missionCorpse) continue;
        if(a->requestedCuts!=a->cuts || a->pendingCutKick || a->pendingShot.valid) {
            wakeRetainedCorpse(*a,now);
            if(!activePeds.hasSimulationSlot()) return;
        } else probes.offer(*a, now-a->wakeCheckAt);
    }
    const unsigned limit=workBudget.probeLimit();
    for(unsigned i=0;i<limit && probes.entries[i].actor;++i)
        wakeRetainedCorpse(*probes.entries[i].actor,now);
}

void assignSimulationDetail(Ped* player,std::uint32_t now) {
    const auto root=player ? toVector(field<Vec3>(player,0x34)) : btVector3(0,0,0);
    struct Item { ActivePed* actor; float distance2; };
    std::array<Item,maxSimulations> sorted{};
    unsigned count=0;
    for(auto& a:activePeds) if(a && a->physics) {
        a->background=false;
        if(!player || !workBudget.reduced() || count>=sorted.size()) {
            a->physics->setBackgroundSolver(false);
            continue;
        }
        const auto d=(a->pose[ragdoll::Hips].getOrigin()-root).length2();
        unsigned i=count++;
        while(i && sorted[i-1].distance2>d) {sorted[i]=sorted[i-1];--i;}
        sorted[i]={a.get(),d};
    }
    for(unsigned i=0;i<count;++i) {
        auto& a=*sorted[i].actor;
        const auto& state=a.physics->fallFeedback();
        const bool quiet=state.behaviour==ragdoll::Behaviour::Passive || state.behaviour==ragdoll::Behaviour::Legacy;
        const bool protectedBody=a.player || a.living || a.missionCorpse || a.playerStunt || a.riderFlight ||
            a.pendingShot.valid || (a.lastCorpseShot && now-a.lastCorpseShot<500u) || a.pendingCutKick;
        a.background=workBudget.distant(i,sorted[i].distance2,protectedBody,now-a.solverAt,
            state.velocity.length2(), quiet && !a.groundMissing && !state.overVoid && !a.vehicleNearby) &&
            a.physics->hasStaticSupport();
        a.physics->setBackgroundSolver(a.background);
    }
}

#include "game/NearbyPeds.inl"
#include "game/PlayerStuntsRuntime.inl"
#include "game/RiderRuntime.inl"
#include "game/LifecycleRuntime.inl"

#include "game/FrameInput.inl"
#include "game/PedRecovery.inl"
#include "game/FallDiagnostics.inl"
#include "game/SimulationUpdate.inl"

void __cdecl inputHook() {
    address<void __cdecl()>(originalInput)();
    NativePhase inputPhase("plugin update");
    if(!runtimeLifecycle.accepting())return;
    PerformanceScope updateCost(PerfArea::Update);
    readableMemory.forget();
    frameWork.beginFrame();
    closeFrameCosts();
    static bool firstTick = true;
    if (firstTick) {
        firstTick = false;
        log("Input hook is running.\r\n");
        LARGE_INTEGER t0{},t1{},t2{},t3{};QueryPerformanceCounter(&t0);
        loadGoreSettings();
        QueryPerformanceCounter(&t1);
        hooksTogether=true;
        installHitHooks();
#ifdef CLASSIC_GTA3
        installRigidRenderer();
#endif
        QueryPerformanceCounter(&t2);
        enableWaitingHooks();
        QueryPerformanceCounter(&t3);
        const double unit=performanceSecondsPerTick()*1000.0;
        char line[150];std::snprintf(line,sizeof(line),"Start: settings %.0f ms, preparing hooks %.0f ms, switching on %u hooks %.0f ms.\r\n",
            (t1.QuadPart-t0.QuadPart)*unit,(t2.QuadPart-t1.QuadPart)*unit,hooksWaiting,(t3.QuadPart-t2.QuadPart)*unit);log(line);
    }
    static std::uint32_t lastTime = 0;
    const auto now = *address<const std::uint32_t>(gameTime);
    const auto elapsed = now - lastTime;
    reportPerformance(now);
    if (lastTime && now < lastTime && lastTime - now > 1000u) resetForClockChange();
    lastTime = now;
    pruneBulletWounds(now);
    if(goreSettings.nativeBloodTextures)applyNativeBloodLook(now);

    auto input = readFrameInput();
    auto& [pressTest, pressReset, pressGore, gameJ] = input;
    if (updateStoryProtection()) {
        playerStuntDetector.reset();
        clearPendingRiders();
        if (pressTest || pressGore) log("Test skipped: story protection is active.\r\n");
        return;
    }
    if(!storyProtection.allowsDebugTests()) {
        if(pressTest || pressGore)log("Test skipped: debug damage tests are disabled during missions.\r\n");
        pressTest=false;pressGore=false;
    }

    refreshActivePeds(now);
    if (pressTest) log(gameJ ? "J detected by the game.\r\n" : "J detected by Windows.\r\n");
    if (*address<const bool>(userPause) || *address<const bool>(codePause)) {
        playerStuntDetector.reset();
        if (pressTest || pressGore) log("Test skipped: game is paused.\r\n");
        return;
    }
    if (*address<const bool>(cutsceneRunning) && !(goreSettings.fullMissionEffects && goreSettings.missionRagdolls)) {
        previousPeds.count = 0;
        playerWasAlive = false;
        if (pressTest || pressGore) log("Test skipped: cutscene is running.\r\n");
        return;
    }

#ifdef CLASSIC_GTA3
    if(goreSettings.privateBlood)updatePrivateBloodIII(now);
#endif
    if (pressReset) releaseForResetKey();
    updatePlayerAndNearbyPeds(input, now);
    scheduleSimulation(now);
    updateWorldBlood(now);
    pollRetained(now);
    updateSimulatedPeds(now, elapsed);
#ifdef CLASSIC_GTA3
    // The GTA III input hook runs after the native world update.
    syncRagdollPositions();
    syncRecoverySteps();
#else
    if (!worldSyncActive) {
        syncRagdollPositions();
        syncRecoverySteps();
    }
#endif
    if (elapsed && elapsed<250u) updateWoundedFire(now);
}

#include "game/PedRender.inl"

bool imageCode(std::uintptr_t location, std::size_t size) {
    // The game's own code stays where it is: one yes is enough.
    struct Known { std::uintptr_t at = 0; std::size_t size = 0; };
    static thread_local std::array<Known, 64> known{};
    auto& slot = known[(location >> 4) & 63u];
    if (slot.at == location && size <= slot.size && gameModule) return true;
    MEMORY_BASIC_INFORMATION region{};
    if (!VirtualQuery(address<const void>(location), &region, sizeof(region)) ||
        region.AllocationBase != gameModule || region.State != MEM_COMMIT ||
        (region.Protect & (PAGE_GUARD | PAGE_NOACCESS))) return false;
    const auto begin = reinterpret_cast<std::uintptr_t>(region.BaseAddress);
    constexpr DWORD executable = PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
    const bool ours = (region.Protect & executable) && location >= begin &&
           location - begin <= region.RegionSize && size <= region.RegionSize - (location - begin);
    if (ours) slot = {location, size};
    return ours;
}

std::uintptr_t callTarget(std::uintptr_t site) {
    if (!imageCode(site, 5) || *address<const unsigned char>(site) != 0xE8) return 0;
    std::uint32_t displacement;
    std::memcpy(&displacement, address<const void>(site + 1), sizeof(displacement));
    return site + 5 + displacement;
}

bool redirectCall(std::uintptr_t site, std::uintptr_t target) {
    auto* instruction = address<void>(site);
    DWORD previous = 0;
    if (!VirtualProtect(instruction, 5, PAGE_EXECUTE_READWRITE, &previous)) return false;
    const auto displacement = static_cast<std::uint32_t>(target - (site + 5));
    std::memcpy(address<void>(site + 1), &displacement, sizeof(displacement));
    FlushInstructionCache(GetCurrentProcess(), instruction, 5);
    DWORD discarded = 0;
    VirtualProtect(instruction, 5, previous, &discarded);
    return true;
}

#ifdef CLASSIC_GTA3
constexpr std::uintptr_t fragmentSceneCall=0x48E5F9,fragmentStateGet=0x5A4410,fragmentStateSet=0x5A43C0;
constexpr std::uintptr_t fragmentAmbient=0x526F80,fragmentDirectional=0x526F50,fragmentResetAmbient=0x526F60,fragmentResetDirectional=0x526F40;
#else
constexpr std::uintptr_t fragmentSceneCall=0x4A604A,fragmentStateGet=0x649BF0,fragmentStateSet=0x649BA0;
constexpr std::uintptr_t fragmentAmbient=0x57FAF0,fragmentDirectional=0x57FB50,fragmentResetAmbient=0x57FB10,fragmentResetDirectional=0x57FB60;
#endif
void (__cdecl* originalFragmentScene)()=nullptr;
void drawIndependentFragments() {
    NativePhase scope("fragment render state");
    constexpr std::array<unsigned,12> states{1,3,4,6,7,8,9,10,11,12,14,20};
    // Callable adapters keep the native cdecl pointer type out of the scope's
    // template parameters. MinGW otherwise removes this pass at -O3.
    const auto get = [](unsigned state,void* output) {
        return address<int __cdecl(unsigned,void*)>(fragmentStateGet)(state,output);
    };
    const auto set = [](unsigned state,void* value) {
        return address<int __cdecl(unsigned,void*)>(fragmentStateSet)(state,value);
    };
    ragdoll::RenderStateScope restore(states,get,set);
    set(6,reinterpret_cast<void*>(1));set(8,reinterpret_cast<void*>(1));set(12,reinterpret_cast<void*>(1));
    set(10,reinterpret_cast<void*>(5));set(11,reinterpret_cast<void*>(6));set(14,reinterpret_cast<void*>(1));
    set(7,reinterpret_cast<void*>(2));set(20,reinterpret_cast<void*>(1));
    address<void __cdecl()>(fragmentAmbient)();address<void __cdecl()>(fragmentDirectional)();
    for(auto& active:activePeds)if(active && active->goreGraphics && active->cuts && active->simulationStarted) {
        if (!active->orphan && !customPedAllowed(active->ped)) continue;
        NativePhase phase("independent fragment draw",active->ped,active->handle,active->player);
        active->goreGraphics->drawFragments(active->pose,active->bindings);
    }
    address<void __cdecl()>(fragmentResetDirectional)();address<void __cdecl()>(fragmentResetAmbient)();
}
void __cdecl fragmentSceneHook() {
    originalFragmentScene();
    if(customReactionsBlocked() || !goreRwLive() || !goreSettings.enabled)return;
    // Lighting belongs to detached geometry only. Decals use a separate scope.
    const bool fragments=std::any_of(activePeds.begin(),activePeds.end(),[](const auto& ped) {
        return ped && ped->goreGraphics && ped->cuts && ped->simulationStarted;
    });
    if(fragments)drawIndependentFragments();
    if(std::any_of(worldBloodMarks.begin(),worldBloodMarks.end(),[](const auto& mark){return mark.valid;}))
        drawWorldBlood();
    drawFluidBlood();
    drawLiquidDrops();
}
bool installFragmentRenderer() {
    if(fragmentRendererActive)return true;
    if(fragmentRendererTried)return false;
    fragmentRendererTried=true;
    // These call sites are Plugin-SDK's renderSceneEvent for English 1.0.
    const auto original=callTarget(fragmentSceneCall);
    if(!original){log("Independent fragment render call unavailable; using pedestrian-render fallback.\r\n");return false;}
    originalFragmentScene=reinterpret_cast<void (__cdecl*)()>(original);
    fragmentRendererActive=redirectCall(fragmentSceneCall,reinterpret_cast<std::uintptr_t>(&fragmentSceneHook));
    log(fragmentRendererActive ? "Independent fragment scene pass installed.\r\n" : "Independent fragment scene pass could not install.\r\n");
    return fragmentRendererActive;
}

void install() {
    gameModule = GetModuleHandleW(nullptr);
    if (reinterpret_cast<std::uintptr_t>(gameModule) != preferredImageBase ||
        !imageCode(versionSignature, sizeof(std::uint32_t)) ||
        *address<const std::uint32_t>(versionSignature) != 0x53E58955) {
        char message[110];
        std::snprintf(message, sizeof(message), "%s: expected classic %s 1.0 English.\r\n", pluginName, gameName);
        log(message);
        return;
    }

    if (callTarget(inputCall) != originalInput) {
        log("Ragdoll plugin: input call differs from expected game code.\r\n");
        return;
    }
#ifdef CLASSIC_GTA3
    // Renderer plugins may replace the old CALL at 0x4D0484 or route it into
    // another module. Attach to CPed::Render on the first game tick instead.
    if (!imageCode(pedRenderEntry, 5)) {
        log("GTA III renderer entry differs from expected game code.\r\n");
        return;
    }
    originalRender = address<void __thiscall(Ped*)>(pedRenderEntry);
    if (!redirectCall(inputCall, reinterpret_cast<std::uintptr_t>(&inputHook))) {
        log("Ragdoll plugin: could not install input hook.\r\n");
        return;
    }
#else
    const auto render = callTarget(renderCall);
    if (!render || !imageCode(render, 1)) {
        log("Ragdoll plugin: render call differs from expected game code.\r\n");
        return;
    }
    originalRender = address<void __thiscall(Ped*)>(render);
    if (!redirectCall(renderCall, reinterpret_cast<std::uintptr_t>(&renderHook))) {
        log("Ragdoll plugin: could not install render hook.\r\n");
        return;
    }
    if (!redirectCall(inputCall, reinterpret_cast<std::uintptr_t>(&inputHook))) {
        redirectCall(renderCall, render);
        log("Ragdoll plugin: could not install input hook.\r\n");
        return;
    }
#endif
    char message[145];
    std::snprintf(message, sizeof(message), "%s " CLASSIC_PLUGIN_VERSION " loaded for %s 1.0 English. J ragdoll, F9/F7 gore test, F10 clears.\r\n",
                  pluginName, gameName);
    log(message);
    log("Loaded ASI path: ");log(pluginPath);log("\r\n");
    pluginInstalled=true;
}

}  // namespace

BOOL WINAPI DllMain(HINSTANCE self, DWORD reason, LPVOID reserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(self);
        const DWORD length = GetModuleFileNameA(self, logPath, MAX_PATH);
        if(length>0 && length<MAX_PATH)std::memcpy(pluginPath,logPath,length+1);
        if (length > 4 && length < MAX_PATH && std::strcmp(logPath + length - 4, ".asi") == 0) {
            std::memcpy(logPath + length - 4, ".log", 5);
        } else {
            logPath[0] = '\0';
        }
        install();
        if(pluginInstalled)installExceptionObserver();
    } else if (reason == DLL_PROCESS_DETACH) {
        if(exceptionObserver){RemoveVectoredExceptionHandler(exceptionObserver);exceptionObserver=nullptr;}
        goreGraphicsAPIEnabled=false; // RW can already be shut down before CRT destructors run.
        if (reserved) return TRUE;
        if(fragmentRendererActive && callTarget(fragmentSceneCall)==reinterpret_cast<std::uintptr_t>(&fragmentSceneHook))
            redirectCall(fragmentSceneCall,reinterpret_cast<std::uintptr_t>(originalFragmentScene));
        if (originalRender && callTarget(inputCall) == reinterpret_cast<std::uintptr_t>(&inputHook)) {
            redirectCall(inputCall, originalInput);
        }
#ifdef CLASSIC_GTA3
        if (rigidRendererHooked) {
            MH_DisableHook(address<void>(pedRenderEntry));
            MH_RemoveHook(address<void>(pedRenderEntry));
            rigidRendererHooked = false;
        }
#else
        if (originalRender && callTarget(renderCall) == reinterpret_cast<std::uintptr_t>(&renderHook)) {
            redirectCall(renderCall, reinterpret_cast<std::uintptr_t>(originalRender));
        }
#endif
    }
    return TRUE;
}
