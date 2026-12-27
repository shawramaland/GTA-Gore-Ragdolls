#include "CutSurface.h"
#include "WoundSurface.h"
#include <cmath>
#include <iostream>

using namespace ragdoll;
namespace {
bool passed=true;
void check(bool ok,const char* message){if(!ok){std::cerr<<"FAIL: "<<message<<'\n';passed=false;}}
btVector3 point(const SurfacePoint& p,const std::vector<btVector3>& input){btVector3 out(0,0,0);for(unsigned j=0;j<3;++j)out+=input[p.source[j]]*p.blend[j];return out;}
std::vector<btVector3> rimPoints(const WoundBoundary& rim,const CutSurface& surface,const std::vector<btVector3>& input){std::vector<btVector3> out;for(auto index:rim.vertices)out.push_back(point(surface.points[index],input));return out;}
void ring(std::vector<btVector3>& p,std::vector<PartWeights>& w,std::vector<SurfaceFace>& f,unsigned n,
          float bottom,float top,Part part) {
    const auto base=p.size();
    for(float z:{bottom,top})for(unsigned i=0;i<n;++i){const float a=SIMD_2_PI*i/n;p.emplace_back(.07f*btCos(a),.07f*btSin(a),z);PartWeights weight{};weight[part]=1;w.push_back(weight);}
    for(unsigned i=0;i<n;++i){const auto a=static_cast<std::uint16_t>(base+i),b=static_cast<std::uint16_t>(base+(i+1)%n),c=static_cast<std::uint16_t>(a+n),d=static_cast<std::uint16_t>(b+n);f.push_back({{a,b,c},{}});f.push_back({{b,d,c},{}});}
}
}
int main() {
    // Double-sided clothing repeats the same skin triangle with reversed
    // winding and separate UV vertices. It still has two real cut rims.
    {
        std::vector<btVector3> p;std::vector<PartWeights> w;std::vector<SurfaceFace> f;
        ring(p,w,f,12,-.2f,.2f,Chest);
        for(unsigned i=0;i<w.size();++i){const float t=i<12 ? .1f : .9f;w[i]={};w[i][Chest]=1-t;w[i][LeftThigh]=t;}
        const auto front=f;
        for(auto face:front){std::swap(face.vertices[0],face.vertices[2]);f.push_back(face);}
        std::string reason;const auto surface=cutSurface(p,w,f,cutBit(LeftThigh),reason);
        check(surface && surface->boundaries.size()==2,"Reversed duplicate skirt triangles cannot hide the body and leg wound rims");
    }
    // Two leg contours can meet at a crotch vertex without becoming one hole.
    {
        std::vector<btVector3> p{{0,0,0},{-.12f,0,0},{-.06f,.09f,0},{.12f,0,0},{.06f,.09f,0}};
        CutSurface s;
        for(unsigned i=0;i<p.size();++i)s.points.push_back({{static_cast<std::uint16_t>(i),0,0},btVector3(1,0,0),LeftThigh+1});
        s.triangles.push_back({{{0,1,2},{true,true,true}},0});
        s.triangles.push_back({{{0,3,4},{true,true,true}},1});
        const auto rims=reconstructSurfaceRims(s,p);
        check(rims.cuts.size()==2,"Closed wound loops sharing a vertex are recovered separately");
        for(const auto& rim:rims.cuts)check(rim.vertices.size()==3,"A shared-vertex recovery keeps each rim bounded");
    }
    {
        const std::vector<WoundSite> sites{{LeftThigh,{0,0,0},{0,0,0},{0,0,-1},{0,0,1},.42f}};
        const auto ringAt=[](float height,float radius,float offset=0.f) {
            std::vector<btVector3> rim;for(unsigned i=0;i<16;++i){const float a=SIMD_2_PI*i/16;rim.emplace_back(offset+radius*btCos(a),radius*btSin(a),height);}return rim;
        };
        const auto leg=ringAt(-.23f,.07f);
        check(matchWoundBoundary(leg,0,true,sites)==LeftThigh &&
              matchWoundBoundary(leg,LeftThigh+1,true,sites)==LeftThigh,
              "An actual exposed leg rim below a skirt receives body and fragment wound fills");
        check(!matchWoundBoundary(ringAt(-.23f,.24f),0,true,sites),"A broad skirt hem cannot become a single leg wound");
        check(!matchWoundBoundary(ringAt(-.42f,.07f),LeftThigh+1,true,sites) &&
              !matchWoundBoundary(ringAt(-.65f,.07f),LeftThigh+1,true,sites),"Knee and shoe openings are not mistaken for the proximal cut");
        check(!matchWoundBoundary(ringAt(-.23f,.07f,.2f),0,true,sites),"An unrelated nearby leg opening cannot claim this cut");
        for(bool fragment:{false,true}) {
            const auto plan=planWound(leg.size(),LeftThigh);std::vector<btVector3> detail;
            check(placeWound(plan,leg,fragment ? btVector3(0,0,1) : btVector3(0,0,-1),detail),
                  "The recovered skirt-leg rim produces real tissue and bone geometry");
        }
    }
    // UV seams duplicate source vertices. Native float skinning can put those
    // duplicates on opposite quantization buckets despite negligible gaps.
    for(unsigned n:{8u,16u,32u})for(float translation:{0.f,173.42f}) {
        std::vector<btVector3> p;std::vector<PartWeights> w;std::vector<SurfaceFace> f;
        ring(p,w,f,n,-.2f,.2f,Chest);
        for(unsigned i=0;i<w.size();++i){const float amount=i<n ? .1f : .9f;w[i]={};w[i][Chest]=1-amount;w[i][LeftUpperArm]=amount;}
        std::vector<btVector3> split;std::vector<PartWeights> weights;std::vector<SurfaceFace> faces;
        for(unsigned t=0;t<f.size();++t){SurfaceFace face;for(unsigned j=0;j<3;++j){const auto source=f[t].vertices[j];const float jitter=((t*13+j*7)%9-4.f)*.000002f;auto q=p[source]+btVector3(jitter,-jitter*.4f,jitter*.3f);q+=btVector3(translation,-translation*.71f,3.27f);face.vertices[j]=split.size();split.push_back(q);weights.push_back(w[source]);}faces.push_back(face);}
        std::string reason;const auto surface=cutSurface(split,weights,faces,cutBit(LeftUpperArm),reason);
        check(surface.has_value(),"Native-style UV-split mesh can be cut");
        if(surface)check(surface->boundaries.size()==2,"Submillimetre UV-seam gaps close on both sides of a cut, including translated peds");
    }
    // A native T-junction has a long edge on one triangle and two matching
    // short edges on its neighbour. They are internal, not wound branches.
    {
        constexpr unsigned n=8;std::vector<btVector3> p;std::vector<PartWeights> w;std::vector<SurfaceFace> unused;
        ring(p,w,unused,n,-.1f,0,Chest);CutSurface surface;
        const auto face=[&](std::uint16_t a,std::uint16_t b,std::uint16_t c){SurfaceTriangle t;t.face.vertices={a,b,c};for(unsigned j=0;j<3;++j)t.face.seam[j]=p[t.face.vertices[j]].z()==0 && p[t.face.vertices[(j+1)%3]].z()==0;surface.triangles.push_back(t);};
        for(unsigned i=0;i<n;++i){const auto a=static_cast<std::uint16_t>(i),b=static_cast<std::uint16_t>((i+1)%n),c=static_cast<std::uint16_t>(a+n),d=static_cast<std::uint16_t>(b+n);const auto m=static_cast<std::uint16_t>(p.size());p.push_back((p[b]+p[c])*.5f);face(a,b,c);face(b,d,m);face(m,d,c);}
        for(unsigned i=0;i<p.size();++i)surface.points.push_back({{static_cast<std::uint16_t>(i),0,0},btVector3(1,0,0),0});
        const auto rims=reconstructSurfaceRims(surface,p);
        check(rims.cuts.size()==1 && rims.openings.size()==1,"T-junctions do not break a closed wound into ambiguous chains");
    }
    // Some classic models already have disconnected but touching part rims.
    // No triangle crosses the cut, so there are no new seam-edge labels.
    for(unsigned n:{3u,8u,24u})for(float translation:{0.f,219.7f}) {
        std::vector<btVector3> p;std::vector<PartWeights> w;std::vector<SurfaceFace> faces;
        ring(p,w,faces,n,-.25f,0,Chest);ring(p,w,faces,n,0,.25f,LeftUpperArm);
        const btTransform world(btQuaternion(btVector3(1,0,0),.43f),btVector3(translation,-37.5f,4));for(auto& q:p)q=world*q;
        std::string reason;const auto surface=cutSurface(p,w,faces,cutBit(LeftUpperArm),reason);
        check(surface.has_value(),"Disconnected native part geometry retains its surface");if(!surface)continue;
        check(surface->boundaries.empty() && surface->modelOpenings.size()==4,"Pre-existing joint rims are discovered separately from generated seams");
        const auto normal=world.getBasis().getColumn(2);const std::vector<WoundSite> sites{{LeftUpperArm,world.getOrigin(),world.getOrigin(),normal,-normal}};
        unsigned fills=0;
        for(const auto& rim:surface->modelOpenings) {
            const auto boundary=rimPoints(rim,*surface,p);const auto root=matchWoundBoundary(boundary,rim.island,true,sites);if(!root)continue;
            ++fills;const auto plan=planWound(boundary.size(),*root);std::vector<btVector3> detail;
            check(placeWound(plan,boundary,rim.island ? -normal : normal,detail),"A recovered native joint opening creates a renderable wound");
            unsigned bone=0,muscle=0;for(const auto& sample:plan.samples){bone+=sample.layer==WoundLayer::Cortex;muscle+=sample.layer==WoundLayer::Muscle;}
            check(bone>=12 && muscle>=24,"Each recovered opening contains actual bone and muscle geometry");
            for(unsigned i=0;i<plan.samples.size();++i)if(plan.samples[i].layer==WoundLayer::Rim){const auto& sample=plan.samples[i];const auto expected=boundary[sample.edge].lerp(boundary[(sample.edge+1)%boundary.size()],sample.along);check((detail[i]-expected).length()<.0001f,"Recovered wound outer vertices meet the real model rim exactly");}
        }
        check(fills==2,"Both joint ends are filled while the distant cuff and torso opening remain untouched");
    }
    {
        std::vector<btVector3> neck,mouth,cuff;for(unsigned i=0;i<16;++i){const float a=SIMD_2_PI*i/16;neck.emplace_back(.05f*btCos(a),.05f*btSin(a),0);mouth.emplace_back(0,.025f*btCos(a),.012f*btSin(a));cuff.push_back(neck.back()+btVector3(0,0,.3f));}
        const std::vector<WoundSite> sites{{Head,btVector3(0,0,0),btVector3(0,0,0),btVector3(0,0,1),btVector3(0,0,-1)}};
        check(matchWoundBoundary(neck,0,true,sites).has_value(),"An existing neck rim qualifies at a head cut");
        check(!matchWoundBoundary(mouth,0,true,sites) && !matchWoundBoundary(cuff,0,true,sites),"Unrelated mouth and cuff openings are not filled");
        check(!matchWoundBoundary(neck,LeftUpperArm+1,true,sites),"A different detached branch cannot claim a wound site");
    }
    std::cout<<"Native mesh rims, joint fills, bone detail and exclusions "<<(passed ? "passed" : "FAILED")<<'\n';return passed ? 0 : 1;
}
