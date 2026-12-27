#include "ShotResponse.h"
#include "LiveReaction.h"
#include <algorithm>
#include <cmath>

namespace ragdoll {
namespace {
const btVector3 up(0,0,1);
float smooth(float x) { x=std::clamp(x,0.f,1.f); return x*x*(3.f-2.f*x); }
btVector3 unit(btVector3 v, const btVector3& fallback) {
    v.setZ(0); return v.length2()>1e-6f ? v.normalized() : fallback;
}
btVector3 limit(const btVector3& v, float max) { return v.length2()>max*max ? v.normalized()*max : v; }
void spring(btVector3& x, btVector3& v, const btVector3& goal, float frequency, float damping, float dt) {
    v+=((goal-x)*(frequency*frequency)-v*(2.f*damping*frequency))*dt;
    x+=v*dt;
}
float side(Part p) {
    return p==LeftThigh || p==LeftCalf || p==LeftUpperArm || p==LeftForearm ? -1.f :
           p==RightThigh || p==RightCalf || p==RightUpperArm || p==RightForearm ? 1.f : 0.f;
}
}

btQuaternion responseRotation(const btVector3& v) {
    const auto length=v.length();
    return length>1e-6f ? btQuaternion(v/length,length) : btQuaternion::getIdentity();
}

void addShotResponse(BalanceRecovery& r, const Impact& hit) {
    if (hit.kind!=ImpactKind::Gunshot) return;
    auto& s=r.shot;
    const float power=std::clamp(hit.strength,0.f,1.f);
    s.direction=unit(hit.direction,s.forward);
    s.wound=hit.wound; s.woundSide=side(hit.wound); s.sinceHit=0.f;
    s.pain=std::min(1.4f,s.pain+.35f+.42f*power);
    s.fatigue=std::min(1.3f,s.fatigue+.05f+.12f*power);
    const bool leftArm=hit.wound==LeftUpperArm || hit.wound==LeftForearm;
    const bool rightArm=hit.wound==RightUpperArm || hit.wound==RightForearm;
    if (leftArm || rightArm) {
        auto& strength=s.armStrength[leftArm ? 0 : 1];
        strength=std::max(.18f,strength-(.35f+.35f*power));
    }
    // A local impulse first disturbs the chest; hips and head respond later.
    // Do not translate the entire body as if every bullet were a shove.
    const bool leg=hit.wound==LeftThigh || hit.wound==LeftCalf || hit.wound==RightThigh || hit.wound==RightCalf;
    s.chestRate=limit(s.chestRate+up.cross(s.direction)*(leg ? .55f : .85f+power*.65f)+
                      up*(s.woundSide*.40f),3.2f);
    s.dipRate=std::max(s.dipRate,.05f+.10f*power);
}

void beginShotResponse(BalanceRecovery& r, const Impact& hit) {
    if (hit.kind!=ImpactKind::Gunshot) return;
    r.shot={}; r.shot.enabled=true;
    r.shot.armStrength=hit.armStrength;
    r.shot.support=std::clamp(hit.reflexStrength,0.f,1.f);
    r.shot.reserve=r.shot.support;
    r.shot.fatigue=(1.f-r.shot.support)*.5f;
    r.shot.across=r.across; r.shot.forward=unit(up.cross(r.across),{0,1,0});
    addShotResponse(r,hit);
}

void advanceShotResponse(BalanceRecovery& r, float dt) {
    auto& s=r.shot;
    if (!s.enabled || r.fallRequested) return;
    s.sinceHit+=dt;
    s.pain*=std::exp(-dt*(r.shotCollapse ? 1.25f : 2.8f));
    const auto& p=r.predictive;
    const float capacity=p.enabled ? p.stanceCapacity : 1.f;
    const float urgency=p.enabled ? p.urgency : 0.f;
    // Fatal staggers lose muscle reserve continuously. A wounded load-bearing
    // leg and failed catches exhaust it sooner; a planted step can absorb sway
    // without restarting this state or imposing a particular step count.
    if (r.shotCollapse) s.fatigue=std::min(1.4f,s.fatigue+dt*(.74f+.22f*r.strain+
        .35f*(1.f-capacity)+.18f*urgency+(r.catchBlocked ? .55f : 0.f)));
    else s.fatigue=std::max(0.f,s.fatigue-dt*.28f);
    if (!r.shotCollapse) {
        s.reserve=std::min(1.f,s.reserve+dt*.20f);
        for (auto& strength:s.armStrength) strength=std::min(1.f,strength+dt*.12f);
    }
    const float goal=r.shotCollapse ? smooth((s.fatigue-.22f)/.82f) : 0.f;
    s.collapse+=(goal-s.collapse)*(1.f-std::exp(-dt*10.f));
    s.support=std::clamp(1.f-.85f*s.collapse-.20f*s.pain-.22f*(1.f-capacity),.08f,1.f)*s.reserve;

    const auto fall=unit(s.direction*.55f+(p.enabled ? p.captureError : btVector3(0,0,0)),s.direction);
    const auto tilt=up.cross(fall);
    const auto correction=up.cross(unit(p.enabled ? p.captureError : s.direction,s.direction));
    const auto fold=up.cross(s.forward);
    const float landing=1.f-smooth(r.landingAge/.16f);
    const float transfer=r.swing.active() ? (r.swing.left ? 1.f : -1.f)*
        std::sin(SIMD_PI*std::clamp(r.swing.elapsed/r.swing.duration,0.f,1.f)) : 0.f;
    // While a catch is still possible, counter the capture error. Let the
    // collapse drive take over as the remaining support disappears.
    const float recovery=(1.f-s.collapse)*s.support;
    const auto pelvisGoal=correction*(-.10f*urgency*recovery)+tilt*(.32f*s.collapse)+
        up.cross(s.across)*(.028f*transfer+.055f*s.woundSide*s.collapse);
    const auto chestGoal=pelvisGoal+correction*(-.16f*urgency*recovery)+tilt*(.32f*s.collapse)+
        fold*(.16f*s.pain+.11f*s.collapse)+up*(s.woundSide*.10f*s.pain);
    spring(s.pelvis,s.pelvisRate,pelvisGoal,10.f,.95f,dt);
    spring(s.chest,s.chestRate,chestGoal,13.f,.72f,dt);
    spring(s.head,s.headRate,s.chest*.64f+fold*(.035f*s.pain),9.f,.85f,dt);
    s.pelvis=limit(s.pelvis,.6f); s.chest=limit(s.chest,.95f); s.head=limit(s.head,.8f);
    const float dipGoal=.035f*s.pain+.025f*landing+.33f*s.collapse+.035f*(1.f-capacity);
    s.dipRate+=((dipGoal-s.dip)*110.f-s.dipRate*19.f)*dt;
    s.dip=std::clamp(s.dip+s.dipRate*dt,0.f,.36f);
}

void carryReactionControl(Impact& impact, const BalanceRecovery& r) {
    if (!r.shot.enabled || impact.kind!=ImpactKind::Gunshot) return;
    impact.reflexStrength=std::min(impact.reflexStrength,
        r.shotCollapse ? r.shot.support : std::clamp(1.f-.35f*r.shot.fatigue,.35f,1.f));
    for (unsigned i=0;i<2;++i) impact.armStrength[i]=std::min(impact.armStrength[i],r.shot.armStrength[i]);
}
}
