#include "Gore.h"
#include <algorithm>
#include <cmath>

namespace ragdoll {
GoreWeapon goreWeapon(bool iii,unsigned weapon) {
    if (iii) return {(weapon>=4 && weapon<=7) || weapon==13,weapon==8 || weapon==11 || weapon==18};
    return {weapon==10 || weapon==11 || (weapon>=19 && weapon<=21) ||
        (weapon>=26 && weapon<=29) || weapon==32 || weapon==33 || weapon==35,
        weapon==12 || weapon==13 || weapon==16 || weapon==30 || weapon==41};
}
bool validGoreInverse(const std::array<float,12>& m) {
    for (const auto value:m) if (!std::isfinite(value) || std::abs(value)>1e6f) return false;
    const float determinant=m[0]*(m[4]*m[8]-m[5]*m[7])-m[3]*(m[1]*m[8]-m[2]*m[7])+m[6]*(m[1]*m[5]-m[2]*m[4]);
    return std::isfinite(determinant) && std::abs(determinant)>1e-9f;
}
BloodDroplet bloodDroplet(std::uint32_t seed,unsigned index,btVector3 direction,bool drip,float scale) {
    std::uint32_t random=seed^(index*0x9e3779b9u+0x85ebca6bu);
    if(!random)random=0xa341316cu;
    const auto sample=[&]() { random^=random<<13;random^=random>>17;random^=random<<5;return (random&65535u)/65535.f; };
    if(!(direction.length2()>.00001f) || !std::isfinite(direction.length2()))direction=btVector3(0,0,1);else direction.normalize();
    if(!std::isfinite(scale))scale=1.f;scale=std::clamp(scale,.5f,1.5f);
    const auto reference=std::abs(direction.z())>.8f ? btVector3(0,1,0) : btVector3(0,0,1);
    const auto u=direction.cross(reference).normalized(),v=direction.cross(u);
    const float angle=sample()*SIMD_2_PI,radial=btSqrt(sample());
    BloodDroplet result;const float mixture=sample();
    if(drip) {
        result.size=(.004f+.0045f*sample())*scale;
        result.lifetime=750u+static_cast<unsigned>(sample()*600);
        result.velocity=direction*.0008f+(u*btCos(angle)+v*btSin(angle))*(.0015f*radial)+btVector3(0,0,-.008f-.006f*sample());
        result.offset=direction*.0015f+(u*btCos(angle)+v*btSin(angle))*(.003f*radial);
    } else if(mixture>=.80f && mixture<.91f) {
        // v0.62: a small puff back out of the entry wound, toward the shooter.
        // Slow, fine and short-lived; the exit spray carries the volume.
        const float cone=1.05f;
        const float cosine=1.f-sample()*(1.f-btCos(cone));const float sine=btSqrt(std::max(0.f,1.f-cosine*cosine));
        const auto ray=-direction*cosine+(u*btCos(angle)+v*btSin(angle))*sine;
        result.size=(.0025f+.0025f*sample())*scale;
        result.lifetime=450u+static_cast<unsigned>(sample()*250);
        result.velocity=ray*(.006f+.008f*sample());
        result.offset=-direction*(.001f+.002f*sample())+(u*btCos(angle)+v*btSin(angle))*(.004f*radial);
    } else {
        const bool fine=mixture<.58f,coarse=mixture>=.91f;
        const float cone=fine ? .68f : coarse ? .25f : .43f;
        const float cosine=1.f-sample()*(1.f-btCos(cone));const float sine=btSqrt(std::max(0.f,1.f-cosine*cosine));
        const auto ray=direction*cosine+(u*btCos(angle)+v*btSin(angle))*sine;
        result.size=(fine ? .0025f+.0035f*sample() : coarse ? .012f+.006f*sample() : .006f+.005f*sample())*scale;
        result.lifetime=(fine ? 450u : 850u)+static_cast<unsigned>(sample()*(fine ? 400 : 600));
        result.velocity=ray*(fine ? .027f+.028f*sample() : .022f+.028f*sample());
        result.offset=direction*(.001f+.003f*sample())+(u*btCos(angle)+v*btSin(angle))*(.006f*radial);
    }
    // v0.62: darker, GTA IV-like blood (v0.61: red 83-127).
    const auto red=static_cast<unsigned char>(58+sample()*32);
    result.color={red,static_cast<unsigned char>(3+sample()*6),static_cast<unsigned char>(7+sample()*8),
                  static_cast<unsigned char>((!drip && (mixture<.58f || (mixture>=.80f && mixture<.91f)) ? 160 : 214)+sample()*30)};
    return result;
}
Part severRoot(Part part) {
    if (part==LeftForearm) return LeftUpperArm;
    if (part==RightForearm) return RightUpperArm;
    if (part==LeftCalf) return LeftThigh;
    if (part==RightCalf) return RightThigh;
    return part;
}
int goreIsland(Part part,CutMask cuts) {
    const auto root=severRoot(part);
    return (allowedCuts&cutBit(root)&cuts) ? static_cast<int>(root)+1 : 0;
}
CutMask chooseCuts(Part wound,bool fatal,bool heavy,bool explosive,float strength,std::uint32_t seed) {
    if (!fatal) return 0;
    if (explosive) {
        CutMask mask=0;
        const unsigned count=strength>.65f ? 3u : 2u;
        for (unsigned i=0;i<count;++i) mask|=cutBit(severRoots[(seed+i*2u)%severRoots.size()]);
        return mask;
    }
    const auto root=severRoot(wound);
    // Shotguns can report the killing pellet as a small individual damage
    // event. Fatality and weapon class, rather than that pellet's strength,
    // decide whether the struck limb can separate.
    if (root==Head || heavy) return cutBit(root)&allowedCuts;
    return 0;
}
int vertexIsland(const std::array<std::uint8_t,4>& indices,const std::array<float,4>& weights,
                 const Part* boneParts,int bones,CutMask cuts) {
    if (!boneParts || bones<=0) return -1;
    int owner=-2; float total=0.f;
    for (unsigned i=0;i<4;++i) {
        if (!std::isfinite(weights[i]) || weights[i]<0.f) return -1;
        if (weights[i]<=.00001f) continue;
        if (indices[i]>=bones) return -1;
        const int island=goreIsland(boneParts[indices[i]],cuts);
        if (owner!=-2 && owner!=island) return -1;
        owner=island; total+=weights[i];
    }
    return total>.5f && total<1.5f && owner>=0 ? owner : -1;
}
bool keepGoreTriangle(const std::array<std::uint16_t,3>& t,const std::vector<int>& islands) {
    if (t[0]>=islands.size() || t[1]>=islands.size() || t[2]>=islands.size() ||
        t[0]==t[1] || t[1]==t[2] || t[0]==t[2]) return false;
    const int island=islands[t[0]];
    return island>=0 && islands[t[1]]==island && islands[t[2]]==island;
}
unsigned GoreBloodClock::advance(float dt,unsigned wounds,float lifetime,unsigned maximum,float rateScale) {
    if (!(dt>0.f && dt<=.25f) || age>=lifetime || !wounds) return 0;
    const float active=std::min(dt,lifetime-age);
    const float fade=std::max(.15f,1.f-age/std::max(.01f,lifetime));
    accumulator+=active*std::min(wounds,5u)*5.f*fade*std::clamp(rateScale,0.f,1.f);
    age+=dt;
    const unsigned result=std::min(maximum,static_cast<unsigned>(accumulator));
    accumulator-=result;
    accumulator=std::min(accumulator,static_cast<float>(maximum));
    return result;
}
} // namespace ragdoll
