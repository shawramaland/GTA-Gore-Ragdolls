#include "BallisticWounds.h"
#include <algorithm>
#include <cmath>

namespace ragdoll {
namespace {
float smooth(float a,float b,float x) {const auto t=std::clamp((x-a)/(b-a),0.f,1.f);return t*t*(3-2*t);}
float noise(float x,float y,std::uint32_t seed) {
    const int ix=static_cast<int>(std::floor(x)),iy=static_cast<int>(std::floor(y));
    const auto hash=[&](int a,int b){std::uint32_t h=static_cast<std::uint32_t>(a)*0x8da6b343u^static_cast<std::uint32_t>(b)*0xd8163841u^seed;h^=h>>16;h*=0x7feb352du;h^=h>>15;return (h&65535u)/65535.f;};
    const float u=smooth(0,1,x-ix),v=smooth(0,1,y-iy);
    return (hash(ix,iy)*(1-u)+hash(ix+1,iy)*u)*(1-v)+(hash(ix,iy+1)*(1-u)+hash(ix+1,iy+1)*u)*v;
}
bool finite(const btVector3& p){return std::isfinite(p.length2());}
bool region(Part a,Part b){return a==b || ((a==Chest || a==Hips) && (b==Chest || b==Hips)) ||
    (a!=Head && b!=Head && severRoot(a)==severRoot(b) && severRoot(a)!=Hips);}
btVector3 nearestBlend(const btVector3& p,const btVector3& a,const btVector3& b,const btVector3& c) {
    const auto ab=b-a,ac=c-a,ap=p-a;const float d1=ab.dot(ap),d2=ac.dot(ap);
    if(d1<=0 && d2<=0)return {1,0,0};
    const auto bp=p-b;const float d3=ab.dot(bp),d4=ac.dot(bp);
    if(d3>=0 && d4<=d3)return {0,1,0};
    const float vc=d1*d4-d3*d2;
    if(vc<=0 && d1>=0 && d3<=0){const auto v=d1/(d1-d3);return {1-v,v,0};}
    const auto cp=p-c;const float d5=ab.dot(cp),d6=ac.dot(cp);
    if(d6>=0 && d5<=d6)return {0,0,1};
    const float vb=d5*d2-d1*d6;
    if(vb<=0 && d2>=0 && d6<=0){const auto w=d2/(d2-d6);return {1-w,0,w};}
    const float va=d3*d6-d5*d4;
    if(va<=0 && d4-d3>=0 && d5-d6>=0){const auto w=(d4-d3)/((d4-d3)+(d5-d6));return {0,1-w,w};}
    const float inv=1/(va+vb+vc),v=vb*inv,w=vc*inv;return {1-v-w,v,w};
}
struct ProjectedFace {std::array<SurfaceBinding,3> source; std::array<btVector3,3> local;std::array<std::uint16_t,3> indices;};
}
namespace {
struct SurfaceSpot {btVector3 point,normal;Part part=Chest;bool exact=false;unsigned face=0;};
std::optional<BulletPatch> buildBulletPatch(const std::vector<SurfaceBinding>& vertices,
    const std::vector<SurfaceFace>& faces,const std::vector<btVector3>& positions,const Pose& pose,const SurfaceSpot& spot,
    const btVector3& originalPoint,float radius,std::uint32_t seed,CutMask cuts,const BulletProjectionOptions& options,
    float minFacing,float minAffinity,const std::vector<WoundSkinVertex>* skin);
// v0.81: the nearest cloth the shot could have entered, whatever its region.
// `used` holds triangles that were already tried and gave no usable patch.
std::optional<SurfaceSpot> nearestVisibleSpot(const std::vector<SurfaceBinding>& vertices,const std::vector<SurfaceFace>& faces,
    const std::vector<btVector3>& positions,const Pose& pose,Part part,const btVector3& point,const btVector3& outward,
    const btVector3& ray,bool hasRay,CutMask cuts,unsigned pass,const std::vector<unsigned>& used,bool lineOnly=false) {
    const int island=goreIsland(part,cuts);
    // v0.84, last pass: the body rolled away between the hit and this frame.
    // The struck limb is known, so its nearest cloth is right at any distance.
    const float reach=pass==3 ? 2.f : pass ? .35f : .55f;
    float best=reach*reach;std::optional<SurfaceSpot> found;
    for(unsigned f=0;f<faces.size();++f) {
        const auto& v=faces[f].vertices;
        if(v[0]>=vertices.size() || v[1]>=vertices.size() || v[2]>=vertices.size())return {};
        const auto& a=positions[v[0]];const auto& b=positions[v[1]];const auto& c=positions[v[2]];
        const auto cross=(b-a).cross(c-a);if(cross.length2()<4e-10f)continue;      // slivers give no patch
        float affinity=0;bool valid=true;PartWeights owner{};
        for(const auto i:v)for(const auto& q:vertices[i].anchors)if(q.weight>0) {
            if(goreIsland(q.part,cuts)!=island)valid=false;
            if(region(q.part,part))affinity+=q.weight;
            owner[q.part]+=q.weight;
        }
        // First the struck region, then its neighbours.
        if(!valid || ((pass==0 || pass==3) && affinity<.3f))continue;
        const auto use=[&](btVector3 blend,bool exact,float cost) {
            if(cost>=best)return;
            blend=blend*.94f+btVector3(.02f,.02f,.02f);                            // off the very edge
            auto normal=surfaceNormal(vertices[v[0]],pose)*blend.x()+surfaceNormal(vertices[v[1]],pose)*blend.y()+surfaceNormal(vertices[v[2]],pose)*blend.z();
            if(!finite(normal) || normal.length2()<.0001f)return;
            normal.normalize();
            // Facing the shooter; the last pass takes any side rather than none.
            if(pass<2 && (hasRay ? -normal.dot(ray) : normal.dot(outward))<.08f)return;
            if(std::find(used.begin(),used.end(),f)!=used.end())return;
            Part strongest=part;
            if(affinity<1.2f)for(unsigned p=0;p<PartCount;++p)if(owner[p]>owner[strongest])strongest=static_cast<Part>(p);
            best=cost;found=SurfaceSpot{a*blend.x()+b*blend.y()+c*blend.z(),normal,strongest,exact,f};
        };
        if(hasRay) {
            const float denom=cross.dot(ray);
            if(std::abs(denom)>1e-9f) {
                const float travel=cross.dot(a-point)/denom;
                if(travel>-.20f && travel<.40f) {
                    const auto hit=point+ray*travel;const auto blend=nearestBlend(hit,a,b,c);
                    // On the line itself: far better than merely close to it.
                    if((a*blend.x()+b*blend.y()+c*blend.z()-hit).length2()<1e-7f)use(blend,true,(travel+.20f)*(travel+.20f)*.02f);
                }
            }
        }
        if(lineOnly)continue;
        const auto blend=nearestBlend(point,a,b,c);
        use(blend,false,(a*blend.x()+b*blend.y()+c*blend.z()-point).length2()+(hasRay ? .008f : 0.f));
    }
    return found;
}
}
std::optional<BulletPatch> projectBulletPatch(const std::vector<SurfaceBinding>& vertices,
    const std::vector<SurfaceFace>& faces,const Pose& pose,Part part,btVector3 point,
    btVector3 outward,float radius,std::uint32_t seed,CutMask cuts,BulletProjectionOptions options,const std::vector<WoundSkinVertex>* skin) {
    if(skin && skin->size()!=vertices.size())return {};
    if(part>=PartCount || vertices.empty() || vertices.size()>65535 || faces.size()>65535 ||
       !finite(point) || !finite(outward) || outward.length2()<.0001f ||
       !std::isfinite(radius) || radius<.02f || radius>.12f || !std::isfinite(options.maxSnap) || options.maxSnap<.02f || options.maxSnap>.18f ||
       !std::isfinite(options.minFacing) || options.minFacing<.01f || options.minFacing>1.f)return {};
    outward.normalize();const auto originalPoint=point;
    std::vector<btVector3> positions;positions.reserve(vertices.size());
    for(const auto& v:vertices){
        float total=0;for(const auto& a:v.anchors){if(a.part>=PartCount || !std::isfinite(a.weight) || a.weight<0 || !finite(a.position) || !finite(a.normal))return {};total+=a.weight;}
        if(std::abs(total-1.f)>.001f)return {};
        const auto p=surfacePosition(v,pose);if(!finite(p))return {};positions.push_back(p);
    }
    const int island=goreIsland(part,cuts);
    // Collision volumes often sit just outside the visible mesh. Anchor to a
    // nearby facing triangle in the same region, then use its actual normal.
    // Keep same-region, same-island and front-facing gates on every attempt.
    // Bounded retries can accommodate grazing normals and thicker clothing.
    auto ray=options.shot;
    const bool hasRay=finite(ray) && ray.length2()>.0001f && ray.dot(outward)<0;
    if(hasRay)ray.normalize();
    if(options.always && hasRay) {
        // v0.81: first of all, where the line of the bullet enters the cloth.
        std::vector<unsigned> used;
        for(unsigned tries=0;tries<3;++tries) {
            const auto spot=nearestVisibleSpot(vertices,faces,positions,pose,part,originalPoint,outward,ray,true,cuts,1,used,true);
            if(!spot)break;
            if(auto patch=buildBulletPatch(vertices,faces,positions,pose,*spot,originalPoint,radius,seed,cuts,options,.025f,.3f,skin))return patch;
            used.push_back(spot->face);
        }
    }
    const unsigned tiers=options.always ? 3u : 1u;
    for(unsigned tier=0;tier<tiers;++tier) {
    const float maxSnap=tier ? .18f : options.maxSnap,minFacing=tier ? std::min(.025f,options.minFacing) : options.minFacing;
    const float minAffinity=tier==2 ? std::min(.3f,options.minAffinity) : options.minAffinity;
    float snap2=maxSnap*maxSnap;std::optional<btVector3> surfacePoint,surfaceDirection;
    bool onShotLine=false;
    for(const auto& face:faces) {
        std::array<SurfaceBinding,3> source;float affinity=0;bool valid=true;
        for(unsigned j=0;j<3;++j) {
            const auto i=face.vertices[j];if(i>=vertices.size())return {};
            source[j]=vertices[i];
            for(const auto& a:source[j].anchors)if(a.weight>0){if(goreIsland(a.part,cuts)!=island)valid=false;if(region(a.part,part))affinity+=a.weight;}
        }
        if(!valid || affinity<minAffinity)continue;
        const auto& a=positions[face.vertices[0]];const auto& b=positions[face.vertices[1]];const auto& c=positions[face.vertices[2]];
        const auto faceNormal=(b-a).cross(c-a);
        if(faceNormal.length2()<1e-12f)continue;
        const auto consider=[&](const btVector3& blend,bool exact) {
            const auto closest=a*blend.x()+b*blend.y()+c*blend.z();
            const float distance=(closest-originalPoint).length2();
            const float limit=exact && !onShotLine ? maxSnap*maxSnap : snap2;
            if(!std::isfinite(distance) || distance>limit)return;
            auto normal=surfaceNormal(source[0],pose)*blend.x()+surfaceNormal(source[1],pose)*blend.y()+surfaceNormal(source[2],pose)*blend.z();
            if(!finite(normal) || normal.length2()<.0001f)return;
            normal.normalize();
            if(normal.dot(outward)<minFacing || (exact && normal.dot(ray)>=-.01f))return;
            snap2=distance;surfacePoint=closest;surfaceDirection=normal;onShotLine=exact;
        };
        if(hasRay) {
            // Collision volumes often stand proud of the shirt. Following the
            // line to the mesh prevents an oblique shot sliding toward a seam.
            const float denom=faceNormal.dot(ray);
            if(std::abs(denom)>1e-9f) {
                const float travel=faceNormal.dot(a-originalPoint)/denom;
                if(std::abs(travel)<=maxSnap) {
                    const auto hit=originalPoint+ray*travel;
                    const auto blend=nearestBlend(hit,a,b,c);
                    if((a*blend.x()+b*blend.y()+c*blend.z()-hit).length2()<1e-7f)consider(blend,true);
                }
            }
        }
        if(!onShotLine)consider(nearestBlend(originalPoint,a,b,c),false);
    }
    if(!surfacePoint)continue;
    auto patch=buildBulletPatch(vertices,faces,positions,pose,{*surfacePoint,*surfaceDirection,part,onShotLine,0},originalPoint,radius,seed,cuts,options,minFacing,minAffinity,skin);
    if(patch){patch->tier=tier;return patch;}
    }
    if(!options.always)return {};
    std::vector<unsigned> used;
    for(unsigned pass=0;pass<4;++pass) {
        for(unsigned tries=0;tries<5;++tries) {
            const auto spot=nearestVisibleSpot(vertices,faces,positions,pose,part,originalPoint,outward,ray,hasRay,cuts,pass,used);
            if(!spot)break;
            auto patch=buildBulletPatch(vertices,faces,positions,pose,*spot,originalPoint,radius,seed,cuts,options,.025f,.3f,skin);
            if(patch){patch->tier=3;return patch;}
            used.push_back(spot->face);
        }
        if(pass!=2)used.clear();
    }
    return {};
}
namespace {
std::optional<BulletPatch> buildBulletPatch(const std::vector<SurfaceBinding>& vertices,
    const std::vector<SurfaceFace>& faces,const std::vector<btVector3>& positions,const Pose& pose,const SurfaceSpot& spot,
    const btVector3& originalPoint,float radius,std::uint32_t seed,CutMask cuts,const BulletProjectionOptions& options,
    float minFacing,float minAffinity,const std::vector<WoundSkinVertex>* skin) {
    const auto point=spot.point,outward=spot.normal;const auto part=spot.part;const int island=goreIsland(part,cuts);
    auto down=btVector3(0,0,-1)-outward*outward.dot(btVector3(0,0,-1));
    if(down.length2()<.01f)down=pose[part].getBasis().getColumn(1)-outward*outward.dot(pose[part].getBasis().getColumn(1));
    if(down.length2()<.0001f)down=outward.cross(btVector3(1,0,0));
    if(down.length2()<.0001f)down=outward.cross(btVector3(0,1,0));
    down.normalize();const auto up=-down,right=up.cross(outward).normalized();
    std::vector<ProjectedFace> candidates;
    for(const auto& face:faces) {
        ProjectedFace f;f.indices=face.vertices;float affinity=0;bool valid=true;
        for(unsigned j=0;j<3;++j) {
            const auto i=face.vertices[j];if(i>=vertices.size())return {};
            f.source[j]=vertices[i];const auto delta=positions[i]-point;
            f.local[j]=btVector3(delta.dot(right),delta.dot(up),delta.dot(outward));
            float owned=0;for(const auto& a:vertices[i].anchors)if(a.weight>0) {
                if(a.part>=PartCount || !std::isfinite(a.weight))return {};
                if(goreIsland(a.part,cuts)!=island)valid=false;
                if(region(a.part,part))owned+=a.weight;
            }
            affinity+=owned;
        }
        if(!valid || affinity<minAffinity)continue;
        auto normal=(positions[face.vertices[1]]-positions[face.vertices[0]]).cross(positions[face.vertices[2]]-positions[face.vertices[0]]);
        if(normal.length2()<1e-12f)continue;
        // Account for models with reversed face winding using their skin normals.
        auto skinNormal=surfaceNormal(f.source[0],pose)+surfaceNormal(f.source[1],pose)+surfaceNormal(f.source[2],pose);
        if(skinNormal.length2()<.0001f || skinNormal.normalized().dot(outward)<minFacing)continue;
        float lx=BT_LARGE_FLOAT,hx=-lx,ly=lx,hy=-lx,lz=lx,hz=-lx;
        for(const auto& p:f.local){lx=std::min(lx,p.x());hx=std::max(hx,p.x());ly=std::min(ly,p.y());hy=std::max(hy,p.y());lz=std::min(lz,p.z());hz=std::max(hz,p.z());}
        if(lx>radius || hx<-radius || ly>radius || hy<-3*radius || lz>.16f || hz<-.16f)continue;
        candidates.push_back(f);
    }
    const auto sample=[&](float x,float y,WoundSampleRef& ref)->std::optional<SurfaceBinding> {
        float nearest=.16f;std::optional<SurfaceBinding> result;
        for(const auto& f:candidates) {
            const auto a=f.local[1]-f.local[0],b=f.local[2]-f.local[0];
            const float det=a.x()*b.y()-a.y()*b.x();if(std::abs(det)<1e-10f)continue;
            const auto dx=x-f.local[0].x(),dy=y-f.local[0].y();
            float v=(dx*b.y()-dy*b.x())/det,w=(a.x()*dy-a.y()*dx)/det,u=1-v-w;
            if(u<-.00001f || v<-.00001f || w<-.00001f)continue;
            const auto depth=f.local[0].z()*u+f.local[1].z()*v+f.local[2].z()*w;
            if(std::abs(depth)>=nearest)continue;
            btVector3 blend(std::max(0.f,u),std::max(0.f,v),std::max(0.f,w));blend/=blend.x()+blend.y()+blend.z();
            auto binding=interpolateSurfaceBinding(f.source,blend,pose,island,cuts);
            if(binding){nearest=std::abs(depth);result=*binding;if(skin)ref={f.indices,blend};}
        }
        return result;
    };
    BulletPatch patch;
    const auto centre=sample(0,0,patch.skin.centre);if(!centre)return {};
    patch.centreRef=patch.skin.centre;
    patch.part=part;patch.seed=seed;patch.radius=radius;patch.centre=*centre;patch.onShotLine=spot.exact;patch.snapDistance=(point-originalPoint).length();
    constexpr unsigned nx=16,ny=28;std::array<int,(nx+1)*(ny+1)> grid;grid.fill(-1);
    for(unsigned row=0;row<=ny;++row)for(unsigned col=0;col<=nx;++col) {
        const float x=-1.f+2.f*col/nx,y=1.f-4.f*row/ny;
        WoundSampleRef ref;
        if(auto binding=sample(x*radius,y*radius,ref)) {
            if(skin)patch.skin.stains.push_back(ref);
            grid[row*(nx+1)+col]=static_cast<int>(patch.vertices.size());patch.vertices.push_back({*binding,x,y});
        }
    }
    const auto triangle=[&](int a,int b,int c) {
        if(a<0 || b<0 || c<0)return;
        const auto pa=surfacePosition(patch.vertices[a].binding,pose),pb=surfacePosition(patch.vertices[b].binding,pose),pc=surfacePosition(patch.vertices[c].binding,pose);
        // Do not span a clothing hole, separate limb, or abrupt projection jump.
        const auto edge=radius*.55f;
        if((pa-pb).length2()>edge*edge || (pa-pc).length2()>edge*edge || (pb-pc).length2()>edge*edge)return;
        patch.indices.insert(patch.indices.end(),{static_cast<std::uint16_t>(a),static_cast<std::uint16_t>(b),static_cast<std::uint16_t>(c)});
    };
    for(unsigned row=0;row<ny;++row)for(unsigned col=0;col<nx;++col) {
        const auto i=row*(nx+1)+col;
        triangle(grid[i],grid[i+1],grid[i+nx+1]);triangle(grid[i+1],grid[i+nx+2],grid[i+nx+1]);
    }
    if(patch.indices.empty())return {};
    // A small, layered entry wound gets its own sampling density. The shared
    // limb tissue atlas supplies fibres/fascia instead of coarse vertex noise.
    constexpr unsigned sides=32,rings=7;
    // v0.62: a smaller, darker entry wound (GTA IV): a dark hole, a dark red
    // ring and a thin lip; v0.52-v0.61 opened a 3 cm tear with pale fat.
    constexpr float ringRadius[rings]{.045f,.08f,.12f,.155f,.19f,.24f,.29f};
    constexpr float lift[rings]{.0010f,.0012f,.0016f,.0033f,.0037f,.0028f,.0022f};
    constexpr std::array<unsigned char,4> tints[rings]{{40,20,26,255},{70,40,44,255},{112,70,70,255},{128,82,78,255},{96,56,60,250},{82,46,52,115},{72,40,48,0}};
    constexpr std::array<unsigned char,4> colors[rings]{{16,2,6,255},{36,5,10,255},{66,9,15,255},{84,16,19,255},{64,8,14,250},{56,6,12,115},{48,5,11,0}};
    const float phase=(seed%1024)*.006135923f,twist=((seed>>10)%1024)*.006135923f;
    const float uc=.32f+.09f*std::sin(phase),vc=.5f+.13f*std::cos(phase);
    if(skin)patch.skin.details.push_back(patch.skin.centre);
    BulletPatchVertex middle;middle.binding=*centre;middle.u=uc;middle.v=vc;middle.lift=.0008f;middle.tint={26,12,18,255};middle.fallback={12,2,5,255};patch.detail.push_back(middle);
    std::array<int,rings*sides> ringGrid;ringGrid.fill(-1);
    for(unsigned ring=0;ring<rings;++ring)for(unsigned side=0;side<sides;++side) {
        const float angle=SIMD_2_PI*side/sides;
        const float uneven=1+.10f*std::sin(angle*3+phase)+.055f*std::sin(angle*7-twist)+.025f*std::sin(angle*11+phase);
        const float r=ringRadius[ring]*uneven,x=r*std::cos(angle),y=r*std::sin(angle)*(.82f+.07f*std::sin(phase));
        WoundSampleRef ref;
        const auto binding=sample(x*radius,y*radius,ref);if(!binding)continue;
        if(skin)patch.skin.details.push_back(ref);
        BulletPatchVertex v;v.binding=*binding;v.x=x;v.y=y;v.u=uc+.23f*std::cos(angle+twist)*ringRadius[ring]/.46f;
        v.v=vc+.28f*std::sin(angle+twist)*ringRadius[ring]/.46f;
        v.lift=lift[ring]+(ring>=3 ? .00025f*std::sin(angle*5+phase) : 0.f);v.tint=tints[ring];v.fallback=colors[ring];
        // Directional lip shading makes the rolled edge and inner bed distinct.
        const float shade=ring==3 || ring==4 ? .83f+.17f*std::cos(angle-.8f) : 1.f;
        for(unsigned c=0;c<3;++c){v.tint[c]=static_cast<unsigned char>(v.tint[c]*shade);v.fallback[c]=static_cast<unsigned char>(v.fallback[c]*shade);}
        ringGrid[ring*sides+side]=static_cast<int>(patch.detail.size());patch.detail.push_back(v);
    }
    const auto detailFace=[&](int a,int b,int c){
        if(a<0 || b<0 || c<0)return;
        const auto p=surfacePosition(patch.detail[a].binding,pose),q=surfacePosition(patch.detail[b].binding,pose),r=surfacePosition(patch.detail[c].binding,pose);
        if((p-q).length2()>radius*radius*.25f || (p-r).length2()>radius*radius*.25f || (q-r).length2()>radius*radius*.25f)return;
        patch.detailIndices.insert(patch.detailIndices.end(),{static_cast<std::uint16_t>(a),static_cast<std::uint16_t>(b),static_cast<std::uint16_t>(c)});
    };
    for(unsigned side=0;side<sides;++side)detailFace(0,ringGrid[side],ringGrid[(side+1)%sides]);
    for(unsigned ring=0;ring+1<rings;++ring)for(unsigned side=0;side<sides;++side) {
        const auto a=ring*sides+side,b=ring*sides+(side+1)%sides,c=(ring+1)*sides+side,d=(ring+1)*sides+(side+1)%sides;
        detailFace(ringGrid[a],ringGrid[c],ringGrid[b]);detailFace(ringGrid[b],ringGrid[c],ringGrid[d]);
    }
    if(skin) {
        if(!patch.skin.bind(*skin))return {};
        // Keep the decal just off the cloth for depth testing. The raised
        // 3.7 mm lip used on detached geometry can float in a close camera.
        if(!options.raised) {
            for(auto& v:patch.vertices)v.lift=.0006f;
            for(auto& v:patch.detail)v.lift=.0008f+v.lift*.20f;
        }
    }
    return patch;
}
}
bool bulletBindingVisible(const SurfaceBinding& binding,Part part,CutMask cuts) {
    if(part>=PartCount)return false;const int island=goreIsland(part,cuts);float total=0;
    for(const auto& a:binding.anchors) {
        if(a.part>=PartCount || !std::isfinite(a.weight) || a.weight<0)return false;
        if(a.weight>.001f && goreIsland(a.part,cuts)!=island)return false;total+=a.weight;
    }
    return std::abs(total-1.f)<.001f;
}
std::vector<std::uint16_t> visibleBulletTriangles(const std::vector<BulletPatchVertex>& vertices,
    const std::vector<std::uint16_t>& indices,Part part,CutMask cuts) {
    std::vector<std::uint16_t> kept;kept.reserve(indices.size());
    for(unsigned i=0;i+2<indices.size();i+=3) {
        bool valid=true;for(unsigned j=0;j<3;++j)if(indices[i+j]>=vertices.size() || !bulletBindingVisible(vertices[indices[i+j]].binding,part,cuts))valid=false;
        if(valid)kept.insert(kept.end(),{indices[i],indices[i+1],indices[i+2]});
    }
    return kept;
}
std::array<unsigned char,4> bulletDetailColor(const BulletPatchVertex& vertex,float age,bool textured) {
    auto color=textured ? vertex.tint : vertex.fallback;
    const float darkening=.72f+.28f*std::exp(-std::max(0.f,age)/70.f);
    for(unsigned c=0;c<3;++c)color[c]=static_cast<unsigned char>(color[c]*darkening);
    return color;
}
// v0.62: split into the parts that depend only on where the vertex is (the
// noise, the ragged outline, the run paths), computed once per vertex, and the
// parts that change with the wound's age, which are cheap.
BulletStainShape bulletStainShape(float x,float y,std::uint32_t seed) {
    BulletStainShape s{};
    if(!std::isfinite(x) || !std::isfinite(y)){s.valid=false;return s;}
    const float phase=(seed%1024)*.006135923f;
    const float angle=std::atan2(y,x),r=std::sqrt(x*x+y*y);
    const float ragged=.92f+.14f*noise(x*5,y*5,seed)+.055f*std::sin(angle*5+phase);
    // Hold directional fabric variation fixed to the skin coordinates.
    s.wick=(noise(x*8+phase,y*3,seed+19)-.5f)*.27f+.075f*std::sin(angle*3+phase);
    s.rr=r/ragged;s.r=r;s.y=y;
    s.core=1-smooth(.10f,.20f,s.rr);
    s.rim=(1-smooth(.19f,.30f,r))*(1-s.core);
    s.below=smooth(-.12f,.16f,-y);
    for(unsigned i=0;i<3;++i) {
        const float offset=(static_cast<float>(i)-1)*.19f+.035f*std::sin(phase+i*2);
        const float path=offset+.016f*std::sin(y*3+phase+i)+.006f*std::sin(y*8+i);
        const float width=.045f+.015f*std::sin(phase+i);
        s.across[i]=1-smooth(width*.4f,width,std::abs(x-path));
    }
    s.detail=noise(x*19,y*19,seed)*.65f+noise(x*43,y*43,seed+71)*.35f;
    return s;
}
std::array<unsigned char,4> bulletStainColor(const BulletStainShape& s,float age,bool liquid) {
    if(!s.valid || !std::isfinite(age))return {0,0,0,0};
    age=std::max(0.f,age);
    // A wetter interior feeding an uneven permeable front. The run tips
    // advance at different rates and carry a small, brighter bead.
    const float spread=.40f+.50f*(1-std::exp(-age*.10f));
    const float edge=liquid ? std::min(.98f,spread*(1.f+s.wick)) : spread;
    const float stain=1-smooth(edge*.62f,edge,s.rr);
    const float runLength=std::min(2.4f,age*.10f);
    float runs=0,bead=0;
    for(unsigned i=0;i<3;++i) {
        const float end=liquid ? std::min(2.48f,std::max(0.f,age-i*.6f)*(.18f-i*.051f)) : runLength*(1.f-i*.22f);
        if(liquid && end>.23f)bead=std::max(bead,s.across[i]*(1-smooth(.012f,.12f,std::abs(s.y+end-.045f))));
        runs=std::max(runs,s.across[i]*s.below*(1-smooth(end-.13f,end+.02f,-s.y)));
    }
    const float wet=std::exp(-age/55.f);
    const float alpha=std::max({stain*(.80f+.14f*s.detail),runs*.90f,s.core*.99f,s.rim*.95f});
    float red=46.f+34.f*wet+14.f*s.detail,green=5.f+5.f*(1-wet)+3.f*s.detail,blue=7.f+3.f*s.detail;
    const float run=runs>stain ? runs : 0.f;
    red+=(62.f+24.f*wet-red)*run*.6f;
    if(liquid) {
        const float film=stain*stain*(1.f-s.core);
        red+=wet*(26.f*film+36.f*runs+20.f*bead-15.f*stain*(1-stain));
        green+=wet*(2.f*film+20.f*bead);
        blue+=wet*(4.f*film+15.f*bead);
    }
    red+=(50.f-red)*s.rim;green+=(5.f-green)*s.rim;blue+=(9.f-blue)*s.rim;
    red+=(16.f-red)*s.core;green+=(3.f-green)*s.core;blue+=(5.f-blue)*s.core;
    return {static_cast<unsigned char>(std::clamp(red,0.f,255.f)),static_cast<unsigned char>(std::clamp(green,0.f,255.f)),
            static_cast<unsigned char>(std::clamp(blue,0.f,255.f)),static_cast<unsigned char>(std::clamp(alpha,0.f,1.f)*255)};
}
std::array<unsigned char,4> bulletPatchColor(float x,float y,float age,std::uint32_t seed) {
    if(!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(age))return {0,0,0,0};
    return bulletStainColor(bulletStainShape(x,y,seed),age);
}
unsigned BulletBleedClock::advance(std::uint32_t now,float duration,float rate) {
    const auto delta=now-last;last=now;
    const float age=(now-born)*.001f;
    if(!std::isfinite(duration) || duration<=0 || !std::isfinite(rate) || rate<=0 || age>=duration)return 0;
    // A hidden body or a long frame never releases a catch-up burst.
    credit+=std::min(delta,250u)*.001f*rate*(1.f-.6f*std::clamp(age/duration,0.f,1.f));
    const auto count=std::min(1u,static_cast<unsigned>(credit));credit-=count;return count;
}
bool BulletBleedClock::drip(std::uint32_t now,float duration,unsigned percent,BleedLimiter& body) {
    if(!percent || !(duration>0))return false;
    const float scale=std::min(percent,100u)*.01f;
    const float age=std::min(1.f,(now-born)*.001f/duration);
    // Keep the first drop visible, then taper the tail more at lower settings.
    // Spend each clock's credit even if another wound already used this slot.
    const float rate=2.f*scale*(1.f-(1.f-scale)*age);
    return advance(now,duration,rate) && body.admit(now,percent);
}
bool sameBulletPose(const std::array<btTransform,PartCount>& a,const Pose& b,float distance,float angle) {
    for(unsigned i=0;i<PartCount;++i) {
        if((a[i].getOrigin()-b[i].getOrigin()).length2()>distance*distance)return false;
        const btScalar d=std::abs(a[i].getRotation().dot(b[i].getRotation()));
        if(!(d>=std::cos(angle*.5f)))return false;
    }
    return true;
}
unsigned updateBulletLayer(BulletLayerCache& cache,const std::vector<BulletPatchVertex>& vertices,
    const std::vector<std::uint16_t>& indices,const Pose& pose,Part part,CutMask cuts,float age,
    std::uint32_t seed,bool detail,bool textured,bool liquid,
    const PlayerWoundSkin* skin,float patchRadius) {
    unsigned changed=0;
    const bool tracked=skin && skin->active();
    const bool moved=!cache.posed || cache.tracked!=tracked || cache.positions.size()!=vertices.size() ||
        (tracked ? cache.skinRevision!=skin->revision() : !sameBulletPose(cache.pose,pose));
    if(moved) {
        cache.positions.resize(vertices.size());cache.normals.resize(vertices.size());
        if(tracked) {
            const auto& refs=detail ? skin->details : skin->stains;
            for(std::size_t i=0;i<vertices.size();++i) {
                WoundLocation p;
                if(refs.size()!=vertices.size() || !skin->locate(refs[i],p)) {
                    cache.posed=cache.keptValid=false;
                    cache.kept.clear();
                    return 4;
                }
                cache.normals[i]=p.normal;
                cache.positions[i]=p.position+p.normal*vertices[i].lift;
            }
            cache.skinRevision=skin->revision();
        } else {
            for(std::size_t i=0;i<vertices.size();++i) {
                const auto n=surfaceNormal(vertices[i].binding,pose);
                cache.normals[i]=n;
                cache.positions[i]=surfacePosition(vertices[i].binding,pose)+n*vertices[i].lift;
            }
            for(unsigned i=0;i<PartCount;++i)cache.pose[i]=pose[i];
        }
        cache.posed=true;cache.tracked=tracked;changed|=1u;
    }
    if(!cache.keptValid || cache.cuts!=cuts || (tracked && moved) || (moved && cache.keptTracked!=tracked)) {
        if(!tracked)cache.kept=visibleBulletTriangles(vertices,indices,part,cuts);
        else {
            cache.kept.clear();
            cache.kept.reserve(indices.size());
            // Do not bridge two surfaces that separated when the player moved.
            const float limit=std::clamp(patchRadius,.02f,.12f)*(detail?.30f:.50f);
            const auto& pos=cache.positions;
            for(std::size_t j=0;j+2<indices.size();j+=3) {
                bool visible=true;
                for(unsigned k=0;k<3;++k) {
                    const auto a=indices[j+k],b=indices[j+(k+1)%3];
                    if(a>=pos.size() || b>=pos.size() || (pos[a]-pos[b]).length2()>limit*limit ||
                       (cuts && !bulletBindingVisible(vertices[a].binding,part,cuts))) {visible=false;break;}
                }
                if(visible)cache.kept.insert(cache.kept.end(),indices.begin()+j,indices.begin()+j+3);
            }
        }
        cache.cuts=cuts;cache.keptValid=true;cache.keptTracked=tracked;changed|=4u;
    }
    // Wounds made in the same burst would otherwise all refresh on one frame.
    const float jitter=.85f+.20f*((seed>>7)%1024)/1023.f;
    if(cache.colouredAge<0.f || cache.colours.size()!=vertices.size() || cache.textured!=textured || cache.liquid!=liquid ||
       age<cache.colouredAge || age-cache.colouredAge>=bulletColourInterval(age)*jitter) {
        cache.colours.resize(vertices.size());
        if(!detail && cache.shapes.size()!=vertices.size()) {
            cache.shapes.resize(vertices.size());
            for(std::size_t i=0;i<vertices.size();++i)cache.shapes[i]=bulletStainShape(vertices[i].x,vertices[i].y,seed);
        }
        for(std::size_t i=0;i<vertices.size();++i)
            cache.colours[i]=detail ? bulletDetailColor(vertices[i],age,textured) : bulletStainColor(cache.shapes[i],age,liquid);
        cache.colouredAge=age;cache.textured=textured;cache.liquid=liquid;changed|=2u;
    }
    return changed;
}
}
