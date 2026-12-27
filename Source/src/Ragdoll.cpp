#include "RagdollInternal.h"
#include "EuphoriaTuning.h"
#include "PredictiveBalance.h"
#include "Gore.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace ragdoll {
using namespace detail;
namespace {

float controlScale(float value) {
    return std::isfinite(value) ? std::clamp(value,0.f,1.f) : 0.f;
}

btVector3 segmentAxis(Part part, const Pose& pose, const btVector3& right) {
    const auto point = [&](Part bone) { return pose[bone].getOrigin(); };
    switch (part) {
        case Hips: return right;
        case Chest:
        case Head: return unitOr(point(Head) - point(Chest), up);
        case LeftUpperArm: return unitOr(point(LeftForearm) - point(part), -up);
        case RightUpperArm: return unitOr(point(RightForearm) - point(part), -up);
        case LeftThigh: return unitOr(point(LeftCalf) - point(part), -up);
        case RightThigh: return unitOr(point(RightCalf) - point(part), -up);
        default: return unitOr(point(part) - point(specs[part].parent), -up);
    }
}

struct Overlap : btCollisionWorld::ContactResultCallback {
    bool penetrating = false;

    btScalar addSingleResult(btManifoldPoint& contact, const btCollisionObjectWrapper*, int, int,
                             const btCollisionObjectWrapper*, int, int) override {
        penetrating |= contact.getDistance() < -.015f;
        return 0.f;
    }
};

}  // namespace

btVector3 poseCenterOfMass(const Pose& pose, const PoseTips& tips) {
    const auto right = unitOr(pose[RightThigh].getOrigin() - pose[LeftThigh].getOrigin(), btVector3(1,0,0));
    btVector3 center(0,0,0);
    float mass = 0.f;
    for (unsigned i = 0; i < PartCount; ++i) {
        const auto part = static_cast<Part>(i);
        auto axis = segmentAxis(part, pose, right);
        auto length = specs[i].length;
        const bool calf=part==LeftCalf || part==RightCalf;
        const bool forearm=part==LeftForearm || part==RightForearm;
        if (calf || forearm) {
            const auto tip=calf ? (part==LeftCalf ? tips.leftFoot : tips.rightFoot) :
                (part==LeftForearm ? tips.leftHand : tips.rightHand);
            const auto segment=tip-pose[i].getOrigin();
            if (segment.length2()>=(calf ? .04f : .01f) && segment.length2()<=(calf ? .4225f : .3025f)) {
                length=segment.length();
                axis=segment/length;
            }
        }
        center += (pose[i].getOrigin() + axis * (part == Hips ? 0.f : length * .34f)) * specs[i].mass;
        mass += specs[i].mass;
    }
    return center / mass;
}

PoseMotion estimatePoseMotion(const Pose& previous, const Pose& current, float seconds) {
    PoseMotion result;
    if (!(seconds >= 1.f / 240.f && seconds <= .12f)) return result;
    const auto finite = [](const btVector3& value) {
        return std::isfinite(value.x()) && std::isfinite(value.y()) && std::isfinite(value.z());
    };
    const auto shift = current[Hips].getOrigin() - previous[Hips].getOrigin();
    if (!finite(shift) || shift.length2() > .75f * .75f) return result;
    const auto translation = shift / seconds;
    result.translation = capped(translation, 5.5f);
    for (unsigned i = 0; i < PartCount; ++i) {
        const auto before = previous[i].getRotation();
        const auto after = current[i].getRotation();
        if (!finite(previous[i].getOrigin()) || !finite(current[i].getOrigin()) ||
            !(before.length2() > .5f && before.length2() < 1.5f &&
              after.length2() > .5f && after.length2() < 1.5f)) return PoseMotion{};
        auto turn = after.normalized() * before.normalized().inverse();
        // q and -q describe the same orientation; always use the shorter arc.
        if (turn.w() < 0.f) turn = -turn;
        const btVector3 vector(turn.x(), turn.y(), turn.z());
        const float sine = vector.length();
        const float angle = 2.f * btAtan2(sine, std::clamp(turn.w(), 0.f, 1.f));
        const bool leg = i >= LeftThigh;
        const auto relative = (current[i].getOrigin() - previous[i].getOrigin()) / seconds - translation;
        if (!finite(relative)) return PoseMotion{};
        result.bones[i].linear = capped(relative, leg ? 2.f : 3.f);
        result.bones[i].angular = sine > .000001f ?
            capped(vector * (angle / (sine * seconds)), leg ? 4.f : 6.f) : btVector3(0, 0, 0);
    }
    result.valid = true;
    return result;
}

Ragdoll::Ragdoll(const Pose& pose, const btVector3& groundNormal, const btVector3& groundPoint,
                 const Impact& impact, const PoseTips* tips, const PoseMotion* motion,
                 const BodyCalibration* calibration)
    : groundNormal_(unitOr(groundNormal, up)), groundHeight_(groundNormal_.dot(groundPoint)),
      impact_{impact.kind, unitOr(impact.direction, btVector3(0, 1, 0)),
              capped(impact.velocity, impact.playerFlight ? 45.f : impact.kind == ImpactKind::Explosion ? 11.f : 5.5f),
              std::clamp(impact.strength, 0.f, 1.f), impact.wound, impact.continuingFall, impact.buckshot,
              static_cast<std::uint16_t>(impact.severingCuts & allowedCuts), controlScale(impact.reflexStrength),
              {{controlScale(impact.armStrength[0]),controlScale(impact.armStrength[1])}},
              controlScale(impact.vitality), impact.stagger,
              impact.hasPoint && std::isfinite(impact.point.length2()) && impact.point.length2() < 1e12f,
              impact.point,impact.playerFlight,impact.grip,impact.aimDirection} {
    const bool groundedHit = (impact_.kind == ImpactKind::Gunshot || impact_.kind == ImpactKind::Shove) &&
        groundNormal_.dot(pose[Hips].getOrigin()) - groundHeight_ < 1.24f;
    auto velocity = impact_.velocity;
    if (impact_.buckshot && !impact_.continuingFall && !impact_.severingCuts) {
        auto horizontal = impact_.direction;
        horizontal.setZ(0.f);
        velocity = capped(velocity + unitOr(horizontal, btVector3(0, 1, 0)) *
                          (1.2f + 1.5f * impact_.strength), 5.f);
    }
    if (groundedHit) {
        velocity -= groundNormal_ * std::max(0.f, velocity.dot(groundNormal_) - .18f);
    }
    right_ = unitOr(pose[RightThigh].getOrigin() - pose[LeftThigh].getOrigin(), btVector3(1, 0, 0));
    auto torsoUp = unitOr(pose[Head].getOrigin() - pose[Hips].getOrigin(), up);
    if (calibration) {
        right_=quatRotate(pose[Hips].getRotation(),calibration->rightInHips);
        torsoUp=quatRotate(pose[Hips].getRotation(),calibration->upInHips);
    }
    calibration_.rightInHips=quatRotate(pose[Hips].getRotation().inverse(),right_);
    calibration_.upInHips=quatRotate(pose[Hips].getRotation().inverse(),torsoUp);
    forward_ = unitOr(torsoUp.cross(right_), btVector3(0, 1, 0));
    nearArm_ = impact_.direction.dot(right_) >= 0.f ? LeftUpperArm : RightUpperArm;
    if (impact_.wound == LeftUpperArm || impact_.wound == LeftForearm) nearArm_ = RightUpperArm;
    if (impact_.wound == RightUpperArm || impact_.wound == RightForearm) nearArm_ = LeftUpperArm;
    if (impact_.wound == LeftThigh || impact_.wound == LeftCalf) nearArm_ = LeftUpperArm;
    if (impact_.wound == RightThigh || impact_.wound == RightCalf) nearArm_ = RightUpperArm;

    // v0.49: GravityPercent. Exactly 9.81 unless the behaviour layer is on and
    // the setting was changed.
    world_.setGravity(-up * (gravity * (euphoriaTuning().enabled ? std::clamp(euphoriaTuning().gravityScale, .5f, 2.5f) : 1.f)));
    auto& solver = world_.getSolverInfo();
    solver.m_numIterations = 32;
    solver.m_splitImpulse = true;
    solver.m_splitImpulsePenetrationThreshold = -.014f;

    groundShape_ = std::make_unique<btStaticPlaneShape>(groundNormal_, groundHeight_);
    ground_ = std::make_unique<btRigidBody>(0, nullptr, groundShape_.get());
    ground_->setFriction(.96f);
    world_.addRigidBody(ground_.get(), groundGroup, bodyGroup);
    // The ankle and shoe extend past the old shin capsule. Give the rendered
    // foot a contact surface that follows the same rigid calf transform.
    shoeShape_ = std::make_unique<btCapsuleShapeX>(.060f, .185f);

    for (unsigned i = 0; i < PartCount; ++i) {
        const auto part = static_cast<Part>(i);
        const auto& spec = specs[part];
        auto axis = segmentAxis(part, pose, right_);
        float length = spec.length;
        const bool calf = part == LeftCalf || part == RightCalf;
        if (tips && (part == LeftForearm || part == RightForearm)) {
            const auto hand = part == LeftForearm ? tips->leftHand : tips->rightHand;
            const auto forearm = hand - pose[part].getOrigin();
            if (forearm.length2() >= .10f*.10f && forearm.length2() <= .55f*.55f) {
                axis = forearm.normalized();
                length = forearm.length();
            }
        }
        btVector3 ankle;
        if (calf) {
            ankle = tips ? (part == LeftCalf ? tips->leftFoot : tips->rightFoot) :
                           pose[part].getOrigin() + axis * .40f;
            auto lowerLeg = ankle - pose[part].getOrigin();
            if (lowerLeg.length2() < .20f * .20f || lowerLeg.length2() > .65f * .65f) {
                ankle = pose[part].getOrigin() + axis * .40f;
                lowerLeg = ankle - pose[part].getOrigin();
            }
            axis = lowerLeg.normalized();
            length = lowerLeg.length();
        }
        const auto center = pose[part].getOrigin() + axis * (part == Hips ? 0.f : length * .34f);
        btTransform bodyPose(shortestArcQuat(btVector3(0, 1, 0), axis), center);
        if (calibration) {
            bodyPose=pose[i]*calibration->bodyToBone[i].inverse();
            axis=bodyPose.getBasis().getColumn(1);
            length=calibration->lengths[i];
            if (calf) ankle=bodyPose*calibration->feet[part==LeftCalf ? 0 : 1];
        }
        calibration_.lengths[i]=length;
        calibration_.radii[i]=spec.radius;
        auto capsule = std::make_unique<btCapsuleShape>(spec.radius, std::max(0.f, length - 2 * spec.radius));
        if (calf) {
            const unsigned foot = part == LeftCalf ? 0u : 1u;
            footLocal_[foot] = bodyPose.inverse() * ankle;
            auto compound = std::make_unique<btCompoundShape>();
            compound->addChildShape(btTransform::getIdentity(), capsule.get());
            const auto toeDirection = unitOr(groundNormal_.cross(right_), forward_);
            auto shoeOrigin = ankle + toeDirection * .0475f - groundNormal_ * .025f;
            // v0.58.1: the shoe reaches 8.5 cm below the ankle bone. A pose
            // whose ankle is lower than that above the floor (a slope, a small
            // model, a foot drawn a little into the ground, as the game does)
            // would start with the shoe inside the floor, and the body would be
            // lifted out of it: a small jump as the simulation takes over.
            // Seat the shoe on the floor instead; the drawn foot stays put.
            if (!calibration && euphoriaTuning().enabled) {
                const float under = groundHeight_ + .064f - groundNormal_.dot(shoeOrigin);
                if (under > 0.f && under < .14f) shoeOrigin += groundNormal_ * under;
            }
            const btTransform shoePose(shortestArcQuat(btVector3(1, 0, 0), toeDirection), shoeOrigin);
            const auto shoeLocal=calibration ? calibration->shoes[foot] : bodyPose.inverseTimes(shoePose);
            compound->addChildShape(shoeLocal, shoeShape_.get());
            calibration_.feet[foot]=footLocal_[foot];
            calibration_.shoes[foot]=shoeLocal;
            calfShapes_[foot] = std::move(capsule);
            shapes_[i] = std::move(compound);
        } else {
            shapes_[i] = std::move(capsule);
        }
        btVector3 inertia(0, 0, 0);
        shapes_[i]->calculateLocalInertia(spec.mass, inertia);
        auto body = std::make_unique<btRigidBody>(spec.mass, nullptr, shapes_[i].get(), inertia);
        body->setWorldTransform(bodyPose);
        body->setInterpolationWorldTransform(bodyPose);
        body->setDamping(.24f, .72f);
        body->setFriction(.84f);
        body->setRollingFriction(.09f);
        body->setSpinningFriction(.04f);
        body->setSleepingThresholds(.14f, .28f);
        body->setCcdMotionThreshold(.055f);
        body->setCcdSweptSphereRadius(spec.radius * .70f);
        auto bodyVelocity = velocity;
        if (motion && motion->valid) {
            const auto& sample = motion->bones[i];
            // Convert joint motion to the body's centre of mass, including
            // the tangential velocity caused by rotation around that joint.
            bodyVelocity += sample.linear + sample.angular.cross(center - pose[part].getOrigin());
            if (groundedHit) {
                const float ceiling = calf || part == LeftThigh || part == RightThigh ? .55f : .35f;
                bodyVelocity -= groundNormal_ * std::max(0.f, bodyVelocity.dot(groundNormal_) - ceiling);
            }
            body->setAngularVelocity(sample.angular);
        }
        body->setLinearVelocity(capped(bodyVelocity, impact_.playerFlight ? 45.f : impact_.kind == ImpactKind::Explosion ? 12.f : 6.5f));
        bodyToBone_[i] = bodyPose.inverseTimes(pose[part]);
        calibration_.bodyToBone[i]=bodyToBone_[i];
        previousBodyPose_[i] = bodyPose;
        world_.addRigidBody(body.get(), bodyGroup, groundGroup | bodyGroup | vehicleGroup);
        bodies_[i] = std::move(body);

        if (part == Hips) continue;
        auto& parent = *bodies_[spec.parent];
        const auto& parentPose = parent.getWorldTransform();
        const auto pivot = pose[part].getOrigin();
        if (spec.swing == 0.f) {
            const bool knee = part == LeftCalf || part == RightCalf;
            // Choose the flexion axis perpendicular to the limb, including poses
            // where an elbow starts away from the torso.
            btVector3 perpendicular, other;
            btPlaneSpace1(axis, perpendicular, other);
            auto hingeAxis = unitOr(right_ - axis * right_.dot(axis), perpendicular);
            if (hingeAxis.dot(right_) < 0) hingeAxis = -hingeAxis;
            if (knee) hingeAxis = -hingeAxis;
            const btTransform jointPose(shortestArcQuat(up, hingeAxis), pivot);
            auto joint = std::make_unique<btHingeConstraint>(
                parent, *bodies_[i], parentPose.inverseTimes(jointPose), bodyPose.inverseTimes(jointPose), true);
            // Both joint frames coincide at capture, so Bullet reports zero
            // even if the knee/elbow was already bent. Offset its allowed arc
            // by that captured flexion; otherwise a crouched handoff locks the
            // legs in a crouch and can leave the corpse perched upright.
            const auto parentAxis = parentPose.getBasis().getColumn(1);
            const float capturedFlex = std::clamp(std::atan2(hingeAxis.dot(parentAxis.cross(axis)),
                parentAxis.dot(axis)), knee ? -.10f : -.16f, knee ? 2.25f : 2.40f);
            capturedFlex_[i] = capturedFlex;
            joint->setLimit((knee ? -.10f : -.16f) - capturedFlex,
                            (knee ? 2.25f : 2.40f) - capturedFlex, .92f, .32f, 1.f);
            joints_[i - 1] = std::move(joint);
        } else {
            // Cone limits have different forward/side ranges. A shortest arc
            // from world X leaves their roll tied to the map axes, changing
            // the allowed fall when an otherwise identical ped turns around.
            // Build their frame from the captured body's anatomical axes.
            const auto reference = btFabs(axis.dot(forward_)) < .95f ? forward_ : right_;
            const auto sagittal = unitOr(reference - axis * reference.dot(axis), up);
            const auto lateral = axis.cross(sagittal).normalized();
            const btMatrix3x3 frame(axis.x(), sagittal.x(), lateral.x(),
                                    axis.y(), sagittal.y(), lateral.y(),
                                    axis.z(), sagittal.z(), lateral.z());
            btQuaternion jointRotation;
            frame.getRotation(jointRotation);
            const btTransform jointPose(jointRotation, pivot);
            auto joint = std::make_unique<btConeTwistConstraint>(
                parent, *bodies_[i], parentPose.inverseTimes(jointPose), bodyPose.inverseTimes(jointPose));
            joint->setLimit(spec.swing, spec.sideSwing, spec.twist, .90f, .30f, 1.f);
            joint->setDamping(.24f);
            joints_[i - 1] = std::move(joint);
        }
        world_.addConstraint(joints_[i - 1].get(), true);
    }

    // A captured animation can already put two capsules inside each other.
    // Keep those pairs out of the solver so they cannot kick the model apart.
    for (unsigned a = 0; a < PartCount; ++a) {
        for (unsigned b = a + 1; b < PartCount; ++b) {
            if (specs[b].parent == a) continue;
            Overlap contact;
            world_.contactPairTest(bodies_[a].get(), bodies_[b].get(), contact);
            if (contact.penetrating) {
                bodies_[a]->setIgnoreCollisionCheck(bodies_[b].get(), true);
                bodies_[b]->setIgnoreCollisionCheck(bodies_[a].get(), true);
            }
        }
    }

    initBehaviour();
    if (impact_.kind == ImpactKind::Gunshot && !impact_.continuingFall && !impact_.severingCuts && !impact_.buckshot && !nm_.stagger.active) {
        // v0.79: a crouched or bent body cannot stumble, and the impulse of a
        // bullet alone moves it a few centimetres. Throw it off its feet.
        const auto spine = unitOr(pose[Chest].getOrigin() - pose[Hips].getOrigin(), up);
        const float hipHeight = groundNormal_.dot(pose[Hips].getOrigin()) - groundHeight_;
        if (hipHeight < .74f || spine.dot(groundNormal_) < .80f) drivenDown(impact_.direction, 1.15f + .95f * impact_.strength);
    }
    const auto push = impact_.direction;
    const float power = impact_.strength;
    if (severingShot(impact_)) {
        // A cut bypasses the living catch. The struck branch will be removed
        // before the first solver step, so transmit the impact to the torso
        // explicitly instead of relying on a joint which is about to vanish.
        // This is a new hit even when an earlier stumble supplied the pose.
        return;
    }
    // A living catch has already consumed the push. Transfer its remaining
    // motion instead of hitting the chest a second time at the handover.
    if (impact_.continuingFall) return;
    switch (impact_.kind) {
        case ImpactKind::Gunshot: {
            if (impact_.buckshot) {
                auto horizontal = push;
                horizontal.setZ(0.f);
                horizontal = unitOr(horizontal, forward_);
                bodies_[Chest]->applyImpulse(horizontal * (18.f + 25.f * power), up * .08f);
                bodies_[Hips]->applyCentralImpulse(horizontal * (12.f + 15.f * power));
                break;
            }
            const float side = nearArm_ == LeftUpperArm ? -1.f : 1.f;
            const auto part = impact_.wound == Head ? Chest : impact_.wound;
            const auto impulse = push * (8.f + 9.f * power);
            if (groundedHit && part >= LeftThigh) {
                bodies_[part]->applyCentralImpulse(impulse * .42f);
                bodies_[Hips]->applyCentralImpulse(impulse * .58f);
            } else if (impact_.hasPoint) {
                // v0.42: a known entry point supplies the real lever arm.
                bodies_[part]->applyImpulse(impulse, capped(impact_.point - bodies_[part]->getCenterOfMassPosition(), .20f));
            } else {
                bodies_[part]->applyImpulse(impulse, right_ * (side * .09f) + up * .07f);
            }
            break;
        }
        case ImpactKind::Vehicle:
            bodies_[Hips]->applyImpulse(push * (28.f + 57.f * power) + up * (3.f + 14.f * power), -up * .10f);
            bodies_[Chest]->applyImpulse(push * (7.f + 20.f * power), up * .13f);
            break;
        case ImpactKind::Shove:
            bodies_[Chest]->applyImpulse(push * (24.f + 18.f * power), up * .17f);
            break;
        case ImpactKind::Collapse:
            bodies_[Chest]->applyImpulse(push * 9.f, up * .11f);
            break;
        case ImpactKind::Explosion:
            bodies_[Chest]->applyImpulse(push * (13.f + 26.f * power), up * .20f);
            break;
    }
}

Ragdoll::~Ragdoll() {
    if (sceneryBody_) world_.removeRigidBody(sceneryBody_.get());
    for (auto& vehicle : vehicles_) {
        if (vehicle.body) world_.removeRigidBody(vehicle.body.get());
    }
    for (auto& joint : joints_) if (joint) world_.removeConstraint(joint.get());
    for (auto& body : bodies_) world_.removeRigidBody(body.get());
    if(groundEnabled_)world_.removeRigidBody(ground_.get());
}

bool Ragdoll::translate(const btVector3& displacement) {
    if(!std::isfinite(displacement.length2()) || displacement.length2()>36.f)return false;
    if(displacement.length2()<1e-12f)return true;
    for(unsigned i=0;i<PartCount;++i) {
        auto pose=bodies_[i]->getWorldTransform();pose.getOrigin()+=displacement;
        auto previous=bodies_[i]->getInterpolationWorldTransform();previous.getOrigin()+=displacement;
        bodies_[i]->setWorldTransform(pose);bodies_[i]->setInterpolationWorldTransform(previous);
        previousBodyPose_[i].getOrigin()+=displacement;
        bodies_[i]->activate(true);world_.updateSingleAabb(bodies_[i].get());
    }
    for(auto& point:nm_.stagger.plant)point+=displacement;
    nm_.stagger.from+=displacement;nm_.stagger.to+=displacement;
    feedback_.feet.fill(false);feedback_.arms.fill(false);nm_.contacts=0;nm_.torsoTouching=false;
    return true;
}

bool Ragdoll::setGroundPlane(const btVector3& normal,const btVector3& point,bool underCentre) {
    const float length2=normal.length2();
    if(!std::isfinite(length2) || length2<.5f || length2>2.f ||
       !std::isfinite(point.length2()) || point.length2()>1e12f)return false;
    const auto n=normal/btSqrt(length2);if(n.z()<.55f)return false;
    const float height=n.dot(point);
    // v0.57: once the scenery has shown that the body left its floor, a late
    // floor sample at the old height must not put that floor back under it.
    // A sample taken under the body's own weight is the game's word, though:
    // if the game still finds that floor there, the imported mesh has a hole,
    // and this body stops believing the mesh rather than sink through a floor.
    if(nm_.overVoid && height>nm_.voidCeiling-.5f) {
        if(!underCentre)return false;
        nm_.overVoid=false;feedback_.overVoid=false;nm_.edgePull=0.f;
        if(nm_.voidByMesh) {
            nm_.sceneryTrusted=false;nm_.sceneryRefused=true;
            feedback_.sceneryTrusted=false;feedback_.sceneryRefused=true;
        }
    } else if(!nm_.overVoid && groundEnabled_ && elapsed_>0.f && euphoriaTuning().enabled && height<groundHeight_-1.f &&
              n.dot(feedback_.center)>height+1.f && std::isfinite(feedback_.center.length2())) {
        // The floor under the body is now more than a metre lower and the body
        // is still up here: it has gone off an edge, whoever noticed first.
        nm_.overVoid=true;nm_.voidByMesh=false;nm_.voidCeiling=groundHeight_;feedback_.overVoid=true;
    }
    if(groundEnabled_ && (n-groundNormal_).length2()<1e-6f && std::abs(height-groundHeight_)<.005f)return false;
    if(groundEnabled_)world_.removeRigidBody(ground_.get());
    groundNormal_=n;groundHeight_=height;
    groundShape_=std::make_unique<btStaticPlaneShape>(n,height);
    ground_->setCollisionShape(groundShape_.get());
    world_.addRigidBody(ground_.get(),groundGroup,bodyGroup);groundEnabled_=true;
    for(auto& body:bodies_)body->activate(true);
    return true;
}

void Ragdoll::disableGroundPlane() {
    if(!groundEnabled_)return;
    world_.removeRigidBody(ground_.get());groundEnabled_=false;
    for(auto& body:bodies_)body->activate(true);
}

std::array<bool,PartCount+1> Ragdoll::supportedIslands(bool staticOnly) const {
    std::array<bool,PartCount+1> supported{};
    std::array<std::array<bool,PartCount+1>,PartCount+1> restsOn{};
    const auto partOf=[&](const btCollisionObject* object) {
        for(unsigned i=0;i<PartCount;++i)if(object==bodies_[i].get())return static_cast<int>(i);
        return -1;
    };
    for(int i=0;i<dispatcher_.getNumManifolds();++i) {
        const auto* manifold=dispatcher_.getManifoldByIndexInternal(i);
        const btCollisionObject* object[2]{static_cast<const btCollisionObject*>(manifold->getBody0()),
                                         static_cast<const btCollisionObject*>(manifold->getBody1())};
        const int part[2]{partOf(object[0]),partOf(object[1])};
        for(int j=0;j<manifold->getNumContacts();++j) {
            const auto& point=manifold->getContactPoint(j);
            if(point.getDistance()>.025f)continue;
            for(unsigned side=0;side<2;++side)if(part[side]>=0) {
                const auto normal=side==0 ? point.m_normalWorldOnB : -point.m_normalWorldOnB;
                if(normal.z()<.2f)continue; // A brushing wall is not support.
                const auto island=goreIsland(static_cast<Part>(part[side]),cuts_);
                if(part[1-side]>=0) {
                    const auto other=goreIsland(static_cast<Part>(part[1-side]),cuts_);
                    if(other!=island)restsOn[island][other]=true;
                } else if(object[1-side]==ground_.get() || object[1-side]==sceneryBody_.get() ||
                          (!staticOnly && object[1-side]->isKinematicObject())) supported[island]=true;
            }
        }
    }
    // Most frames have just one connected island. No support propagation
    // is needed there, even when it is touching itself.
    if (!cuts_) return supported;
    // Detached pieces may rest on the supported torso or on another piece.
    // A mutually touching pile in mid-air cannot create its own support.
    for(unsigned pass=0;pass<PartCount;++pass) {
        bool changed=false;
        for(unsigned a=0;a<=PartCount;++a)if(!supported[a])
            for(unsigned b=0;b<=PartCount;++b)if(restsOn[a][b] && supported[b]) {
                supported[a]=true; changed=true; break;
            }
        if(!changed) break;
    }
    return supported;
}

void Ragdoll::wakeUnsupportedBodies() {
    const auto support=supportedIslands(false);
    for(unsigned i=0;i<PartCount;++i)
        if(!bodies_[i]->isActive() && !support[goreIsland(static_cast<Part>(i),cuts_)])bodies_[i]->activate(true);
}

void Ragdoll::letThrough(Part part, bool open) {
    if (sceneryBody_) {
        bodies_[part]->setIgnoreCollisionCheck(sceneryBody_.get(), open);
        sceneryBody_->setIgnoreCollisionCheck(bodies_[part].get(), open);
        // Contacts already found would keep holding it.
        if (auto* proxy = bodies_[part]->getBroadphaseHandle())
            world_.getBroadphase()->getOverlappingPairCache()->cleanProxyFromPairs(proxy, &dispatcher_);
        bodies_[part]->activate(true);
    }
    const auto bit = static_cast<std::uint16_t>(1u << part);
    through_ = static_cast<std::uint16_t>(open ? through_ | bit : through_ & ~bit);
}

// The walls of these games are single sheets. An arm or a leg that is thrown
// hard enough can end up on the other side of one, and then the wall holds the
// whole body by it: it hangs there and shakes. Such a limb stops colliding with
// the scenery until its joint has pulled it back out. The floor still holds it.
void Ragdoll::freeTrappedLimbs() {
    if (!sceneryBody_ || !euphoriaTuning().enabled) return;
    trapProbe_ += fixedStep;
    if (trapProbe_ < .05f) return;
    const float step = trapProbe_;
    trapProbe_ = 0.f;
    const auto middle = bodies_[Hips]->getCenterOfMassPosition().lerp(bodies_[Chest]->getCenterOfMassPosition(), .5f);
    for (unsigned i = Head; i < PartCount; ++i) {
        const auto part = static_cast<Part>(i);
        if (detached(part)) { if (through_ & (1u << i)) letThrough(part, false); trappedFor_[i] = 0.f; continue; }
        const auto parent = specs[i].parent;
        const auto from = parent == Hips || parent == Chest ? middle : bodies_[parent]->getCenterOfMassPosition();
        const auto to = bodies_[i]->getCenterOfMassPosition();
        const auto cast = [&](const btVector3& end, float margin) {
            btCollisionWorld::ClosestRayResultCallback hit(from, end);
            btTransform a, b;
            a.setIdentity(); a.setOrigin(from); b.setIdentity(); b.setOrigin(end);
            btCollisionWorld::rayTestSingle(a, b, sceneryBody_.get(), sceneryShape_.get(), sceneryBody_->getWorldTransform(), hit);
            if (!hit.hasHit()) return false;
            const auto normal = hit.m_hitNormalWorld.normalized();
            // A wall, or a ledge or table top well above the floor. The floor
            // itself never lets anything through.
            return (std::abs(normal.dot(groundNormal_)) < .60f || groundNormal_.dot(hit.m_hitPointWorld) - groundHeight_ > .25f) &&
                std::abs((end - hit.m_hitPointWorld).dot(normal)) > margin && std::abs((from - hit.m_hitPointWorld).dot(normal)) > .03f;
        };
        const bool parentThrough = through_ & (1u << parent);
        const bool open = through_ & (1u << i);
        // Shut again only once the whole thickness of the limb is back, or the
        // sheet would catch it halfway and push it either way.
        const bool behind = open ? cast(to + unitOr(to - from, up) * (specs[i].radius + .03f), 0.f) : cast(to, .03f);
        trappedFor_[i] = behind || parentThrough ? std::max(0.f, trappedFor_[i]) + step : open ? std::min(0.f, trappedFor_[i]) - step : 0.f;
        if (!open && trappedFor_[i] > .09f) { letThrough(part, true); ++freedTotal_; }
        else if (open && trappedFor_[i] < -.12f) { letThrough(part, false); trappedFor_[i] = 0.f; }
        if (through_ & (1u << i)) {
            // The joint alone may be too weak to lift it out against friction.
            const auto home = unitOr(from - to, up);
            bodies_[i]->activate(true);
            bodies_[i]->applyCentralImpulse(home * (specs[i].mass * std::max(0.f, 1.3f - bodies_[i]->getLinearVelocity().dot(home))));
        }
    }
}

void Ragdoll::setWorldGeometry(const std::vector<WorldTriangle>& triangles) {
    std::uint64_t signature = 1469598103934665603ull;
    for (const auto& triangle : triangles) for (const auto& point : {triangle.a, triangle.b, triangle.c}) {
        for (int axis = 0; axis < 3; ++axis) {
            const float value = point[axis];
            std::uint32_t bits;
            std::memcpy(&bits, &value, sizeof(bits));
            signature = (signature ^ bits) * 1099511628211ull;
        }
    }
    if (signature == scenerySignature_) return;
    scenerySignature_ = signature;
    // A list cut off at the limit may be missing floor: good enough to
    // collide with, not good enough to say where a floor ends.
    sceneryComplete_ = triangles.size() < maxWorldTriangles;
    // Removing/replacing a support surface does not reliably wake a sleeping
    // Bullet island. Let gravity run again before considering it settled.
    for(auto& body:bodies_)body->activate(true);
    for (unsigned i = 0; i < PartCount; ++i) if (through_ & (1u << i)) letThrough(static_cast<Part>(i), false);
    if (sceneryBody_) world_.removeRigidBody(sceneryBody_.get());
    sceneryBody_.reset();
    sceneryShape_.reset();
    sceneryMesh_ = std::make_unique<btTriangleMesh>();
    for (std::size_t i = 0; i < std::min(triangles.size(), maxWorldTriangles); ++i) {
        const auto& triangle = triangles[i];
        if ((triangle.b - triangle.a).cross(triangle.c - triangle.a).length2() > .000001f)
            sceneryMesh_->addTriangle(triangle.a, triangle.b, triangle.c, false);
    }
    if (sceneryMesh_->getNumTriangles() == 0) return;
    sceneryShape_ = std::make_unique<btBvhTriangleMeshShape>(sceneryMesh_.get(), true);
    sceneryShape_->setMargin(.012f);
    sceneryBody_ = std::make_unique<btRigidBody>(0, nullptr, sceneryShape_.get());
    sceneryBody_->setFriction(.8f);
    sceneryBody_->setRestitution(.02f);
    world_.addRigidBody(sceneryBody_.get(), groundGroup, bodyGroup);
}

void Ragdoll::setVehicles(const VehicleCollider* vehicles, std::size_t count) {
    count = std::min(count, vehicles_.size());
    for (auto& proxy : vehicles_) {
        if (!proxy.body) continue;
        bool found = false;
        for (std::size_t i = 0; i < count; ++i) {
            if (vehicles[i].id == proxy.id && vehicles[i].profiled == bool(proxy.profile) &&
                (vehicles[i].halfExtents-proxy.bounds).length2()<.0001f) found = true;
        }
        if (!found) {
            for(auto& body:bodies_)body->activate(true);
            world_.removeRigidBody(proxy.body.get());
            proxy.body.reset();
            proxy.shape.reset();
            proxy.profile.reset();
            proxy.id = 0;
        }
    }
    for (std::size_t i = 0; i < count; ++i) {
        const auto& collider = vehicles[i];
        auto slot = std::find_if(vehicles_.begin(), vehicles_.end(), [&](const auto& proxy) {
            return proxy.body && proxy.id == collider.id;
        });
        if (slot == vehicles_.end()) {
            slot = std::find_if(vehicles_.begin(), vehicles_.end(), [](const auto& proxy) {
                return !proxy.body;
            });
            if (slot == vehicles_.end()) continue;
            slot->id = collider.id;
            slot->bounds = collider.halfExtents;
            btCollisionShape* shape;
            if (collider.profiled) {
                slot->profile = std::make_unique<CarProfile>(collider.halfExtents);
                shape = &slot->profile->combined;
            } else {
                slot->shape = std::make_unique<btBoxShape>(collider.halfExtents);
                shape = slot->shape.get();
            }
            slot->body = std::make_unique<btRigidBody>(0, nullptr, shape);
            slot->body->setCollisionFlags(btCollisionObject::CF_KINEMATIC_OBJECT);
            slot->body->setActivationState(DISABLE_DEACTIVATION);
            slot->body->setFriction(collider.profiled ? .40f : .56f);
            slot->body->setWorldTransform(collider.pose);
            slot->body->setInterpolationWorldTransform(collider.pose);
            world_.addRigidBody(slot->body.get(), vehicleGroup, bodyGroup);
        } else if ((slot->body->getWorldTransform().getOrigin() - collider.pose.getOrigin()).length2() > 16.f) {
            slot->body->setWorldTransform(collider.pose);
            slot->body->setInterpolationWorldTransform(collider.pose);
        }
        slot->goal = collider.pose;
    }
}

void Ragdoll::aim(Part part, Part parent, const btVector3& desired, float strength) {
    if (detached(part)) return;
    auto& body = *bodies_[part];
    auto& base = *bodies_[parent];
    const auto current = body.getWorldTransform().getBasis().getColumn(1);
    const auto relativeSpeed = body.getAngularVelocity() - base.getAngularVelocity();
    const auto torque = capped((current.cross(desired) * 14.f - relativeSpeed * 1.35f) * strength, 11.f);
    body.applyTorque(torque);
    base.applyTorque(-torque);
}

void Ragdoll::supportFoot(Part calf, float strength, float contactHeight) {
    const unsigned index=calf==LeftCalf ? 0 : 1;
    if (detached(calf) || !feedback_.feet[index]) return;
    auto& body = *bodies_[calf];
    const auto lever = body.getWorldTransform().getBasis() * footLocal_[calf == LeftCalf ? 0 : 1];
    const auto foot = body.getCenterOfMassPosition() + lever;
    const auto& normal=supportNormal_[index];
    const auto distance = normal.dot(foot-supportPoint_[index]);
    if (distance > contactHeight) return;
    const auto velocity = body.getVelocityInLocalPoint(lever);
    const auto vertical = velocity.dot(normal);
    const auto support = std::clamp((.12f - distance) * 1900.f - vertical * 150.f, 0.f, 340.f);
    body.applyForce((normal * support - capped((velocity - normal * vertical) * 110.f, 120.f))
                    * strength, lever);
}

void Ragdoll::updateFallContact() {
    feedback_.feet.fill(false); feedback_.arms.fill(false);
    nm_.rollLoad=0.f;
    nm_.contacts = 0; nm_.torsoTouching = false;
    for (int i = 0; i < dispatcher_.getNumManifolds(); ++i) {
        const auto* contact = dispatcher_.getManifoldByIndexInternal(i);
        const auto* a = contact->getBody0();
        const auto* b = contact->getBody1();
        const auto environment = [&](const btCollisionObject* object) {
            return object == ground_.get() || object == sceneryBody_.get();
        };
        if (!environment(a) && !environment(b)) continue;
        const auto* actor = environment(a) ? b : a;
        for (int j = 0; j < contact->getNumContacts(); ++j) {
            const auto& point = contact->getContactPoint(j);
            if (point.getDistance()>=.015f || point.getAppliedImpulse()<=.02f) continue;
            // A brushing wall is not a landing. Release the reflex only when
            // an upward-facing surface actually carries the torso's weight.
            const auto normal = environment(b) ? point.m_normalWorldOnB : -point.m_normalWorldOnB;
            const auto position = environment(b) ? point.getPositionWorldOnB() : point.getPositionWorldOnA();
            for (unsigned foot=0;foot<2;++foot) {
                const auto calf=foot==0 ? LeftCalf : RightCalf;
                if (actor==bodies_[calf].get() && !detached(calf) && normal.dot(groundNormal_)>.45f) {
                    feedback_.feet[foot]=true; supportPoint_[foot]=position; supportNormal_[foot]=normal;
                }
                const auto upper=foot==0 ? LeftUpperArm : RightUpperArm;
                const auto fore=static_cast<Part>(upper+1);
                if ((actor==bodies_[upper].get() || actor==bodies_[fore].get()) && !detached(fore))
                    feedback_.arms[foot]=true;
            }
            const bool torso=actor==bodies_[Hips].get() || actor==bodies_[Chest].get() ||
                (actor==bodies_[Head].get() && !detached(Head));
            if ((actor==bodies_[Hips].get() || actor==bodies_[Chest].get()) &&
                normal.dot(groundNormal_)>.65f && point.getAppliedImpulse()>nm_.rollLoad) {
                nm_.rollLoad=point.getAppliedImpulse();
                nm_.rollPart=actor==bodies_[Hips].get() ? Hips : Chest;
                nm_.rollNormal=normal;
                nm_.rollPoint=position;
            }
            ++nm_.contacts;
            if (torso && normal.dot(groundNormal_)>.45f) nm_.torsoTouching = true;
            if (torso && torsoContactAt_<0.f && normal.dot(groundNormal_)>.45f && point.getAppliedImpulse()>.08f) {
                torsoContactAt_ = elapsed_;
            }
        }
    }
}

void Ragdoll::controlArm(Part upper, const btVector3& currentUp, const btVector3& currentRight,
                         const btVector3& currentForward, float upright, float effort) {
    const unsigned index=upper==LeftUpperArm ? 0 : 1;
    const auto fore=static_cast<Part>(upper+1);
    auto& motor=static_cast<btHingeConstraint&>(*joints_[fore-1]);
    auto& control=feedback_.control[index];
    const bool injured=upper==LeftUpperArm ? impact_.wound==LeftUpperArm || impact_.wound==LeftForearm :
        impact_.wound==RightUpperArm || impact_.wound==RightForearm;
    effort*=impact_.armStrength[index]*(impact_.kind==ImpactKind::Gunshot && injured ? .40f : 1.f);
    if (detached(upper) || detached(fore) || effort<=.001f) {
        motor.enableMotor(false); control.action=ArmAction::Relaxed; control.effort=0.f; return;
    }
    const auto shoulder=(bodies_[upper]->getWorldTransform()*bodyToBone_[upper]).getOrigin();
    const auto elbow=(bodies_[fore]->getWorldTransform()*bodyToBone_[fore]).getOrigin();
    const auto hand=elbow+bodies_[fore]->getWorldTransform().getBasis().getColumn(1)*calibration_.lengths[fore];
    const float first=std::clamp((elbow-shoulder).length(),.10f,.55f);
    const float second=std::clamp(calibration_.lengths[fore],.10f,.55f);
    const float reach=first+second;
    const float side=index==0 ? -1.f : 1.f;
    const auto outward=currentRight*side;
    const auto planarVelocity=feedback_.velocity-groundNormal_*feedback_.velocity.dot(groundNormal_);
    const auto lean=currentUp-groundNormal_*upright;
    const auto travel=unitOr(planarVelocity+lean*1.4f,impact_.direction);
    const bool backward=travel.dot(currentForward)<-.30f;
    const auto shoulderVelocity=bodies_[upper]->getVelocityInLocalPoint(shoulder-bodies_[upper]->getCenterOfMassPosition());
    const float down=shoulderVelocity.dot(groundNormal_);
    const bool falling=upright<.86f || down<-.45f;
    ArmAction action=ArmAction::Balance;
    btVector3 target=hand+outward*.09f-planarVelocity*.045f+currentForward*.04f;
    if (falling) {
        // Cast ahead of each shoulder against scenery only. This can discover
        // a step or obstacle; it never mistakes another limb for a handhold.
        const auto ahead=capped(planarVelocity*.16f+travel*.20f,.34f)+outward*.035f;
        const auto from=shoulder+groundNormal_*.025f;
        const auto to=shoulder+ahead-groundNormal_*(reach+.85f);
        btCollisionWorld::ClosestRayResultCallback ray(from,to);
        ray.m_collisionFilterGroup=bodyGroup; ray.m_collisionFilterMask=groundGroup;
        world_.rayTest(from,to,ray);
        if (!backward && ray.hasHit() && (ray.m_hitPointWorld-shoulder).length()<reach+.32f &&
            (ray.m_hitPointWorld-shoulder).dot(currentForward)>-.10f) {
            action=ArmAction::Brace;
            target=ray.m_hitPointWorld+ray.m_hitNormalWorld*.06f;
        } else {
            // A backward or distant landing calls for an inward protective
            // posture, not a reach through the back toward the floor.
            action=ArmAction::Protect;
            target=(bodies_[Chest]->getWorldTransform()*bodyToBone_[Chest]).getOrigin()+
                currentUp*.16f+currentForward*.18f+outward*.19f;
        }
        const float lateral=travel.dot(currentRight);
        effort*=std::abs(lateral)>.45f && lateral*side<0.f ? .65f : 1.f;
    }
    if (feedback_.arms[index]) {
        action=ArmAction::Absorb; target=shoulder+(hand-shoulder)*.85f; effort*=.30f;
    }
    if (control.action==ArmAction::Relaxed) control.target=hand;
    control.target=control.target.lerp(target,1.f-std::exp(-fixedStep*20.f));
    control.action=action; control.effort=effort;

    // A two-link target supplies a shoulder direction and elbow flexion.
    // Torque tracking keeps the physical joints and collision solver in charge.
    const auto delta=control.target-shoulder;
    const auto direction=unitOr(delta,-currentUp);
    const float distance=std::clamp(delta.length(),std::abs(first-second)+.035f,reach-.025f);
    const float along=(first*first-second*second+distance*distance)/(2.f*distance);
    const float bend=btSqrt(std::max(0.f,first*first-along*along));
    const auto preference=outward*.65f-currentUp*.20f+currentForward*.12f;
    const auto perpendicular=unitOr(preference-direction*preference.dot(direction),outward);
    const auto upperDirection=unitOr(direction*along+perpendicular*bend,-currentUp);
    aim(upper,Chest,upperDirection,effort*.80f);
    const float flex=btAcos(std::clamp((distance*distance-first*first-second*second)/(2.f*first*second),-1.f,1.f));
    motor.enableMotor(true);
    motor.setMaxMotorImpulse(.14f*effort);
    motor.setMotorTarget(std::clamp(flex,.12f,1.8f)-capturedFlex_[fore],fixedStep);
}

void Ragdoll::controlMuscles() {
    // Restored corpse poses wake for collision without a new balancing effort.
    if (impact_.continuingFall && impact_.kind == ImpactKind::Collapse) return;
    const bool shot = impact_.kind == ImpactKind::Gunshot;
    const bool groundReaction = shot || impact_.kind == ImpactKind::Shove;
    const bool vehicle = impact_.kind == ImpactKind::Vehicle;
    const bool blast = impact_.kind == ImpactKind::Explosion;
    const bool immediate = shot && (impact_.wound == Head || (cuts_ & cutBit(Head)));
    feedback_.center.setZero(); feedback_.velocity.setZero();
    float mass=0.f;
    for (unsigned i=0;i<PartCount;++i) if (!detached(static_cast<Part>(i))) {
        feedback_.center+=bodies_[i]->getCenterOfMassPosition()*specs[i].mass;
        feedback_.velocity+=bodies_[i]->getLinearVelocity()*specs[i].mass;
        mass+=specs[i].mass;
    }
    feedback_.center/=mass; feedback_.velocity/=mass;
    const float supportEnd = shot ? (impact_.continuingFall || immediate ? 0.f : .08f) :
        groundReaction ? .18f : vehicle ? .16f * (1.f - impact_.strength) : blast ? 0.f : .22f;
    const auto hips = bodies_[Hips]->getCenterOfMassPosition();
    const auto chest = bodies_[Chest]->getCenterOfMassPosition();
    const auto upright = unitOr(chest - hips, up).dot(groundNormal_);
    const auto height = groundNormal_.dot(chest) - groundHeight_;
    // Damping in air was previously as strong as damping on the floor. That
    // erased rotation and made a falling body look suspended and rigid.
    // Keep the original resting damping after contact/after the reflex fades.
    if (shot) {
        const float landing = torsoContactAt_ >= 0.f ?
            std::clamp((elapsed_ - torsoContactAt_) / .16f, 0.f, 1.f) : 0.f;
        const float relax = std::max(landing, std::clamp((elapsed_ - .8f) / .35f, 0.f, 1.f));
        for (auto& body : bodies_) body->setDamping(.10f + .14f * relax, .28f + .44f * relax);
    }
    if (elapsed_ < supportEnd && upright > .62f && height > .67f) {
        const float effort = std::clamp((supportEnd - elapsed_) * 9.f, 0.f, 1.f)*impact_.reflexStrength;
        const float contactHeight = groundReaction ? .15f : .24f;
        supportFoot(LeftCalf, effort, contactHeight);
        supportFoot(RightCalf, effort, contactHeight);
        const auto left=bodies_[LeftCalf]->getWorldTransform()*footLocal_[0];
        const auto right=bodies_[RightCalf]->getWorldTransform()*footLocal_[1];
        const auto region=supportRegion(capturePoint(feedback_.center,feedback_.velocity,
            groundNormal_.dot(feedback_.center)-groundHeight_),left,right,right_,feedback_.feet[0],feedback_.feet[1]);
        if (region.valid) aim(Chest,Hips,unitOr(groundNormal_-capped(region.error*1.2f,.22f),up),effort);
        for (const auto calf : {LeftCalf, RightCalf}) {
            auto& hinge = static_cast<btHingeConstraint&>(*joints_[calf - 1]);
            hinge.enableMotor(!groundReaction && !detached(calf));
            if (groundReaction || detached(calf)) continue;
            hinge.setMaxMotorImpulse(.30f * effort);
            hinge.setMotorTarget(.18f + .46f * (1.f - effort) - capturedFlex_[calf], fixedStep);
        }
    } else {
        for (const auto calf : {LeftCalf, RightCalf}) {
            static_cast<btHingeConstraint&>(*joints_[calf - 1]).enableMotor(false);
        }
    }

    const auto currentRight = unitOr(quatRotate(
        (bodies_[Hips]->getWorldTransform() * bodyToBone_[Hips]).getRotation(), calibration_.rightInHips), right_);
    const auto currentUp = unitOr(chest - hips, groundNormal_);
    const auto currentForward = unitOr(currentUp.cross(currentRight), forward_);
    if (shot) {
        const float landing = torsoContactAt_ >= 0.f ?
            std::clamp(1.f - (elapsed_ - torsoContactAt_) / .10f, 0.f, 1.f) : 1.f;
        const float tone = landing * std::clamp((.52f - elapsed_) / .18f, 0.f, 1.f)*impact_.reflexStrength;
        for (const auto calf : {LeftCalf, RightCalf}) {
            auto& hinge = static_cast<btHingeConstraint&>(*joints_[calf - 1]);
            const bool injured = calf == LeftCalf ?
                impact_.wound == LeftCalf || impact_.wound == LeftThigh :
                impact_.wound == RightCalf || impact_.wound == RightThigh;
            const bool leading = impact_.wound >= LeftThigh ? injured :
                (calf == LeftCalf) == (nearArm_ == LeftUpperArm);
            const float phase = std::clamp((elapsed_ - (leading ? .025f : .10f)) / .24f, 0.f, 1.f);
            const bool active = tone > 0.f && phase > 0.f && upright > .35f && height > .60f && !detached(calf);
            hinge.enableMotor(active);
            if (!active) continue;
            // A short, bounded flexion effort initiates support loss. The
            // solver then supplies the fall; there is no position/height snap.
            const float flex = std::max(capturedFlex_[calf],
                std::min(1.55f, capturedFlex_[calf] + (leading ? .95f : .65f) * phase*
                    (impact_.continuingFall ? impact_.reflexStrength : 1.f)));
            hinge.setMaxMotorImpulse((leading ? .18f : .12f) * tone);
            hinge.setMotorTarget(flex - capturedFlex_[calf], fixedStep);
        }
    }

    const float braceEnd = shot ? 1.05f : vehicle ? .42f : blast ? .27f : .52f;
    const float contactFade = torsoContactAt_ >= 0.f ?
        std::clamp(1.f - (elapsed_ - torsoContactAt_) / .16f, 0.f, 1.f) : 1.f;
    const float effort = (immediate ? 0.f : std::clamp((braceEnd - elapsed_) * 7.f, 0.f, 1.f)) *
        contactFade*impact_.reflexStrength;
    for (const auto upper : {LeftUpperArm, RightUpperArm}) {
        controlArm(upper,currentUp,currentRight,currentForward,upright,effort);
    }
}

bool Ragdoll::detached(Part part) const { return goreIsland(part,cuts_)!=0; }

bool Ragdoll::severingShot(const Impact& impact) {
    if(impact.kind!=ImpactKind::Gunshot || impact.wound>=PartCount ||
       !std::isfinite(impact.direction.length2()) || !std::isfinite(impact.strength) ||
       !goreIsland(impact.wound,impact.severingCuts&allowedCuts) || detached(impact.wound))return false;
    const auto point=(bodies_[impact.wound]->getWorldTransform()*bodyToBone_[impact.wound]).getOrigin();
    const float power=std::clamp(impact.strength,0.f,1.f);
    severImpulse(impact.wound,point,impact.direction,
                  impact.buckshot ? 48.f+28.f*power : 32.f+24.f*power);
    return true;
}

void Ragdoll::severImpulse(Part part,const btVector3& point,const btVector3& direction,float impulse) {
    const auto root=severRoot(part);
    if (root==Chest || root==Hips || detached(part)) return;
    const auto push=unitOr(direction,up)*std::clamp(impulse,0.f,80.f);
    // Share one bounded total impulse. Use the branch mass to keep the elbow
    // or knee from kicking its lighter child away from the rest of the piece.
    for (const auto core : {Hips,Chest}) {
        auto& body=*bodies_[core];body.activate(true);
        const float share=core==Hips ? .32f : .40f;
        const auto lever=core==Hips ? btVector3(0,0,0) : capped(point-body.getCenterOfMassPosition(),.12f);
        body.applyImpulse(push*share,lever);
    }
    float mass=0.f;
    for(unsigned i=0;i<PartCount;++i) if(severRoot(static_cast<Part>(i))==root) mass+=specs[i].mass;
    for(unsigned i=0;i<PartCount;++i) if(severRoot(static_cast<Part>(i))==root) {
        auto& body=*bodies_[i];body.activate(true);
        body.applyCentralImpulse(push*(.28f*specs[i].mass/mass));
    }
    for(auto& body:bodies_) {
        body->setLinearVelocity(capped(body->getLinearVelocity(),12.f));
        body->setAngularVelocity(capped(body->getAngularVelocity(),12.f));
    }
}

void Ragdoll::hit(Part part,const btVector3& point,const btVector3& direction,float impulse,bool severing) {
    if(part>=PartCount || !std::isfinite(point.length2()) || !std::isfinite(direction.length2()))return;
    if(severing && !detached(part) && severRoot(part)!=Chest && severRoot(part)!=Hips) {
        severImpulse(part,point,direction,std::clamp(impulse,0.f,9.f));return;
    }
    auto& body=*bodies_[part];body.activate(true);
    registerBullet(part,&point,direction,std::clamp(impulse/9.f,0.f,1.f));
    body.applyImpulse(unitOr(direction,up)*std::clamp(impulse,0.f,9.f),capped(point-body.getCenterOfMassPosition(),.25f));
    if(!severing && !nm_.stagger.active) {
        // v0.79: the same for a body that is hit while it kneels, falls or
        // lies there. Rounds of one burst add up to one push, not to ten.
        const float fresh=.22f+.78f*std::clamp((nm_.sinceBullet-.04f)/.30f,0.f,1.f);
        drivenDown(direction,(.55f+1.5f*std::clamp(impulse/9.f,0.f,1.f))*fresh,part);
    }
    body.setLinearVelocity(capped(body.getLinearVelocity(),12.f));
    body.setAngularVelocity(capped(body.getAngularVelocity(),12.f));
}

// Speed along the shot, most at the shoulders and little at the feet, so the
// body is bowled over instead of sliding away. A lying body is only nudged.
void Ragdoll::drivenDown(const btVector3& direction,float speed,Part struck) {
    const float scale=euphoriaTuning().enabled ? std::clamp(euphoriaTuning().downPush,0.f,2.f) : 0.f;
    if(scale<=0.f || !(speed>0.f) || !std::isfinite(direction.length2()) || detached(struck))return;
    auto along=direction-groundNormal_*direction.dot(groundNormal_);
    if(along.length2()<1e-4f)return;
    along.normalize();
    const float chest=groundNormal_.dot(bodies_[Chest]->getCenterOfMassPosition())-groundHeight_;
    const float raised=std::clamp((chest-.22f)/.32f,0.f,1.f);
    // Never faster than a hard shove, however many rounds arrive.
    const float room=std::clamp(2.6f*scale-linearVelocity().dot(along),0.f,2.6f*scale);
    const float gain=std::min(speed*scale*(.26f+.74f*raised),room);
    constexpr float share[PartCount]{.72f,1.f,.85f,.95f,.85f,.95f,.85f,.42f,.12f,.42f,.12f};
    for(unsigned i=0;i<PartCount;++i) {
        const auto part=static_cast<Part>(i);if(detached(part))continue;
        float amount=share[i];
        // Lying down there is no top to tip over: the struck region leads.
        if(raised<1.f)amount=amount*raised+(1.f-raised)*(part==struck ? 1.2f : part==specs[struck].parent || specs[i].parent==struck ? .8f : .35f);
        auto& body=*bodies_[i];body.activate(true);
        body.setLinearVelocity(capped(body.getLinearVelocity()+along*(gain*amount)+groundNormal_*(gain*.10f*raised*amount),12.f));
    }
}

void Ragdoll::detach(std::uint16_t cuts,bool kick) {
    cuts&=allowedCuts;
    for (const auto part : severRoots) {
        if (!(cuts&cutBit(part)) || (cuts_&cutBit(part))) continue;
        auto& joint=joints_[part-1];
        if (joint) { world_.removeConstraint(joint.get()); joint.reset(); }
        const auto parent=specs[part].parent;
        // Avoid a cut capsule being launched by its parent's initial overlap.
        bodies_[part]->setIgnoreCollisionCheck(bodies_[parent].get(),true);
        bodies_[parent]->setIgnoreCollisionCheck(bodies_[part].get(),true);
        if (kick) {
            const auto away=unitOr(bodies_[part]->getCenterOfMassPosition()-bodies_[parent]->getCenterOfMassPosition(),right_);
            bodies_[parent]->activate(true);
            for (unsigned i=0;i<PartCount;++i) if (severRoot(static_cast<Part>(i))==part) {
                bodies_[i]->activate(true);
                bodies_[i]->setLinearVelocity(capped(bodies_[i]->getLinearVelocity()+away*.55f,12.f));
            }
        }
        cuts_|=cutBit(part);
    }
}

void Ragdoll::advance(float seconds) {
    accumulator_ += std::clamp(seconds, 0.f, .05f);
    for (int steps = static_cast<int>(accumulator_ / fixedStep); steps > 0; --steps) {
        wakeUnsupportedBodies();
        for (auto& proxy : vehicles_) {
            if (!proxy.body) continue;
            const auto from = proxy.body->getWorldTransform();
            // A 144 Hz render update may contain no 120 Hz physics step.
            // Interpolate over all time still in the accumulator, including
            // the fraction carried to the next update. Going all the way to
            // the latest car sample here would alternate slow and fast hits.
            const float blend = std::min(1.f,fixedStep/accumulator_);
            const auto displacement = capped((proxy.goal.getOrigin() - from.getOrigin()) * blend, .35f);
            proxy.body->setWorldTransform(btTransform(from.getRotation().slerp(proxy.goal.getRotation(), blend),
                                                     from.getOrigin() + displacement));
        }
        for (unsigned i = 0; i < PartCount; ++i) previousBodyPose_[i] = bodies_[i]->getWorldTransform();
        freeTrappedLimbs();
        controlBody();
        world_.stepSimulation(fixedStep, 0);
        updateFallContact();
        if (sceneryBody_ && !worldContact_) {
            for (int i = 0; i < dispatcher_.getNumManifolds() && !worldContact_; ++i) {
                const auto* contact = dispatcher_.getManifoldByIndexInternal(i);
                if (contact->getBody0() != sceneryBody_.get() && contact->getBody1() != sceneryBody_.get()) continue;
                for (int j = 0; j < contact->getNumContacts(); ++j)
                    worldContact_ |= contact->getContactPoint(j).getAppliedImpulse() > .25f;
            }
        }
        if (!vehicleContact_) {
            for (int i = 0; i < dispatcher_.getNumManifolds() && !vehicleContact_; ++i) {
                const auto* contact = dispatcher_.getManifoldByIndexInternal(i);
                if (!contact->getBody0()->isKinematicObject() && !contact->getBody1()->isKinematicObject()) continue;
                for (int j = 0; j < contact->getNumContacts(); ++j) {
                    if (contact->getContactPoint(j).getAppliedImpulse() > 1.f) {
                        vehicleContact_ = true;
                        break;
                    }
                }
            }
        }
        elapsed_ += fixedStep;
        accumulator_ -= fixedStep;
    }
}

bool Ragdoll::readyToGetUp() const {
    if (performing()) return false;
    if (elapsed_ < 1.f) return false;
    // v0.79: a body sitting against a wall, or draped over something, has its
    // chest higher than one lying down. It used to wait for a fall that never
    // came. Once it has been still for a moment it may get up from there.
    if (nm_.restTime > .45f) return true;
    if (groundNormal_.dot(bodies_[Chest]->getCenterOfMassPosition()) - groundHeight_ > .65f) return false;
    for (const auto part : {Hips, Chest, LeftCalf, RightCalf}) {
        if (bodies_[part]->getLinearVelocity().length2() > .28f * .28f ||
            bodies_[part]->getAngularVelocity().length2() > 1.1f * 1.1f) return false;
    }
    return true;
}

bool Ragdoll::hasStaticSupport() const {
    const auto support=supportedIslands(true);
    for(unsigned i=0;i<PartCount;++i)if(!support[goreIsland(static_cast<Part>(i),cuts_)])return false;
    return true;
}

bool Ragdoll::settled() const {
    if (elapsed_ < 1.5f || dying() || nm_.kneel.active || !hasStaticSupport()) return false;
    // v0.72: a body balanced on something can rock for a very long time. Ten
    // seconds after its last movement, slow is still enough to free its solver.
    const float slack = nm_.last.length > 0.f && !nm_.last.active && elapsed_ - nm_.last.endedAt > 10.f ? 2.5f : 1.f;
    for (const auto& body : bodies_) {
        const auto linear=body->getLinearVelocity().length2(),angular=body->getAngularVelocity().length2();
        if (!std::isfinite(linear) || !std::isfinite(angular) || linear > .18f * .18f * slack * slack || angular > .7f * .7f * slack * slack) return false;
    }
    return true;
}

PoseTips transformPoseTips(const Pose& previous, const Pose& current, const PoseTips& tips) {
    const auto move = [&](Part part, const btVector3& tip) {
        return current[part] * (previous[part].inverse() * tip);
    };
    return {move(LeftForearm, tips.leftHand), move(RightForearm, tips.rightHand),
            move(LeftCalf, tips.leftFoot), move(RightCalf, tips.rightFoot)};
}

bool movingVehicleNearPose(const Pose& pose, const VehicleCollider& vehicle, const btVector3& velocity) {
    const auto speed2 = velocity.length2();
    if (!(speed2 > .4f * .4f && speed2 < 6400.f)) return false;
    const auto localVelocity = vehicle.pose.getBasis().transpose() * velocity;
    const auto anticipation = capped(localVelocity * .2f, 1.5f).absolute();
    const auto extent = vehicle.halfExtents + btVector3(.55f, .55f, .55f) + anticipation;
    const auto inverse = vehicle.pose.inverse();
    for (const auto& bone : pose) {
        const auto point = (inverse * bone.getOrigin()).absolute();
        if (point.x() < extent.x() && point.y() < extent.y() && point.z() < extent.z()) return true;
    }
    return false;
}

btVector3 Ragdoll::linearVelocity() const {
    btVector3 velocity(0,0,0);float mass=0;
    for(unsigned i=0;i<PartCount;++i)if(!detached(static_cast<Part>(i))) {
        velocity+=bodies_[i]->getLinearVelocity()*specs[i].mass;mass+=specs[i].mass;
    }
    return mass>0 ? velocity/mass : btVector3(0,0,0);
}

Pose Ragdoll::bonePose() const {
    Pose pose;
    const float alpha = accumulator_ / fixedStep;
    for (unsigned i = 0; i < PartCount; ++i) {
        const auto& body = bodies_[i]->getWorldTransform();
        const btTransform blended(previousBodyPose_[i].getRotation().slerp(body.getRotation(), alpha),
                                  previousBodyPose_[i].getOrigin().lerp(body.getOrigin(), alpha));
        pose[i] = blended * bodyToBone_[i];
    }
    return pose;
}

}  // namespace ragdoll
