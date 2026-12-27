#include "WoundSurface.h"
#include <algorithm>
#include <cmath>

namespace ragdoll {
std::optional<Part> matchWoundBoundary(const std::vector<btVector3>& boundary,
    int island,bool modelOpening,const std::vector<WoundSite>& sites) {
    if(boundary.size()<3 || boundary.size()>96 || island<0 || island>PartCount)return {};
    btVector3 centre(0,0,0),area(0,0,0);
    for(const auto& p:boundary){if(!std::isfinite(p.length2()))return {};centre+=p;}
    centre/=static_cast<float>(boundary.size());float radius=0;
    for(unsigned i=0;i<boundary.size();++i){const auto a=boundary[i]-centre,b=boundary[(i+1)%boundary.size()]-centre;radius=std::max(radius,a.length());area+=a.cross(b);}
    if(radius<.008f || radius>.32f || area.length2()<1e-12f)return {};
    const auto planeNormal=area.normalized();
    if(modelOpening) {
        float deviation=0;for(const auto& p:boundary)deviation=std::max(deviation,std::abs((p-centre).dot(planeNormal)));
        if(deviation>std::max(.002f,radius*.35f))return {};
    }
    std::optional<Part> result;float nearest=.30f;
    for(const auto& site:sites) {
        if(site.root>=PartCount)continue;
        if(!(allowedCuts&cutBit(site.root)) || (island>0 && island!=static_cast<int>(site.root)+1))continue;
        const auto point=island>0 ? site.limb : site.body;
        auto normal=island>0 ? site.limbNormal : site.bodyNormal;
        if(!std::isfinite(point.length2()) || !std::isfinite(normal.length2()) || normal.length2()<.0001f)continue;
        normal.normalize();const auto delta=centre-point;const float distance=delta.length2();
        if(distance>=nearest)continue;
        if(modelOpening) {
            const float axial=delta.dot(normal);const auto radial=delta-normal*axial;
            const float jointTolerance=std::clamp(radius*.9f,.025f,.09f);
            float low=-jointTolerance,high=jointTolerance;
            if((site.root==LeftThigh || site.root==RightThigh) && site.limbLength>.15f) {
                // On skirt models the exposed leg can begin below the hip
                // bone. Recover its real proximal rim within the upper thigh,
                // not a whole skirt hem, the knee or a distant shoe opening.
                if(radius>std::clamp(site.limbLength*.42f,.08f,.18f))continue;
                const float covered=std::clamp(site.limbLength*.8f,.12f,.4f);
                if(island>0)low=-covered;else high=covered;
            }
            if(std::abs(planeNormal.dot(normal))<.65f || axial<low || axial>high || radial.length()>radius*.6f+.015f)continue;
        }
        nearest=distance;result=site.root;
    }
    return result;
}
int splitGoreWeights(const std::array<std::uint8_t,4>& indices,std::array<float,4>& weights,const Part* parts,int bones,CutMask cuts) {
    if(!parts || bones<=0)return -1;
    std::array<float,PartCount+1> contribution{};float total=0;
    for(unsigned i=0;i<4;++i) {
        if(!std::isfinite(weights[i]) || weights[i]<0)return -1;
        if(weights[i]<=.00001f)continue;
        if(indices[i]>=bones)return -1;
        contribution[goreIsland(parts[indices[i]],cuts)]+=weights[i];total+=weights[i];
    }
    if(!(total>.5f && total<1.5f))return -1;
    const int owner=static_cast<int>(std::max_element(contribution.begin(),contribution.end())-contribution.begin());
    const float retained=contribution[owner];if(!(retained>.00001f))return -1;
    for(unsigned i=0;i<4;++i) {
        if(weights[i]<=.00001f){weights[i]=0;continue;}
        weights[i]=goreIsland(parts[indices[i]],cuts)==owner ? weights[i]/retained : 0.f;
    }
    return owner;
}
namespace {
float woundNoise(std::uint32_t seed,unsigned index) {
    std::uint32_t value=seed^(index*0x9e3779b9u+0x85ebca6bu);value^=value>>16;value*=0x7feb352du;value^=value>>15;value*=0x846ca68bu;value^=value>>16;
    return (value&65535u)/65535.f;
}
void tissueUV(WoundSample& sample,float angle,float radial) {
    sample.u=.375f+.335f*btCos(angle)*radial;sample.v=.5f+.44f*btSin(angle)*radial;
}
}
WoundPlan planWound(unsigned boundaryCount,Part root,std::uint32_t variation) {
    WoundPlan plan;plan.boundaryCount=boundaryCount;plan.root=root;
    if(boundaryCount<3 || boundaryCount>96 || root>=PartCount || !(allowedCuts&cutBit(root)))return plan;
    const unsigned subdivisions=std::max(1u,(48u+boundaryCount-1)/boundaryCount),n=boundaryCount*subdivisions;
    const auto seed=variation^(static_cast<unsigned>(root)*0x9e3779b9u);
    const float twist=woundNoise(seed,0)*SIMD_2_PI,phase=woundNoise(seed,1)*SIMD_2_PI;
    constexpr unsigned rings=6;
    constexpr float radial[rings]{1.f,.91f,.73f,.53f,.32f,.14f};
    constexpr float depth[rings]{0.f,-.002f,-.007f,-.012f,-.017f,-.021f};
    for(unsigned ring=0;ring<rings;++ring)for(unsigned i=0;i<n;++i) {
        const float angle=SIMD_2_PI*i/n;
        const float bundle=btSin(angle*5+phase+ring*.37f)*.6f+btSin(angle*9-phase)*.4f;
        const float detail=woundNoise(seed+ring*71u,i)-.5f;
        WoundSample sample;sample.edge=i/subdivisions;sample.along=(i%subdivisions)/static_cast<float>(subdivisions);
        sample.radial=ring==0 ? 1.f : radial[ring]+bundle*(ring==1 ? .023f : .038f);
        sample.depth=ring==0 ? 0.f : depth[ring]+bundle*.0025f+detail*.0015f;
        sample.layer=ring==0 ? WoundLayer::Rim : ring==1 ? WoundLayer::Fat : ring<5 ? WoundLayer::Muscle : WoundLayer::Bed;
        const auto shade=static_cast<unsigned>(woundNoise(seed+ring,i)*21);
        if(ring==0){sample.color={static_cast<unsigned char>(48+shade),7,14,255};sample.tint={128,103,106,255};}
        else if(ring==1){sample.color={static_cast<unsigned char>(135+shade),static_cast<unsigned char>(93+shade),65,255};sample.tint={224,210,188,255};}
        else if(ring<5){sample.color={static_cast<unsigned char>(91+shade),static_cast<unsigned char>(22+shade/3),31,255};const auto light=static_cast<unsigned char>(225+shade);sample.tint={light,static_cast<unsigned char>(light-12),static_cast<unsigned char>(light-9),255};}
        else {sample.color={static_cast<unsigned char>(45+shade),9,17,255};sample.tint={145,115,119,255};}
        tissueUV(sample,angle+twist,sample.radial);plan.samples.push_back(sample);
    }
    const auto face=[&](unsigned a,unsigned b,unsigned c){plan.triangles.push_back({static_cast<std::uint16_t>(a),static_cast<std::uint16_t>(b),static_cast<std::uint16_t>(c)});};
    for(unsigned ring=0;ring+1<rings;++ring)for(unsigned i=0;i<n;++i){const auto j=(i+1)%n;face(ring*n+i,ring*n+j,(ring+1)*n+i);face(ring*n+j,(ring+1)*n+j,(ring+1)*n+i);}
    WoundSample bed;bed.radial=0;bed.depth=-.023f;bed.layer=WoundLayer::Bed;bed.color={32,5,12,255};bed.tint={120,91,96,255};tissueUV(bed,twist,0);
    const auto centre=plan.samples.size();plan.samples.push_back(bed);
    for(unsigned i=0;i<n;++i)face(centre,(rings-1)*n+i,(rings-1)*n+(i+1)%n);
    // Uneven elliptical cortex with a fractured, variable-height rim.
    // The marrow bed is recessed geometry, separately shaded and textured.
    constexpr unsigned sides=16;const unsigned bone=plan.samples.size();
    for(unsigned ring=0;ring<3;++ring)for(unsigned i=0;i<sides;++i) {
        const float angle=SIMD_2_PI*i/sides;
        const float uneven=.94f+.12f*btSin(angle*3+phase)+.07f*(woundNoise(seed+19,i)-.5f);
        const float fracture=.003f+.012f*woundNoise(seed+27,i)+.002f*btSin(angle*2+phase);
        WoundSample sample;sample.angle=angle+twist*.2f;
        sample.radial=(ring==2 ? .54f : 1.f)*uneven;
        sample.depth=ring==0 ? -.024f : fracture-(ring==2 ? .0015f : 0.f);
        sample.layer=ring==0 ? WoundLayer::BoneWall : WoundLayer::Cortex;
        const auto shade=static_cast<unsigned>(woundNoise(seed+41,i)*19);
        sample.color=ring==0 ? std::array<unsigned char,4>{124,96,76,255} : std::array<unsigned char,4>{static_cast<unsigned char>(189+shade),static_cast<unsigned char>(177+shade),static_cast<unsigned char>(149+shade),255};
        sample.tint=ring==0 ? std::array<unsigned char,4>{174,131,117,255} : std::array<unsigned char,4>{250,244,231,255};
        sample.u=.785f+.19f*i/sides;sample.v=std::clamp(.5f-sample.depth*12.f,.06f,.92f);plan.samples.push_back(sample);
    }
    for(unsigned ring=0;ring<2;++ring)for(unsigned i=0;i<sides;++i){const auto j=(i+1)%sides;face(bone+ring*sides+i,bone+ring*sides+j,bone+(ring+1)*sides+i);face(bone+ring*sides+j,bone+(ring+1)*sides+j,bone+(ring+1)*sides+i);}
    // Duplicate the cortex's inner edge for the blood-coloured chart. UVs
    // must not interpolate across the tissue/bone atlas boundary.
    const unsigned marrowRim=plan.samples.size();
    for(unsigned i=0;i<sides;++i){auto sample=plan.samples[bone+2*sides+i];sample.layer=WoundLayer::Marrow;sample.color={83,24,26,255};sample.tint={119,81,85,255};tissueUV(sample,sample.angle,.23f);plan.samples.push_back(sample);}
    const unsigned marrow=plan.samples.size();
    for(unsigned i=0;i<sides;++i){WoundSample sample;sample.layer=WoundLayer::Marrow;sample.angle=SIMD_2_PI*i/sides+twist*.2f;sample.radial=.43f;sample.depth=-.009f-.003f*woundNoise(seed+51,i);sample.color={64,22,25,255};sample.tint={101,68,73,255};tissueUV(sample,sample.angle,.18f);plan.samples.push_back(sample);}
    for(unsigned i=0;i<sides;++i){const auto j=(i+1)%sides;face(marrowRim+i,marrowRim+j,marrow+i);face(marrowRim+j,marrow+j,marrow+i);}
    WoundSample core;core.layer=WoundLayer::Marrow;core.radial=0;core.depth=-.013f;core.color={43,11,16,255};core.tint={78,50,56,255};tissueUV(core,twist,0);
    const auto middle=plan.samples.size();plan.samples.push_back(core);
    for(unsigned i=0;i<sides;++i)face(middle,marrow+i,marrow+(i+1)%sides);
    return plan;
}
bool placeWound(const WoundPlan& plan,const std::vector<btVector3>& boundary,btVector3 normal,std::vector<btVector3>& vertices) {
    if(boundary.size()!=plan.boundaryCount || boundary.size()<3 || plan.samples.empty() || !std::isfinite(normal.length2()) || normal.length2()<.0001f)return false;
    normal.normalize();btVector3 centre(0,0,0);
    for(const auto& point:boundary){if(!std::isfinite(point.length2()))return false;centre+=point;}centre/=static_cast<float>(boundary.size());
    auto u=boundary[0]-centre;u-=normal*u.dot(normal);
    if(u.length2()<1e-10f)return false;u.normalize();const auto v=normal.cross(u);
    float minimum=BT_LARGE_FLOAT,maximum=0;
    for(const auto& point:boundary) {const auto offset=point-centre;const float radius=(offset-normal*offset.dot(normal)).length();minimum=std::min(minimum,radius);maximum=std::max(maximum,radius);}
    if(!(minimum>.001f && maximum<.6f))return false;
    const float limit=plan.root==LeftThigh || plan.root==RightThigh ? .024f : plan.root==Head ? .016f : .017f;
    const float boneRadius=std::min(limit,minimum*.23f),depthScale=std::min(1.f,minimum/.04f);
    const auto boneCentre=centre+u*(minimum*.06f)-v*(minimum*.04f);
    vertices.resize(plan.samples.size());
    for(unsigned i=0;i<plan.samples.size();++i) {
        const auto& sample=plan.samples[i];
        const bool bone=sample.layer==WoundLayer::BoneWall || sample.layer==WoundLayer::Cortex || sample.layer==WoundLayer::Marrow;
        if(bone){const float aspect=plan.root==Head ? .72f : plan.root==LeftThigh || plan.root==RightThigh ? .9f : .78f;vertices[i]=boneCentre+(u*btCos(sample.angle)+v*(btSin(sample.angle)*aspect))*(boneRadius*sample.radial)+normal*(sample.depth*depthScale);}
        else {
            const auto edge=boundary[sample.edge].lerp(boundary[(sample.edge+1)%boundary.size()],sample.along);
            vertices[i]=centre.lerp(edge,sample.radial)+normal*(sample.depth*depthScale);
        }
    }
    return true;
}
}
