// Optional offline A/B preview. Writes a 1280x640 RGB24 video to stdout at
// 24 fps. Build with the native 'blood_preview' target and pipe to ffmpeg.
// Both sides sample the actual packed texture streams and 5x5 UV animation.
// Neutral procedural concrete and a virtual camera stand in for the games.
// --bleed compares the v0.66 and v0.67 clocks on the same material.
// Both sides simulate a stationary body with 3 hits over a common pool.
// --ground compares the III stock overlay and growing floor deposits.
// Both panels share the same virtual stock quad and 3 stationary wounds.
#include "BloodFlow.h"
#include "PrivateBlood.h"
#include "BallisticWounds.h"
#include <cstring>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>
using namespace ragdoll;
namespace {
constexpr int n=640;
using RGB=std::array<unsigned char,3>;
using Texel=std::array<unsigned char,4>;
unsigned char byte(float x){return static_cast<unsigned char>(std::clamp(x+.5f,0.f,255.f));}
float clamp(float x){return std::clamp(x,0.f,1.f);}
float hash(int i,int j) {
    unsigned k=i*0x96273f11u+j*0x32a71137u;
    k^=k>>16;k*=0x7feb352du;k^=k>>15;k*=0x846ca68bu;k^=k>>16;
    return (k&65535)/65535.f;
}
float noise(float x,float y) {
    int i=int(std::floor(x)),j=int(std::floor(y));
    float a=x-i,b=y-j;a=a*a*(3-2*a);b=b*b*(3-2*b);
    return (hash(i,j)*(1-a)+hash(i+1,j)*a)*(1-b)+(hash(i,j+1)*(1-a)+hash(i+1,j+1)*a)*b;
}
struct SurfacePixel {RGB color;float x,h;bool wall;};
SurfacePixel cast(int i,int j,bool floorView) {
    const float pitch=.54f,s=std::sin(pitch),c=std::cos(pitch);
    const float a=(i+.5f-320)/809.f,b=(319.5f-j)/809.f;
    const float yw=2.58f/(c+b*s),yf=1.68f/(s-b*c);
    bool wall=yw<=yf;
    float x=a*std::min(yw,yf),h=wall?1.68f+yw*(b*c-s):yf*(c+b*s)-2.58f;
    if(floorView) {
        // Downward camera covering the same floor on both sides.
        const float z=1.22f/(.90f-b*.43589f);
        x=a*z;
        h=z*(.43589f+b*.9f)-1.295f;
        wall=false;
    }
    float u=x*250,v=h*250;
    float rough=hash(i,j),grit=noise(u*1.2f,v*1.2f),g=noise(u*.35f,v*.35f);
    float l=noise(u*.05f,v*.05f),broad=noise(u*.013f,v*.013f);
    float base=(wall?146:102)+25*(broad-.5f)+19*(l-.5f)+20*(g-.5f)+31*(grit-.5f)+21*(rough-.5f);
    base-=44*clamp((.12f-grit)*11);
    base+=28*clamp((rough-.959f)*27);
    const float joint=std::abs(std::remainder((x+.52f+.0009f*g),1.24f));
    if(joint<.006f)base-=44*clamp((.006f-joint)*400);
    else if(joint<.009f)base+=9;
    if(!wall && std::abs(h+1.18f)<.005f)base-=41;
    if(wall && h<.055f)base*=.76f;
    if(wall && h<.058f && h>.051f)base-=22;
    float shade=.99f-.21f*clamp((x+.62f+h*.28f)*2.f);
    shade*=1-.50f*std::exp(-std::abs(h)*17);
    shade*=1-.15f*std::abs(a)*1.6f;
    base*=shade;
    return {{byte(base*(wall?1.09f:1.02f)),byte(base*(wall?1.052f:1.01f)),byte(base*(wall?.98f:1.02f))},x,h,wall};
}
// Render the actual drip schedule at 60 simulation steps/s. The two
// versions use identical shot times, material, pool location and lighting.
std::vector<unsigned> deposits(bool reduced,std::vector<unsigned>* sources=nullptr) {
    std::array<BulletBleedClock,3> wounds{};
    constexpr unsigned hits[3]={270,640,880};
    for(unsigned i=0;i<wounds.size();++i) {
        const unsigned seed=((i+1)*0x9e3779b9u)^0x173u;
        wounds[i]={hits[i],hits[i],reduced ? (seed>>24)*(.30f/255.f) : 0.f};
    }
    std::vector<unsigned> drops;
    BleedLimiter body;
    for(unsigned step=0;step<=1200;++step) {
        const unsigned t=step*1000u/60u;
        for(auto& w:wounds)if(t>=w.born && (reduced ? w.drip(t,18,50,body) : w.advance(t,18)))
        {
            drops.push_back(t);
            if(sources)sources->push_back(unsigned(&w-wounds.data()));
        }
    }
    return drops;
}
struct Fragment {unsigned pixel;float x,y;};
struct Decal {
    BloodDecal kind;
    unsigned start,seed;
    std::vector<Texel> texture;
    std::vector<Fragment> hits;
    float width,volume,height;
    bool fronts=false;
    std::vector<unsigned> sources;
    bool liquid;
    std::vector<unsigned> drops;
    Decal(const std::vector<SurfacePixel>& plane,bool modern,bool wall,BloodDecal d,
          float cx,float cy,float angle,float amount,unsigned serial,unsigned birth):
          kind(d),start(birth),seed(serial),texture(256*256),volume(amount),liquid(modern) {
        if(!decodeBloodDecal(d,texture[0].data(),1024,modern))std::abort();
        const auto ext=bloodDecalExtent(d,amount,serial);width=ext.first;height=ext.second;
        const float c=std::cos(angle),s=std::sin(angle);
        for(unsigned i=0;i<plane.size();++i) {
            const auto& p=plane[i];if(wall!=p.wall)continue;
            float dx=p.x-cx,dy=p.h-cy;
            float x=2+2*(dx*c+dy*s)/width,y=2+2*(dy*c-dx*s)/ext.second;
            if(x>=0 && x<4 && y>=0 && y<4)hits.push_back({i,x,y});
        }
    }
    void draw(unsigned time,std::vector<RGB>& out) const {
        if(time<start)return;
        const unsigned age=time-start;
        BloodFeed feed{volume,volume};unsigned touched=0;
        WetFront edge;
        if(!drops.empty()) {
            constexpr float px[3]={0,.205f,.175f},py[3]={0,.065f,.12f};
            for(unsigned i=1;i<drops.size() && drops[i]<=time;++i) {
                const unsigned t=drops[i]-start;
                if(fronts)edge.deposit(feed,px[sources[i]],py[sources[i]],1,volume,t,touched,seed);
                else feed.add(volume,t-touched);
                touched=t;
            }
        } else if(bloodDecalIsPool(kind)) {
            for(unsigned t=180;t<=age && t<=11700;t+=180){feed.add(.16f,t-touched);touched=t;}
        }
        auto f=bloodFilm(kind,feed,width,kind==BloodDecal::WallRun?0:1,seed,false,age,age-touched,1,75,liquid);
        drawFilm(f,nullptr,out);
        if(edge.active()) {
            auto wing=bloodFilm(kind,edge.feed,width,1,seed^0xd1b54a35u,true,age-edge.born,age-edge.touched,
                                std::min(1.f,(age-edge.born)/520.f),75,true);
            drawFilm(wing,&edge,out);
        }
    }
    void drawFilm(const BloodFilm& f,const WetFront* edge,std::vector<RGB>& out) const {
        std::array<BloodUV,25> uv;
        for(unsigned i=0;i<25;i++)uv[i]=edge ? edge->vertex(f,i,width,height) : f.vertex(i);
        float color[4]{};
        for(int k=0;k<4;++k)color[k]=((f.argb>>((k==3?3:2-k)*8))&255)/255.f;
        for(auto h:hits) {
            int i=int(h.x),j=int(h.y),idx=i+5*j;
            const auto p=uv[idx],q=uv[idx+1],r=uv[idx+5];
            const float x=h.x-i,y=h.y-j;
            float u=256*(p.u+x*(q.u-p.u)+y*(r.u-p.u))-.5f;
            float v=256*(p.v+x*(q.v-p.v)+y*(r.v-p.v))-.5f;
            if(x+y>1) {
                const auto top=uv[idx+6];
                v+=256*(x+y-1)*(top.v+p.v-q.v-r.v);
                u+=256*(x+y-1)*(top.u+p.u-q.u-r.u);
            }
            if(u<0 || u>=255 || v<0 || v>=255)continue;
            const int a=int(u),b=int(v);
            const auto* pix=&texture[256*b+a];
            u-=a;v-=b;
            const auto sample=[&](int k) {
                return (pix[0][k]*(1-u)+pix[1][k]*u)*(1-v)+(pix[256][k]*(1-u)+pix[257][k]*u)*v;
            };
            const float alpha=sample(3)*color[3]/255.f;
            if(alpha<.002f)continue;
            auto& rgb=out[h.pixel];
            for(int k=0;k<3;++k)rgb[k]=byte(rgb[k]*(1-alpha)+sample(k)*color[k]*alpha);
        }
    }
};
// Apply the real III pool frames over an illustrative fixed 0.9 m quad.
// Stock placement, age, and lighting are controlled by the game in use.
struct Contact {
    struct Sample {unsigned pixel; Texel rgba;};
    std::vector<Sample> samples;
    void prepare(const std::vector<SurfacePixel>& plane,bool updated) {
        std::array<Texel,64*64> pixels{};
        fillStockBlood(StockBlood::Pool,pixels[0].data(),256,true,updated);
        if(!updated)for(auto& p:pixels)p[3]=(p[3]*2u+1u)/3u;
        for(unsigned i=0;i<plane.size();++i) {
            const auto& p=plane[i];
            const float u=.5f-(p.h+.705f)/.9f, v=.5f+(p.x-.045f)/.9f;
            if(u<0 || u>=1 || v<0 || v>=1)continue;
            const float a=std::clamp(u*64-.5f,0.f,62.999f),b=std::clamp(v*64-.5f,0.f,62.999f);
            const int x=int(a),y=int(b),j=y*64+x;
            const float fx=a-x,fy=b-y;
            Texel c;
            for(unsigned k=0;k<4;++k)c[k]=byte((1-fy)*(pixels[j][k]*(1-fx)+pixels[j+1][k]*fx)+
                                              fy*(pixels[j+64][k]*(1-fx)+pixels[j+65][k]*fx));
            if(c[3])samples.push_back({i,c});
        }
    }
    void draw(unsigned time,std::vector<RGB>& out) const {
        const float fade=clamp((time-1300.f)/1700.f);
        if(!fade)return;
        for(const auto& s:samples) {
            auto& rgb=out[s.pixel];const float a=s.rgba[3]*fade/255.f;
            for(unsigned k=0;k<3;++k)rgb[k]=byte(rgb[k]*(1-a)+s.rgba[k]*a);
        }
    }
};
}
int main(int argc,char** argv) {
    const bool compare=argc>1 && std::strcmp(argv[1],"--bleed")==0;
    const bool floorView=argc>1 && std::strcmp(argv[1],"--ground")==0;
    std::array<Contact,2> contacts;
    const int first=(compare || floorView)?2:1;
    std::vector<SurfacePixel> plane;
    std::vector<RGB> ground;
    for(int j=0;j<n;++j)for(int i=0;i<n;++i) {
        plane.push_back(cast(i,j,floorView));ground.push_back(plane.back().color);
    }
    std::array<std::vector<Decal>,2> sets;
    for(int k=0;k<2;++k) {
        auto& scene=sets[k];
        if(floorView) {
            contacts[k].prepare(plane,k!=0);
            scene.emplace_back(plane,true,false,BloodDecal::SpatterWide,.24f,-.31f,.72f,1.0f,0x9a3f68cbu,270);
            scene.emplace_back(plane,true,false,BloodDecal::Mist,-.25f,-.78f,2.45f,.8f,0x835ab12fu,640);
            scene.emplace_back(plane,true,false,BloodDecal::Drops,-.24f,-.99f,.32f,.16f,0x65761f2du,880);
            scene.emplace_back(plane,true,false,BloodDecal::PoolFan,-.1f,-.80f,.14f,.16f,0x36ac65b2u,0);
            auto& pool=scene.back();
            pool.drops=deposits(true,&pool.sources);
            if(pool.drops.empty() || pool.sources.front()!=0)return 1;
            pool.start=pool.drops.front();
            pool.fronts=k!=0;
            if(pool.fronts)gradeWetPool(pool.texture[0].data(),1024);
            continue;
        }
        const bool modern=compare || k;
        scene.emplace_back(plane,modern,false,BloodDecal::PoolFlowing,-.08f,-.73f,.08f,.16f,0x36ac65b2u,700);
        scene.emplace_back(plane,modern,true,BloodDecal::WallRun,-.16f,.60f,0,1.8f,0xc3a42123u,270);
        scene.emplace_back(plane,modern,true,BloodDecal::SpatterWide,.22f,.72f,.37f,1.38f,0x64d8352eu,640);
        scene.emplace_back(plane,modern,true,BloodDecal::Mist,.28f,.56f,-.35f,1.25f,0x63374f11u,670);
        scene.emplace_back(plane,modern,false,BloodDecal::Spatter,.23f,-.30f,.66f,1.12f,0x249afdc0u,420);
        scene.emplace_back(plane,modern,false,BloodDecal::Drops,-.62f,-.93f,-.65f,.16f,0xa5d9af26u,880);
        scene.emplace_back(plane,modern,false,BloodDecal::Drops,.51f,-.95f,-.4f,.16f,0x6d59ad78u,1250);
        if(compare) {
            auto& pool=scene.front();
            pool.drops=deposits(k!=0);
            if(pool.drops.empty())return 1;
            pool.start=pool.drops.front();
            std::fprintf(stderr,"v0.6%d",6+k);
            for(auto t:pool.drops)std::fprintf(stderr," %u",t);
            std::fprintf(stderr,"\n");
        }
    }
    std::vector<RGB> image(2*n*n);
    for(int frame=0;frame<(argc>first?1:((compare || floorView)?480:240));++frame) {
        const unsigned time=argc>first?unsigned(std::atoi(argv[first])):frame*1000/24;
        for(int k=0;k<2;++k) {
            auto side=ground;
            if(floorView)contacts[k].draw(time,side);
            for(auto& mark:sets[k])mark.draw(time,side);
            for(int j=0;j<n;++j)std::copy_n(&side[j*n],n,&image[2*j*n+k*n]);
        }
        std::fwrite(image.data(),sizeof(RGB),image.size(),stdout);
    }
}
