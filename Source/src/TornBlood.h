#pragma once
// v0.85. What the torn end of a limb does with its blood: a trail while it flies,
// a splat where it comes down, and a pool of its own where it stays. Through
// v0.84 only the body had a pool, and every piece that a blast threw further
// than a metre was "kept out" of it and lay there dry.
#include "Ragdoll.h"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace ragdoll {
// One pool for each piece, apart from the one under the body.
constexpr int pieceOwnerBit=0x40000000;
constexpr int pieceOwner(int body,Part root) {
    return body<0 ? -1 : pieceOwnerBit|((body&0xffffff)<<4)|(static_cast<int>(root)&15);
}
constexpr bool pieceOwned(int owner) {return owner>=0 && (owner&pieceOwnerBit);}
// Of what a whole body loses. A head holds more than an arm.
constexpr float pieceShare(int owner) {
    return !pieceOwned(owner) ? 1.f : (owner&15)==Head ? .42f : (owner&15)==LeftThigh || (owner&15)==RightThigh ? .38f : .26f;
}
struct TornStep {bool trail=false,land=false,seep=false;float force=0;btVector3 velocity{0,0,0};};
struct TornEnd {
    static constexpr float flying=1.5f,resting=.35f,trailSeconds=5.f;
    static constexpr std::uint32_t seepGap=330u,seepFor=6500u;
    bool seen=false;
    btVector3 last{0,0,0},velocity{0,0,0};
    std::uint32_t at=0,born=0,trailed=0,landedAt=0,stillSince=0,seeped=0;
    unsigned landings=0;
    float sink=0;                          // how fast it was coming down a moment ago, at any frame rate
    btVector3 falling{0,0,0};
    TornStep advance(const btVector3& point,std::uint32_t now) {
        TornStep out;
        if(!std::isfinite(point.length2()))return out;
        if(!seen) {seen=true;last=point;at=born=now;trailed=now;return out;}
        const std::uint32_t elapsed=now-at;
        if(!elapsed)return out;
        // A pause, a loaded game or a jump of the record: no movement to read.
        if(elapsed>250u || (point-last).length2()>4.f*4.f) {last=point;at=now;velocity={0,0,0};sink=0;stillSince=0;return out;}
        const float dt=elapsed*.001f;
        const auto raw=(point-last)/dt;
        velocity=velocity.lerp(raw,1.f-std::exp(-dt/.030f));
        last=point;at=now;
        out.velocity=velocity;
        const float speed=velocity.length();
        if(speed>flying && (now-born)*.001f<trailSeconds) {
            // Dense while it is fast, so the drops lie on its path like beads.
            const auto gap=static_cast<std::uint32_t>(std::clamp(190.f/speed,26.f,90.f));
            if(now-trailed>=gap){trailed=now;out.trail=true;}
        }
        // It was falling and something stopped it.
        if(-raw.z()>=sink){sink=-raw.z();falling=raw;}
        else if(sink>1.3f && -raw.z()<sink*.45f) {
            if(landings<3u && (!landedAt || now-landedAt>280u)) {
                landedAt=now;++landings;out.land=true;out.force=std::clamp(sink/6.f,.25f,1.f);out.velocity=falling;
            }
            sink=0;
        } else sink*=std::exp(-dt/.25f);
        if(speed>resting)stillSince=0;
        else {
            if(!stillSince)stillSince=now;
            if(now-stillSince>=180u && now-stillSince<seepFor && (!seeped || now-seeped>=seepGap)){seeped=now;out.seep=true;}
        }
        return out;
    }
};
}
