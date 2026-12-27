#include "CorpseHits.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <tuple>

namespace ragdoll {
std::vector<WoundBoundary> woundBoundaries(const std::vector<btVector3>& positions,
    const std::vector<int>& islands,const std::vector<std::array<std::uint16_t,3>>& triangles) {
    std::vector<WoundBoundary> result;
    if (positions.size()!=islands.size() || positions.size()>20000 || triangles.size()>40000) return result;
    using Key=std::tuple<int,int,int,int>;
    std::map<Key,std::uint16_t> welded;
    std::vector<std::uint16_t> canonical(positions.size());
    btVector3 low(BT_LARGE_FLOAT,BT_LARGE_FLOAT,BT_LARGE_FLOAT),high=-low;
    for(const auto& point:positions) {
        if(!std::isfinite(point.length2()) || point.length2()>1e8f)return result;
        low.setMin(point);high.setMax(point);
    }
    const float quantization=10000.f/std::max(.00001f,(high-low).length());
    for (std::size_t i=0;i<positions.size();++i) {
        const auto p=positions[i];
        if (!std::isfinite(p.length2()) || p.length2()>1e8f) return result;
        const auto relative=(p-low)*quantization;
        const Key key{islands[i],static_cast<int>(std::round(relative.x())),
            static_cast<int>(std::round(relative.y())),static_cast<int>(std::round(relative.z()))};
        canonical[i]=welded.emplace(key,static_cast<std::uint16_t>(i)).first->second;
    }
    struct Edge {unsigned total=0,kept=0;};
    std::map<std::pair<std::uint16_t,std::uint16_t>,Edge> edges;
    for (const auto& face:triangles) {
        if (face[0]>=positions.size() || face[1]>=positions.size() || face[2]>=positions.size()) continue;
        const bool keep=keepGoreTriangle(face,islands);
        for (unsigned i=0;i<3;++i) {
            auto a=canonical[face[i]],b=canonical[face[(i+1)%3]];
            if(a==b || islands[a]<0 || islands[a]!=islands[b])continue;
            if(a>b)std::swap(a,b);
            auto& edge=edges[{a,b}];++edge.total;edge.kept+=keep;
        }
    }
    std::map<std::uint16_t,std::vector<std::uint16_t>> neighbors;
    for(const auto& [pair,edge]:edges) if(edge.kept==1 && edge.total==2) {
        neighbors[pair.first].push_back(pair.second);neighbors[pair.second].push_back(pair.first);
    }
    std::set<std::uint16_t> visited;
    for(const auto& [start,adjacent]:neighbors) {
        if(visited.count(start))continue;
        std::vector<std::uint16_t> component{start};visited.insert(start);bool valid=true;
        for(std::size_t i=0;i<component.size();++i) {
            const auto& next=neighbors[component[i]];valid&=next.size()==2;
            for(const auto vertex:next)if(visited.insert(vertex).second)component.push_back(vertex);
        }
        if(!valid || component.size()<3 || component.size()>96)continue;
        WoundBoundary boundary;boundary.island=islands[start];
        auto current=start,previous=start;
        do {
            boundary.vertices.push_back(current);
            const auto& next=neighbors[current];
            const auto chosen=next[0]==previous ? next[1] : next[0];
            previous=current;current=chosen;
        }while(current!=start && boundary.vertices.size()<=component.size());
        if(current==start && boundary.vertices.size()==component.size())result.push_back(std::move(boundary));
        if(result.size()>=24)break;
    }
    return result;
}

std::optional<float> rayCapsule(const btVector3& from,const btVector3& to,const btVector3& a,const btVector3& b,float radius) {
    const auto delta=to-from,axis=b-a,origin=from-a;
    if(!std::isfinite(delta.length2()) || delta.length2()<1e-12f || !std::isfinite(radius) || radius<=0) return {};
    const float length=delta.length();const auto direction=delta/length;
    const float axis2=axis.length2();
    const auto closest=a+axis*(axis2>1e-12f ? std::clamp(origin.dot(axis)/axis2,0.f,1.f) : 0.f);
    if((from-closest).length2()<=radius*radius)return 0.f;
    float nearest=length+1.f;
    const auto sphere=[&](const btVector3& center) {
        const auto offset=from-center;const float proj=offset.dot(direction);
        const float discriminant=proj*proj-offset.length2()+radius*radius;
        if(discriminant>=0) {const float distance=-proj-btSqrt(discriminant);if(distance>=0 && distance<=length)nearest=std::min(nearest,distance);}
    };
    sphere(a);sphere(b);
    if(axis2>1e-12f) {
        const float ad=axis.dot(direction),ao=axis.dot(origin),od=origin.dot(direction);
        const float qa=axis2-ad*ad,qb=axis2*od-ao*ad,qc=axis2*origin.length2()-ao*ao-radius*radius*axis2;
        const float discriminant=qb*qb-qa*qc;
        if(qa>1e-10f && discriminant>=0) {
            const float distance=(-qb-btSqrt(discriminant))/qa,along=ao+distance*ad;
            if(distance>=0 && distance<=length && along>=0 && along<=axis2)nearest=std::min(nearest,distance);
        }
    }
    return nearest<=length ? std::optional<float>(nearest/length) : std::nullopt;
}
std::optional<CorpseRayHit> rayCorpse(const Pose& pose,const BodyCalibration& calibration,
    const btVector3& from,const btVector3& to,float maximum,CutMask visibleCuts) {
    if(!(maximum>=0 && maximum<=1))return {};
    std::optional<CorpseRayHit> result;
    const auto test=[&](Part part,const btVector3& a,const btVector3& b,float radius) {
        const auto fraction=rayCapsule(from,to,a,b,radius);
        if(!fraction || *fraction>maximum || (result && *fraction>=result->fraction))return;
        const auto point=from.lerp(to,*fraction),axis=b-a;
        const auto closest=a+axis*(axis.length2()>1e-12f ? std::clamp((point-a).dot(axis)/axis.length2(),0.f,1.f) : 0.f);
        auto normal=point-closest;
        if(normal.length2()<1e-10f)normal=from-to;
        normal.normalize();result=CorpseRayHit{part,*fraction,point,normal};
    };
    for(unsigned i=0;i<PartCount;++i) {
        const auto part=static_cast<Part>(i);if(visibleCuts && !goreIsland(part,visibleCuts))continue;
        const auto body=pose[i]*calibration.bodyToBone[i].inverse();
        const float radius=calibration.radii[i],half=std::max(0.f,calibration.lengths[i]*.5f-radius);
        const auto axis=body.getBasis().getColumn(1)*half;
        test(part,body.getOrigin()-axis,body.getOrigin()+axis,radius);
        if(part==LeftCalf || part==RightCalf) {
            const auto shoe=body*calibration.shoes[part==LeftCalf ? 0 : 1];
            const auto end=shoe.getBasis().getColumn(0)*.0925f;
            test(part,shoe.getOrigin()-end,shoe.getOrigin()+end,.06f);
        }
    }
    return result;
}
}
