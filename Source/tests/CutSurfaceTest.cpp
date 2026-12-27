#include "CutSurface.h"
#include <cmath>
#include <iostream>

using namespace ragdoll;
namespace {
bool passed=true;
void check(bool ok,const char* message){if(!ok){std::cerr<<"FAIL: "<<message<<'\n';passed=false;}}
btVector3 point(const SurfacePoint& p,const std::vector<btVector3>& positions){btVector3 r(0,0,0);for(unsigned i=0;i<3;++i)r+=positions[p.source[i]]*p.blend[i];return r;}
PartWeights mix(const SurfacePoint& p,const std::vector<PartWeights>& weights){PartWeights r{};for(unsigned i=0;i<3;++i)for(unsigned j=0;j<PartCount;++j)r[j]+=weights[p.source[i]][j]*p.blend[i];return r;}
float area(const std::vector<btVector3>& positions,const std::vector<SurfaceFace>& faces){float r=0;for(const auto& f:faces){const auto& t=f.vertices;r+=(positions[t[1]]-positions[t[0]]).cross(positions[t[2]]-positions[t[0]]).length()*.5f;}return r;}
Pose standing(){Pose pose;for(auto& p:pose)p=btTransform::getIdentity();return pose;}
void exercise(unsigned n,float scale,bool throughVertices=false) {
    std::vector<btVector3> positions;std::vector<PartWeights> weights;std::vector<SurfaceFace> faces;
    // Open cylinder ends must stay open; only the new weight-field cut closes.
    for(unsigned branch=0;branch<severRoots.size();++branch) {
        const auto base=positions.size();
        for(unsigned row=0;row<4;++row)for(unsigned i=0;i<n;++i) {
            const float a=SIMD_2_PI*i/n;positions.emplace_back((branch*.26f+.07f*btCos(a))*scale,.07f*btSin(a)*scale,row*.12f*scale);
            const float amount=throughVertices ? (row==0 ? 0.f : row==1 ? .5f : row==2 ? .8f : 1.f) : row/3.f;
            PartWeights w{};w[Hips]=1.f-amount;w[severRoots[branch]]=amount;weights.push_back(w);
        }
        for(unsigned row=0;row<3;++row)for(unsigned i=0;i<n;++i) {
            const auto a=static_cast<std::uint16_t>(base+row*n+i),b=static_cast<std::uint16_t>(base+row*n+(i+1)%n),c=static_cast<std::uint16_t>(a+n),d=static_cast<std::uint16_t>(b+n);
            faces.push_back({{a,b,c},{}});faces.push_back({{b,d,c},{}});
        }
    }
    Pose pose=standing();CutMask cuts=0;std::string reason;
    for(unsigned branch=0;branch<severRoots.size();++branch) {
        cuts|=cutBit(severRoots[branch]);const float previousArea=area(positions,faces);
        const auto mesh=cutSurface(positions,weights,faces,cuts,reason);
        check(mesh.has_value(),"Supported smooth-weight meshes can be cut");if(!mesh)return;
        const auto components=compactCutSurface(*mesh);
        check(components.has_value(),"A clipped surface produces independent render buffers");
        if(components) {
            unsigned total=0;
            for(const auto& component:*components) {
                std::vector<bool> used(component.sourceVertices.size(),false);
                for(const auto& triangle:component.triangles) {
                    ++total;check(triangle.sourceFace<mesh->triangles.size(),"Compact faces retain their material source");
                    for(unsigned j=0;j<3;++j){const auto local=triangle.face.vertices[j];check(local<used.size(),"Compact triangle indices address their own vertex buffer");if(local>=used.size())continue;used[local]=true;const auto source=component.sourceVertices[local];check(source==mesh->triangles[triangle.sourceFace].face.vertices[j] && mesh->points[source].island==component.island,"Render remapping preserves every triangle corner and excludes other islands");}
                }
                for(const auto value:used)check(value,"A component buffer contains no unused body or fragment vertices");
            }
            check(total==mesh->triangles.size(),"Every face is drawn exactly once without collapsed placeholder triangles");
        }
        check(mesh->boundaries.size()==(branch+1)*2,"New and previous closed cut rims survive; natural openings remain unfilled");
        std::vector<btVector3> nextPositions;std::vector<PartWeights> nextWeights;std::vector<SurfaceBinding> bindings;
        for(const auto& vertex:mesh->points) {
            const auto p=point(vertex,positions);const auto binding=bindSurfacePoint(p,btVector3(0,1,0),mix(vertex,weights),pose,vertex.island,cuts);
            check(binding.has_value(),"Clipped seam vertices bind only to their surviving body component");if(!binding)return;
            check((surfacePosition(*binding,pose)-p).length()<.00001f,"Severing a blended joint does not shrink or snap the visible mesh");
            for(const auto& anchor:binding->anchors)if(anchor.weight>0)check(goreIsland(anchor.part,cuts)==vertex.island,"No remaining weight stretches across a severed joint");
            nextPositions.push_back(surfacePosition(*binding,pose));nextWeights.push_back(surfaceWeights(*binding));bindings.push_back(*binding);
        }
        std::vector<SurfaceFace> nextFaces;for(const auto& triangle:mesh->triangles) {
            nextFaces.push_back(triangle.face);const auto& t=triangle.face.vertices;
            check(mesh->points[t[0]].island==mesh->points[t[1]].island && mesh->points[t[0]].island==mesh->points[t[2]].island,"No triangle bridges two components");
        }
        check(std::abs(area(nextPositions,nextFaces)-previousArea)<std::max(.00001f,previousArea*.0001f),"Clipping preserves surface area instead of deleting seam triangles");
        for(const auto& rim:mesh->boundaries)for(auto index:rim.vertices)check(index<nextPositions.size(),"Wound boundaries reference the clipped mesh");
        // Translate and rotate each detached island independently. Its internal
        // edges must keep their lengths even while another cut is committed.
        auto moved=pose;
        for(unsigned i=0;i<=branch;++i){const auto root=severRoots[i];const btTransform delta(btQuaternion(btVector3(0,1,0),.15f),btVector3(.02f,0,.01f));for(unsigned p=0;p<PartCount;++p)if(severRoot(static_cast<Part>(p))==root)moved[p]=delta*pose[p];}
        std::vector<btVector3> movedPositions;for(const auto& binding:bindings)movedPositions.push_back(surfacePosition(binding,moved));
        for(const auto& f:nextFaces)for(unsigned i=0;i<3;++i){const auto a=f.vertices[i],b=f.vertices[(i+1)%3];check(std::abs((movedPositions[a]-movedPositions[b]).length()-(nextPositions[a]-nextPositions[b]).length())<.00001f,"A separated rigid island cannot grow triangular spikes");}
        pose=moved;positions=std::move(movedPositions);weights=std::move(nextWeights);faces=std::move(nextFaces);
    }
}
}
int main() {
    {
        const std::vector<btVector3> p{{0,0,0},{.05f,0,0},{0,.05f,0}};
        const std::vector<SurfaceFace> f{{{0,1,2},{}}};std::string reason;
        auto moved=p;for(auto& v:moved)v=btTransform(btQuaternion(btVector3(0,0,1),1.1f),btVector3(110,-380,9))*v;
        check(validSurfaceDeformation(p,moved,f,reason),"Surface guard accepts world translation and rotation");
        moved[1]+=btVector3(0,0,2);
        check(!validSurfaceDeformation(p,moved,f,reason) && !reason.empty(),"Surface guard rejects a long triangular spike before rendering");
        CutSurface invalid;invalid.points.resize(3);invalid.points[1].island=LeftUpperArm+1;invalid.triangles.push_back({f[0],0});
        check(!compactCutSurface(invalid),"A render buffer cannot contain a face bridging detached islands");
    }
    {
        // GTA III with Skin and Bones: the body ends in a closed neck, the head
        // is another mesh. The cut has to open the neck.
        auto pose=standing();pose[Chest].setOrigin({0,0,1.35f});pose[Head].setOrigin({0,0,1.67f});const auto joint=pose[Head].getOrigin();auto up=(joint-pose[Chest].getOrigin()).normalized();
        auto side=up.cross(btVector3(0,1,0)).normalized(),front=side.cross(up);
        std::vector<btVector3> p;std::vector<SurfaceFace> f;constexpr int n=8;
        for(float at:{-.12f,-.03f,.04f})for(int i=0;i<n;++i){const float a=SIMD_2_PI*i/n;p.push_back(joint+up*at+(side*std::cos(a)+front*std::sin(a))*.055f);}
        p.push_back(joint+up*.05f);
        for(int r=0;r<2;++r)for(int i=0;i<n;++i){const std::uint16_t a=r*n+i,b=r*n+(i+1)%n,c=a+n,d=b+n;f.push_back({{a,b,c},{}});f.push_back({{b,d,c},{}});}
        for(int i=0;i<n;++i)f.push_back({{std::uint16_t(2*n+i),std::uint16_t(2*n+(i+1)%n),std::uint16_t(3*n)},{}});
        std::vector<SurfaceBinding> v;std::vector<PartWeights> w;
        for(const auto& q:p){SurfaceBinding b;b.anchors[0]={Chest,1,pose[Chest].inverse()*q,{0,0,1}};v.push_back(b);w.push_back(surfaceWeights(b));}
        std::string reason;auto before=cutSurface(p,w,f,cutBit(Head),reason);
        check(before && before->boundaries.empty(),"Without help a cut finds nothing to open in a closed neck");
        const auto was=p;check(handNeckToHead(v,p,w,pose)==n*2+1,"The top of the neck goes to the head");
        bool still=true;for(std::size_t i=0;i<v.size();++i)still=still && (surfacePosition(v[i],pose)-was[i]).length()<1e-5f;
        check(still,"Nothing moves at the moment of the cut");
        const auto after=cutSurface(p,w,f,cutBit(Head),reason);
        check(after && after->boundaries.size()==2,"The cut leaves one open ring on the body and one under the head");
        if(after)for(const auto& ring:after->boundaries)check(ring.vertices.size()>=n,"Each ring goes all the way round");
        check(!handNeckToHead(v,p,w,pose),"A body that already has head skin is left alone");
    }
    // A cut must preserve native LBS coordinates through later articulation.
    // Binding the already blended point independently to both bones passes an
    // instant-position test, but changes the surface on the very next bend.
    for(float heading:{0.f,.8f}) {
        auto rest=standing();const btTransform entity(btQuaternion(btVector3(0,0,1),heading),btVector3(230,-450,7));
        rest[LeftUpperArm]=entity;rest[LeftForearm]=entity*btTransform(btQuaternion::getIdentity(),btVector3(0,0,-.3f));
        SurfaceBinding skin;
        const auto restPoint=entity*btVector3(.09f,.03f,-.24f);
        for(unsigned i=0;i<2;++i){auto& a=skin.anchors[i];a.part=i ? LeftForearm : LeftUpperArm;a.weight=i ? .45f : .55f;a.position=rest[a.part].inverse()*restPoint;a.normal=btVector3(1,0,0);}
        auto captured=rest;captured[LeftForearm].setRotation(entity.getRotation()*btQuaternion(btVector3(0,1,0),1.2f));
        const auto displayed=surfacePosition(skin,captured);
        const auto rebound=bindSurfacePoint(displayed,surfaceNormal(skin,captured),surfaceWeights(skin),captured,LeftUpperArm+1,cutBit(LeftUpperArm));
        const auto preserved=interpolateSurfaceBinding({skin,skin,skin},btVector3(1,0,0),captured,LeftUpperArm+1,cutBit(LeftUpperArm));
        check(preserved.has_value(),"Native per-bone offsets survive clipping");
        auto next=captured;next[LeftForearm].setRotation(entity.getRotation()*btQuaternion(btVector3(0,1,0),-.7f));
        if(preserved)check((surfacePosition(*preserved,next)-surfacePosition(skin,next)).length()<.0001f,"Moving a blended elbow after a cut matches native skinning exactly");
        if(rebound)check((surfacePosition(*rebound,next)-surfacePosition(skin,next)).length()>.005f,"Regression fixture exposes the old posed-point rebound deformation");
        if(!preserved)continue;auto current=*preserved;
        for(unsigned recut=0;recut<8;++recut){const auto again=interpolateSurfaceBinding({current,current,current},btVector3(.2f,.3f,.5f),next,LeftUpperArm+1,allowedCuts);check(again.has_value(),"Repeated cuts preserve surviving skin coordinates");if(!again)break;current=*again;check((surfacePosition(current,captured)-displayed).length()<.0005f,"Repeated recuts do not accumulate deformation");}
        auto seam=skin;seam.anchors[0].part=Chest;seam.anchors[0].position=captured[Chest].inverse()*displayed;
        const auto severed=interpolateSurfaceBinding({seam,seam,seam},btVector3(1,0,0),captured,LeftUpperArm+1,cutBit(LeftUpperArm));
        check(severed.has_value(),"A seam filters a severed connection");
        if(severed){check((surfacePosition(*severed,captured)-surfacePosition(seam,captured)).length()<.0001f,"Filtering a severed influence retains the displayed seam position");for(const auto& a:severed->anchors)if(a.weight>0)check(goreIsland(a.part,cutBit(LeftUpperArm))==LeftUpperArm+1,"A detached seam contains no torso influence");}
    }
    for(unsigned n:{4u,8u,16u})for(float scale:{.1f,1.f})for(bool exact:{false,true})exercise(n,scale,exact);
    std::string reason;
    check(!cutSurface({btVector3(0,0,0)},{PartWeights{}},{},cutBit(Head),reason),"Empty or invalid maps do not become spike geometry");
    // Equal weights must choose one owner without emitting duplicate surfaces.
    PartWeights w{};w[Chest]=.5f;w[LeftUpperArm]=.5f;
    const std::vector<btVector3> triangle{{0,0,0},{.1f,0,0},{0,.1f,0}};
    const auto tie=cutSurface(triangle,{w,w,w},{{{0,1,2},{}}},cutBit(LeftUpperArm),reason);
    check(tie && tie->triangles.size()==1,"A constant equal-weight field never duplicates a face");
    // Area conservation is independent of any expected clip coordinates.
    // Exercise oblique cuts and multi-component junctions, including ties.
    std::uint32_t seed=421337;
    const auto random=[&](){seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;return (seed%100u+1u)*.01f;};
    const std::vector<SurfaceFace> original{{{0,1,2},{}}};
    for(unsigned trial=0;trial<500;++trial) {
        std::vector<PartWeights> sourceWeights(3);
        for(auto& weights:sourceWeights){float total=0;weights[Hips]=random();total+=weights[Hips];for(auto root:severRoots){weights[root]=random();total+=weights[root];}for(auto& weight:weights)weight/=total;}
        const auto clipped=cutSurface(triangle,sourceWeights,original,allowedCuts,reason);
        check(clipped.has_value(),"Multi-component junctions remain valid");if(!clipped)continue;
        std::vector<btVector3> p;for(const auto& vertex:clipped->points)p.push_back(point(vertex,triangle));
        std::vector<SurfaceFace> f;for(const auto& face:clipped->triangles)f.push_back(face.face);
        check(std::abs(area(p,f)-.005f)<.000001f,"Clipped polygons neither overlap nor discard the original triangle surface");
        // A multi-component field can form a closed interior region even on
        // one triangle. Its actual closed seam is valid; natural outer edges
        // are excluded by the open-cylinder fixtures above.
    }
    // Mixed upper/lower limb influences must keep a seam attached while the
    // elbow bends. World translation and rotation cannot affect the binding.
    auto pose=standing();const btTransform entity(btQuaternion(btVector3(0,0,1),.7f),btVector3(37,-29,3));
    pose[LeftUpperArm]=entity;pose[LeftForearm]=entity*btTransform(btQuaternion::getIdentity(),btVector3(0,0,-.3f));
    PartWeights elbow{};elbow[LeftUpperArm]=.6f;elbow[LeftForearm]=.4f;
    const auto location=entity*btVector3(.03f,0,-.28f);
    const auto bound=bindSurfacePoint(location,entity.getBasis().getColumn(0),elbow,pose,LeftUpperArm+1,cutBit(LeftUpperArm));
    check(bound && (surfacePosition(*bound,pose)-location).length()<.00001f,"A rotated and translated mixed elbow keeps its displayed position at the cut");
    if(bound){pose[LeftForearm].setRotation(entity.getRotation()*btQuaternion(btVector3(1,0,0),1.1f));const auto p=surfacePosition(*bound,pose);check((p-pose[LeftUpperArm].getOrigin()).length()<.5f && (p-pose[LeftForearm].getOrigin()).length()<.5f,"Elbow blending remains local to its detached arm");}
    std::cout<<"Clipped cut surfaces, repeated cuts and deformation "<<(passed ? "passed" : "FAILED")<<'\n';return passed ? 0 : 1;
}
