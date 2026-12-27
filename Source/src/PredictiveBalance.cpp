#include "PredictiveBalance.h"
#include "LiveReaction.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace ragdoll {
namespace {
btVector3 flat(btVector3 v) { v.setZ(0); return v; }
bool finite(const btVector3& v) { return std::isfinite(v.x()) && std::isfinite(v.y()) && std::isfinite(v.z()); }
btVector3 limit(const btVector3& v, float maximum) {
    return v.length2() > maximum*maximum ? v.normalized()*maximum : v;
}
btVector3 unit(const btVector3& v, const btVector3& fallback) {
    return v.length2() > 1e-6f ? v.normalized() : fallback;
}
float cross(const btVector3& a, const btVector3& b) { return a.x()*b.y()-a.y()*b.x(); }
float smooth(float v) { v=std::clamp(v,0.f,1.f); return v*v*(3.f-2.f*v); }
float floorAt(const PredictiveControl& p, const btVector3& point) {
    return p.floorPoint.z()-p.floorNormal.dot(flat(point-p.floorPoint))/p.floorNormal.z();
}
}

btVector3 capturePoint(const btVector3& center, const btVector3& velocity, float height) {
    if (!finite(center)) return btVector3(0,0,0);
    if (!std::isfinite(height)) height=1.f;
    // Linear inverted-pendulum approximation: xi = c + v / sqrt(g / h).
    return flat(center) + (finite(velocity) ? flat(velocity) : btVector3(0,0,0)) *
        btSqrt(std::clamp(height,.45f,1.5f)/9.81f);
}

SupportRegion supportRegion(const btVector3& point, const btVector3& left, const btVector3& right,
                            const btVector3& across, bool leftContact, bool rightContact,
                            float leftCapacity, float rightCapacity) {
    SupportRegion result;
    if ((!leftContact && !rightContact) || !finite(point) || !finite(left) || !finite(right)) return result;
    const auto side=unit(flat(across),btVector3(1,0,0));
    const auto forward=btVector3(-side.y(),side.x(),0);
    std::array<btVector3,8> points;
    int count=0;
    const auto foot=[&](const btVector3& center, float capacity) {
        capacity=std::clamp(capacity,.25f,1.f);
        const float width=.070f*(.55f+.45f*capacity), length=.14f*(.7f+.3f*capacity);
        for (float x : {-1.f,1.f}) for (float y : {-1.f,1.f})
            points[count++]=flat(center)+side*(x*width)+forward*(y*length);
    };
    if (leftContact) foot(left,leftCapacity);
    if (rightContact) foot(right,rightCapacity);
    std::sort(points.begin(),points.begin()+count,[](const auto& a,const auto& b) {
        return a.x()<b.x() || (a.x()==b.x() && a.y()<b.y());
    });
    std::array<btVector3,16> hull;
    int size=0;
    for (int i=0;i<count;++i) {
        while (size>=2 && cross(hull[size-1]-hull[size-2],points[i]-hull[size-1])<=0.f) --size;
        hull[size++]=points[i];
    }
    const int lower=size+1;
    for (int i=count-2;i>=0;--i) {
        while (size>=lower && cross(hull[size-1]-hull[size-2],points[i]-hull[size-1])<=0.f) --size;
        hull[size++]=points[i];
    }
    --size;
    if (size<3) return result;
    const auto p=flat(point);
    float distance2=std::numeric_limits<float>::max(), margin=std::numeric_limits<float>::max();
    bool inside=true;
    for (int i=0;i<size;++i) {
        const auto a=hull[i], edge=hull[(i+1)%size]-a;
        const float length2=edge.length2();
        if (length2<1e-10f) continue;
        const float signedDistance=cross(edge,p-a)/btSqrt(length2);
        inside &= signedDistance>=-1e-5f;
        margin=std::min(margin,signedDistance);
        const auto closest=a+edge*std::clamp((p-a).dot(edge)/length2,0.f,1.f);
        const float d2=(p-closest).length2();
        if (d2<distance2) { distance2=d2; result.closest=closest; }
    }
    result.valid=true;
    result.margin=inside ? std::max(0.f,margin) : -btSqrt(distance2);
    if (inside) result.closest=p;
    result.error=p-result.closest;
    return result;
}

void injureBalanceSupport(BalanceRecovery& r, const Impact& impact) {
    if (impact.kind!=ImpactKind::Gunshot) return;
    const bool left=impact.wound==LeftThigh || impact.wound==LeftCalf;
    const bool right=impact.wound==RightThigh || impact.wound==RightCalf;
    if (!left && !right) return;
    auto& capacity=left ? r.predictive.leftCapacity : r.predictive.rightCapacity;
    capacity=std::max(.28f,capacity-(.25f+.45f*std::clamp(impact.strength,0.f,1.f)));
    // Prefer moving the injured foot, leaving the healthier one to support
    // the body. Capacity is a temporary gameplay response, not a medical model.
    r.predictive.preferredLeft=left;
    r.predictive.havePreferredFoot=true;
}

void enablePredictiveBalance(BalanceRecovery& r, const Pose& pose, const PoseTips& tips,
                             const Impact& impact, const btVector3& root,
                             const btVector3& ground, const btVector3& normal) {
    auto& p=r.predictive;
    p={}; p.enabled=true;
    p.floorPoint=ground;
    p.floorNormal=finite(normal) && normal.z()>.55f ? normal.normalized() : btVector3(0,0,1);
    const auto center=poseCenterOfMass(pose,tips);
    p.centerOffset=limit(flat(center-root),.28f);
    p.height=std::clamp(p.floorNormal.dot(center-ground),.55f,1.40f);
    p.lastCenter=center; p.lastRoot=root; p.observed=finite(center);
    const auto plant=[&](const btVector3& foot, Part thigh) {
        const auto hip=pose[thigh].getOrigin();
        const float raised=foot.z()-floorAt(p,foot)-r.ankleHeight;
        const float trust=1.f-smooth((raised-.04f)/.16f);
        auto point=hip+limit(flat(foot-hip),.22f)*trust;
        point.setZ(floorAt(p,point)+r.ankleHeight);
        return point;
    };
    r.left=plant(tips.leftFoot,LeftThigh); r.right=plant(tips.rightFoot,RightThigh);
    const float phase=(tips.leftFoot.z()-floorAt(p,tips.leftFoot))-
                      (tips.rightFoot.z()-floorAt(p,tips.rightFoot));
    if (btFabs(phase)>.035f) { p.havePreferredFoot=true; p.preferredLeft=phase>0.f; }
    injureBalanceSupport(r,impact);
    p.stanceCapacity=(p.leftCapacity+p.rightCapacity)*.5f;
}

void observePredictiveBalance(BalanceRecovery& r, const Pose& pose, const PoseTips& tips,
                              const btVector3& root, float seconds) {
    auto& p=r.predictive;
    if (!p.enabled) return;
    const auto center=poseCenterOfMass(pose,tips);
    if (!finite(center) || !finite(root) || (center-root).length2()>4.f) return;
    if (p.observed && seconds>=1.f/240.f && seconds<=.12f && (root-p.lastRoot).length2()<.5625f) {
        const auto shape=limit(flat((center-p.lastCenter)-(root-p.lastRoot))/seconds,1.f);
        p.shapeVelocity=p.shapeVelocity.lerp(shape,1.f-std::exp(-seconds*12.f));
    } else p.shapeVelocity.setZero();
    const float blend=seconds>0.f && seconds<=.12f ? 1.f-std::exp(-seconds*16.f) : 1.f;
    p.centerOffset=p.centerOffset.lerp(limit(flat(center-root),.28f),blend);
    p.height=p.height+(std::clamp(p.floorNormal.dot(center-p.floorPoint),.55f,1.40f)-p.height)*blend;
    p.lastCenter=center; p.lastRoot=root; p.observed=true; p.observationAge=0.f;
}

btVector3 advancePredictiveBalance(BalanceRecovery& r, const btVector3& root, float age,
                                   float dt, bool nativeGait, bool drivingCatch) {
    auto& p=r.predictive;
    auto& swing=r.swing;
    r.nativeVelocity=r.nativeVelocity.lerp(limit(flat(root-r.lastRoot)/dt,3.5f),1.f-std::exp(-dt*12.f));
    r.lastRoot=root; r.landingAge+=dt; r.sincePush+=dt; p.observationAge+=dt;
    r.runLock=std::max(0.f,r.runLock-dt);
    if (p.observationAge>.12f) p.shapeVelocity*=std::exp(-dt*10.f);
    if (r.fallRequested) return btVector3(0,0,0);
    bool landed=false;
    if (swing.active()) {
        swing.elapsed+=dt;
        if (swing.elapsed>=swing.duration) {
            (swing.left ? r.left : r.right)=swing.to;
            swing.duration=0.f; r.landingAge=0.f;
            if (!r.catchBlocked) {
                ++r.landedSteps; landed=true;
                const float capacity=swing.left ? p.leftCapacity : p.rightCapacity;
                r.momentum*=r.shotCollapse ? .72f : .38f+.30f*(1.f-capacity);
                r.strain*=.84f;
            }
        }
    }
    const auto center=flat(root)+p.centerOffset;
    const auto velocity=limit(r.momentum+(drivingCatch ? btVector3(0,0,0) : r.nativeVelocity*.35f)+p.shapeVelocity*.35f,4.f);
    p.capturePoint=capturePoint(center,velocity,p.height);
    const bool airborne=swing.active() && swing.elapsed>swing.duration*.12f;
    const bool leftContact=!(airborne && swing.left), rightContact=!(airborne && !swing.left);
    const auto current=supportRegion(p.capturePoint,r.left,r.right,r.across,leftContact,rightContact,
                                     p.leftCapacity,p.rightCapacity);
    const auto future=supportRegion(p.capturePoint,swing.active() && swing.left ? swing.to : r.left,
        swing.active() && !swing.left ? swing.to : r.right,r.across,true,true,p.leftCapacity,p.rightCapacity);
    p.captureError=current.error; p.singleSupport=airborne;
    p.urgency=std::clamp(current.error.length()/.35f,0.f,1.f);
    const auto span=flat(r.right-r.left);
    const float rightLoad=std::clamp(flat(center-r.left).dot(span)/std::max(span.length2(),.001f),0.f,1.f);
    p.stanceCapacity=airborne ? (swing.left ? p.rightCapacity : p.leftCapacity) :
        p.leftCapacity*(1.f-rightLoad)+p.rightCapacity*rightLoad;
    const float leftReserve=p.leftCapacity*p.leftCapacity, rightReserve=p.rightCapacity*p.rightCapacity;
    const auto support=airborne ? (swing.left ? r.right : r.left) :
        (r.left*leftReserve+r.right*rightReserve)/(leftReserve+rightReserve);
    p.weightShift=limit(flat(support-center)*.25f,.055f)*(1.f-r.gaitBlend);

    const float reserve=std::clamp(1.f-.30f*std::max(0.f,r.strain-.65f),.60f,1.f);
    const bool unreachable=future.error.length()>.24f*reserve && r.momentum.length()>1.70f*reserve;
    p.unstableTime=unreachable ? p.unstableTime+dt : std::max(0.f,p.unstableTime-dt*2.f);
    const bool shotFall = r.shotCollapse &&
        ((r.shot.collapse>.70f && r.shot.dip>.20f) || age>=shotStaggerLimit ||
         (r.catchBlocked && r.blockedAge>.12f));
    const bool lostBalance = !r.shotCollapse &&
        ((swing.active() && swing.elapsed>.14f && p.unstableTime>.12f && r.strain>=.95f) ||
         (landed && r.stepsSincePush>=4 && current.error.length()>.10f) ||
         (age>1.90f && current.error.length()>.12f && r.momentum.length()>.55f));
    if (shotFall || lostBalance) {
        r.fallRequested=true; return btVector3(0,0,0);
    }
    if (r.catchBlocked) {
        r.blockedAge+=dt;
        if (!r.shotCollapse && r.blockedAge>.16f && r.strain>.68f && r.momentum.length()>.65f*r.failureSpeed)
            r.fallRequested=true;
        r.momentum*=std::exp(-dt*(r.strain>.68f ? .8f : 12.f));
        if (r.blockedAge>.20f && !r.fallRequested) stopBalance(r);
        return btVector3(0,0,0);
    }
    const bool captured=!swing.active() && current.error.length()<.035f && r.momentum.length()<.36f;
    p.stableTime=captured ? p.stableTime+dt : 0.f;
    if (!r.shotCollapse && !r.returningToGait && r.runLock<=0.f && age>.20f &&
        (p.stableTime>.12f || (nativeGait && r.strain<.35f && captured))) {
        r.returningToGait=true; r.stopped=true; r.momentum.setZero();
    }
    if (r.returningToGait) { r.gaitBlend=std::min(1.f,r.gaitBlend+dt/.16f); return btVector3(0,0,0); }
    if (r.stopped || age<.045f) return btVector3(0,0,0);

    if (!landed && !swing.active() && r.stepsSincePush<4 && r.sincePush<1.65f &&
        (!r.shotCollapse || r.shot.support>.32f) &&
        current.error.length()>.025f && r.momentum.length()>.28f) {
        const auto direction=unit(current.error,unit(r.momentum,btVector3(0,1,0)));
        const float side=direction.dot(r.across);
        const float load=std::clamp((center-flat(r.left)).dot(flat(r.right-r.left))/
            std::max(flat(r.right-r.left).length2(),.001f),0.f,1.f);
        const bool left=r.steps>0 ? !swing.left : p.havePreferredFoot ? p.preferredLeft :
            btFabs(side)>.22f ? side<0.f : load>.55f;
        const auto start=left ? r.left : r.right, stance=left ? r.right : r.left;
        const auto outward=r.across*(left ? -1.f : 1.f);
        auto goal=p.capturePoint+direction*.015f+outward*.04f;
        goal+=outward*std::max(0.f,.12f-flat(goal-stance).dot(outward));
        const float capacity=left ? p.leftCapacity : p.rightCapacity;
            const float effort=r.shot.enabled ? .62f+.38f*r.shot.support : 1.f;
            const auto stride=limit(flat(goal-start),(r.stepsSincePush==0 ? .42f : .48f)*(.8f+.2f*capacity)*effort);
        const float length=stride.length();
        if (length>.06f) {
            auto landing=start+stride;
            landing.setZ(floorAt(p,landing)+r.ankleHeight);
            swing={start,landing,0.f,.20f+.20f*length+.04f*(1.f-capacity)+
                   (r.shot.enabled ? .05f*(1.f-r.shot.support) : 0.f),
                   std::clamp((.05f+.10f*length)*effort,.035f,.105f),left};
            ++r.steps; ++r.stepsSincePush;
        }
    }
    if (!swing.active()) {
        r.momentum*=std::exp(-dt*8.f);
        if (r.sincePush>.18f) r.strain=std::max(0.f,r.strain-dt*1.2f);
        return btVector3(0,0,0);
    }
    const auto direction=unit(r.momentum,btVector3(0,0,0));
    const auto stance=swing.left ? r.right : r.left;
    const float room=std::max(0.f,.46f-(center-flat(stance)).dot(direction));
    const auto movement=limit(r.momentum*dt,std::min(.10f,room));
    r.momentum*=std::exp(-dt*.95f);
    return nativeGait && !drivingCatch ? btVector3(0,0,0) : movement;
}

}  // namespace ragdoll
