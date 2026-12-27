// Native RW bridge. Game addresses/layouts checked against the bundled
// Plugin-SDK revision. Private CPU-skinned meshes never share RpSkin ownership.
struct GoreColor { unsigned char r,g,b,a; };
struct GoreTriangle { std::uint16_t vertex[3]; std::int16_t material; };
struct GoreMorph { void* parent; Vec3 sphere; float radius; Vec3* vertices; Vec3* normals; };
struct GoreMaterial {
    void* texture; GoreColor color;
    void* pipeline;
    struct Surface { float ambient,specular,diffuse; } surfaceProps;
};
struct GoreGeometry; // Opaque: the installed RW build chooses the layout.
struct GoreGeometryData {
    // Allocation snapshots are temporary: assigning materials may replace the
    // material table. Refresh from the owning geometry before any later cut.
    unsigned flags=0;
    int trianglesCount=0,verticesCount=0,uvCount=0,materialCount=0;
    GoreMaterial** materials=nullptr;
    GoreTriangle* triangles=nullptr;
    GoreColor* colors=nullptr;
    std::array<void*,8> uv{};
    GoreMorph* morph=nullptr;
};
std::optional<GoreGeometryData> goreGeometryData(GoreGeometry* geometry,bool fresh=false) {
    std::string reason;
    const auto reader=[](std::uint32_t at,void* destination,std::size_t bytes) {
        const auto* source=reinterpret_cast<const void*>(static_cast<std::uintptr_t>(at));
        if (!accessible(source,bytes)) return false;
        if (destination) std::memcpy(destination,source,bytes);
        return true;
    };
    const auto result=ragdoll::decodeRwGeometry(reinterpret_cast<std::uint32_t>(geometry),reader,reason,fresh);
    if (!result) {
        char message[240]; std::snprintf(message,sizeof(message),"Gore geometry rejected (%s): %s.\r\n",fresh ? "new" : "source",reason.c_str());
        log(message);
        if (accessible(geometry,28)) {
            std::array<std::uint32_t,7> h{}; std::memcpy(h.data(),geometry,28);
            std::snprintf(message,sizeof(message),"Gore geometry header: type %u flags 0x%X triangles %u vertices %u morphs %u.\r\n",
                h[0]&255u,h[2],h[4],h[5],h[6]); log(message);
        }
        return {};
    }
    static unsigned loggedProfile=0;
    const auto profile=(result->materialOffset<<16)|(result->uvSlots<<8)|result->morphOffset;
    if (loggedProfile!=profile) {
        char message[160]; std::snprintf(message,sizeof(message),"RW gore geometry layout: materials +0x%X, morph +0x%X, %u UV slots.\r\n",
            result->materialOffset,result->morphOffset,result->uvSlots); log(message); loggedProfile=profile;
    }
    GoreGeometryData data;
    data.flags=result->flags; data.trianglesCount=result->triangles; data.verticesCount=result->vertices;
    data.uvCount=result->uvCount; data.materialCount=result->materials;
    data.materials=reinterpret_cast<GoreMaterial**>(result->materialTable);
    data.triangles=reinterpret_cast<GoreTriangle*>(result->triangleData);
    data.colors=reinterpret_cast<GoreColor*>(result->colors);
    data.morph=reinterpret_cast<GoreMorph*>(result->morph);
    for (unsigned i=0;i<8;++i) data.uv[i]=reinterpret_cast<void*>(result->uv[i]);
    return data;
}

#ifdef CLASSIC_GTA3
constexpr std::uintptr_t goreGeoCreate=0x5ACD10,goreGeoDestroy=0x5ACF50,goreGeoUnlock=0x5ACC60;
constexpr std::uintptr_t goreGeoLock=0x5ACC30;
constexpr std::uintptr_t goreTriMaterial=0x5ACB90,goreSetGeometry=0x59EFA0;
constexpr std::uintptr_t goreSkinGet=0x5B1080,goreSkinSet=0x5B1090,goreSkinMatrices=0x5B10D0;
constexpr std::uintptr_t goreMatCreate=0x5ADC30,goreMatDestroy=0x5ADCB0;
constexpr std::uintptr_t goreAtomicCreate=0x59EEB0,goreAtomicDestroy=0x59F020,goreAtomicFrame=0x5A0600;
constexpr std::uintptr_t goreFrameCreate=0x5A1A00,goreFrameDestroy=0x5A1A30,goreFrameUpdate=0x5A1C60;
constexpr std::uintptr_t goreRwInstance=0x661228;
#else
constexpr std::uintptr_t goreGeoCreate=0x64CDB0,goreGeoDestroy=0x64CFE0,goreGeoUnlock=0x64CD00;
constexpr std::uintptr_t goreGeoLock=0x64CCD0;
constexpr std::uintptr_t goreTriMaterial=0x64CC30,goreSetGeometry=0x640ED0;
constexpr std::uintptr_t goreSkinGet=0x649960,goreSkinSet=0x649970,goreSkinMatrices=0x6499E0;
constexpr std::uintptr_t goreMatCreate=0x6557B0,goreMatDestroy=0x655830;
constexpr std::uintptr_t goreAtomicCreate=0x640DE0,goreAtomicDestroy=0x640F50,goreAtomicFrame=0x6423C0;
constexpr std::uintptr_t goreFrameCreate=0x644AA0,goreFrameDestroy=0x644AD0,goreFrameUpdate=0x644D00;
constexpr std::uintptr_t goreRwInstance=0x7870C0;
#endif
bool goreGraphicsAPIEnabled=true;
bool fragmentRendererActive=false,fragmentRendererTried=false;
bool installFragmentRenderer();
bool goreRwLive() { return goreGraphicsAPIEnabled && runtimeLifecycle.graphicsLive() && gameModule && *address<void*>(goreRwInstance); }
#include "GoreWoundTexture.inl"
GoreGeometry* goreGeometry(Atomic* a) {
    if (!accessible(a,0x70) || *reinterpret_cast<unsigned char*>(a)!=1) return nullptr;
    GoreGeometry* g; std::memcpy(&g,reinterpret_cast<std::byte*>(a)+0x18,4); return g;
}

#include "GoreMaterials.inl"

void logGoreSurface(int model,const GoreGeometryData& source) {
    char message[240];
    std::snprintf(message,sizeof(message),"Gore texture source: model %d, flags 0x%X, UV sets %d, materials %d.\r\n",
        model,source.flags,source.uvCount,source.materialCount);log(message);
    for(int i=0;i<source.materialCount;++i) {
        auto* material=source.materials[i];
        if(!accessible(material,sizeof(GoreMaterial)))continue;
        auto* texture=static_cast<const std::byte*>(material->texture);
        char name[33]{};void* raster=nullptr;
        // RwTexture's common III/VC prefix: raster, dictionary, list links,
        // then the fixed 32-byte texture name (Plugin-SDK rwcore.h).
        if(accessible(texture,0x30)) {
            std::memcpy(&raster,texture,4);std::memcpy(name,texture+0x10,32);
            for(auto& c:name)if(c && (static_cast<unsigned char>(c)<32u || static_cast<unsigned char>(c)>126u))c='?';
        }
        std::snprintf(message,sizeof(message),"Gore texture material: model %d material %d name '%s' texture %s raster %s.\r\n",
            model,i,name[0] ? name : "<none>",material->texture ? "present" : "missing",raster ? "present" : "missing");log(message);
        if(material->texture && !source.uvCount)log("Gore texture warning: source has a texture but no readable UV set.\r\n");
    }
}

struct GoreSkinView { unsigned bones=0; const std::uint32_t* indices=nullptr; const float* weights=nullptr; };
GoreSkinView goreSkinView(void* skin,int vertices) {
    GoreSkinView result;
    if (!accessible(skin,0x1C)) return result;
    const RwMatrix* inverse=address<const RwMatrix* __cdecl(void*)>(goreSkinMatrices)(skin);
#ifdef CLASSIC_GTA3
    std::memcpy(&result.bones,skin,4); // RW 3.3, also used by iii_anim.
#else
    result.bones=address<unsigned __cdecl(void*)>(0x6499C0)(skin);
#endif
    if (!result.bones || result.bones>maxBones || !accessible(inverse,result.bones*sizeof(RwMatrix))) return {};
    // RW 3.3 and the later SkinBoneData layout have different map offsets.
    for (auto offset : {4u,12u}) {
        void* matrixField; std::memcpy(&matrixField,static_cast<std::byte*>(skin)+offset,4);
        if (matrixField!=inverse) continue;
        const auto indicesOffset=offset==4u ? 8u : 20u;
        if (!accessible(skin,indicesOffset+8u)) continue;
        std::memcpy(&result.indices,static_cast<std::byte*>(skin)+indicesOffset,4);
        std::memcpy(&result.weights,static_cast<std::byte*>(skin)+indicesOffset+4u,4);
        if (accessible(result.indices,vertices*4u) && accessible(result.weights,vertices*16u)) return result;
    }
    return {};
}

struct PrivateSurfaceAPI {
    void detach(Atomic* atomic){address<Atomic* __cdecl(Atomic*,Frame*)>(goreAtomicFrame)(atomic,nullptr);}
    void destroyAtomic(Atomic* atomic){address<int __cdecl(Atomic*)>(goreAtomicDestroy)(atomic);}
    void destroyFrame(Frame* frame){address<int __cdecl(Frame*)>(goreFrameDestroy)(frame);}
    void destroyGeometry(GoreGeometry* geometry){address<int __cdecl(GoreGeometry*)>(goreGeoDestroy)(geometry);}
};
void releasePrivateGraphics(Atomic*& atomic,Frame*& frame,GoreGeometry*& geometry,const char* role) {
    if(!goreRwLive())return;
    const auto saved=nativeGraphicsTrace;
    nativeGraphicsTrace.geometry=geometry;nativeGraphicsTrace.role=role;
    ragdoll::releasePrivateSurface(atomic,frame,geometry,PrivateSurfaceAPI{});
    nativeGraphicsTrace=saved;
}

struct GorePiece {
    int island=0;GoreGeometry* geometry=nullptr;GoreGeometryData native;
    Atomic* drawing=nullptr;Frame* frame=nullptr;
    std::vector<std::uint16_t> used;
    unsigned seen=~0u;   // v0.61: version of the parent mesh last copied
    ~GorePiece() {
        releasePrivateGraphics(drawing,frame,geometry,"private CPU surface geometry (explicit release)");
    }
    bool update(const GoreGeometryData& parent,unsigned version) {
        // v0.61: unchanged parent, nothing to copy or re-upload.
        if(seen==version)return true;
        if(!address<GoreGeometry* __cdecl(GoreGeometry*,int)>(goreGeoLock)(geometry,6))return false;
        btVector3 low(BT_LARGE_FLOAT,BT_LARGE_FLOAT,BT_LARGE_FLOAT),high=-low;
        for(unsigned i=0;i<used.size();++i){const auto source=used[i];native.morph->vertices[i]=parent.morph->vertices[source];if(native.flags&16u)native.morph->normals[i]=parent.morph->normals[source];const auto point=toVector(native.morph->vertices[i]);low.setMin(point);high.setMax(point);}
        native.morph->sphere=toRwVector((low+high)*.5f);native.morph->radius=(high-low).length()*.5f+.04f;
        if(!address<GoreGeometry* __cdecl(GoreGeometry*)>(goreGeoUnlock)(geometry))return false;
        address<Atomic* __cdecl(Atomic*,GoreGeometry*,unsigned)>(goreSetGeometry)(drawing,geometry,0);
        address<Frame* __cdecl(Frame*)>(goreFrameUpdate)(frame);seen=version;return true;
    }
    bool draw() {
        Atomic* (__cdecl* render)(Atomic*) = nullptr;
        std::memcpy(&render, reinterpret_cast<std::byte*>(drawing) + 0x48, 4);
        return render && render(drawing);
    }
};

struct GoreSkinMesh {
    Atomic* atomic=nullptr; // Original atomic is only used while its ped is valid.
    Atomic** slot=nullptr;  // v0.84: a separate head is shared by all men of a model. While this one is drawn, nobody finds it here.
    GoreGeometry* source=nullptr;
    GoreGeometry* geometry=nullptr;
    GoreGeometryData native;
    Atomic* drawing=nullptr;Frame* frame=nullptr;
    unsigned char flags=0;bool hidden=false,hasBodyFaces=true;
    std::vector<std::unique_ptr<GorePiece>> pieces;
    ragdoll::CutMask represented=0;
    std::vector<ragdoll::SurfaceBinding> vertices;
    std::vector<btVector3> referencePositions;
    bool deformationReported=false;
    // v0.61: the pose the private geometry was last written for. A corpse at
    // rest is drawn every frame in the same pose; v0.60 re-skinned and
    // re-uploaded its whole mesh every frame anyway.
    ragdoll::Pose posedAt{};bool posed=false;unsigned version=0;
    std::vector<ragdoll::SurfaceFace> surfaceFaces;
    std::vector<std::int16_t> faceMaterials;
    std::vector<ragdoll::WoundBoundary> boundaries;
    // Always given back, whatever happened to this man in between.
    void showSlot() {
        if(!hidden)return;hidden=false;
        if(accessible(slot,4,true) && !*slot && accessible(atomic,0x70) && goreGeometry(atomic)==source)*slot=atomic;
    }
    ~GoreSkinMesh() {
        if(slot)showSlot();
        releasePrivateGraphics(drawing,frame,geometry,"private CPU surface geometry (explicit release)");
    }
    static btVector3 vector(const RwMatrix& m,const btVector3& v) {return toVector(m.right)*v.x()+toVector(m.up)*v.y()+toVector(m.at)*v.z();}
    btVector3 positionInPose(std::uint16_t index,const ragdoll::Pose& pose,const ragdoll::SkinBindings&) const {return ragdoll::surfacePosition(vertices[index],pose);}
    bool updatePose(const ragdoll::Pose& pose,const ragdoll::SkinBindings&) {
        if(posed && ragdoll::sameBulletPose(posedAt,pose))return true;
        std::vector<btVector3> positioned;positioned.reserve(vertices.size());
        for(const auto& vertex:vertices)positioned.push_back(ragdoll::surfacePosition(vertex,pose));
        std::string reason;
        if(!ragdoll::validSurfaceDeformation(referencePositions,positioned,surfaceFaces,reason)) {
            if(!deformationReported){log(("Gore render rejected: "+reason+".\r\n").c_str());deformationReported=true;}
            return false;
        }
        if(!address<GoreGeometry* __cdecl(GoreGeometry*,int)>(goreGeoLock)(geometry,6))return false;
        btVector3 low(BT_LARGE_FLOAT,BT_LARGE_FLOAT,BT_LARGE_FLOAT),high=-low;
        for(unsigned i=0;i<vertices.size();++i) {
            const auto& position=positioned[i];native.morph->vertices[i]=toRwVector(position);
            if(native.flags&16u)native.morph->normals[i]=toRwVector(ragdoll::surfaceNormal(vertices[i],pose));
            low.setMin(position);high.setMax(position);
        }
        native.morph->sphere=toRwVector((low+high)*.5f);native.morph->radius=(high-low).length()*.5f+.04f;
        const bool ok=address<GoreGeometry* __cdecl(GoreGeometry*)>(goreGeoUnlock)(geometry)!=nullptr;
        address<Atomic* __cdecl(Atomic*,GoreGeometry*,unsigned)>(goreSetGeometry)(drawing,geometry,0);
        address<Frame* __cdecl(Frame*)>(goreFrameUpdate)(frame);
        if(ok){posedAt=pose;posed=true;++version;}
        return ok;
    }
    void draw(){for(const auto& piece:pieces)if((!fragmentRendererActive || piece->island==0) && piece->update(native,version))piece->draw();}
};

std::unique_ptr<GoreSkinMesh> buildGoreSkinMesh(Atomic* atomic,int model,const SkeletonView& skeleton,
    const ragdoll::SkinBindings& bindings,const ragdoll::Pose& pose,ragdoll::CutMask cuts,
    const GoreSkinMesh* previous=nullptr,const ragdoll::SkinBinding* rigidBinding=nullptr,bool openNeck=false) {
    auto* source=goreGeometry(atomic);auto sourceData=goreGeometryData(source);if(!sourceData)return nullptr;
    if(previous && (previous->source!=source || previous->atomic!=atomic))return nullptr;
    auto ownedData=previous ? goreGeometryData(previous->geometry) : std::optional<GoreGeometryData>{};
    if(previous && !ownedData){log("Gore recut rejected: owned geometry snapshot unavailable.\r\n");return nullptr;}
    const auto* src=previous ? &*ownedData : &*sourceData;
    const int sourceVertices=src->verticesCount;
    if((src->flags&16u) && !accessible(src->morph->normals,sourceVertices*sizeof(Vec3)))return nullptr;
    if((src->flags&8u) && !accessible(src->colors,sourceVertices*sizeof(GoreColor)))return nullptr;
    for(int i=0;i<src->uvCount;++i)if(!accessible(src->uv[i],sourceVertices*8u))return nullptr;
    for(int i=0;i<src->materialCount;++i)if(!accessible(src->materials[i],sizeof(GoreMaterial)))return nullptr;
    logGoreSurface(model,*src);
    std::vector<btVector3> positions(sourceVertices),normals(sourceVertices);
    std::vector<ragdoll::PartWeights> weights(sourceVertices);
    std::vector<ragdoll::SurfaceBinding> sourceBindings(sourceVertices);
    std::vector<ragdoll::SurfaceFace> faces;
    std::vector<std::int16_t> materials;
    if(previous) {
        if(previous->vertices.size()!=static_cast<unsigned>(sourceVertices))return nullptr;
        faces=previous->surfaceFaces;materials=previous->faceMaterials;
        if(faces.size()!=materials.size() || faces.size()!=static_cast<unsigned>(src->trianglesCount)) {
            log("Gore recut rejected: surface/material count mismatch.\r\n");return nullptr;
        }
        char message[140];std::snprintf(message,sizeof(message),"Gore recut live snapshot: %d vertices, %d materials.\r\n",sourceVertices,src->materialCount);log(message);
        for(int i=0;i<sourceVertices;++i) {
            sourceBindings[i]=previous->vertices[i];
            positions[i]=ragdoll::surfacePosition(previous->vertices[i],pose);
            normals[i]=ragdoll::surfaceNormal(previous->vertices[i],pose);
            weights[i]=ragdoll::surfaceWeights(previous->vertices[i]);
        }
    } else {
        const auto* skin=rigidBinding ? nullptr : address<void* __cdecl(GoreGeometry*)>(goreSkinGet)(source);
        const auto view=rigidBinding ? GoreSkinView{1,nullptr,nullptr} : goreSkinView(const_cast<void*>(skin),sourceVertices);
        if(!view.bones || (!rigidBinding && view.bones>static_cast<unsigned>(skeleton.count))) {log("Gore skin rejected: bone count or weight layout.\r\n");return nullptr;}
        const auto* inverse=rigidBinding ? nullptr : address<const RwMatrix* __cdecl(void*)>(goreSkinMatrices)(const_cast<void*>(skin));
        btTransform space=btTransform::getIdentity();if(!rigidBinding && !matrixSpace(skeleton,space))return nullptr;
        std::array<bool,maxBones> validInverse{};
        if(!rigidBinding)for(unsigned i=0;i<view.bones;++i){const auto& m=inverse[i];validInverse[i]=ragdoll::validGoreInverse({m.right.x,m.right.y,m.right.z,m.up.x,m.up.y,m.up.z,m.at.x,m.at.y,m.at.z,m.pos.x,m.pos.y,m.pos.z});}
        for(int i=0;i<sourceVertices;++i) {
            const auto position=toVector(src->morph->vertices[i]);const auto normal=(src->flags&16u) ? toVector(src->morph->normals[i]) : btVector3(0,0,1);
            positions[i].setZero();normals[i].setZero();
            if(rigidBinding){auto& anchor=sourceBindings[i].anchors[0];anchor.part=rigidBinding->part;anchor.weight=1;anchor.position=rigidBinding->offset*position;anchor.normal=rigidBinding->offset.getBasis()*normal;positions[i]=ragdoll::surfacePosition(sourceBindings[i],pose);normals[i]=ragdoll::surfaceNormal(sourceBindings[i],pose);weights[i][rigidBinding->part]=1;continue;}
            const auto packed=view.indices[i];std::array<float,4> w{};std::memcpy(w.data(),view.weights+i*4,16);float total=0;
            for(unsigned j=0;j<4;++j) {
                if(!std::isfinite(w[j]) || w[j]<0)return nullptr;if(w[j]<=.00001f)continue;
                const unsigned bone=(packed>>(j*8))&255u;if(bone>=view.bones || !validInverse[bone]) {log("Gore skin rejected: invalid used index or inverse matrix.\r\n");return nullptr;}
                const auto& binding=bindings[bone];const auto local=GoreSkinMesh::vector(inverse[bone],position)+toVector(inverse[bone].pos);
                const auto localNormal=GoreSkinMesh::vector(inverse[bone],normal);
                auto& anchor=sourceBindings[i].anchors[j];anchor.part=binding.part;anchor.weight=w[j];
                if(binding.drives){anchor.position=binding.offset*local;anchor.normal=binding.offset.getBasis()*localNormal;}
                else {const auto& raw=skeleton.matrices[bone];anchor.position=pose[binding.part].inverse()*(space*(GoreSkinMesh::vector(raw,local)+toVector(raw.pos)));anchor.normal=pose[binding.part].getBasis().transpose()*space.getBasis()*GoreSkinMesh::vector(raw,localNormal);}
                weights[i][binding.part]+=w[j];total+=w[j];
            }
            if(!(total>.5f && total<1.5f))return nullptr;
            for(auto& anchor:sourceBindings[i].anchors)anchor.weight/=total;
            positions[i]=ragdoll::surfacePosition(sourceBindings[i],pose);normals[i]=ragdoll::surfaceNormal(sourceBindings[i],pose);
            for(auto& weight:weights[i])weight/=total;
            normals[i]=normals[i].length2()>.000001f ? normals[i].normalized() : btVector3(0,0,1);
        }
        faces.reserve(src->trianglesCount);materials.reserve(src->trianglesCount);
        for(int i=0;i<src->trianglesCount;++i) {
            const auto& t=src->triangles[i];if(t.material<0 || t.material>=src->materialCount)return nullptr;
            faces.push_back({{t.vertex[0],t.vertex[1],t.vertex[2]}, {}});materials.push_back(t.material);
        }
    }
    // Every material dereference below uses this validated live snapshot,
    // never the empty allocation-time table retained by older builds.
    for(const auto material:materials)if(material<0 || material>=src->materialCount || !src->materials) {
        log("Gore cut rejected: surface material index is outside the live table.\r\n");return nullptr;
    }
    if(!previous) {
        std::vector<btVector3> rest;rest.reserve(sourceVertices);
        for(int i=0;i<sourceVertices;++i)rest.push_back(toVector(src->morph->vertices[i]));
        std::string reason;
        if(!ragdoll::validSurfaceDeformation(rest,positions,faces,reason)) {
            log(("Gore source skin rejected: "+reason+".\r\n").c_str());return nullptr;
        }
    }
    if(openNeck)ragdoll::handNeckToHead(sourceBindings,positions,weights,pose);
    std::string reason;const auto plan=ragdoll::cutSurface(positions,weights,faces,cuts,reason);
    if(!plan){log(("Cut surface rejected: "+reason+".\r\n").c_str());return nullptr;}
    auto mesh=std::make_unique<GoreSkinMesh>();mesh->atomic=atomic;mesh->source=source;mesh->boundaries=plan->boundaries;
    mesh->boundaries.insert(mesh->boundaries.end(),plan->modelOpenings.begin(),plan->modelOpenings.end());
    const auto vertices=static_cast<int>(plan->points.size()),triangles=static_cast<int>(plan->triangles.size());
    mesh->vertices.reserve(vertices);
    std::vector<btVector3> clippedPositions,clippedNormals;
    for(const auto& point:plan->points) {
        btVector3 p(0,0,0),n(0,0,0);ragdoll::PartWeights w{};
        for(unsigned i=0;i<3;++i){const auto index=point.source[i];const float blend=point.blend[i];p+=positions[index]*blend;n+=normals[index]*blend;for(unsigned part=0;part<ragdoll::PartCount;++part)w[part]+=weights[index][part]*blend;}
        if(n.length2()>.000001f)n.normalize();else n=btVector3(0,0,1);
        const auto binding=ragdoll::interpolateSurfaceBinding(
            {sourceBindings[point.source[0]],sourceBindings[point.source[1]],sourceBindings[point.source[2]]},
            point.blend,pose,point.island,cuts);
        if(!binding){log("Cut surface rejected: a vertex is outside its calibrated component.\r\n");return nullptr;}
        mesh->vertices.push_back(*binding);clippedPositions.push_back(p);clippedNormals.push_back(n);
    }
    mesh->referencePositions=clippedPositions;
    GoreMaterials materialsCopy;
    if (!materialsCopy.copy(*src)) { log("Gore cut rejected: could not retain textured surface materials.\r\n"); return nullptr; }
    const auto surfaceFormat=ragdoll::cpuSurfaceFormat(src->flags,src->uvCount);
    mesh->geometry=address<GoreGeometry* __cdecl(int,int,unsigned)>(goreGeoCreate)(vertices,triangles,surfaceFormat);
    if(!mesh->geometry)return nullptr;const auto data=goreGeometryData(mesh->geometry,true);if(!data)return nullptr;mesh->native=*data;auto* dst=&mesh->native;
    if(dst->uvCount!=src->uvCount){log("Gore surface rejected: new geometry UV count differs from its source.\r\n");return nullptr;}
    struct UV{float u,v;};
    for(int i=0;i<vertices;++i) {
        dst->morph->vertices[i]=toRwVector(clippedPositions[i]);if(src->flags&16u)dst->morph->normals[i]=toRwVector(clippedNormals[i]);
        const auto& point=plan->points[i];
        if(src->flags&8u) {
            std::array<float,3> color{};
            for(unsigned j=0;j<3;++j){const auto& c=src->colors[point.source[j]];color[0]+=c.r*point.blend[j];color[1]+=c.g*point.blend[j];color[2]+=c.b*point.blend[j];}
            dst->colors[i]={static_cast<unsigned char>(std::clamp(std::round(color[0]),0.f,255.f)),static_cast<unsigned char>(std::clamp(std::round(color[1]),0.f,255.f)),static_cast<unsigned char>(std::clamp(std::round(color[2]),0.f,255.f)),255};
        }
        for(int channel=0;channel<src->uvCount;++channel){UV uv{};for(unsigned j=0;j<3;++j){const auto input=static_cast<const UV*>(src->uv[channel])[point.source[j]];uv.u+=input.u*point.blend[j];uv.v+=input.v*point.blend[j];}static_cast<UV*>(dst->uv[channel])[i]=uv;}
    }
    const auto setMaterial=address<GoreGeometry* __cdecl(GoreGeometry*,GoreTriangle*,GoreMaterial*)>(goreTriMaterial);
    std::array<unsigned,ragdoll::PartCount+1> componentFaces{};
    for(int i=0;i<triangles;++i) {
        const auto& input=plan->triangles[i];const auto material=materials[input.sourceFace];const int owner=plan->points[input.face.vertices[0]].island;
        ++componentFaces[owner];mesh->surfaceFaces.push_back(input.face);mesh->faceMaterials.push_back(material);
        auto& output=dst->triangles[i];for(unsigned j=0;j<3;++j)output.vertex[j]=input.face.vertices[j];
        setMaterial(mesh->geometry,&output,materialsCopy.entries[material]);
    }
    mesh->hasBodyFaces=componentFaces[0]>0 || !fragmentRendererActive;
    for(const auto root:ragdoll::severRoots)if(componentFaces[root+1])mesh->represented|=ragdoll::cutBit(root);
    if(!address<GoreGeometry* __cdecl(GoreGeometry*)>(goreGeoUnlock)(mesh->geometry))return nullptr;
    const auto components=ragdoll::compactCutSurface(*plan);if(!components)return nullptr;
    for(const auto& component:*components) {
        auto piece=std::make_unique<GorePiece>();piece->island=component.island;piece->used=component.sourceVertices;
        piece->geometry=address<GoreGeometry* __cdecl(int,int,unsigned)>(goreGeoCreate)(piece->used.size(),component.triangles.size(),surfaceFormat);
        if(!piece->geometry)return nullptr;const auto data=goreGeometryData(piece->geometry,true);if(!data)return nullptr;piece->native=*data;
        if(piece->native.uvCount!=src->uvCount){log("Gore fragment rejected: new geometry UV count differs from its source.\r\n");return nullptr;}
        for(unsigned i=0;i<piece->used.size();++i) {
            const auto source=piece->used[i];piece->native.morph->vertices[i]=dst->morph->vertices[source];
            if(src->flags&16u)piece->native.morph->normals[i]=dst->morph->normals[source];
            if(src->flags&8u)piece->native.colors[i]=dst->colors[source];
            for(int channel=0;channel<src->uvCount;++channel)static_cast<UV*>(piece->native.uv[channel])[i]=static_cast<const UV*>(dst->uv[channel])[source];
        }
        for(unsigned i=0;i<component.triangles.size();++i) {
            const auto& triangle=component.triangles[i];auto& output=piece->native.triangles[i];
            for(unsigned j=0;j<3;++j)output.vertex[j]=triangle.face.vertices[j];
            setMaterial(piece->geometry,&output,materialsCopy.entries[mesh->faceMaterials[triangle.sourceFace]]);
        }
        if(!address<GoreGeometry* __cdecl(GoreGeometry*)>(goreGeoUnlock)(piece->geometry))return nullptr;
        const auto surfaceData = goreGeometryData(piece->geometry);
        if (!surfaceData || !surfaceData->materialCount) {
            log("Gore cut rejected: a compact surface has no valid textured materials.\r\n");
            return nullptr;
        }
        piece->native = *surfaceData;
        piece->drawing=address<Atomic* __cdecl()>(goreAtomicCreate)();piece->frame=address<Frame* __cdecl()>(goreFrameCreate)();
        if(!piece->drawing || !piece->frame)return nullptr;
        address<Atomic* __cdecl(Atomic*,GoreGeometry*,unsigned)>(goreSetGeometry)(piece->drawing,piece->geometry,0);
        address<Atomic* __cdecl(Atomic*,Frame*)>(goreAtomicFrame)(piece->drawing,piece->frame);mesh->pieces.push_back(std::move(piece));
    }
    mesh->drawing=address<Atomic* __cdecl()>(goreAtomicCreate)();mesh->frame=address<Frame* __cdecl()>(goreFrameCreate)();if(!mesh->drawing || !mesh->frame)return nullptr;
    address<Atomic* __cdecl(Atomic*,GoreGeometry*,unsigned)>(goreSetGeometry)(mesh->drawing,mesh->geometry,0);
    address<Atomic* __cdecl(Atomic*,Frame*)>(goreAtomicFrame)(mesh->drawing,mesh->frame);
    // RpGeometryTriangleSetMaterial builds a private material list, whose order
    // can differ from the source list. Later cuts read this owned list.
    const auto finalized=goreGeometryData(mesh->geometry);
    if(!finalized){log("Gore cut rejected: finalized geometry did not validate.\r\n");return nullptr;}
    mesh->native=*finalized;
    for(int i=0;i<triangles;++i)mesh->faceMaterials[i]=dst->triangles[i].material;
    // Initialize valid world-space bounds before the first scene callback.
    if(!mesh->updatePose(pose,bindings))return nullptr;
    char rimMessage[160];std::snprintf(rimMessage,sizeof(rimMessage),"Wound rim scan: %u cut loops, %u existing model opening candidates.\r\n",static_cast<unsigned>(plan->boundaries.size()),static_cast<unsigned>(plan->modelOpenings.size()));log(rimMessage);
    char message[200];std::snprintf(message,sizeof(message),"Clipped CPU gore surface: %d triangles, %d vertices, %u closed rim candidates; native skin offsets, %u compact render components.\r\n",triangles,vertices,static_cast<unsigned>(mesh->boundaries.size()),static_cast<unsigned>(mesh->pieces.size()));log(message);
    return mesh;
}

struct GoreCap {
    Atomic* atomic=nullptr; Frame* frame=nullptr;
    GoreGeometry* geometry=nullptr;
    GoreGeometryData native;
    GoreSkinMesh* skin=nullptr;
    std::vector<std::uint16_t> boundary;
    ragdoll::Part anchor=ragdoll::Hips,root=ragdoll::Head;
    bool fragment=false,placementReported=false;
    std::uint32_t detailSeed=0;
    ragdoll::WoundPlan plan;
    std::vector<btVector3> rim,placed;
    btTransform offset=btTransform::getIdentity(); // Blood attachment, updated from the actual rim.
    btVector3 normalInAnchor{0,0,1};
    ragdoll::Pose capPose{};unsigned capVersion=~0u;bool capPosed=false;   // v0.61
    ~GoreCap() {
        releasePrivateGraphics(atomic,frame,geometry,"private wound geometry (explicit release)");
    }
    bool build(const ragdoll::Pose& pose) {
        const int n=static_cast<int>(boundary.size());
        if(!skin || n<3 || n>96)return false;
        plan=ragdoll::planWound(static_cast<unsigned>(n),root,detailSeed);
        rim.clear();for(const auto index:boundary)rim.push_back(toVector(skin->native.morph->vertices[index]));
        btVector3 centre(0,0,0);for(const auto& p:rim)centre+=p;centre/=static_cast<float>(rim.size());offset.setOrigin(pose[anchor].inverse()*centre);
        const auto normal=pose[anchor].getBasis()*normalInAnchor;
        if(!ragdoll::placeWound(plan,rim,normal,placed))return false;
        geometry=address<GoreGeometry* __cdecl(int,int,unsigned)>(goreGeoCreate)(static_cast<int>(plan.samples.size()),static_cast<int>(plan.triangles.size()*2),0x1005Eu);
        if (!geometry) return false;
        const auto release=[&] {address<int __cdecl(GoreGeometry*)>(goreGeoDestroy)(geometry);geometry=nullptr;};
        auto data=goreGeometryData(geometry,true);
        if (!data) {release();return false;}native=*data;
        auto* material=address<GoreMaterial* __cdecl()>(goreMatCreate)();
        if (!material) {release();return false;}
        material->color={255,255,255,255};
        auto* texture=goreWoundTexture.get();
        const bool textured=texture && address<GoreMaterial* __cdecl(GoreMaterial*,void*)>(woundMaterialTexture)(material,texture);
        struct UV{float u,v;};
        for(unsigned i=0;i<plan.samples.size();++i) {
            native.morph->vertices[i]=toRwVector(placed[i]);native.morph->normals[i]=toRwVector(normal.normalized());
            const auto& sample=plan.samples[i];const auto& c=textured ? sample.tint : sample.color;native.colors[i]={c[0],c[1],c[2],c[3]};
            static_cast<UV*>(native.uv[0])[i]={sample.u,sample.v};
        }
        btVector3 low(BT_LARGE_FLOAT,BT_LARGE_FLOAT,BT_LARGE_FLOAT),high=-low;
        for(const auto& p:placed){low.setMin(p);high.setMax(p);}native.morph->sphere=toRwVector((low+high)*.5f);native.morph->radius=(high-low).length()*.5f+.02f;
        int count=0;
        const auto face=[&](int a,int b,int c) {
            for(bool reverse:{false,true}) {
                auto& t=native.triangles[count++];
                t.vertex[0]=a;t.vertex[1]=reverse ? c : b;t.vertex[2]=reverse ? b : c;
                address<GoreGeometry* __cdecl(GoreGeometry*,GoreTriangle*,GoreMaterial*)>(goreTriMaterial)(geometry,&t,material);
            }
        };
        for(const auto& triangle:plan.triangles)face(triangle[0],triangle[1],triangle[2]);
        address<int __cdecl(GoreMaterial*)>(goreMatDestroy)(material);
        if(count!=static_cast<int>(plan.triangles.size()*2) || !address<GoreGeometry* __cdecl(GoreGeometry*)>(goreGeoUnlock)(geometry)) {release();return false;}
        atomic=address<Atomic* __cdecl()>(goreAtomicCreate)();frame=address<Frame* __cdecl()>(goreFrameCreate)();
        if(!atomic || !frame) {release();return false;}
        address<Atomic* __cdecl(Atomic*,GoreGeometry*,unsigned)>(goreSetGeometry)(atomic,geometry,0);
        address<Atomic* __cdecl(Atomic*,Frame*)>(goreAtomicFrame)(atomic,frame);
        // Keep the creation reference, just like body/fragment surfaces. The
        // repeated SetGeometry in draw may release-before-add even for the same
        // pointer. Dropping this reference makes that update a use-after-free.
        return true;
    }
    void draw(const ragdoll::Pose& pose) {
        if(!skin)return;
        // v0.61: same mesh and same pose as last time: draw what is there.
        if(capPosed && capVersion==skin->version && ragdoll::sameBulletPose(capPose,pose)) {
            Atomic* (__cdecl* render)(Atomic*)=nullptr;
            std::memcpy(&render,reinterpret_cast<std::byte*>(atomic)+0x48,4);
            if(render)render(atomic);
            return;
        }
        capPosed=false;
        if(!address<GoreGeometry* __cdecl(GoreGeometry*,int)>(goreGeoLock)(geometry,6))return;
        rim.resize(boundary.size());btVector3 centre(0,0,0);
        for(unsigned i=0;i<boundary.size();++i){rim[i]=toVector(skin->native.morph->vertices[boundary[i]]);centre+=rim[i];}
        centre/=static_cast<float>(rim.size());
        auto normal=pose[anchor].getBasis()*normalInAnchor;
        if(normal.length2()<.0001f)normal=btVector3(0,0,1);else normal.normalize();
        if(!ragdoll::placeWound(plan,rim,normal,placed)) {if(!placementReported){log("Wound fill placement rejected after rim deformation.\r\n");placementReported=true;}address<GoreGeometry* __cdecl(GoreGeometry*)>(goreGeoUnlock)(geometry);return;}
        offset.setOrigin(pose[anchor].inverse()*centre);float radius=0;
        for(unsigned i=0;i<placed.size();++i) {native.morph->vertices[i]=toRwVector(placed[i]);native.morph->normals[i]=toRwVector(normal);radius=std::max(radius,(placed[i]-centre).length());}
        native.morph->sphere=toRwVector(centre);native.morph->radius=radius+.02f;
        if(!address<GoreGeometry* __cdecl(GoreGeometry*)>(goreGeoUnlock)(geometry))return;
        address<Atomic* __cdecl(Atomic*,GoreGeometry*,unsigned)>(goreSetGeometry)(atomic,geometry,0);
        address<Frame* __cdecl(Frame*)>(goreFrameUpdate)(frame); // Identity frame: CPU vertices are world-space.
        capPose=pose;capVersion=skin->version;capPosed=true;
        Atomic* (__cdecl* render)(Atomic*)=nullptr;
        std::memcpy(&render,reinterpret_cast<std::byte*>(atomic)+0x48,4);
        if(render)render(atomic);
    }
};

struct GoreGraphics {
    std::vector<std::unique_ptr<GoreSkinMesh>> meshes;
    std::vector<std::unique_ptr<GoreCap>> caps;
    bool fragmentDrawReported = false;
    bool fragmentFailureReported = false;
    bool beginDraw() {
        for (const auto& mesh:meshes) if (!accessible(mesh->atomic,0x70,true) || goreGeometry(mesh->atomic)!=mesh->source ||
            (mesh->slot && (!accessible(mesh->slot,4,true) || *mesh->slot!=mesh->atomic))) return false;
        for (const auto& mesh:meshes) {
            if(mesh->slot){*mesh->slot=nullptr;mesh->hidden=true;continue;}
            auto& flags=reinterpret_cast<unsigned char*>(mesh->atomic)[2];
            mesh->flags=flags; mesh->hidden=true; flags&=~4u;
        }
        return true;
    }
    void endDraw() {
        for (const auto& mesh:meshes) if (mesh->hidden) {
            if(mesh->slot){mesh->showSlot();continue;}
            if(accessible(mesh->atomic,0x70,true) && goreGeometry(mesh->atomic)==mesh->source)
                reinterpret_cast<unsigned char*>(mesh->atomic)[2]=mesh->flags;
            else log("Source gore atomic changed; stale flag restoration skipped.\r\n");
            mesh->hidden=false;
        }
    }
    bool updateMeshes(const ragdoll::Pose& pose,const ragdoll::SkinBindings& bindings) {
        for (const auto& mesh:meshes) if (!mesh->updatePose(pose,bindings)) return false;
        return true;
    }
    void abandonDraw() {for(const auto& mesh:meshes){if(mesh->slot)mesh->showSlot();mesh->hidden=false;}}
    void drawMeshes() { for (const auto& mesh:meshes) if(mesh->hasBodyFaces)mesh->draw(); }
    void drawCaps(const ragdoll::Pose& pose) { for (const auto& cap:caps) if(!fragmentRendererActive || !cap->fragment)cap->draw(pose); }
    void drawFragments(const ragdoll::Pose& pose,const ragdoll::SkinBindings& bindings) {
        unsigned surfaces = 0, triangles = 0;
        bool complete = true;
        for (const auto& mesh : meshes) {
            if (!mesh->updatePose(pose,bindings)) { complete = false; continue; }
            for (const auto& piece : mesh->pieces) if (piece->island > 0) {
                if (piece->update(mesh->native,mesh->version) && piece->draw()) {
                    ++surfaces;
                    triangles += piece->native.trianglesCount;
                } else complete = false;
            }
        }
        if (!complete && !fragmentFailureReported) {
            log("Detached surface submission failed: see mesh validation diagnostics.\r\n");
            fragmentFailureReported = true;
        }
        if (!surfaces) return;
        for(const auto& cap:caps)if(cap->fragment)cap->draw(pose);
        if (!fragmentDrawReported) {
            char message[180];
            std::snprintf(message,sizeof(message),"Detached surface submitted: %u components, %u triangles; see per-model texture/UV diagnostics.\r\n",surfaces,triangles);
            log(message);
            fragmentDrawReported = true;
        }
    }
    ragdoll::CutMask visibleParts() const {ragdoll::CutMask result=0;for(const auto& mesh:meshes)result|=mesh->represented;return result;}
};
