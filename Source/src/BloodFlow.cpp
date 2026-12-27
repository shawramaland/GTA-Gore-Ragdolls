#include "BloodFlow.h"
#include <algorithm>
#include <cmath>

namespace ragdoll {
namespace {
float fraction(std::uint32_t seed,unsigned shift) {
    return float((seed>>shift)&255u)/255.f;
}
float saturate(float t) {return std::clamp(t,0.f,1.f);}
float ease(float t) {t=saturate(t);return t*t*(3-2*t);}
unsigned byte(float value) {return static_cast<unsigned>(std::clamp(value,0.f,255.f)+.5f);}
}
float BloodFeed::volume(std::uint32_t elapsed) const {
    if(!elapsed)return previous;
    if(elapsed>=1600 || target==previous)return target;
    const float t=elapsed/1600.f;
    return target+(previous-target)*(1-t)*(1-t)*(1-t);
}
void BloodFeed::add(float amount,std::uint32_t elapsed) {
    if(!std::isfinite(amount) || amount<=0)return;
    previous=volume(elapsed);
    target=std::min(12.f,target+amount);
}

void WetFront::deposit(BloodFeed& main,float dx,float dy,float normalZ,float amount,
                       std::uint32_t now,std::uint32_t last,std::uint32_t seed) {
    if(!std::isfinite(dx+dy+amount+normalZ) || amount<=0)return;
    const float mass=std::min(amount,std::max(0.f,12.f-main.target-feed.target));
    if(mass<=0){main.previous=main.volume(now-last);return;}
    const float incline=saturate((1.f-normalZ)*30.f);
    const float phase=fraction(seed,16);
    const float d2=dx*dx+dy*dy;
    const bool split=active() || d2>.095f*.095f || main.target>=.47f;
    if(!active() && split) {
        // A second wound wets its actual landing point. Repeated drops from
        // one wound gradually feed a short side channel, biased downhill.
        if(d2>.095f*.095f) {
            x=dx;y=dy;
        } else {
            const float a=(phase-.5f)*5.7f*(1.f-.89f*incline);
            const float reach=.095f+.062f*fraction(seed,8);
            x=std::cos(a)*reach;
            y=std::sin(a)*reach;
        }
        const float angle=std::atan2(y,x)*(.58f-.50f*incline)+
                          (.5f-fraction(seed,24))*1.32f*(1.f-.8f*incline);
        cosine=std::cos(angle);sine=std::sin(angle);
        born=touched=now;
    }
    float share=0;
    if(split) {
        const float dist=(x-dx)*(x-dx)+(y-dy)*(y-dy);
        share=std::clamp(.40f+(d2-dist)*3.8f,.24f,.91f);
        feed.add(mass*share,now-touched);
        touched=now;
    }
    main.add(mass*(1.f-share),now-last);
}
BloodUV WetFront::vertex(const BloodFilm& film,unsigned i,float w,float h) const {
    const float a=((i%5)*.5f-1.f)*w-x,b=((i/5)*.5f-1.f)*h-y;
    return film.sample((a*cosine+b*sine)/std::max(.01f,2*w),
                       (b*cosine-a*sine)/std::max(.01f,1.70f*h));
}
float poolHeading(const btVector3& normal,float randomAngle) {
    const auto downhill=bloodSpatterAngle(normal,btVector3(0,0,-1));
    if(!downhill || normal.z()>.9992f)return randomAngle;
    return *downhill+.13f*std::sin(randomAngle);
}

BloodFilm bloodFilm(BloodDecal kind,const BloodFeed& feed,float halfWidth,float normalZ,
    std::uint32_t seed,bool mirror,std::uint32_t ageMs,std::uint32_t idleMs,
    float opacity,float drySeconds,bool liquid) {
    BloodFilm f;
    if(!std::isfinite(opacity) || opacity<=0 || !std::isfinite(halfWidth) || halfWidth<=0 ||
       !std::isfinite(normalZ) || !std::isfinite(drySeconds))return f;
    const bool pool=bloodDecalIsPool(kind), wall=kind==BloodDecal::WallRun;
    const float age=ageMs*.001f;
    f.mirrorU=mirror;
    if(!liquid) {
        if(pool)f.left=f.right=f.below=f.above=1.f/bloodPoolScale(feed.target,age,halfWidth);
        f.argb=(byte(opacity*(pool?235.f:245.f))<<24)|0xffffffu;
        return f;
    }

    const float r=fraction(seed,8),s=fraction(seed,16),t=fraction(seed,24);
    // Thin sprays lose their sheen before a deep pool does. Refresh on feed.
    const float duration=std::max(1.f,drySeconds)*(pool?1.f:wall?.66f:.40f)*(.83f+.34f*r);
    const float dry=ease(idleMs*.001f/duration);
    f.argb=(byte(opacity*(pool?251.f:248.f)*(1-.15f*dry))<<24) |
           (byte(255-105*dry)<<16) | (byte(255-80*dry)<<8) | byte(255-152*dry);
    if(pool) {
        const float amount=std::sqrt(std::clamp(feed.volume(idleMs),0.f,12.f));
        // Quick initial wetting, followed by a slower advancing fringe.
        const float advance=1.f-1.f/(1.f+age*.26f);
        const float creep=ease(age/(12.f+10.f*t));
        const float radius=.075f+amount*(.062f+.157f*advance+.049f*creep);
        const float scale=std::clamp(radius/halfWidth,.095f,1.f);
        const float slope=saturate((1-normalZ)*24.f);
        // +u points downhill. Keep the entry point anchored while the upper
        // edge stalls and the lower side spreads farther.
        f.left=1.f/(scale*(.92f+.08f*r-.35f*slope*advance));
        f.right=1.f/std::min(1.f,scale*(.96f+.04f*s+.19f*slope*advance));
        f.above=1.f/(scale*(.75f+.24f*t+.11f*advance*(1-t)));
        f.below=1.f/(scale*(.94f-.23f*s+.12f*creep*s));
        f.bend=(s-.5f)*.34f*advance;
        f.shear=(r-.5f)*.25f*creep;
        f.mirrorV=(seed&8u)!=0;
    } else if(wall) {
        // The centre of the painted impact is row 176 of 256. Stretch only
        // the part below that point. Top droplets stay pinned to the wall.
        f.anchor=176.f/256;
        const float seconds=3.1f+4.3f*s;
        const float run=saturate((age-.08f)/seconds);
        const float reach=.102f+(.32f+.07f*t)*run*(2-run);
        f.below=f.anchor/reach;
        f.runBias=(fraction(seed,0)-.5f)*(1.6f-.8f*run);
        f.above=1.22f;
        f.left=f.right=.94f+.17f*r;
    } else {
        f.mirrorV=(seed&4u)!=0;
        f.shear=(t-.5f)*.18f;
        f.bend=(r-.5f)*.15f;
        f.above=.96f+.22f*s;
        f.below=1.16f-.20f*t;
        // Centre the dense part of the directional fan over the impact.
        if(kind==BloodDecal::Splash || kind==BloodDecal::Spatter || kind==BloodDecal::SpatterWide) {
            f.left=1.17f;
            f.right=.96f;
        }
    }
    return f;
}
} // namespace ragdoll
