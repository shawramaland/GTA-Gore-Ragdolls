#include "PlayerStunts.h"
#include <algorithm>
#include <cmath>

namespace ragdoll {
namespace {
bool finite(const btVector3& v){return std::isfinite(v.length2()) && v.length2()<1e12f;}
btVector3 bounded(btVector3 v,float limit){return v.length2()>limit*limit ? v.normalized()*limit : v;}
float speed(const btVector3& v){return btVector3(v.x(),v.y(),0).length();}
}
void PlayerStuntDetector::reset(){previous_={};sampled_=falling_=hasEvent_=airborne_=false;fallingAt_=lastEvent_=airborneAt_=0;highestZ_=0;}
PlayerStuntEvent PlayerStuntDetector::update(const PlayerStuntFrame& f,const PlayerStuntTuning& tune) {
    if(!f.valid || !f.player || f.blocked || !(std::isfinite(f.health) && f.health>0) ||
       !finite(f.position) || !finite(f.velocity) || !finite(f.vehicleVelocity)) {reset();return {};}
    if(sampled_ && (previous_.player!=f.player || f.now<previous_.now ||
                   f.now-previous_.now>200u || (f.position-previous_.position).length2()>100.f))reset();
    const auto old=previous_;const bool consecutive=sampled_ && f.now>old.now;
    previous_=f;sampled_=true;
    if(f.alreadyActive || (hasEvent_ && f.now-lastEvent_<2500u)){falling_=airborne_=false;return {};}
    const auto event=[&](PlayerStunt kind,btVector3 velocity,float strength) {
        hasEvent_=true;lastEvent_=f.now;falling_=airborne_=false;
        return PlayerStuntEvent{kind,bounded(velocity,40.f),std::clamp(strength,0.f,1.f)};
    };
    if(consecutive && old.inVehicle && old.driver && !f.inVehicle && !f.standing && f.falling && f.canFall &&
       speed(old.vehicleVelocity)>=(old.kind==StuntVehicle::Bike ? tune.bikeSpeed : tune.carSpeed) && f.velocity.length2()>9.f &&
       ((old.kind==StuntVehicle::Bike && tune.bikeCrashes) || (old.kind==StuntVehicle::Car && tune.carCrashes)))
        return event(PlayerStunt::NativeBailout,f.velocity,.55f);
    if(f.inVehicle) {
        falling_=airborne_=false;
        if(!consecutive || !f.driver || !old.driver || !old.inVehicle || !f.vehicle || old.vehicle!=f.vehicle ||
           f.kind!=old.kind || !f.collision)return {};
        const bool bike=f.kind==StuntVehicle::Bike;
        if((bike && !tune.bikeCrashes) || (!bike && (f.kind!=StuntVehicle::Car || !tune.carCrashes)))return {};
        auto direction=old.vehicleVelocity;direction.setZ(0);
        const float before=direction.length();
        const float after=speed(f.vehicleVelocity),actualLoss=before-after;
        const auto carResult=[&](CarCrashDecision decision,PlayerStuntEvent result=PlayerStuntEvent{}) {
            result.carDecision=decision;result.speedBefore=before;result.speedAfter=after;return result;
        };
        if(before<(bike ? tune.bikeSpeed : tune.carSpeed))return bike ? PlayerStuntEvent{} : carResult(CarCrashDecision::TooSlow);
        direction/=before;
        const float loss=(old.vehicleVelocity-f.vehicleVelocity).dot(direction);
        if(bike) {
            if(loss<tune.crashDelta || loss<before*.30f)return {};
        } else {
            // A glancing hit can turn the velocity vector without removing
            // much speed. Cars require real speed loss as well as the forward
            // loss, a high prior speed and a severe fractional slowdown.
            constexpr float epsilon=.0001f;
            if(actualLoss+epsilon<tune.carCrashDelta || actualLoss+epsilon<before*tune.carLossRatio ||
               loss+epsilon<tune.carCrashDelta)return carResult(CarCrashDecision::InsufficientLoss);
        }
        auto launch=old.vehicleVelocity*.72f;
        launch.setZ(std::clamp(old.vehicleVelocity.z()+2.7f,1.8f,5.f));
        const auto result=event(bike ? PlayerStunt::BikeCrash : PlayerStunt::CarCrash,launch,(bike ? loss : actualLoss)/22.f);
        return bike ? result : carResult(CarCrashDecision::Eject,result);
    }
    if(f.standing || !f.canFall || !tune.highFalls){falling_=airborne_=false;return {};}
    if(!airborne_){airborne_=true;airborneAt_=f.now;highestZ_=f.position.z();}
    highestZ_=std::max(highestZ_,f.position.z());
    // Clearance alone also describes an ordinary jump near a ledge. Require
    // real descent from the observed apex and time to start before landing.
    const float downward=-f.velocity.z();
    const float remaining=std::max(0.f,f.clearance-1.f);
    const float timeToGround=downward>0 ? (std::sqrt(downward*downward+19.62f*remaining)-downward)/9.81f : 0.f;
    const bool descent=f.floorKnown && std::isfinite(f.clearance) && f.clearance>=3.f && downward>=5.f &&
        highestZ_-f.position.z()>=tune.fallHeight && timeToGround>=.28f && f.now-airborneAt_>=200u;
    if(!descent){falling_=false;return {};}
    if(!falling_){falling_=true;fallingAt_=f.now;return {};}
    if(f.now-fallingAt_<80u)return {};
    return event(PlayerStunt::HighFall,f.velocity,std::clamp(-f.velocity.z()/20.f,.2f,.8f));
}

StuntHandover inspectPlayerStunt(PlayerStuntGuard& guard,const PlayerDeathSnapshot& s) {
    if(!s.sameIdentity || s.inVehicle || s.cutscene || !finite(s.nativeRoot) ||
       !finite(guard.lastNativeRoot) || !std::isfinite(s.health) ||
       (s.nativeRoot-guard.lastNativeRoot).length2()>64.f || s.now-guard.startedAt>30000u)return StuntHandover::Native;
    if(s.phase==PlayerPhase::Dying && s.health<=0)return StuntHandover::Death;
    if(s.phase!=PlayerPhase::Alive || s.health<=0)return StuntHandover::Native;
    if(s.body) {
        for(const auto& bone:*s.body) {
            if(!finite(bone.getOrigin()) || (bone.getOrigin()-(*s.body)[Hips].getOrigin()).length2()>9.f)return StuntHandover::Native;
            for(unsigned row=0;row<3;++row)if(!finite(bone.getBasis().getRow(row)))return StuntHandover::Native;
            const auto d=bone.getBasis().determinant();if(!(d>.25f && d<4.f))return StuntHandover::Native;
        }
        const auto centre=(*s.body)[Hips].getOrigin().lerp((*s.body)[Chest].getOrigin(),.4f);
        if((centre-s.nativeRoot).length2()>100.f)return StuntHandover::Native;
    }
    guard.lastNativeRoot=s.nativeRoot;return StuntHandover::Continue;
}
std::optional<PlayerRootMotion> playerRootMotion(const Pose& pose,const btVector3& anchor,const btVector3& root,
    const btVector3& velocity,const std::optional<btVector3>& floor,float footOffset,bool standing) {
    const auto centre=pose[Hips].getOrigin().lerp(pose[Chest].getOrigin(),.4f);
    if(!finite(root) || !finite(anchor) || !finite(centre) || !finite(velocity) ||
       !std::isfinite(footOffset) || footOffset<.5f || footOffset>1.5f)return {};
    PlayerRootMotion motion;motion.position=centre+anchor;motion.velocity=bounded(velocity,100.f);
    if(floor) {
        if(!finite(*floor))return {};
        const float minimum=floor->z()+footOffset;
        if(motion.position.z()<minimum) {
            motion.position.setZ(minimum);motion.floorClamped=true;
            // Native damage owns the first landing. Once native support has
            // accepted it, do not feed the same downward impact back again.
            if(standing && motion.velocity.z()<0)motion.velocity.setZ(0);
        }
    }
    if(!finite(motion.position) || (motion.position-root).length2()>36.f)return {};
    return motion;
}
bool playerStuntCanRecover(std::uint32_t now,std::uint32_t startedAt,std::uint32_t groundedAt,bool standing,bool ready,std::uint32_t restedMs) {
    // v0.79: on top of a car, a fence or a bench the game never reports the
    // player as standing. A body that has been still for a second is down.
    if(ready && restedMs>=900u && now-startedAt>1200u)return true;
    return standing && ((now-startedAt>1200u && ready) || (groundedAt && now-groundedAt>4000u));
}
const char* playerStuntName(PlayerStunt kind) {
    switch(kind){case PlayerStunt::HighFall:return "high fall";case PlayerStunt::CarCrash:return "car crash ejection";
    case PlayerStunt::BikeCrash:return "bike crash ejection";case PlayerStunt::NativeBailout:return "native vehicle bailout";
    default:return "none";}
}
}
