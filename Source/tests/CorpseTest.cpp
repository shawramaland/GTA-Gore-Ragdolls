#include "StandingPose.h"
#include "CorpseHits.h"
#include <cmath>
#include <iostream>

using namespace ragdoll;
namespace {
bool passed=true;
void check(bool ok,const char* what){if(!ok){std::cerr<<"FAIL: "<<what<<'\n';passed=false;}}
using ragdoll::fixture::standing;
void boundaries() {
    for(unsigned n:{4u,8u,16u,32u}) {
        std::vector<btVector3> positions;std::vector<int> owners;
        for(unsigned row=0;row<5;++row)for(unsigned i=0;i<n;++i) {
            const float a=SIMD_2_PI*i/n;
            positions.emplace_back(.1f*btCos(a),.1f*btSin(a),row*.1f);
            owners.push_back(row<2 ? 0 : row==2 ? -1 : static_cast<int>(LeftUpperArm)+1);
        }
        std::vector<std::array<std::uint16_t,3>> faces;
        for(unsigned row=0;row<4;++row)for(unsigned i=0;i<n;++i) {
            const auto a=static_cast<std::uint16_t>(row*n+i),b=static_cast<std::uint16_t>(row*n+(i+1)%n);
            const auto c=static_cast<std::uint16_t>(a+n),d=static_cast<std::uint16_t>(b+n);
            faces.push_back({a,b,c});faces.push_back({b,d,c});
        }
        // Duplicate a vertex as a model exporter would at a UV seam.
        positions.push_back(positions[faces[0][0]]);owners.push_back(owners[faces[0][0]]);
        faces[0][0]=static_cast<std::uint16_t>(positions.size()-1);
        const auto original=positions;
        const auto rings=woundBoundaries(positions,owners,faces);
        check(rings.size()==2,"Only the two cut boundaries get wound fills; natural mesh openings stay excluded");
        for(float scale:{.01f,100.f}) {
            auto scaled=positions;for(auto& vertex:scaled)vertex*=scale;
            check(woundBoundaries(scaled,owners,faces).size()==2,"UV welding adapts to a model's bind-space scale");
        }
        for(const auto& ring:rings) {
            check(ring.vertices.size()==n,"Welded wound rims retain their actual mesh outline");
            const float z=ring.island==0 ? .1f : .3f;
            for(auto vertex:ring.vertices)check(std::abs(positions[vertex].z()-z)<.00001f,"Wound fill vertices sit on the cut edge, not the joint centre");
        }
        check(original==positions,"Boundary extraction never moves shared source vertices");
        faces.erase(faces.begin()+n*2,faces.begin()+n*2+2);
        const auto incomplete=woundBoundaries(positions,owners,faces);
        check(incomplete.size()<2,"An open or ambiguous rim is skipped instead of adding a floating disc");
    }
}
void rays() {
    const auto a=btVector3(0,0,-1),b=btVector3(0,0,1);
    const auto straight=rayCapsule(btVector3(-2,0,0),btVector3(2,0,0),a,b,.2f);
    check(straight && std::abs(*straight-.45f)<.0001f,"Capsule body hit returns the entry point");
    check(!rayCapsule(btVector3(-2,.3f,0),btVector3(2,.3f,0),a,b,.2f),"Near misses do not emit corpse blood");
    const auto cap=rayCapsule(btVector3(0,0,2),btVector3(0,0,-2),a,b,.2f);
    check(cap && std::abs(*cap-.2f)<.0001f,"Parallel rays hit the capsule end cap");
    check(rayCapsule(btVector3(0,0,0),btVector3(1,0,0),a,b,.2f)==std::optional<float>(0),"Rays beginning inside a body are bounded");
    check(!rayCapsule(a,a,a,b,.2f),"Zero-length rays are ignored");
    Ragdoll initial(standing(),btVector3(0,0,1),btVector3(0,0,0),{});
    const auto calibration=initial.calibration();auto pose=initial.bonePose();
    const auto headCentre=(pose[Head]*calibration.bodyToBone[Head].inverse()).getOrigin();
    const auto start=headCentre+btVector3(0,-3,0),end=headCentre+btVector3(0,3,0);
    const auto head=rayCorpse(pose,calibration,start,end);
    check(head && head->part==Head,"Current pose head is hittable");
    check(!rayCorpse(pose,calibration,start,end,.2f),"A nearer wall or living target blocks the corpse hit");
    // Move only a severed branch. Its old native skeleton location is irrelevant.
    for(auto part:{LeftUpperArm,LeftForearm})pose[part].getOrigin()+=btVector3(-2,0,0);
    const auto shifted=rayCorpse(pose,calibration,btVector3(-2.21f,-3,1.40f),btVector3(-2.21f,3,1.40f));
    check(shifted && (shifted->part==LeftUpperArm || shifted->part==LeftForearm),"A detached moving limb can still be shot");
    const auto fragments=cutBit(LeftUpperArm);
    const auto visible=rayCorpse(pose,calibration,btVector3(-2.21f,-3,1.40f),btVector3(-2.21f,3,1.40f),1.f,fragments);
    check(visible && (visible->part==LeftUpperArm || visible->part==LeftForearm),"Independent debris retains its detached limb hit regions");
    check(!rayCorpse(pose,calibration,start,end,1.f,fragments),"Removed native corpses leave no invisible head hitbox behind");
    const auto chest=(pose[Chest]*calibration.bodyToBone[Chest].inverse()).getOrigin();
    check(!rayCorpse(pose,calibration,chest+btVector3(0,-3,0),chest+btVector3(0,3,0),1.f,fragments),
          "The invisible parent torso cannot block shots against independent debris");
    for(int fps:{30,60,144}) {
        Ragdoll body(standing(),btVector3(0,0,1),btVector3(0,0,0),{});
        body.detach(cutBit(LeftUpperArm));
        for(int i=0;i<fps*5;++i)body.advance(1.f/fps);
        const auto frozen=body.bonePose();
        const auto frame=frozen[Head]*body.calibration().bodyToBone[Head].inverse();
        const auto hit=rayCorpse(frozen,body.calibration(),frame.getOrigin()+btVector3(0,-2,0),frame.getOrigin()+btVector3(0,2,0));
        check(hit.has_value(),"Retained corpse pose stays hittable without an active physics ray world");
        const auto before=frozen[LeftUpperArm].getOrigin();
        body.hit(LeftUpperArm,before,btVector3(-1,0,1),5.f);
        for(int i=0;i<fps;++i)body.advance(1.f/fps);
        check((body.bonePose()[LeftUpperArm].getOrigin()-before).length()>.01f,"Postmortem shots wake and move a sleeping detached branch");
    }
}
}
int main(){boundaries();rays();std::cout<<"Corpse ray/wound rim checks "<<(passed ? "passed" : "FAILED")<<'\n';return passed ? 0 : 1;}
