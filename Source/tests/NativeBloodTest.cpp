#include "PrivateBlood.h"
#include <iostream>
#include <limits>
#include <cmath>
#include <vector>
#include <string>
#include <algorithm>
using namespace ragdoll;
namespace {bool ok=true;void check(bool x,const char* m){if(!x){ok=false;std::cerr<<"FAIL: "<<m<<'\n';}}}
int main() {
    check(stockBloodName(StockBlood::Pool,"bloodpool_64") && stockBloodName(StockBlood::Pool,"BloodPool") &&
          stockBloodName(StockBlood::Drop,"BLOODSPLAT2") && stockBloodName(StockBlood::Spray,"blood"),
          "Known stock blood textures are recognized");
    check(!stockBloodName(StockBlood::Pool,"bloodpool_64_extra") && !stockBloodName(StockBlood::Drop,"bloodpool") &&
          !stockBloodName(StockBlood::Spray,nullptr),"Reject unrelated textures and lookalikes");
    {
        constexpr unsigned n=stockBloodSize,pitch=n*4+12;
        std::array<unsigned char,pitch*n> full{},layer{};
        for(bool liquid:{true,false})for(StockBlood slot:{StockBlood::Pool,StockBlood::Spray,StockBlood::Drop}) {
            full.fill(211);layer.fill(211);
            check(fillStockBlood(slot,full.data(),pitch,liquid,false) && fillStockBlood(slot,layer.data(),pitch,liquid,true),
                  "Both materials produce the three private frames");
            unsigned alpha=0,overlay=0;
            for(unsigned y=0;y<n;++y) {
                for(unsigned x=0;x<n;++x) {
                    unsigned pos=y*pitch+x*4+3;
                    alpha+=full[pos];overlay+=layer[pos];
                }
                for(unsigned x=n*4;x<pitch;++x)check(full[y*pitch+x]==211 && layer[y*pitch+x]==211,"Respect row padding");
            }
            if(slot==StockBlood::Pool && liquid) {
                check(overlay<alpha/6,"Stock contact cannot dominate the projected pool");
                for(unsigned y=0;y<n;++y)for(unsigned x=0;x<n;++x)
                    if(x<n/4 || y<n/4 || x>=3*n/4 || y>=3*n/4)
                        check(layer[y*pitch+x*4+3]==0,"No repeated stock silhouette outside the contact centre");
            }
            check(alpha>0 && overlay>0 && (slot==StockBlood::Pool ? overlay<alpha : layer==full),
                  "Overlapping pools get a lighter layer, both spray frames keep their strength");
        }
        check(!fillStockBlood(StockBlood::Pool,full.data(),n*4-1,true,false),"Reject an undersized pitch");
    }
    {
        PrivateBloodBindings b;
        int keys[7]{};
        for(unsigned i=0;i<3;++i)b.entries[i]={keys+i,keys+i+3};
        unsigned calls=0;
        void* bound=nullptr;
        auto apply=[&](unsigned,void* key){++calls;bound=key;return key==keys+4 ? 0 : 1;};
        b.bind(6,keys,apply);check(bound==keys,"Other states pass through even on a pointer match");
        b.bind(1,nullptr,apply);check(!bound,"Clearing textures stays a real unbind");
        b.bind(1,keys+6,apply);check(bound==keys+6,"Non-blood textures pass through");
        b.bind(1,keys,apply);check(bound==keys+3 && b.entries[0].used && b.owns(bound) && !b.owns(keys),"Pool binding");
        b.bind(1,keys+2,apply);check(bound==keys+5 && b.entries[2].used,"Droplet binding");
        check(b.bind(1,keys+1,apply) && bound==keys+1 && b.entries[1].failed && !b.entries[1].used && calls==7,
              "A rejected replacement restores the requested stock raster");
        b.bind(1,keys+1,apply);check(calls==8 && bound==keys+1,"Rejected replacement stays disabled");
        b={};b.bind(1,keys,apply);check(!b.owns(keys+3) && bound==keys,"Reset forgets both pointer sets");
    }
    for(auto frame:{BloodArt::Pool,BloodArt::Smear,BloodArt::Splatter,BloodArt::Droplet})for(unsigned size:{16u,32u,64u,128u,256u}) {
        unsigned transparent=0,opaque=0,partial=0;float red=0,green=0;unsigned samples=0;
        for(unsigned y=0;y<size;++y)for(unsigned x=0;x<size;++x) {
            const auto c=bloodArtPixel(frame,x,y,size,size);transparent+=c[3]==0;opaque+=c[3]>128;partial+=c[3]>0 && c[3]<255;
            if(c[3]>128){red+=c[0];green+=c[1];++samples;}
        }
        check(transparent>size*size/4 && opaque>size*size/200,"Art has true transparent padding and visible blood, not a rectangular red decal");
        check(partial>0,"Downsampled blood keeps antialiased organic edges");
        check(samples && red>green*2 && red/samples<170,"Authored pools and droplets use restrained dark red material");
        for(auto xy:{std::array<unsigned,2>{0,0},{size-1,0},{0,size-1},{size-1,size-1}})check(bloodArtPixel(frame,xy[0],xy[1],size,size)[3]==0,"Atlas frame corners remain transparent at native raster resolutions");
    }
    check(bloodArtPixel(static_cast<BloodArt>(99),0,0,64,64)[3]==0 && bloodArtPixel(BloodArt::Pool,65,0,64,64)[3]==0,"Invalid atlas samples are bounded");
    for(bool iii:{false,true})for(unsigned type=0;type<80;++type) {
        const unsigned first=iii ? 4u : 6u;
        const bool blood=type>=first && type<=first+2;
        const auto style=nativeBloodStyle(iii,type,.5f,51,true);
        check(style.has_value()==blood,"Only native blood/blood-small/spurt types are styled; rain, smoke, sparks and on-screen filters are excluded");
        if(style){check(style->size<=.04f && style->size>=.004f,"Native blood cannot expand into giant red particles");check(style->color[0]==255 && style->color[1]==255,"Authored sprite colors are preserved by a neutral particle tint");}
    }
    const auto tiny=nativeBloodStyle(false,7,.005f,51,false);check(tiny && std::abs(tiny->size-.005f)<1e-6f && tiny->color[0]>tiny->color[1]*5,"Existing fine mod drips stay small and dark when texture replacement is disabled");
    check(!nativeBloodStyle(false,7,std::numeric_limits<float>::quiet_NaN(),0,true),"Invalid native particle sizes cannot enter the filter");
    // v0.63: the world decal set.
    {
        std::vector<unsigned char> rgba(BloodDecalSize*1040);
        unsigned distinct=0;std::vector<unsigned> coverage;
        for(unsigned k=0;k<BloodDecalCount;++k) {
            const auto decal=static_cast<BloodDecal>(k);
            const bool decoded=decodeBloodDecal(decal,rgba.data(),1040);
            check(decoded,"Every world decal decodes to exactly 256x256 pixels");if(!decoded)continue;
            unsigned visible=0,edge=0;float red=0,green=0;int minX=999,maxX=-1,minY=999,maxY=-1;
            for(unsigned y=0;y<BloodDecalSize;++y)for(unsigned x=0;x<BloodDecalSize;++x) {
                const auto* c=&rgba[y*1040+x*4];
                if(c[3]>96){++visible;red+=c[0];green+=c[1];minX=std::min<int>(minX,x);maxX=std::max<int>(maxX,x);minY=std::min<int>(minY,y);maxY=std::max<int>(maxY,y);}
                if((x==0 || y==0 || x==BloodDecalSize-1 || y==BloodDecalSize-1) && c[3])++edge;
                if(!c[3])check(c[0]>c[1]*3,"Transparent texels carry blood colour, so filtering never fringes black");
            }
            check(!edge,"World decals are transparent at their borders (no clamped smear at the edge)");
            check(visible>200 && visible<BloodDecalSize*BloodDecalSize*.75f,"World decals show blood with real transparent space around it");
            check(visible && red>green*3 && red/visible<120,"World decals stay dark red, not bright");
            coverage.push_back(visible);
            if(decal==BloodDecal::Spatter || decal==BloodDecal::SpatterWide || decal==BloodDecal::Splash || decal==BloodDecal::Mist)
                check(maxX-128>128-minX,"Spray decals reach farther along +x, the way the blood flew");
            if(decal==BloodDecal::WallRun) {
                // Runs: columns that stay wet down 80 rows. They must be near
                // row 0 (the lower edge of a wall mark), none near row 255.
                const auto runs=[&](unsigned from){unsigned n=0;for(unsigned x=0;x<BloodDecalSize;++x){unsigned wet=0;for(unsigned y=from;y<from+80;++y)wet+=rgba[y*1040+x*4+3]>96;n+=wet>=64;}return n;};
                check(runs(20)>=2 && runs(156)==0,"The wall run's runs hang toward row 0, the lower edge of a wall mark");
            }
        }
        for(unsigned a=0;a<coverage.size();++a)for(unsigned b=a+1;b<coverage.size();++b)distinct+=coverage[a]!=coverage[b];
        check(coverage.size()==BloodDecalCount && distinct==coverage.size()*(coverage.size()-1)/2,"Every decal has distinct coverage");
        check(!decodeBloodDecal(BloodDecal::Count,rgba.data(),1040) && !decodeBloodDecal(BloodDecal::PoolRound,rgba.data(),1020),"Invalid decal or short rows are refused");
        check(std::string(bloodDecalName(BloodDecal::WallRun))=="wall run" && std::string(bloodDecalName(BloodDecal::Count))=="none","Decal names for the log");
    }
    std::cout<<"Native blood artwork, transparency, resampling and particle policy "<<(ok ? "passed" : "FAILED")<<'\n';return ok ? 0 : 1;
}
