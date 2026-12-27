#include "WoundSurface.h"
#include "WoundAtlas.h"
#include <cmath>
#include <fstream>
#include <iostream>

using namespace ragdoll;
namespace {
bool passed=true;
void check(bool ok,const char* message){if(!ok){std::cerr<<"FAIL: "<<message<<'\n';passed=false;}}
std::vector<btVector3> outline(unsigned count,float radius) {
    std::vector<btVector3> result;
    for(unsigned i=0;i<count;++i){const float a=SIMD_2_PI*i/count,r=radius*(1.f+.12f*btSin(a*3));result.emplace_back(r*btCos(a),r*.82f*btSin(a),.001f*btSin(a*2));}
    return result;
}
}
int main(int argc,char** argv) {
    for(auto root:severRoots)for(unsigned n:{3u,8u,24u,64u,96u})for(float radius:{.025f,.065f,.13f}) {
        const auto boundary=outline(n,radius);const auto plan=planWound(n,root);std::vector<btVector3> vertices;
        check(placeWound(plan,boundary,btVector3(0,0,1),vertices),"Anatomical wound geometry fits supported rims");
        check(vertices.size()==plan.samples.size() && vertices.size()<1000,"Wound detail has bounded geometry cost");
        unsigned pale=0,flesh=0;float shallow=-100,deep=100;
        for(unsigned i=0;i<vertices.size();++i) {
            const auto& sample=plan.samples[i];check(std::isfinite(vertices[i].length2()),"Wound vertices remain finite");
            check(std::isfinite(sample.u) && std::isfinite(sample.v) && sample.u>=0 && sample.u<=1 && sample.v>=0 && sample.v<=1,"Detail UVs remain inside the atlas");
            const bool ivory=sample.layer==WoundLayer::BoneWall || sample.layer==WoundLayer::Cortex;
            check(ivory ? sample.u>.77f : sample.u<.74f,"Bone and tissue use their own atlas patches");
            if(sample.layer==WoundLayer::Rim) {
                const auto expected=boundary[sample.edge].lerp(boundary[(sample.edge+1)%n],sample.along);
                check((expected-vertices[i]).length()<1e-6f,"The outer wound edge stays exactly on the skin mesh");
            }
            pale+=sample.layer==WoundLayer::Cortex && sample.color[0]>150;
            flesh+=sample.layer==WoundLayer::Muscle && sample.color[0]>90;
            shallow=std::max(shallow,vertices[i].z());deep=std::min(deep,vertices[i].z());
        }
        check(pale>=12 && flesh>=24 && shallow-deep>.012f,"Bone cortex and recessed flesh have distinct colours and physical depth");
        for(const auto& triangle:plan.triangles) {
            const bool ivory=plan.samples[triangle[0]].u>.75f;
            for(auto index:triangle)check((plan.samples[index].u>.75f)==ivory,"A triangle never samples across the atlas material boundary");
            check(triangle[0]<vertices.size() && triangle[1]<vertices.size() && triangle[2]<vertices.size(),"Wound indices are valid");
            check((vertices[triangle[1]]-vertices[triangle[0]]).cross(vertices[triangle[2]]-vertices[triangle[0]]).length2()>1e-16f,
                  "Bone and tissue surfaces do not collapse into empty triangles");
        }
        auto moved=boundary;const btTransform rotation(btQuaternion(btVector3(1,0,0),.65f),btVector3(12,-7,2));
        for(auto& vertex:moved)vertex=rotation*vertex;std::vector<btVector3> placed;
        check(placeWound(plan,moved,rotation.getBasis().getColumn(2),placed),"Wounds follow a moving detached limb");
        for(unsigned i=0;i<vertices.size();++i)check((rotation*vertices[i]-placed[i]).length()<.00002f,"Wound detail transforms with its rim");
    }
    {
        const auto a=planWound(16,LeftThigh,42),b=planWound(16,LeftThigh,43),again=planWound(16,LeftThigh,42);
        bool varied=false;
        for(unsigned i=0;i<a.samples.size();++i){check(a.samples[i].depth==again.samples[i].depth && a.samples[i].u==again.samples[i].u,"Wound variation is stable for one body and cut");varied|=std::abs(a.samples[i].depth-b.samples[i].depth)>.0001f;}
        check(varied,"Different bodies have different tissue and fracture geometry");
        const auto flesh=woundAtlasPixel(170,240),bone=woundAtlasPixel(455,130);
        check(flesh[0]>flesh[1]*1.5f && bone[1]>100 && bone[2]>90 && flesh[3]==255 && bone[3]==255,"Embedded atlas contains opaque red tissue and pale bone");
    }
    const Part parts[]{Chest,LeftUpperArm,LeftForearm};const auto cut=cutBit(LeftUpperArm);
    std::array<float,4> weights{.15f,.6f,.25f,0};const std::array<std::uint8_t,4> indices{0,1,2,255};
    check(splitGoreWeights(indices,weights,parts,3,cut)==LeftUpperArm+1,"Mixed seam vertices keep their dominant fragment");
    check(weights[0]==0 && std::abs(weights[1]+weights[2]-1)<1e-6f,"Cross-cut weights are removed and surviving weights renormalized");
    check(keepGoreTriangle({0,1,2},{LeftUpperArm+1,LeftUpperArm+1,LeftUpperArm+1}),"Recovered fragment surfaces remain visible");
    check(splitGoreWeights({0,255,0,0},weights,parts,3,cut)==-1,"Used invalid skin indices are still rejected");
    if(argc>1) {
        const auto boundary=outline(16,.08f);const auto plan=planWound(boundary.size(),LeftThigh);std::vector<btVector3> vertices;
        placeWound(plan,boundary,btVector3(0,0,1),vertices);std::ofstream out(argv[1]);out<<"{\"vertices\":[";
        for(unsigned i=0;i<vertices.size();++i){if(i)out<<',';const auto p=vertices[i];out<<'['<<p.x()<<','<<p.y()<<','<<p.z()<<']';}
        out<<"],\"colors\":[";for(unsigned i=0;i<plan.samples.size();++i){if(i)out<<',';const auto c=plan.samples[i].color;out<<'['<<static_cast<unsigned>(c[0])<<','<<static_cast<unsigned>(c[1])<<','<<static_cast<unsigned>(c[2])<<']';}
        out<<"],\"tints\":[";for(unsigned i=0;i<plan.samples.size();++i){if(i)out<<',';const auto c=plan.samples[i].tint;out<<'['<<static_cast<unsigned>(c[0])<<','<<static_cast<unsigned>(c[1])<<','<<static_cast<unsigned>(c[2])<<']';}
        out<<"],\"uvs\":[";for(unsigned i=0;i<plan.samples.size();++i){if(i)out<<',';const auto& sample=plan.samples[i];out<<'['<<sample.u<<','<<sample.v<<']';}
        out<<"],\"faces\":[";for(unsigned i=0;i<plan.triangles.size();++i){if(i)out<<',';const auto t=plan.triangles[i];out<<'['<<t[0]<<','<<t[1]<<','<<t[2]<<']';}out<<"]}";
    }
    std::cout<<"Wound detail and retained seam checks "<<(passed ? "passed" : "FAILED")<<'\n';return passed ? 0 : 1;
}
