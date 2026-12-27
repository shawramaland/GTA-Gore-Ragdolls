#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

#include <btBulletDynamicsCommon.h>
#include "PhysicsAllocation.h"
#include "CarProfile.h"
#include "ShotBehaviour.h"

namespace ragdoll {

enum Part : unsigned {
    Hips, Chest, Head, LeftUpperArm, LeftForearm, RightUpperArm, RightForearm,
    LeftThigh, LeftCalf, RightThigh, RightCalf, PartCount
};

using Pose = std::array<btTransform, PartCount>;

struct PoseTips {
    btVector3 leftHand{0, 0, 0}, rightHand{0, 0, 0};
    btVector3 leftFoot{0, 0, 0}, rightFoot{0, 0, 0};
};

struct BoneMotion {
    btVector3 linear{0, 0, 0}; // World motion relative to the hips.
    btVector3 angular{0, 0, 0};
};

struct PoseMotion {
    std::array<BoneMotion, PartCount> bones{};
    btVector3 translation{0, 0, 0};
    bool valid = false;
};

PoseMotion estimatePoseMotion(const Pose& previous, const Pose& current, float seconds);
PoseTips transformPoseTips(const Pose& previous, const Pose& current, const PoseTips& tips);

enum class ImpactKind { Collapse, Shove, Gunshot, Vehicle, Explosion };

struct Impact {
    ImpactKind kind = ImpactKind::Collapse;
    btVector3 direction{0, 1, 0};
    btVector3 velocity{0, 0, 0};
    float strength = 0.f;
    Part wound = Chest;
    bool continuingFall = false;
    bool buckshot = false;
    // Committed cuts caused by this fresh impact, never retained/wake state.
    std::uint16_t severingCuts = 0;
    // Remaining control at the displayed-pose handoff. A fall must not
    // restart with fresh strength after an exhausted stagger.
    float reflexStrength = 1.f;
    std::array<float,2> armStrength{{1.f,1.f}};
    // --- v0.42 behaviour layer -------------------------------------------
    // 1: a conscious, living fall (stays active, guards, settles for get-up).
    // 0: dying or dead (keeps only a brief fading reflex).
    float vitality = 0.f;
    // Ask the physical body to keep its feet and step before it falls. Only
    // honoured when the captured pose is upright with feet near the ground.
    bool stagger = false;
    // World-space bullet entry point, when the caller knows it.
    bool hasPoint = false;
    btVector3 point{0, 0, 0};
    // Living player flight follows native world motion and can exceed the
    // small NPC hit speeds; keep the airborne response until landing.
    bool playerFlight=false;
    Grip grip=Grip::None;
    btVector3 aimDirection{0,1,0};
};

enum class ArmAction { Relaxed, Balance, Brace, Protect, Absorb, Wound, Flail, Aim, SupportGrip };
// What the behaviour layer is doing with the body this step.
enum class Behaviour { Passive, Legacy, Stagger, Falling, Airborne, RollUp, OnGround, Calm, Dying, Kneeling };
struct ArmControl {
    ArmAction action = ArmAction::Relaxed;
    btVector3 target{0,0,0};
    float effort = 0.f;
};
struct FallFeedback {
    btVector3 center{0,0,0}, velocity{0,0,0};
    std::array<bool,2> feet{{false,false}}, arms{{false,false}};
    std::array<ArmControl,2> control{};
    // --- v0.42 behaviour layer -------------------------------------------
    Behaviour behaviour = Behaviour::Legacy;
    float tone = 0.f;            // overall muscle activation, 0 limp .. 1 full
    float balance = 0.f;         // remaining stagger support, 0 .. 1
    unsigned steps = 0;          // physical catch steps taken so far
    int swingFoot = -1;          // 0 left, 1 right, -1 both planted
    int reachArm = -1;           // arm currently holding the wound
    btVector3 wound{0,0,0};      // where that hand is trying to be
    // --- v0.57 ---------------------------------------------------------
    // Why the last stagger ended: 0 still going/none, 1 torso tipped, 2 pelvis
    // dropped, 3 both feet off the ground, 4 strength spent, 5 capture point
    // out of reach, 6 step budget spent, 7 leg lost, 8 walked off an edge,
    // 9 tripped on a kerb at an edge, 10 next step blocked by scenery.
    int staggerEnd = 0;
    float edgeDistance = -1.f;   // nearest usable drop, metres; -1 none
    bool overVoid = false;       // the body has left the floor it stood on (while it is still near that height)
    bool wentOver = false;       // it did so at some point
    // --- v0.58 ---------------------------------------------------------
    // A living body has caught itself and is standing: the caller can hand it
    // back to the game's own animation.
    bool standing = false;
    // What became of the request to stagger: 0 not asked, 1 started, 2 head
    // shot, 3 severing hit, 4 pelvis too low or high, 5 torso not upright,
    // 6 a foot off the ground, 7 switched off, 8 wrong kind of impact.
    int staggerStart = 0;
    float startSpeed = 0.f;      // planar speed the body started with (m/s)
    // v0.58.1: for the log. Height of the lower ankle above the floor when the
    // simulation took over, and how far the centre of mass has risen above
    // where it started during the first 0.6 s (a body should only go down).
    float startAnkle = 0.f, startRise = 0.f;
    bool sceneryTrusted = false;
    bool sceneryRefused = false; // the game found a floor where the scenery mesh had none
    float spin = 0.f;            // current shock-spin torque about the spine
    unsigned redirectedSteps = 0;
    bool rolling = false;
    float rollImpulse = 0.f; // cumulative tangential impulse during this landing
    bool strideStart = false, strideCaught = false;
    std::array<float,2> kneeYield{};  // current fraction of load-dependent knee flexion
    // --- v0.72 ---------------------------------------------------------
    float dyingLength = 0.f;     // planned length of the last moments; 0 = none
    float dyingAge = 0.f;
    float crawled = 0.f;         // metres the body has dragged itself
    bool crawling = false;
    // --- v0.73 ---------------------------------------------------------
    float knelt = 0.f;           // seconds spent on the knees
    bool braced = false;         // a hand is on a wall and taking weight
    unsigned braces = 0;         // how many times that began
    btVector3 bracePoint{0,0,0}, braceNormal{0,0,1};
};

struct WorldTriangle { btVector3 a, b, c; };
constexpr std::size_t maxWorldTriangles = 8192;

struct VehicleCollider {
    std::uintptr_t id;
    btTransform pose;
    btVector3 halfExtents;
    bool profiled=false;
};
constexpr std::size_t maxVehicleColliders = 3;
bool movingVehicleNearPose(const Pose& pose, const VehicleCollider& vehicle, const btVector3& velocity);

struct BodyCalibration {
    Pose bodyToBone;
    std::array<float,PartCount> lengths;
    std::array<float,PartCount> radii;
    std::array<btVector3,2> feet;
    std::array<btTransform,2> shoes;
    btVector3 rightInHips, upInHips;
};

class Ragdoll {
public:
    // Each transform describes the current world pose of a model joint.
    Ragdoll(const Pose& pose, const btVector3& groundNormal, const btVector3& groundPoint,
            const Impact& impact, const PoseTips* tips = nullptr, const PoseMotion* motion = nullptr,
            const BodyCalibration* calibration = nullptr);
    ~Ragdoll();

    void advance(float seconds);
    void setBackgroundSolver(bool active) { world_.getSolverInfo().m_numIterations=active ? 18 : 32; }
    void releaseGrip();
    void weaponDischarged();
    void setVehicles(const VehicleCollider* vehicles, std::size_t count);
    void setWorldGeometry(const std::vector<WorldTriangle>& triangles);
    // The sampled floor follows the current body position, not the initial
    // impact position. Static scenery remains separate from this fallback.
    // underCentre: the sample was taken under fallFeedback().center (the
    // caller should do that whenever fallFeedback().overVoid is set).
    bool setGroundPlane(const btVector3& normal,const btVector3& point,bool underCentre=false);
    // v0.58: what a living body has left in its legs (0..1), from its health.
    void setReflexStrength(float strength);
    void disableGroundPlane();
    bool translate(const btVector3& displacement);
    Pose bonePose() const;
    btVector3 linearVelocity() const;
    bool hasVehicleContact() const { return vehicleContact_; }
    bool readyToGetUp() const;
    // v0.79: how long the body has lain, sat or leaned still, seconds.
    float restSeconds() const { return nm_.restTime; }
    // Limbs caught on the far side of a wall, now let through to come back.
    unsigned freedLimbs() const { return freedTotal_; }
    bool settled() const;
    bool hasStaticSupport() const;
    bool hasWorldContact() const { return worldContact_; }
    void detach(std::uint16_t cuts, bool kick = true);
    bool detached(Part part) const;
    void hit(Part part,const btVector3& point,const btVector3& direction,float impulse,bool severing = false);
    bool severingShot(const Impact& impact);
    const BodyCalibration& calibration() const { return calibration_; }
    const FallFeedback& fallFeedback() const { return feedback_; }
    // A living fall whose ped has since died keeps falling as a corpse.
    void setVitality(float vitality);
    // v0.72: a dead ped's body is still in its last moments on the ground.
    bool dying() const { return nm_.behaviour == Behaviour::Dying; }
    float dyingLeft() const { return dying() ? nm_.last.length - nm_.last.age : 0.f; }
    // Let it go limp now (about a quarter of a second), e.g. to free a slot.
    void endLastMoments();
    // True while a living body is still performing and should not be stood up.
    bool performing() const;

private:
    std::array<bool,PartCount+1> supportedIslands(bool staticOnly) const;
    void wakeUnsupportedBodies();
    void freeTrappedLimbs();
    void letThrough(Part part, bool open);
    void controlMuscles();
    void updateFallContact();
    void aim(Part part, Part parent, const btVector3& desired, float strength);
    void supportFoot(Part calf, float strength, float contactHeight);
    void controlArm(Part upper, const btVector3& currentUp, const btVector3& currentRight,
                    const btVector3& currentForward, float upright, float effort);
    void drivenDown(const btVector3& direction, float speed, Part struck = Chest);
    void severImpulse(Part part, const btVector3& point, const btVector3& direction, float impulse);

    // --- v0.42 behaviour layer (Euphoria.cpp) ----------------------------
    void initBehaviour();
    void controlBody();
    void senseBody();
    void updateRollContact();
    void registerBullet(Part part, const btVector3* worldPoint, const btVector3& direction, float power);
    void muscleSwing(Part part, const btVector3& desiredAxis, float stiffness, float damping, float strength);
    void muscleHinge(Part part, float flex, float stiffness, float damping, float strength);
    void muscleLook(const btVector3& direction, float stiffness, float strength);
    void holdAgainstGravity(Part part, float amount);
    void driveArm(unsigned index, const btVector3& target, ArmAction action,
                  float stiffness, float damping, float strength);
    void driveLeg(unsigned index, const btVector3& hip, const btVector3& ankle,
                  float stiffness, float damping, float strength);
    void catchFallArm(unsigned index, float stiffness, float strength);
    void releaseLegacyMotors();
    void topplePerched();
    // v0.57 edges and voids, judged from the imported static scenery only.
    bool sceneryRay(const btVector3& from, const btVector3& to, btVector3* point = nullptr) const;
    void senseScenery();
    void probeEdges(const btVector3& preferred);
    void runStagger();
    void endStagger();
    bool updateLastMoments(bool down, float speed);
    void performLastMoments();
    void startKneel();
    void performKneel();
    bool sceneryHit(const btVector3& from, const btVector3& to, btVector3& point, btVector3& normal) const;
    void senseWall(const btVector3& going, bool leftFree, bool rightFree);
    void leanOnWall();
    void driveSpine(float forwardLean, float sideLean, float stiffness, float damping, float strength);
    void driveHead(float forwardLean, float sideLean, const btVector3* look, float stiffness, float strength,
                   float damping = 1.f);
    btVector3 jointOrigin(Part part) const;
    btVector3 ankle(unsigned index) const;
    btVector3 hand(unsigned index) const;
    float nextRandom();
    float lastRandom();

    struct VehicleProxy {
        std::uintptr_t id = 0;
        btVector3 bounds{0,0,0};
        std::unique_ptr<btBoxShape> shape;
        std::unique_ptr<CarProfile> profile;
        std::unique_ptr<btRigidBody> body;
        btTransform goal;
    };

    btDefaultCollisionConfiguration collision_{ragdollCollisionAllocation()};
    btCollisionDispatcher dispatcher_{&collision_};
    btDbvtBroadphase broadphase_;
    btSequentialImpulseConstraintSolver solver_;
    btDiscreteDynamicsWorld world_{&dispatcher_, &broadphase_, &solver_, &collision_};
    std::unique_ptr<btCollisionShape> groundShape_;
    std::unique_ptr<btRigidBody> ground_;
    std::unique_ptr<btTriangleMesh> sceneryMesh_;
    std::unique_ptr<btBvhTriangleMeshShape> sceneryShape_;
    std::unique_ptr<btRigidBody> sceneryBody_;
    // v0.79: parts that found themselves behind a wall (see freeTrappedLimbs).
    std::uint16_t through_ = 0, trapped_ = 0;
    float trapProbe_ = 0.f;
    std::array<float, PartCount> trappedFor_{};
    unsigned freedTotal_ = 0;
    std::uint64_t scenerySignature_ = 0;
    bool sceneryComplete_ = true;
    std::array<std::unique_ptr<btCollisionShape>, 2> calfShapes_;
    std::unique_ptr<btCollisionShape> shoeShape_;
    std::array<std::unique_ptr<btCollisionShape>, PartCount> shapes_;
    std::array<btVector3, 2> footLocal_;
    std::array<std::unique_ptr<btRigidBody>, PartCount> bodies_;
    std::array<std::unique_ptr<btTypedConstraint>, PartCount - 1> joints_;
    std::array<float, PartCount> capturedFlex_{};
    std::array<VehicleProxy, maxVehicleColliders> vehicles_;
    Pose bodyToBone_;
    Pose previousBodyPose_;
    BodyCalibration calibration_;
    FallFeedback feedback_;
    std::array<btVector3,2> supportPoint_{{btVector3(0,0,0),btVector3(0,0,0)}};
    std::array<btVector3,2> supportNormal_{{btVector3(0,0,1),btVector3(0,0,1)}};
    std::uint16_t cuts_ = 0;
    btVector3 groundNormal_;
    btScalar groundHeight_;
    bool groundEnabled_=true;
    const Impact impact_;
    btVector3 right_;
    btVector3 forward_;
    Part nearArm_;
    float elapsed_ = 0;
    float accumulator_ = 0;
    float torsoContactAt_ = -1.f;
    bool vehicleContact_ = false;
    bool worldContact_ = false;

    struct StaggerState {
        bool active = false, used = false, pulled = false, recovered = false, startedAlive = false;
        float deathCap = 10.f;   // v0.58.1: what the body had when it died; a dying body never has more
        float settled = 0.f, leanAge = 0.f;
        float strength = 0.f, age = 0.f, duration = 1.f, sinceStep = 1.f;
        float leanTime = 0.f, offGround = 0.f, hipHeight = .95f;
        btVector3 heading{0,1,0};
        int steps = 0, maxSteps = 4, swing = -1, lastSwing = -1;
        float swingAge = 0.f, swingTime = .3f;
        bool redirect = false, redirected = false, tough = false, failing = false;
        float failAge = 0.f;                       // v0.79: when its balance starts to go
        std::array<float,2> injuryAge{{-1.f,-1.f}};
        std::array<float,2> severity{};
        float shift = 0.f;  // smoothed lateral weight transfer, positive to the right
        btVector3 from{0,0,0}, to{0,0,0};
        std::array<btVector3,2> plant{{btVector3(0,0,0), btVector3(0,0,0)}};
    };
    struct BehaviourState {
        bool ready = false, motorsReleased = false, everSensed = false;
        std::array<float,PartCount> inertia{};
        std::array<btVector3,PartCount> hingeAxis{};   // parent body space
        btVector3 headForward{0,1,0};                  // head body space
        std::array<float,2> thighLength{{.42f,.42f}}, shinLength{{.42f,.42f}}, ankleHeight{{.1f,.1f}};
        float mass = 75.f;
        std::uint32_t seed = 1u;
        float vitality = 0.f, tone = 0.f, relaxFrom = 0.f, relaxTone = 1.f;
        Behaviour behaviour = Behaviour::Legacy;
        float airTime = 0.f, groundTime = 0.f, quietTime = 0.f, phase = 0.f, groundLength = 1.8f, perchedTime = 0.f, restTime = 0.f;
        bool torsoTouching = false, immediate = false;
        int contacts = 0;
        // Body frame for this step.
        btVector3 up{0,0,1}, right{1,0,0}, forward{0,1,0}, hipsUp{0,0,1};
        float upright = 1.f, height = 1.f;
        bool weaponLost=false;
        float recoilTime=0.f;
        // Shot performance.
        float shotAge = 1000.f, reachDelay = .15f, painTime = 1.f, painGain = 1.f;
        float spin = 0.f, power = 0.f, woundSide = 0.f;
        Part wound = Chest;
        btVector3 woundLocal{0,0,0}, shotDirection{0,1,0};
        int reachArm = -1, leadKnee = 0;
        // v0.57
        float sinceBullet = 10.f;                      // time since the previous bullet
        std::uint64_t scenerySeen = 0;                 // scenery signature the trust test ran on
        bool sceneryTrusted = false;                   // the scenery mesh really holds the floor under this body
        bool sceneryRefused = false;                   // the game overruled the mesh once: never trust it again
        bool overVoid = false, edgeFall = false, voidByMesh = false;
        float kerbDistance = -1.f;                     // low obstacle between the body and the drop
        btVector3 startCentre{0,0,0}, initialNormal{0,0,1};
        // Strongest load on the torso from the preceding fixed step.
        btVector3 rollPoint{0,0,0}, rollNormal{0,0,1};
        Part rollPart = Hips;
        float rollLoad=0.f, rollBlend=0.f, rollSide=0.f, rollAge=0.f;
        bool sliding=false, rollStarted=false;
        float livingStrength = -1.f;                   // set by setReflexStrength; below 0 = use the impact's
        float voidCeiling = 0.f;                       // height of the floor the body left
        float edgeDistance = -1.f, edgeProbeAge = 1.f, edgePull = 0.f;
        btVector3 edgeDirection{0,0,0}, drive{0,0,0};
        int endReason = 0;
        float reachHeld = 0.f;
        std::array<float,2> legStrength{{1.f,1.f}};
        StaggerState stagger;
        // v0.72. Its own random stream: switching the feature off leaves every
        // other draw, and so every earlier behaviour, exactly as it was.
        struct LastMoments {
            bool decided = false, active = false, crawler = false, roller = false;
            float length = 0.f, age = 0.f, lead = 0.f, rate = 1.f, dragged = 0.f, endedAt = 0.f;
            std::uint32_t seed = 1u;
        } last;
        struct Kneel { bool active = false; float age = 0.f, length = 1.f, side = 0.f; } kneel;
        struct Brace { bool seen = false; int arm = -1; float probe = 0.f, held = 0.f, distance = 9.f; btVector3 point{0,0,0}, normal{0,0,1}; } brace;
    } nm_;
};

}  // namespace ragdoll
