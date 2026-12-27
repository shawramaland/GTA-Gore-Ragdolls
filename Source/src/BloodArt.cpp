#include "BloodArt.h"
#include "BloodArtData.inl"
#include "BloodDecalData.inl"
#include "LiquidData.inl"
#include <cstring>
#include <algorithm>
#include <cmath>
namespace ragdoll {
std::array<unsigned char,4> bloodArtPixel(BloodArt frame,unsigned x,unsigned y,unsigned width,unsigned height,bool liquid) {
    const unsigned dim=liquid?64u:BloodArtSize;
    const auto* pixels=liquid?liquidNative:bloodArtRGBA;
    static_assert(sizeof(liquidNative)==4*64*64*4);
    if(static_cast<unsigned>(frame)>3 || !width || !height || x>=width || y>=height || x==0 || y==0 || x+1==width || y+1==height)return {0,0,0,0};
    const float u=std::clamp((x+.5f)*dim/width-.5f,0.f,float(dim-1));
    const float v=std::clamp((y+.5f)*dim/height-.5f,0.f,float(dim-1));
    const unsigned x0=static_cast<unsigned>(u),y0=static_cast<unsigned>(v),x1=std::min(x0+1,dim-1),y1=std::min(y0+1,dim-1);
    const float tx=u-x0,ty=v-y0;
    const unsigned coords[4][2]{{x0,y0},{x1,y0},{x0,y1},{x1,y1}};
    const float weights[4]{(1-tx)*(1-ty),tx*(1-ty),(1-tx)*ty,tx*ty};
    float alpha=0;std::array<float,3> premult{};
    for(unsigned i=0;i<4;++i){const auto at=((static_cast<unsigned>(frame)*dim+coords[i][1])*dim+coords[i][0])*4u;const float a=pixels[at+3]*weights[i];alpha+=a;for(unsigned c=0;c<3;++c)premult[c]+=pixels[at+c]*a;}
    std::array<unsigned char,4> result{0,0,0,static_cast<unsigned char>(std::clamp(alpha,0.f,255.f))};
    if(alpha>.001f)for(unsigned c=0;c<3;++c)result[c]=static_cast<unsigned char>(std::clamp(premult[c]/alpha,0.f,255.f));return result;
}
std::array<unsigned char,4> stockBloodPixel(BloodArt frame,unsigned x,unsigned y,unsigned width,unsigned height,bool liquid,bool growing) {
    if(frame!=BloodArt::Pool || !liquid || !growing)
        return bloodArtPixel(frame,x,y,width,height,liquid);
    if(!width || !height || x>=width || y>=height)return {};
    // The stock quad has one fixed orientation. Keep only a diffuse contact
    // below the body. The projected liquid determines the visible boundary.
    const float u=(x+.5f)/width-.5f,v=(y+.5f)/height-.5f;
    const float core=std::max(0.f,1.f-19.f*(u*u+v*v));
    if(core<=0.f)return {};
    return {54,4,8,static_cast<unsigned char>(84.f*core*core)};
}
const char* bloodDecalName(BloodDecal decal) {
    constexpr const char* names[]{"round pool","lobed pool","flowing pool","spatter","wide spatter","heavy splash","mist","wall run","trail drops","drag smear","fork pool","channel pool","fan pool"};
    static_assert(sizeof(names)/sizeof(names[0])==BloodDecalCount);
    const auto i=static_cast<unsigned>(decal);return i<BloodDecalCount ? names[i] : "none";
}
bool decodeBloodDecal(BloodDecal decal,unsigned char* rgba,unsigned stride,bool liquid) {
    static_assert(std::size(liquidOffsets)==BloodDecalCount+1);
    static_assert(std::size(bloodDecalOffsets)==static_cast<unsigned>(BloodDecal::PoolFork)+1);
    auto f=static_cast<unsigned>(decal);
    if(f>=BloodDecalCount || !rgba || stride<BloodDecalSize*4)return false;
    // The optional classic palette has three pools. Map new styles to flowing.
    if(!liquid && f>=std::size(bloodDecalOffsets)-1)f=static_cast<unsigned>(BloodDecal::PoolFlowing);
    const auto* stream=liquid?liquidStream:bloodDecalStream;
    const auto* palette=liquid?liquidPalette:bloodDecalPalette;
    const auto* offsets=liquid?liquidOffsets:bloodDecalOffsets;
    const auto* at=stream+offsets[f];
    const auto* end=stream+offsets[f+1];
    const auto* fringe=palette+(liquid?54u:bloodDecalFringe)*3;
    unsigned pixel=0;constexpr unsigned total=BloodDecalSize*BloodDecalSize;
    const auto put=[&](const unsigned char* rgb,unsigned char alpha){
        auto* p=rgba+(pixel/BloodDecalSize)*stride+(pixel%BloodDecalSize)*4;std::memcpy(p,rgb,3);p[3]=alpha;++pixel;};
    while(at<end) {
        if(end-at<2)return false;
        const unsigned char alpha=at[0],value=at[1];at+=2;
        if(alpha==0){const unsigned run=value+1u;if(pixel+run>total)return false;for(unsigned i=0;i<run;++i)put(fringe,0);}
        else {if(pixel>=total)return false;put(palette+value*3,alpha);}
    }
    return pixel==total && at==end;
}
void gradeWetPool(unsigned char* rgba,unsigned stride) {
    if(!rgba || stride<BloodDecalSize*4 || stride>BloodDecalSize*4+4096)return;
    for(unsigned y=0;y<BloodDecalSize;++y)for(unsigned x=0;x<BloodDecalSize;++x) {
        auto* c=rgba+y*stride+4*x;
        if(!c[3])continue;
        const unsigned red=c[0];
        const unsigned highlight=red>184 ? red-184 : 0;
        const unsigned depth=red>56 ? 56+(red-56)*39/100 : red;
        c[0]=static_cast<unsigned char>(depth+highlight*3/5);
        c[1]=static_cast<unsigned char>(c[1]*2/5+highlight/2);
        c[2]=static_cast<unsigned char>(c[2]*3/5+highlight/2);
    }
}
std::optional<NativeBloodStyle> nativeBloodStyle(bool iii,unsigned type,float size,std::uint32_t seed,bool authoredSprite) {
    const unsigned first=iii ? 4u : 6u;
    if(type<first || type>first+2 || !std::isfinite(size))return {};
    seed^=seed>>16;seed*=0x7feb352du;const float variation=(seed&65535u)/65535.f;
    const float base=type==first+1 ? .010f : type==first+2 ? .026f : .020f;
    NativeBloodStyle s;s.size=size>0 ? std::clamp(size,.004f,.040f) : base*(.8f+.4f*variation);
    // v0.62: darker (was red 86-111).
    s.color=authoredSprite ? std::array<unsigned char,4>{255,255,255,220} : std::array<unsigned char,4>{static_cast<unsigned char>(60+variation*22),5,10,220};
    return s;
}
}
