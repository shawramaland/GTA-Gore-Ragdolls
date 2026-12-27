#include "RwGeometry.h"
#include <cstring>
#include <iostream>
#include <vector>

#define __cdecl

using namespace ragdoll;
namespace {
struct TestTexture { int references = 1; };
struct TestColor { unsigned char r,g,b,a; };
struct GoreMaterial {
    void* texture = nullptr;
    TestColor color{255,255,255,255};
    struct Surface { float ambient=1.f,specular=1.f,diffuse=1.f; } surfaceProps;
    int references = 1;
};
struct GoreGeometryData {
    unsigned flags = 0;
    int uvCount = 0, materialCount = 0;
    GoreMaterial** materials = nullptr;
};
constexpr unsigned goreMatCreate = 1, goreMatDestroy = 2, woundMaterialTexture = 3;
int materialBudget = -1, liveMaterials = 0;
bool failTexture = false;
bool goreRwLive() { return true; }
GoreMaterial* createMaterial() {
    if (materialBudget == 0) return nullptr;
    if (materialBudget > 0) --materialBudget;
    ++liveMaterials;
    return new GoreMaterial;
}
int destroyMaterial(GoreMaterial* material) {
    if (--material->references) return 1;
    if (material->texture) --static_cast<TestTexture*>(material->texture)->references;
    delete material;
    --liveMaterials;
    return 1;
}
GoreMaterial* setMaterialTexture(GoreMaterial* material,void* texture) {
    if (failTexture) return nullptr;
    if (texture) ++static_cast<TestTexture*>(texture)->references;
    if (material->texture) --static_cast<TestTexture*>(material->texture)->references;
    material->texture = texture;
    return material;
}
template<class Function> Function* address(unsigned api) {
    switch (api) {
        case goreMatCreate: return reinterpret_cast<Function*>(&createMaterial);
        case goreMatDestroy: return reinterpret_cast<Function*>(&destroyMaterial);
        case woundMaterialTexture: return reinterpret_cast<Function*>(&setMaterialTexture);
        default: return nullptr;
    }
}
#include "game/GoreMaterials.inl"

struct Memory {
    std::vector<unsigned char> bytes=std::vector<unsigned char>(1<<20);
    std::uint32_t next=0x1000;
    std::uint32_t alloc(unsigned count) { const auto result=next;next+=(count+15)&~15u;return result; }
    template<class T> void put(std::uint32_t at,const T& value) { std::memcpy(bytes.data()+at,&value,sizeof(value)); }
    void word(std::uint32_t at,std::uint32_t value) {put(at,value);}
    RwReader reader() { return [this](std::uint32_t at,void* dst,std::size_t count) {
        if (at<0x1000 || at>bytes.size() || count>bytes.size()-at) return false;
        if (dst) std::memcpy(dst,bytes.data()+at,count);return true;
    }; }
};
struct Fixture {
    Memory memory;
    std::uint32_t geometry=0,morph=0,positions=0,triangles=0;
    unsigned morphOffset=0;
    Fixture(unsigned materialOffset,unsigned slots,unsigned surface,bool fresh,unsigned uvCount=1) {
        geometry=memory.alloc(0x90);morph=memory.alloc(28);positions=memory.alloc(36);
        const auto normals=memory.alloc(36),uv=memory.alloc(24),colors=memory.alloc(12);
        triangles=memory.alloc(8);const auto table=memory.alloc(4),material=memory.alloc(8);
        memory.word(geometry,8);memory.word(geometry+8,0x1Au|(uvCount ? 4u : 0u));
        memory.word(geometry+16,1);memory.word(geometry+20,3);memory.word(geometry+24,1);
        if(materialOffset==0x20)memory.word(geometry+0x1C,uvCount);
        memory.word(geometry+materialOffset,fresh ? 0 : table);
        memory.word(geometry+materialOffset+4,fresh ? 0 : 1);memory.word(geometry+materialOffset+8,fresh ? 0 : 1);
        memory.word(table,material);
        memory.word(geometry+materialOffset+12,triangles);memory.word(geometry+materialOffset+16,colors);
        if(uvCount)memory.word(geometry+materialOffset+20,uv);
        const std::array<std::uint16_t,4> triangle{0,1,2,static_cast<std::uint16_t>(fresh ? 65535 : 0)};
        memory.put(triangles,triangle);
        morphOffset=materialOffset+20+slots*4+surface+8;
        memory.word(geometry+morphOffset,morph);memory.word(morph,geometry);
        memory.word(morph+20,positions);memory.word(morph+24,normals);
    }
};
bool passed=true;
void check(bool ok,const char* message) { if(!ok){std::cerr<<"FAIL: "<<message<<'\n';passed=false;} }
}
int main() {
    {
        TestTexture texture;
        auto* source = createMaterial();
        setMaterialTexture(source,&texture);
        source->color = {180,190,210,0};
        source->surfaceProps={.35f,.6f,.75f};
        GoreMaterial* sourceList[]{source};
        GoreGeometryData surface{0x0100007Fu,2,1,sourceList};
        GoreMaterial* retained = nullptr;
        {
            GoreMaterials copied;
            check(copied.copy(surface) && copied.entries.size()==1,"A detached surface retains a private textured material");
            retained = copied.entries[0];
            ++retained->references; // The native geometry retains its material.
            source->color = {0,0,0,0};
            destroyMaterial(source);
            sourceList[0] = nullptr;
            check(retained->color.r==180 && retained->color.g==190 && retained->color.b==210 &&
                  retained->color.a==255 && retained->texture==&texture && texture.references==2,
                  "Native corpse fading and removal cannot hide the detached clothing or release its texture");
            check(retained->surfaceProps.ambient==.35f && retained->surfaceProps.specular==.6f &&
                  retained->surfaceProps.diffuse==.75f,"Detached materials preserve the model's lighting properties");
        }
        check(retained->references==1 && texture.references==2 && liveMaterials==1,
              "Finishing a cut releases only the builder reference while the retained geometry stays drawable");
        GoreMaterial* recutList[]{retained};
        surface.materials=recutList;
        {
            GoreMaterials recut;
            check(recut.copy(surface) && recut.entries[0]!=retained && recut.entries[0]->texture==&texture,
                  "A second cut retains the first cut's texture through a new independent material");
            destroyMaterial(retained);
            retained=nullptr;
            check(texture.references==2 && liveMaterials==1,"The previous cut can be destroyed while its replacement stays valid");
        }
        check(texture.references==1 && liveMaterials==0,"The last fragment releases every copied material and texture reference");
    }
    for (bool textureFailure : {false,true}) {
        TestTexture texture;
        GoreMaterial source;
        source.texture=&texture;
        GoreMaterial* sources[]{&source,&source};
        const GoreGeometryData data{0x7Eu,1,2,sources};
        {
            materialBudget=textureFailure ? -1 : 1;
            failTexture=textureFailure;
            GoreMaterials partial;
            check(!partial.copy(data),"A failed material allocation or texture bind aborts the cut");
        }
        check(texture.references==1 && liveMaterials==0,"A failed cut releases partial materials and preserves source texture ownership");
        materialBudget=-1;
        failTexture=false;
    }
    {
        TestTexture coat,skin;
        GoreMaterial a,b,c;a.texture=&coat;b.texture=&skin;c.color={35,50,70,120};
        GoreMaterial* source[]{&a,&b,&c};
        const GoreGeometryData data{0x7Eu,1,3,source};
        {
            GoreMaterials copy;
            check(copy.copy(data) && copy.entries[0]->texture==&coat && copy.entries[1]->texture==&skin &&
                  !copy.entries[2]->texture && copy.entries[2]->color.r==35,
                  "Multi-material clothing, skin and deliberately untextured faces keep separate surfaces");
            check(coat.references==2 && skin.references==2,"Each material retains its own texture independently");
        }
        check(coat.references==1 && skin.references==1 && liveMaterials==0,"All multi-material references are released once");
    }
    for(unsigned uv:{0u,1u,2u,8u}) {
        for(unsigned flags:{0x1Au,0x1Eu,0x9Au,0x0101007Fu}) {
            const auto format=cpuSurfaceFormat(flags,uv);
            check(((format>>16)&255u)==uv,"CPU surface format preserves the actual validated UV count");
            check((format&0x84u)==(uv==1 ? 4u : uv>1 ? 128u : 0u),
                  "Default rendering texture flags follow UV arrays rather than inconsistent source skin flags");
            check((format&0x7Au)==(flags&0x7Au) && !(format&0x01000001u),
                  "CPU conversion preserves lighting/normals/colours and strips native-instancing/strip flags");
        }
    }
    unsigned profiles=0;
    for (unsigned materials:{0x1Cu,0x20u}) for (unsigned slots:{2u,8u}) for (unsigned surface:{0u,12u})
    for(bool fresh:{false,true}) for(unsigned uvCount:{0u,1u}) {
        Fixture f(materials,slots,surface,fresh,uvCount);std::string reason;
        const auto original=f.memory.bytes;
        const auto view=decodeRwGeometry(f.geometry,f.memory.reader(),reason,fresh);
        check(view && view->materialOffset==materials && view->morphOffset==f.morphOffset &&
              view->uvSlots==slots && view->uvCount==static_cast<int>(uvCount) && view->positions==f.positions,
              "Legacy and later geometry layouts resolve without SDK struct casts");
        check(f.memory.bytes==original,"Reading geometry cannot change a shared model");
        if(fresh) check(!decodeRwGeometry(f.geometry,f.memory.reader(),reason),"Empty new geometries are not accepted as source models");
        ++profiles;
    }
    {
        Fixture f(0x1C,2,12,false);std::string reason;
        f.memory.word(f.morph,0x12345678);
        check(!decodeRwGeometry(f.geometry,f.memory.reader(),reason) && !reason.empty(),"Wrong morph owner rejects a guessed pointer layout");
    }
    {
        Fixture f(0x20,8,0,false);std::string reason;
        f.memory.word(f.morph+20,0xFFFFFFF0);
        check(!decodeRwGeometry(f.geometry,f.memory.reader(),reason),"Unreadable vertex arrays are rejected");
    }
    {
        Fixture f(0x20,8,12,false);std::string reason;
        const std::array<std::uint16_t,4> invalid{0,1,999,0};f.memory.put(f.triangles,invalid);
        check(!decodeRwGeometry(f.geometry,f.memory.reader(),reason),"Invalid source triangle indices are rejected");
        f.memory.word(f.geometry+20,200000);
        check(!decodeRwGeometry(f.geometry,f.memory.reader(),reason),"Oversized geometry cannot trigger unbounded copies");
    }
    // Regression: the allocation snapshot has no materials. RenderWare then
    // creates and grows that list. A later cut must resolve the live owner,
    // including a relocated table and its newly assigned local indices.
    for(unsigned surface:{0u,12u}) {
        Fixture f(0x20,8,surface,true);std::string reason;
        const auto allocated=decodeRwGeometry(f.geometry,f.memory.reader(),reason,true);
        check(allocated && allocated->materials==0 && allocated->materialTable==0,"A fresh geometry snapshot really contains no material table");
        std::uint32_t previousTable=0;
        for(unsigned count:{1u,2u,4u}) {
            const auto table=f.memory.alloc(count*4);
            for(unsigned i=0;i<count;++i)f.memory.word(table+i*4,f.memory.alloc(8));
            f.memory.word(f.geometry+0x20,table);f.memory.word(f.geometry+0x24,count);f.memory.word(f.geometry+0x28,count);
            const std::array<std::uint16_t,4> face{0,1,2,static_cast<std::uint16_t>(count-1)};f.memory.put(f.triangles,face);
            const auto live=decodeRwGeometry(f.geometry,f.memory.reader(),reason);
            check(live && live->materials==static_cast<int>(count) && live->materialTable==table && live->materialTable!=previousTable,
                  "Repeated cuts resolve the populated and relocated material list on both game layouts");
            if(live) {
                std::array<std::uint16_t,4> decoded{};f.memory.reader()(live->triangleData,decoded.data(),8);
                std::uint32_t material=0;
                check(decoded[3]<live->materials && f.memory.reader()(live->materialTable+decoded[3]*4,&material,4) && f.memory.reader()(material,nullptr,8),
                      "The final triangle material resolves through the live table instead of a null allocation snapshot");
            }
            check(allocated && allocated->materialTable==0,"Growing native geometry cannot retroactively update a copied allocation snapshot");
            previousTable=table;
        }
        const std::array<std::uint16_t,4> invalid{0,1,2,4};f.memory.put(f.triangles,invalid);
        check(!decodeRwGeometry(f.geometry,f.memory.reader(),reason),"Invalid material indices reject a recut instead of reading past the live table");
    }
    std::cout<<"RW geometry adapter: "<<profiles<<" layout/creation fixtures "<<(passed ? "passed" : "FAILED")<<'\n';
    return passed ? 0 : 1;
}
