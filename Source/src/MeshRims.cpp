#include "CutSurface.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <tuple>

namespace ragdoll {
SurfaceRims reconstructSurfaceRims(const CutSurface& surface,const std::vector<btVector3>& positions) {
    SurfaceRims result;
    if(surface.points.empty() || surface.points.size()>20000 || surface.triangles.size()>40000)return result;
    std::vector<btVector3> points;points.reserve(surface.points.size());
    btVector3 low(BT_LARGE_FLOAT,BT_LARGE_FLOAT,BT_LARGE_FLOAT),high=-low;
    for(const auto& source:surface.points) {
        btVector3 p(0,0,0);
        for(unsigned j=0;j<3;++j){if(source.source[j]>=positions.size())return {};p+=positions[source.source[j]]*source.blend[j];}
        if(!std::isfinite(p.length2()))return {};
        points.push_back(p);low.setMin(p);high.setMax(p);
    }
    // Search neighbouring cells by distance. Rounding to one bucket breaks
    // UV duplicates on bucket boundaries, especially far from world origin.
    const float epsilon=std::clamp((high-low).length()*.0001f,.00002f,.0005f);
    const float epsilon2=epsilon*epsilon;
    using Cell=std::tuple<int,int,int,int>;
    std::map<Cell,std::vector<std::uint16_t>> cells;
    std::vector<std::uint16_t> canonical;canonical.reserve(points.size());
    for(unsigned i=0;i<points.size();++i) {
        const auto relative=(points[i]-low)/epsilon;
        const int x=static_cast<int>(std::floor(relative.x())),y=static_cast<int>(std::floor(relative.y())),z=static_cast<int>(std::floor(relative.z()));
        std::uint16_t best=static_cast<std::uint16_t>(i);float distance=epsilon2;
        const int island=surface.points[i].island;
        for(int dx=-1;dx<=1;++dx)for(int dy=-1;dy<=1;++dy)for(int dz=-1;dz<=1;++dz) {
            const auto found=cells.find({island,x+dx,y+dy,z+dz});if(found==cells.end())continue;
            for(const auto candidate:found->second){const float d=(points[candidate]-points[i]).length2();if(d<=distance){distance=d;best=candidate;}}
        }
        canonical.push_back(best);
        if(best==i)cells[{island,x,y,z}].push_back(best);
    }
    using Pair=std::pair<std::uint16_t,std::uint16_t>;
    struct Edge{unsigned count=0;bool marked=false;};
    std::map<Pair,Edge> edges;
    const auto add=[](auto& target,std::uint16_t a,std::uint16_t b,unsigned count,bool marked) {
        if(a==b)return;if(a>b)std::swap(a,b);auto& edge=target[{a,b}];edge.count+=count;edge.marked|=marked;
    };
    std::set<std::array<std::uint16_t,3>> faces;
    for(const auto& triangle:surface.triangles) {
        const auto& t=triangle.face;
        for(const auto index:t.vertices)if(index>=canonical.size())return {};
        const auto a=canonical[t.vertices[0]],b=canonical[t.vertices[1]],c=canonical[t.vertices[2]];
        if(surface.points[a].island!=surface.points[b].island || surface.points[a].island!=surface.points[c].island)return {};
        if(a==b || b==c || a==c)continue;
        std::array<std::uint16_t,3> face{a,b,c};std::sort(face.begin(),face.end());
        // Double-sided clothing can repeat a face with reversed winding or
        // split UVs. Count its topology once, retaining every seam label.
        const bool first=faces.insert(face).second;
        for(unsigned j=0;j<3;++j)add(edges,canonical[t.vertices[j]],canonical[t.vertices[(j+1)%3]],first ? 1u : 0u,t.seam[j]);
    }
    // Split unmatched long edges where another boundary contributes a vertex.
    // This repairs T-junctions without changing any rendered skin vertex.
    std::set<std::uint16_t> openVertices;unsigned openEdges=0;
    for(const auto& [pair,edge]:edges)if(edge.count==1){++openEdges;openVertices.insert(pair.first);openVertices.insert(pair.second);}
    if(openEdges<=4096 && openVertices.size()<=4096) {
        std::map<Pair,Edge> stitched;
        for(const auto& [pair,edge]:edges) {
            if(edge.count!=1){add(stitched,pair.first,pair.second,edge.count,edge.marked);continue;}
            const auto& a=points[pair.first];const auto delta=points[pair.second]-a;const float length2=delta.length2();
            std::vector<std::pair<float,std::uint16_t>> split{{0,pair.first},{1,pair.second}};
            if(length2>epsilon2*4)for(const auto vertex:openVertices) {
                if(vertex==pair.first || vertex==pair.second || surface.points[vertex].island!=surface.points[pair.first].island)continue;
                const float t=(points[vertex]-a).dot(delta)/length2;
                if(t<=0 || t>=1 || t*t*length2<=epsilon2 || (1-t)*(1-t)*length2<=epsilon2)continue;
                if((a+delta*t-points[vertex]).length2()<=epsilon2)split.push_back({t,vertex});
            }
            std::sort(split.begin(),split.end());
            for(unsigned j=1;j<split.size();++j)add(stitched,split[j-1].second,split[j].second,1,edge.marked);
        }
        edges=std::move(stitched);
    }
    std::map<std::uint16_t,std::vector<std::uint16_t>> neighbors;
    for(const auto& [pair,edge]:edges)if(edge.count==1){neighbors[pair.first].push_back(pair.second);neighbors[pair.second].push_back(pair.first);}
    const auto emit=[&](const std::vector<Pair>& block) {
        if(block.size()<3 || block.size()>96 || result.cuts.size()+result.openings.size()>=96)return;
        std::map<std::uint16_t,std::vector<std::uint16_t>> loop;
        for(const auto& [a,b]:block){loop[a].push_back(b);loop[b].push_back(a);}
        for(const auto& [vertex,next]:loop)if(next.size()!=2)return;
        const auto start=loop.begin()->first;auto current=start,previous=start;bool marked=false;
        WoundBoundary rim;rim.island=surface.points[start].island;
        do {
            rim.vertices.push_back(current);const auto& next=loop[current];const auto chosen=next[0]==previous ? next[1] : next[0];
            marked|=edges[std::minmax(current,chosen)].marked;previous=current;current=chosen;
        }while(current!=start && rim.vertices.size()<=loop.size());
        if(current!=start || rim.vertices.size()!=loop.size())return;
        rim.modelOpening=!marked;
        if(marked)result.cuts.push_back(std::move(rim));else result.openings.push_back(std::move(rim));
    };
    // Separate closed loops at shared crotch/seam vertices. A branch elsewhere
    // must not invalidate a real leg rim. Biconnected blocks preserve loops
    // and discard open bridges; ambiguous complex blocks stay unfilled.
    // Iterative traversal avoids recursion on native meshes in a 32-bit game.
    std::map<std::uint16_t,unsigned> discovered,lowLink;
    std::map<std::uint16_t,std::uint16_t> parent;
    struct Visit{std::uint16_t vertex;unsigned next=0;};
    std::vector<Visit> walk;std::vector<Pair> edgeStack;unsigned clock=0;
    for(const auto& [start,adjacent]:neighbors) {
        if(discovered.count(start))continue;
        discovered[start]=lowLink[start]=++clock;walk.push_back({start});
        while(!walk.empty()) {
            auto& visit=walk.back();const auto vertex=visit.vertex;const auto& next=neighbors[vertex];
            if(visit.next<next.size()) {
                const auto other=next[visit.next++];
                if(!discovered.count(other)) {
                    parent[other]=vertex;edgeStack.push_back({vertex,other});
                    discovered[other]=lowLink[other]=++clock;walk.push_back({other});
                } else if((!parent.count(vertex) || parent[vertex]!=other) && discovered[other]<discovered[vertex]) {
                    lowLink[vertex]=std::min(lowLink[vertex],discovered[other]);edgeStack.push_back({vertex,other});
                }
            } else {
                walk.pop_back();if(!parent.count(vertex))continue;
                const auto above=parent[vertex];lowLink[above]=std::min(lowLink[above],lowLink[vertex]);
                if(lowLink[vertex]>=discovered[above]) {
                    std::vector<Pair> block;
                    while(!edgeStack.empty()) {
                        const auto edge=edgeStack.back();edgeStack.pop_back();block.push_back(edge);
                        if(edge==Pair{above,vertex})break;
                    }
                    emit(block);
                }
            }
        }
    }
    return result;
}
}
