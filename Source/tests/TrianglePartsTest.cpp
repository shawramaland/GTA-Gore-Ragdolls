// The real BloodSink against a stand-in for GTA III's renderer, which spoils the
// colours of any call with more than 10000 indices.
#define CLASSIC_GTA3
#include "FluidBlood.h"
#include "TriangleParts.h"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>
struct Vec3 {float x,y,z;};
struct RwMatrix;
struct BulletImVertex {Vec3 position,normal;std::uint32_t color;float u=0,v=0;};
namespace {
void check(bool ok,const char* what){if(!ok){std::printf("FAILED: %s\n",what);std::exit(1);}}
struct Card {const BulletImVertex* v=nullptr;unsigned count=0;int calls=0,largest=0;bool open=false;std::vector<std::uint32_t> seen;} card;
void* transform(BulletImVertex* v,unsigned n,RwMatrix*,unsigned){check(!card.open && n<=65536u,"one mesh at a time");card.v=v;card.count=n;card.open=true;return v;}
int render(unsigned kind,const std::uint16_t* index,int n) {
    check(card.open && kind==3u && n>0 && n%3==0,"whole triangles");
    check(n<=10000,"GTA III takes this call without spoiling the colours");
    ++card.calls;card.largest=std::max(card.largest,n);
    for(int i=0;i<n;++i){check(index[i]<card.count,"index inside the mesh");card.seen.push_back(card.v[index[i]].color);}
    return 1;
}
int end(){card.open=false;return 1;}
constexpr int bulletImTransform=1,bulletImRender=2,bulletImEnd=3;
template<class F> F* address(int which) {
    return which==1 ? reinterpret_cast<F*>(&transform) : which==2 ? reinterpret_cast<F*>(&render) : reinterpret_cast<F*>(&end);
}
#define __cdecl
#include "../src/game/BloodSink.inl"
}
int main() {
    using namespace ragdoll;
    static_assert(mostIndices==9999 && viceCityIndices%3==0);
    // Every triangle once and in order, whatever the size.
    for(int n:{0,3,9996,9999,10002,19998,30000}) {
        int next=0;inTriangleParts(n,[&](int first,int some){check(first==next && some>0 && some<=9999 && some%3==0,"parts follow each other");next+=some;});
        check(next==n,"nothing left out");
    }
    // A fight: more and more drops on the street, all in one sink.
    int firstTooLarge=0;
    for(unsigned drops:{1u,40u,100u,150u,400u,3200u}) {
        BloodSink sink;std::vector<std::uint32_t> wanted;card=Card{};
        for(unsigned k=0;k<drops;++k) {
            const auto first=sink.open(Fleck::vertices);
            for(unsigned i=0;i<Fleck::vertices;++i)sink.vertices.push_back({{0,0,0},{0,0,1},k*64u+i});
            for(unsigned i=0;i<Fleck::indices;++i){const auto q=i%Fleck::vertices;sink.indices.push_back(static_cast<std::uint16_t>(first+q));wanted.push_back(k*64u+q);}
        }
        for(std::size_t i=0;i<sink.parts.size();++i) {
            const auto stop=i+1<sink.parts.size() ? sink.parts[i+1].index : static_cast<unsigned>(sink.indices.size());
            if(stop-sink.parts[i].index>10000u && !firstTooLarge)firstTooLarge=static_cast<int>(drops);
        }
        sink.send(24u);
        check(card.seen==wanted,"the same blood in the same order");
    }
    check(firstTooLarge==150,"v0.81 broke with a hundred and some marks, not with the first ones");
    std::puts("OK: blood calls fit GTA III's renderer, nothing lost, order kept");
}
