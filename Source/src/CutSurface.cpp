#include "CutSurface.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <tuple>

namespace ragdoll {
namespace {
using Contributions=std::array<float,PartCount+1>;
struct ClipPoint {btVector3 blend;bool incomingSeam=false;};
float value(const btVector3& blend,const std::array<Contributions,3>& contributions,int owner,int other) {
    float result=0;for(unsigned i=0;i<3;++i)result+=blend[i]*(contributions[i][owner]-contributions[i][other]);return result;
}
btVector3 interpolate(const SurfacePoint& point,const std::vector<btVector3>& positions) {
    btVector3 result(0,0,0);for(unsigned i=0;i<3;++i)result+=positions[point.source[i]]*point.blend[i];return result;
}

}
std::optional<CutSurface> cutSurface(const std::vector<btVector3>& positions,
    const std::vector<PartWeights>& weights,const std::vector<SurfaceFace>& faces,CutMask cuts,std::string& reason) {
    const auto reject=[&](const char* message)->std::optional<CutSurface>{reason=message;return {};};
    if(positions.size()!=weights.size() || positions.size()>20000 || faces.size()>40000)return reject("surface size limit");
    std::vector<Contributions> contributions(positions.size());
    for(unsigned i=0;i<positions.size();++i) {
        if(!std::isfinite(positions[i].length2()) || positions[i].length2()>1e8f)return reject("nonfinite or unbounded surface position");
        float sum=0;for(unsigned p=0;p<PartCount;++p){const auto weight=weights[i][p];if(!std::isfinite(weight) || weight<0)return reject("invalid surface weight");contributions[i][goreIsland(static_cast<Part>(p),cuts)]+=weight;sum+=weight;}
        if(!(sum>.5f && sum<1.5f))return reject("empty surface weight map");
        for(auto& weight:contributions[i])weight/=sum;
    }
    CutSurface result;
    for(unsigned f=0;f<faces.size();++f) {
        const auto& face=faces[f];const auto& indices=face.vertices;
        for(auto index:indices)if(index>=positions.size())return reject("surface triangle index");
        const std::array<Contributions,3> c{contributions[indices[0]],contributions[indices[1]],contributions[indices[2]]};
        std::vector<int> owners;
        for(int owner=0;owner<=PartCount;++owner)if(c[0][owner]+c[1][owner]+c[2][owner]>.00001f)owners.push_back(owner);
        for(const auto owner:owners) {
            std::vector<ClipPoint> polygon{{btVector3(1,0,0),face.seam[2]},{btVector3(0,1,0),face.seam[0]},{btVector3(0,0,1),face.seam[1]}};
            for(const auto other:owners)if(other!=owner && !polygon.empty()) {
                bool identical=true;for(unsigned i=0;i<3;++i)identical&=std::abs(c[i][owner]-c[i][other])<1e-7f;
                if(identical){if(owner>other)polygon.clear();continue;}
                auto input=std::move(polygon);polygon.clear();
                for(unsigned i=0;i<input.size();++i) {
                    const auto& a=input[(i+input.size()-1)%input.size()];const auto& b=input[i];
                    const float da=value(a.blend,c,owner,other),db=value(b.blend,c,owner,other);
                    const bool insideA=da>=0,insideB=db>=0;
                    if(insideA!=insideB) {
                        const float t=std::clamp(da/(da-db),0.f,1.f);
                        polygon.push_back({a.blend.lerp(b.blend,t),insideA ? b.incomingSeam : true});
                    }
                    if(insideB)polygon.push_back({b.blend,b.incomingSeam || (std::abs(da)<1e-7f && std::abs(db)<1e-7f)});
                }
                // Remove exact-plane duplicates without losing the incoming edge label.
                for(unsigned i=0;polygon.size()>1 && i<polygon.size();) {
                    const unsigned previous=(i+polygon.size()-1)%polygon.size();
                    if((polygon[i].blend-polygon[previous].blend).length2()<1e-12f){polygon.erase(polygon.begin()+i);if(i>=polygon.size())i=0;}
                    else ++i;
                }
            }
            if(polygon.size()<3)continue;
            if(result.points.size()+polygon.size()>20000)return reject("clipped surface vertex limit");
            const auto base=static_cast<std::uint16_t>(result.points.size());
            for(const auto& point:polygon)result.points.push_back({indices,point.blend,owner});
            for(unsigned i=1;i+1<polygon.size();++i) {
                SurfaceTriangle triangle;triangle.sourceFace=f;
                triangle.face.vertices={base,static_cast<std::uint16_t>(base+i),static_cast<std::uint16_t>(base+i+1)};
                triangle.face.seam={i==1 && polygon[i].incomingSeam,polygon[i+1].incomingSeam,i+2==polygon.size() && polygon[0].incomingSeam};
                const auto a=interpolate(result.points[base],positions),b=interpolate(result.points[base+i],positions),d=interpolate(result.points[base+i+1],positions);
                if((b-a).cross(d-a).length2()>1e-16f)result.triangles.push_back(triangle);
                if(result.triangles.size()>40000)return reject("clipped surface triangle limit");
            }
        }
    }
    if(result.triangles.empty())return reject("surface contains no visible polygons");
    auto rims=reconstructSurfaceRims(result,positions);result.boundaries=std::move(rims.cuts);result.modelOpenings=std::move(rims.openings);reason.clear();return result;
}
std::optional<SurfaceBinding> bindSurfacePoint(const btVector3& position,const btVector3& normal,
    const PartWeights& weights,const Pose& pose,int island,CutMask cuts) {
    if(!std::isfinite(position.length2()) || !std::isfinite(normal.length2()))return {};
    std::array<Part,PartCount> order{};for(unsigned i=0;i<PartCount;++i)order[i]=static_cast<Part>(i);
    std::sort(order.begin(),order.end(),[&](Part a,Part b){return weights[a]>weights[b];});
    SurfaceBinding result;unsigned count=0;float total=0;
    for(auto part:order)if(weights[part]>.00001f && goreIsland(part,cuts)==island) {
        if(count==4)break;auto& anchor=result.anchors[count++];anchor.part=part;anchor.weight=weights[part];total+=anchor.weight;
        anchor.position=pose[part].inverse()*position;anchor.normal=pose[part].getBasis().transpose()*normal;
        if(!std::isfinite(anchor.position.length2()) || anchor.position.length2()>9.f)return {};
    }
    if(total<.00001f)return {};for(auto& anchor:result.anchors)anchor.weight/=total;return result;
}
std::optional<std::vector<SurfaceComponent>> compactCutSurface(const CutSurface& surface) {
    std::map<int,unsigned> components;std::vector<SurfaceComponent> result;
    std::vector<std::map<std::uint16_t,std::uint16_t>> maps;
    for(unsigned f=0;f<surface.triangles.size();++f) {
        const auto& face=surface.triangles[f].face;
        for(auto vertex:face.vertices)if(vertex>=surface.points.size())return {};
        const int island=surface.points[face.vertices[0]].island;
        if(island<0 || island>PartCount)return {};
        for(auto vertex:face.vertices)if(surface.points[vertex].island!=island)return {};
        auto found=components.find(island);
        if(found==components.end()) {
            const unsigned index=result.size();components[island]=index;
            result.push_back({island,{},{}});maps.emplace_back();found=components.find(island);
        }
        auto& component=result[found->second];auto& map=maps[found->second];
        SurfaceTriangle triangle;triangle.sourceFace=f;triangle.face.seam=face.seam;
        for(unsigned j=0;j<3;++j) {
            const auto source=face.vertices[j];auto vertex=map.find(source);
            if(vertex==map.end()) {
                if(component.sourceVertices.size()>=65535)return {};
                const auto index=static_cast<std::uint16_t>(component.sourceVertices.size());
                component.sourceVertices.push_back(source);vertex=map.emplace(source,index).first;
            }
            triangle.face.vertices[j]=vertex->second;
        }
        component.triangles.push_back(triangle);
    }
    return result;
}
bool validSurfaceDeformation(const std::vector<btVector3>& reference,
    const std::vector<btVector3>& deformed,const std::vector<SurfaceFace>& faces,
    std::string& reason) {
    if(reference.size()!=deformed.size()){reason="surface vertex count changed";return false;}
    for(const auto& point:deformed)if(!std::isfinite(point.length2())){reason="nonfinite skin vertex";return false;}
    for(unsigned f=0;f<faces.size();++f)for(unsigned j=0;j<3;++j) {
        const auto a=faces[f].vertices[j],b=faces[f].vertices[(j+1)%3];
        if(a>=reference.size() || b>=reference.size()){reason="surface edge index";return false;}
        const float before=(reference[a]-reference[b]).length(),after=(deformed[a]-deformed[b]).length();
        // Joint skin may stretch; an edge growing by several body widths is
        // corrupt geometry. Absolute tolerance covers tiny seam polygons.
        if(!std::isfinite(before) || after>before*4.f+.10f) {
            reason="skin edge "+std::to_string(f)+":"+std::to_string(j)+" stretched from "+std::to_string(before)+" to "+std::to_string(after)+" m";return false;
        }
    }
    reason.clear();return true;
}
btVector3 surfacePosition(const SurfaceBinding& binding,const Pose& pose) {
    btVector3 result(0,0,0);for(const auto& anchor:binding.anchors)if(anchor.weight>0)result+=(pose[anchor.part]*anchor.position)*anchor.weight;return result;
}
btVector3 surfaceNormal(const SurfaceBinding& binding,const Pose& pose) {
    btVector3 result(0,0,0);for(const auto& anchor:binding.anchors)if(anchor.weight>0)result+=(pose[anchor.part].getBasis()*anchor.normal)*anchor.weight;
    return result.length2()>.000001f ? result.normalized() : btVector3(0,0,1);
}
PartWeights surfaceWeights(const SurfaceBinding& binding) {PartWeights result{};for(const auto& anchor:binding.anchors)result[anchor.part]+=anchor.weight;return result;}
std::optional<SurfaceBinding> interpolateSurfaceBinding(
    const std::array<SurfaceBinding,3>& source,const btVector3& blend,
    const Pose& pose,int island,CutMask cuts) {
    std::array<SurfaceAnchor,PartCount> merged{};
    for(unsigned p=0;p<PartCount;++p){merged[p].part=static_cast<Part>(p);merged[p].normal.setZero();}
    btVector3 displayed(0,0,0);float blendTotal=0;
    for(unsigned i=0;i<3;++i) {
        if(!std::isfinite(blend[i]) || blend[i]<0)return {};
        for(const auto& a:source[i].anchors)if(a.part>=PartCount || !std::isfinite(a.weight) || a.weight<0 ||
            !std::isfinite(a.position.length2()) || !std::isfinite(a.normal.length2()))return {};
        blendTotal+=blend[i];displayed+=surfacePosition(source[i],pose)*blend[i];
        for(const auto& anchor:source[i].anchors)if(anchor.weight>0) {
            if(anchor.part>=PartCount || !std::isfinite(anchor.weight))return {};
            if(goreIsland(anchor.part,cuts)!=island)continue;
            const float w=anchor.weight*blend[i];auto& out=merged[anchor.part];
            out.position+=anchor.position*w;out.normal+=anchor.normal*w;out.weight+=w;
        }
    }
    if(std::abs(blendTotal-1.f)>.0001f || !std::isfinite(displayed.length2()))return {};
    std::array<unsigned,PartCount> order{};for(unsigned p=0;p<PartCount;++p)order[p]=p;
    std::sort(order.begin(),order.end(),[&](unsigned a,unsigned b){return merged[a].weight>merged[b].weight;});
    SurfaceBinding result;float total=0;unsigned count=0;
    for(auto part:order)if(merged[part].weight>.000001f && count<result.anchors.size()) {
        auto& out=result.anchors[count++];out=merged[part];
        out.position/=out.weight;out.normal/=out.weight;total+=out.weight;
    }
    if(total<.000001f)return {};
    for(auto& anchor:result.anchors)anchor.weight/=total;
    const auto correction=displayed-surfacePosition(result,pose);
    for(auto& anchor:result.anchors)if(anchor.weight>0) {
        anchor.position+=pose[anchor.part].getBasis().transpose()*correction;
        if(!std::isfinite(anchor.position.length2()) || anchor.position.length2()>9.f)return {};
    }
    return result;
}
unsigned handNeckToHead(std::vector<SurfaceBinding>& vertices,std::vector<btVector3>& positions,
    std::vector<PartWeights>& weights,const Pose& pose) {
    if(vertices.size()!=positions.size() || vertices.size()!=weights.size())return 0;
    for(const auto& w:weights)if(w[Head]>.01f)return 0;
    const auto joint=pose[Head].getOrigin();auto up=joint-pose[Chest].getOrigin();
    if(!(up.length2()>.0004f))return 0;
    up.normalize();unsigned changed=0;
    for(std::size_t i=0;i<vertices.size();++i) {
        if(weights[i][Chest]<.5f)continue;
        const auto from=positions[i]-joint;const float along=from.dot(up);
        if(along<=-.035f || (from-up*along).length2()>.13f*.13f)continue;
        const float share=std::clamp((along+.01f)/.05f+.5f,0.f,1.f);if(share<=0.f)continue;
        const auto normal=surfaceNormal(vertices[i],pose);
        const auto anchor=[&](Part part,float weight){return SurfaceAnchor{part,weight,pose[part].inverse()*positions[i],pose[part].getBasis().transpose()*normal};};
        vertices[i]=SurfaceBinding{};weights[i]=PartWeights{};
        vertices[i].anchors[0]=anchor(Head,share);weights[i][Head]=share;
        if(share<1.f){vertices[i].anchors[1]=anchor(Chest,1.f-share);weights[i][Chest]=1.f-share;}
        ++changed;
    }
    return changed;
}
}
