// Visible firearm injuries. All persistent surfaces are CPU data; immediate
// mode submits them without allocating or changing a native skin/geometry.
struct NativeWoundContact {
    Ped* ped=nullptr;Clump* clump=nullptr;int handle=-1;
    std::uint32_t time=0;btVector3 point{0,0,0},normal{0,0,1},direction{0,1,0};
};
thread_local NativeWoundContact nativeWoundContact;
struct BulletImVertex;
struct BulletWound {
    // v0.61: stain and tissue layers, kept between frames (BulletLayerCache).
    std::array<ragdoll::BulletLayerCache,2> layers;
    std::array<std::vector<BulletImVertex>,2> drawn;
    std::array<int,2> farStep{};   // v0.81: see drawBulletWounds
    ragdoll::Part part=ragdoll::Chest;
    btVector3 local{0,0,0},normal{0,0,1};
    btVector3 localShot{0,0,0};
    ragdoll::BulletBleedClock bleed;
    std::uint32_t seed=0;
    float radius=.065f;
    ragdoll::BulletPatchAttempts attempts;
    std::optional<ragdoll::BulletPatch> patch;
    // v0.73. Up to three streams: a new one when the body has turned.
    std::vector<ragdoll::BloodStream> streams;
    ragdoll::ArterialPulse pulse;
    std::uint32_t streamTry=0;
    bool heavy=false,onHead=false;   // onHead: on the separate head of Skin and Bones
    btVector3 lastPoint{0,0,0};std::uint32_t lastPointAt=0;
};
struct WoundedPed {
    Ped* ped=nullptr;Clump* clump=nullptr;int handle=-1,model=-1;
    std::uint32_t touched=0;
    std::vector<BulletWound> wounds;
    bool player=false;
    ragdoll::PlayerWoundLife life;
    ragdoll::BleedLimiter dripLimiter;
};
constexpr std::size_t maxWoundedNPCs=32;
std::array<WoundedPed,maxWoundedNPCs+1> woundedPeds; // Last slot is reserved for the player.
bool bulletWoundReady=false;
void clearBulletWounds(){for(auto& p:woundedPeds)p={};nativeWoundContact={};}
bool woundOwnerValid(const WoundedPed& p) {
    return p.ped && *address<void*>(pedPool) && address<Ped* __cdecl(int)>(getPedByHandle)(p.handle)==p.ped &&
        accessible(p.ped,pedInVehicle+1) && field<Clump*>(p.ped,0x4C)==p.clump && field<short>(p.ped,0x5C)==p.model;
}
bool playerWoundRespawned(WoundedPed& p) {
    if(!p.player)return false;
    const float health=field<float>(p.ped,pedHealth);
    const bool dead=dyingOrDead(p.ped) || (std::isfinite(health) && health<=0.f);
    const bool alive=!dead && std::isfinite(health) && health>0.f;
    return !goreSettings.playerWounds || p.life.respawned(dead,alive);
}
void pruneBulletWounds(std::uint32_t now) {
    for(auto& p:woundedPeds)if(p.ped && (!woundOwnerValid(p) || playerWoundRespawned(p) || (!p.player && now-p.touched>180000u)))p={};
}
void rememberNativeWoundContact(Ped* ped,const ColPoint& contact,const btVector3& ray) {
    if(!goreSettings.enabled || !goreSettings.blood || (!goreSettings.shotWounds && !goreSettings.wallSplatter && !goreSettings.growingPools) ||
       !ped || !accessible(ped,pedInVehicle+1) || (field<unsigned char>(ped,0x50)&7u)!=3u || !customPoseAllowed(ped))return;
    const auto handle=address<int __cdecl(Ped*)>(getPedHandle)(ped);
    if(handle<0)return;
    auto normal=toVector(contact.normal);
    if(!std::isfinite(normal.length2()) || normal.length2()<.0001f)normal=-ray;
    if(normal.length2()<.0001f)return;normal.normalize();if(normal.dot(ray)>0)normal=-normal;
    nativeWoundContact={ped,field<Clump*>(ped,0x4C),handle,*address<const std::uint32_t>(gameTime),toVector(contact.point),normal,ray.length2()>.0001f ? ray.normalized() : -normal};
}
bool recordBulletWound(Ped* ped,ragdoll::Part part,const btTransform& pose,
                       btVector3 point,btVector3 normal,std::uint32_t now,bool heavy=false,const btVector3* shot=nullptr) {
    if(!bulletWoundReady || !goreSettings.enabled || !goreSettings.blood || !goreSettings.shotWounds ||
       !customPoseAllowed(ped) || (ped==address<Ped* __cdecl()>(getPlayer)() && !goreSettings.playerWounds) || part>=ragdoll::PartCount ||
       !std::isfinite(point.length2()) || !std::isfinite(normal.length2()) || normal.length2()<.0001f)return false;
    const auto handle=address<int __cdecl(Ped*)>(getPedHandle)(ped);if(handle<0)return false;
    auto* clump=field<Clump*>(ped,0x4C);if(!clump)return false;
    const bool isPlayer=ped==address<Ped* __cdecl()>(getPlayer)();
    WoundedPed* owner=nullptr;
    for(auto& p:woundedPeds)if(p.ped==ped && p.handle==handle && p.clump==clump && p.model==field<short>(ped,0x5C)){owner=&p;break;}
    if(owner && playerWoundRespawned(*owner)){*owner={};owner=nullptr;}
    if(!owner) {
        if(isPlayer)owner=&woundedPeds.back();
        else {
            for(std::size_t i=0;i<maxWoundedNPCs;++i)if(!woundedPeds[i].ped || !woundOwnerValid(woundedPeds[i])){owner=&woundedPeds[i];break;}
            if(!owner)owner=&*std::max_element(woundedPeds.begin(),woundedPeds.begin()+maxWoundedNPCs,[now](const auto& a,const auto& b){return now-a.touched<now-b.touched;});
        }
        *owner={ped,clump,handle,field<short>(ped,0x5C),now,{}};owner->player=isPlayer;
    }
    if(isPlayer)owner->life.respawned(dyingOrDead(ped) || field<float>(ped,pedHealth)<=0.f,false);
    const auto local=pose.inverse()*point;normal.normalize();
    if(!std::isfinite(local.length2()) || local.length2()>1.f)return false;
    // Multiple shotgun rays in a tiny area refresh one hole, not eight layers.
    for(const auto& w:owner->wounds)if(w.part==part && now-w.bleed.born<100u && (w.local-local).length2()<.025f*.025f)return true;
    if(owner->wounds.size()>=goreSettings.maxShotWounds) {
        // v0.81: give up the hole right beside the new one, which the new stain
        // covers; only without such a neighbour the oldest.
        auto gone=owner->wounds.begin();float nearest=.10f*.10f;
        for(auto w=owner->wounds.begin();w!=owner->wounds.end();++w)
            if(w->part==part && (w->local-local).length2()<nearest){nearest=(w->local-local).length2();gone=w;}
        owner->wounds.erase(gone);
    }
    static std::uint32_t serial=0;serial+=0x9e3779b9u;
    BulletWound w;w.part=part;w.local=local;w.normal=pose.getBasis().transpose()*normal;w.bleed={now,now,0};
    // v0.81: NPCs too. The collision balls stand up to 25 cm proud of the
    // clothes; along the line of the shot the hole is where the bullet went in.
    if(shot && std::isfinite(shot->length2()))w.localShot=pose.getBasis().transpose()*(*shot);
    w.radius=.065f*goreSettings.woundScale*(heavy ? 1.15f : 1.f);w.radius=std::clamp(w.radius,.025f,.11f);
    w.seed=serial^static_cast<std::uint32_t>(handle);
    w.heavy=heavy;
    if(goreSettings.spurts && !isPlayer && ragdoll::ArterialPulse::chosen(part,heavy,w.seed) &&
       std::none_of(owner->wounds.begin(),owner->wounds.end(),[](const auto& other){return other.pulse.active;})) {
        w.pulse.active=true;w.pulse.next=now+120u;++liquidStats.pulsing;
    }
    // Offset simultaneous pellets slightly so their drop times do not lock together.
    w.bleed.credit=(w.seed>>24)*(.30f/255.f);
    owner->wounds.push_back(std::move(w));owner->touched=now;
    return true;
}
std::optional<btVector3> recordDamagingBulletWound(Ped* ped,Ped* source,ragdoll::Part part,const std::optional<btTransform>& pose,
                              unsigned char direction,bool heavy=false) {
    const auto contact=nativeWoundContact;nativeWoundContact={};
    const auto now=*address<const std::uint32_t>(gameTime);
    const bool matched=contact.ped==ped && contact.clump==field<Clump*>(ped,0x4C) && now-contact.time<=50u &&
       address<Ped* __cdecl(int)>(getPedByHandle)(contact.handle)==ped;
    // A valid bullet collision can still produce world blood when this model's
    // palette cannot produce an anatomical wound pose.
    const bool corpseHandled=std::any_of(activePeds.begin(),activePeds.end(),[ped,now](const auto& active){return active && !active->orphan && active->ped==ped && !active->living && active->lastCorpseShot && now-active->lastCorpseShot<70u;});
    if(!pose) {
        if(matched && !corpseHandled)queueWorldBloodHit(contact.point,contact.direction,now,static_cast<std::uint32_t>(contact.handle),heavy ? 1.f : .65f);
        return {};
    }
    auto outward=-toVector(field<Vec3>(ped,0x14));
    const auto right=toVector(field<Vec3>(ped,0x04)),forward=toVector(field<Vec3>(ped,0x14));
    const std::array<btVector3,4> directions{forward,-right,-forward,right};outward=directions[direction&3u];
    if(source && source!=ped && accessible(source,0x40))outward=toVector(field<Vec3>(source,0x34))-pose->getOrigin();
    if(outward.length2()<.0001f)outward=forward;outward.normalize();
    auto point=pose->getOrigin()+outward*(part==ragdoll::Head ? .10f : part==ragdoll::Chest || part==ragdoll::Hips ? .14f : .065f);
    // The weapon ray's real collision point wins over the bone-region fallback.
    if(matched){point=contact.point;outward=contact.normal;}
    auto spray=-outward;
    if(matched)spray=contact.direction;
    if(!corpseHandled) {
        queueWorldBloodHit(point,spray,now,static_cast<std::uint32_t>(address<int __cdecl(Ped*)>(getPedHandle)(ped)),heavy ? 1.f : .65f);
        recordBulletWound(ped,part,*pose,point,outward,now,heavy,matched ? &contact.direction : nullptr);
    }
    // Pass through only a fresh, identity-checked collision near this bone.
    // A guessed decal anchor must not change the torque on the body.
    if (matched && (contact.point-pose->getOrigin()).length2()<.55f*.55f) return contact.point;
    return {};
}

float woundStreamLength(const BulletWound& wound) {
    return std::clamp((.22f+.26f*((wound.seed>>9)&255u)/255.f)*(wound.heavy ? 1.25f : 1.f)*(.55f+.45f*goreSettings.bloodAmount),.12f,.64f);
}
struct WoundSourceCollection {
    const ActivePed* capture;const SkeletonView* skeleton;const BulletWound* wound;
    ragdoll::CutMask cuts=0;
    std::optional<ragdoll::BulletPatch> patch;float nearest=BT_LARGE_FLOAT;
    ragdoll::BulletProjectionOptions options;
    unsigned atomics=0,compatible=0;
    const ragdoll::WoundPalette* palette=nullptr;
    // v0.73: also run a stream from the wound; from `from` when it already has
    // its patch and only the way down has changed.
    bool wantStream=false;const ragdoll::SurfaceBinding* from=nullptr;const ragdoll::WoundSampleRef* fromRef=nullptr;
    float streamLength=.45f;std::uint32_t streamSeed=1;
    std::optional<ragdoll::BloodStream> stream,second;
    int limbNode=-1;bool onLimb=false;   // the bone a separate atomic hangs on
    void run(const std::vector<ragdoll::SurfaceBinding>& vertices,const std::vector<ragdoll::SurfaceFace>& faces,const ragdoll::SurfaceBinding& start,
             ragdoll::Part part,const std::vector<ragdoll::WoundSkinVertex>* skin,const ragdoll::WoundSampleRef* ref) {
        stream=ragdoll::traceBloodStream(vertices,faces,capture->pose,start,part,streamLength,streamSeed,cuts,skin,ref);
        // A second run beside the first, a little later and shorter.
        second=ragdoll::traceBloodStream(vertices,faces,capture->pose,start,part,streamLength*.72f,streamSeed^0x6c8e9cf5u,cuts,skin,ref);
        if(second){second->delay=.8f+.9f*((streamSeed>>17)&255u)/255.f;second->width*=.8f;}
    }
    unsigned store(BulletWound& to,std::uint32_t now) {
        unsigned added=0;
        // Last in the list is the one drops fall from: keep the main run there.
        if(second){second->born=now;to.streams.push_back(std::move(*second));++added;}
        if(stream){stream->born=now;to.streams.push_back(std::move(*stream));++added;}
        return added;
    }
};
Atomic* __cdecl collectBulletPatch(Atomic* atomic,void* data) {
    auto& out=*static_cast<WoundSourceCollection*>(data);const auto& capture=*out.capture;
    ++out.atomics;
    const auto& skeleton=*out.skeleton;const auto& wound=*out.wound;
    if(!accessible(atomic,0x70))return atomic;
    ragdoll::SkinBinding rigid;rigid.offset.setIdentity();bool isRigid=false;int rigidNode=-1;
#ifdef CLASSIC_GTA3
    if(!skeleton.hierarchy) {
        Frame* frame=nullptr;std::memcpy(&frame,reinterpret_cast<const std::byte*>(atomic)+4,4);
        int node=-1;for(int i=0;i<capture.count;++i)if(capture.frames[i].frame==frame){node=i;break;}
        rigidNode=node;
        std::vector<int> path;while(node>=0 && capture.frames[node].part<0){path.push_back(node);node=capture.frames[node].parent;}
        if(node<0)return atomic;rigid.part=static_cast<ragdoll::Part>(capture.frames[node].part);rigid.drives=true;
        for(auto i=path.rbegin();i!=path.rend();++i){btTransform t;if(!readTransform(capture.frames[*i].local,t))return atomic;rigid.offset*=t;}
        isRigid=true;
    }
#endif
    if(out.limbNode>=0) {
        // Its vertices are in the space of the bone, as the matrix copied by
        // Skin and Bones says.
        const int node=out.limbNode;
        if(node>=skeleton.count)return atomic;
        const auto& bone=capture.bindings[node];rigid.part=bone.part;rigid.drives=true;
        if(out.palette && node<out.palette->count && out.palette->valid[node])rigid.offset=capture.pose[bone.part].inverse()*out.palette->world[node];
        else if(bone.drives)rigid.offset=bone.offset;
        else return atomic;                               // a hidden head
        isRigid=true;rigidNode=node;
    }
    else if(skeleton.hierarchy) {
#ifdef CLASSIC_GTA3
        constexpr std::uintptr_t hierarchyGetter=0x5B1070;
#else
        constexpr std::uintptr_t hierarchyGetter=0x649950;
#endif
        if(address<HAnimHierarchy* __cdecl(const Atomic*)>(hierarchyGetter)(atomic)!=skeleton.hierarchy)return atomic;
    }
    auto* geometry=goreGeometry(atomic);auto native=goreGeometryData(geometry);if(!native)return atomic;
    const auto& src=*native;const int count=src.verticesCount;
    if(count<=0 || count>12000 || src.trianglesCount<=0 || src.trianglesCount>24000 ||
       !(src.flags&16u) || !accessible(src.morph->normals,count*sizeof(Vec3)))return atomic;
    void* skin=isRigid ? nullptr : address<void* __cdecl(GoreGeometry*)>(goreSkinGet)(geometry);
    const auto view=isRigid ? GoreSkinView{1,nullptr,nullptr} : goreSkinView(skin,count);
    if(!view.bones || (!isRigid && view.bones>static_cast<unsigned>(skeleton.count)))return atomic;
    const auto* inverse=isRigid ? nullptr : address<const RwMatrix* __cdecl(void*)>(goreSkinMatrices)(skin);
    btTransform space=btTransform::getIdentity();if(!isRigid && !matrixSpace(skeleton,space))return atomic;
    std::vector<ragdoll::SurfaceBinding> vertices(count);
    std::vector<ragdoll::WoundSkinVertex> skinSource;
    const bool track=out.palette && (!isRigid || (rigidNode>=0 && rigidNode<out.palette->count));
    if(track)skinSource.resize(count);
    for(int i=0;i<count;++i) {
        const auto position=toVector(src.morph->vertices[i]),normal=toVector(src.morph->normals[i]);
        if(isRigid) {
            vertices[i].anchors[0]={rigid.part,1,rigid.offset*position,rigid.offset.getBasis()*normal};
            if(track)skinSource[i][0]={rigidNode,out.palette->tags[rigidNode],1,position,normal};
            continue;
        }
        float total=0;const auto packed=view.indices[i];
        for(unsigned j=0;j<4;++j) {
            const float weight=view.weights[i*4+j];if(!std::isfinite(weight) || weight<0)return atomic;
            if(weight<=.00001f)continue;const unsigned bone=(packed>>(j*8))&255u;if(bone>=view.bones)return atomic;
            const auto& m=inverse[bone];if(!ragdoll::validGoreInverse({m.right.x,m.right.y,m.right.z,m.up.x,m.up.y,m.up.z,m.at.x,m.at.y,m.at.z,m.pos.x,m.pos.y,m.pos.z}))return atomic;
            const auto& b=capture.bindings[bone];auto& a=vertices[i].anchors[j];a.part=b.part;a.weight=weight;total+=weight;
            const auto local=GoreSkinMesh::vector(m,position)+toVector(m.pos),n=GoreSkinMesh::vector(m,normal);
            if(track)skinSource[i][j]={int(bone),skeleton.nodes[bone].id,weight,local,n};
            if(track && out.palette->valid[bone]) {
                // Project against the same, potentially scaled, palette used for rendering.
                const auto& live=out.palette->world[bone];
                a.position=capture.pose[b.part].inverse()*(live*local);
                a.normal=capture.pose[b.part].getBasis().transpose()*live.getBasis()*n;
            }
            else if(b.drives){a.position=b.offset*local;a.normal=b.offset.getBasis()*n;}
            else {const auto& raw=skeleton.matrices[bone];a.position=capture.pose[b.part].inverse()*(space*(GoreSkinMesh::vector(raw,local)+toVector(raw.pos)));a.normal=capture.pose[b.part].getBasis().transpose()*space.getBasis()*GoreSkinMesh::vector(raw,n);}
        }
        if(total<.5f || total>1.5f)return atomic;for(auto& a:vertices[i].anchors)a.weight/=total;
        if(track)for(auto& a:skinSource[i])a.weight/=total;
    }
    std::vector<ragdoll::SurfaceFace> faces;faces.reserve(src.trianglesCount);
    for(int i=0;i<src.trianglesCount;++i){const auto& t=src.triangles[i];faces.push_back({{t.vertex[0],t.vertex[1],t.vertex[2]}, {}});}
    ++out.compatible;
    if(out.from) {
        if(!out.stream)out.run(vertices,faces,*out.from,wound.part,track && out.fromRef ? &skinSource : nullptr,out.fromRef);
        return atomic;
    }
    auto facing=capture.pose[wound.part].getBasis()*wound.normal;
    if(wound.attempts.finalTry()) {
        // The recorded normal comes from a collision ball or from where the
        // shooter stood and can point along the cloth. Use the direction from
        // the middle of the limb out through the hit instead.
        const auto at=capture.pose[wound.part]*wound.local;
        const auto from=wound.part==ragdoll::Chest || wound.part==ragdoll::Hips || wound.part==ragdoll::Head ? capture.pose[wound.part].getOrigin() :
            capture.pose[wound.part].getOrigin()+(wound.part==ragdoll::LeftForearm ? capture.tips.leftHand : wound.part==ragdoll::RightForearm ? capture.tips.rightHand :
            wound.part==ragdoll::LeftCalf ? capture.tips.leftFoot : wound.part==ragdoll::RightCalf ? capture.tips.rightFoot :
            capture.pose[wound.part+1].getOrigin())*.5f-capture.pose[wound.part].getOrigin()*.5f;
        const auto outward=at-from;if(outward.length2()>.0004f)facing=outward.normalized();
    }
    auto patch=ragdoll::projectBulletPatch(vertices,faces,capture.pose,wound.part,capture.pose[wound.part]*wound.local,
        facing,wound.radius,wound.seed,out.cuts,out.options,track ? &skinSource : nullptr);
    if(patch) {
        const auto distance=(ragdoll::surfacePosition(patch->centre,capture.pose)-capture.pose[wound.part]*wound.local).length2();
        // v0.81: the mesh that needed the least searching wins; a man of several
        // meshes must not get his chest wound on a shoe.
        if(!out.patch || (patch->tier!=out.patch->tier ? patch->tier<out.patch->tier :
           patch->onShotLine!=out.patch->onShotLine ? patch->onShotLine : distance<out.nearest)) {
            out.nearest=distance;out.onLimb=out.limbNode>=0;
            out.patch=std::move(patch);
            if(out.wantStream){out.stream.reset();out.second.reset();out.run(vertices,faces,out.patch->centre,out.patch->part,track ? &skinSource : nullptr,&out.patch->centreRef);}
        }
    }
    return atomic;
}

// Plugin-SDK RenderWare.cpp/rwcore.h: D3D8 RxObjSpace3DVertex, ARGB color.
struct BulletImVertex {Vec3 position,normal;std::uint32_t color;float u=0,v=0;};
static_assert(sizeof(BulletImVertex)==36 && offsetof(BulletImVertex,color)==24);
#ifdef CLASSIC_GTA3
constexpr std::uintptr_t bulletImTransform=0x5B6720,bulletImEnd=0x5B67F0,bulletImRender=0x5B6820;
constexpr std::uintptr_t bulletStateGet=0x5A4410,bulletStateSet=0x5A43C0,bulletVisit=0x59EDD0;
#else
constexpr std::uintptr_t bulletImTransform=0x65AE90,bulletImEnd=0x65AF60,bulletImRender=0x65AF90;
constexpr std::uintptr_t bulletStateGet=0x649BF0,bulletStateSet=0x649BA0,bulletVisit=0x640D00;
#endif
// The clump, and in GTA III with Skin and Bones the head that is not in it. A
// stream of blood stays on the mesh its hole is in.
void visitWoundSources(Ped* ped,WoundSourceCollection& collection) {
#ifdef CLASSIC_GTA3
    const auto head=collection.wound->part==ragdoll::Head || collection.wound->onHead ? separateHead(field<short>(ped,0x5C),*collection.skeleton) : SeparatePiece{};
#endif
    if(!collection.from || !collection.wound->onHead)
        address<Clump* __cdecl(Clump*,AtomicVisitor,void*)>(bulletVisit)(collection.capture->clump,collectBulletPatch,&collection);
#ifdef CLASSIC_GTA3
    if(head.atomic && (!collection.from || collection.wound->onHead)) {
        collection.limbNode=head.node;collectBulletPatch(head.atomic,&collection);collection.limbNode=-1;
    }
#else
    (void)ped;
#endif
}
#include "BloodSink.inl"
unsigned woundLayersDrawn=0;
bool woundDrawBusy=false;   // many wounded bodies in the last frame: fine tissue only up close
void drawBulletWounds(Ped* ped,const ragdoll::Pose* displayed) {
    FrameCostScope frameCost(FrameCost::WoundDraw);
    if(!bulletWoundReady || !goreSettings.enabled || !goreSettings.blood || !goreSettings.shotWounds || !goreRwLive() || !customPoseAllowed(ped))return;
    auto owner=std::find_if(woundedPeds.begin(),woundedPeds.end(),[ped](const auto& p){return p.ped==ped;});
    if(owner==woundedPeds.end())return;if(!woundOwnerValid(*owner) || playerWoundRespawned(*owner)){*owner={};return;}
    ActivePed capture{};capture.ped=ped;capture.clump=owner->clump;capture.handle=owner->handle;
    const auto skeleton=getSkeleton(capture.clump);btTransform space;
    if(!captureModelPose(capture,skeleton,space))return;
    if(displayed){capture.tips=ragdoll::transformPoseTips(capture.pose,*displayed,capture.tips);capture.pose=*displayed;}
    ragdoll::WoundPalette palette;
    if(skeleton.hierarchy && skeleton.count>0 && skeleton.count<=ragdoll::MaxSkinBones) {
        // Capture once per render, before the temporary ragdoll palette is
        // restored. No skin, model or RenderWare pointer survives this call.
        palette.count=skeleton.count;
        for(int i=0;i<palette.count;++i) {
            const auto& m=skeleton.matrices[i];
            palette.tags[i]=skeleton.nodes[i].id;
            palette.valid[i]=capture.bindings[i].drives;
            if(!palette.valid[i])continue;
            const btMatrix3x3 basis(m.right.x,m.up.x,m.at.x,m.right.y,m.up.y,m.at.y,m.right.z,m.up.z,m.at.z);
            palette.world[i]=space*btTransform(basis,toVector(m.pos));
        }
    }
#ifdef CLASSIC_GTA3
    else if(!skeleton.hierarchy && capture.count>0 && capture.count<=ragdoll::MaxSkinBones) {
        // The original GTA III men are separate pieces on a tree of frames.
        palette.count=capture.count;
        for(int i=0;i<palette.count;++i) {
            const auto& node=capture.frames[i];btTransform local;
            palette.tags[i]=i;
            if(node.part>=0){palette.world[i]=capture.pose[node.part];palette.valid[i]=true;}
            else if(node.parent>=0 && node.parent<i && palette.valid[node.parent] && readTransform(node.local,local)) {
                palette.world[i]=palette.world[node.parent]*local;palette.valid[i]=true;
            }
        }
    }
#endif
    const auto now=*address<const std::uint32_t>(gameTime);owner->touched=now;
    ragdoll::CutMask cuts=0;
    bool resting=false;
    auto* limiter=&owner->dripLimiter;
    for(const auto& active:activePeds)if(active && !active->orphan && active->ped==ped && active->handle==owner->handle) {
        cuts=active->cuts;
        resting=!active->living && active->stage==Stage::Retained;
        limiter=&active->dripLimiter;
        break;
    }
    const auto get=[](unsigned s,void* p){return address<int __cdecl(unsigned,void*)>(bulletStateGet)(s,p);};
    const auto set=[](unsigned s,void* p){return address<int __cdecl(unsigned,void*)>(bulletStateSet)(s,p);};
    constexpr std::array<unsigned,12> states{1,3,4,6,7,8,9,10,11,12,14,20};
    ragdoll::RenderStateScope restore(states,get,set);
    set(1,nullptr);set(6,reinterpret_cast<void*>(1));set(8,nullptr);set(12,reinterpret_cast<void*>(1));
    set(10,reinterpret_cast<void*>(5));set(11,reinterpret_cast<void*>(6));set(7,reinterpret_cast<void*>(2));set(20,reinterpret_cast<void*>(1));
    void* tissueRaster=goreWoundTexture.raster();
    // v0.73: streams are for NPCs.
    const bool streaming=goreSettings.bloodStreams && !owner->player;
    // Fine tissue is under a pixel across the street, and half of all the wound
    // layers drawn in a big fight. Same for the thin runs, farther out.
    float away2=0;
    if(!owner->player)if(auto* viewer=address<Ped* __cdecl()>(getPlayer)();viewer && accessible(viewer,0x40))
        away2=(capture.pose[ragdoll::Chest].getOrigin()-toVector(field<Vec3>(viewer,0x34))).length2();
    const bool showDetail=away2<(woundDrawBusy ? 9.f*9.f : 17.f*17.f),showStreams=away2<(woundDrawBusy ? 22.f*22.f : 38.f*38.f),showStains=away2<45.f*45.f;
    // The depth buffer gets coarser with distance and a hole 2 mm above the
    // cloth would flicker. 2 mm more for every 6 m is never as much as a pixel.
    const int farStep=std::min(7,static_cast<int>(std::sqrt(std::max(0.f,away2))/6.f));
    static std::vector<ragdoll::BloodStreamVertex> ribbon;static std::vector<std::uint16_t> ribbonIndices;
    static std::vector<BulletImVertex> ribbonDrawn;
    static BloodSink stains,tissue;stains.clear();tissue.clear();
    ribbon.clear();ribbonIndices.clear();
    const auto drawRibbons=[&] {
        if(!ribbonIndices.empty()) {
            ribbonDrawn.clear();ribbonDrawn.reserve(ribbon.size());
            for(const auto& v:ribbon)ribbonDrawn.push_back({toRwVector(v.position+v.normal*(.002f*farStep)),toRwVector(v.normal),
                (static_cast<std::uint32_t>(v.color[3])<<24)|(static_cast<std::uint32_t>(v.color[0])<<16)|(static_cast<std::uint32_t>(v.color[1])<<8)|v.color[2]});
            set(1,nullptr);
            if(address<void* __cdecl(BulletImVertex*,unsigned,RwMatrix*,unsigned)>(bulletImTransform)(ribbonDrawn.data(),static_cast<unsigned>(ribbonDrawn.size()),nullptr,24u)) {
                ragdoll::inTriangleParts(static_cast<int>(ribbonIndices.size()),[&](int from,int some){address<int __cdecl(unsigned,const std::uint16_t*,int)>(bulletImRender)(3u,ribbonIndices.data()+from,some);});
                address<int __cdecl()>(bulletImEnd)();
            }
        }
        ribbon.clear();ribbonIndices.clear();
    };
    // Blood that reaches a hem or a hand falls from there.
    float lowest=BT_LARGE_FLOAT;
    for(const auto& bone:capture.pose)lowest=std::min(lowest,float(bone.getOrigin().z()));
    if(std::isfinite(capture.tips.leftFoot.z()) && std::isfinite(capture.tips.rightFoot.z()))
        lowest=std::min({lowest,float(capture.tips.leftFoot.z()),float(capture.tips.rightFoot.z())});
    const float underfoot=lowest-.08f;
    for(auto& wound:owner->wounds) {
        if(!wound.patch && wound.attempts.ready(now) && frameWork.buildWound()) {
            PerformanceScope cost(PerfArea::Wound);
            WoundSourceCollection collection{&capture,&skeleton,&wound,cuts};collection.options=wound.attempts.begin(now);
            collection.wantStream=streaming;collection.streamSeed=wound.seed;collection.streamLength=woundStreamLength(wound);
            if(palette.count)collection.palette=&palette;
            collection.options.shot=capture.pose[wound.part].getBasis()*wound.localShot;
            collection.options.always=true;collection.options.raised=!owner->player;
            visitWoundSources(ped,collection);
            wound.patch=std::move(collection.patch);wound.onHead=collection.onLimb;
            wound.layers={};wound.drawn={};
            if(wound.patch && wound.patch->part!=wound.part) {
                // The bullet's line met the cloth of the next part first.
                const auto& carrier=capture.pose[wound.patch->part];
                wound.localShot=carrier.getBasis().transpose()*(capture.pose[wound.part].getBasis()*wound.localShot);
                wound.normal=carrier.getBasis().transpose()*(capture.pose[wound.part].getBasis()*wound.normal);
                wound.local=carrier.inverse()*ragdoll::surfacePosition(wound.patch->centre,capture.pose);
                wound.part=wound.patch->part;
            }
            if(wound.patch && streaming) {
                wound.streamTry=now;
                if(const unsigned added=collection.store(wound,now))liquidStats.streams+=added;
                else ++liquidStats.noStream;
            }
            char message[250];
            if(wound.patch)std::snprintf(message,sizeof(message),"Bullet wound attached: model %d part %u, %u stain / %u tissue triangles, %.1f cm correction, %s, attempt %u; slow bleeding.\r\n",owner->model,static_cast<unsigned>(wound.part),static_cast<unsigned>(wound.patch->indices.size()/3),static_cast<unsigned>(wound.patch->detailIndices.size()/3),wound.patch->snapDistance*100.f,wound.patch->tier>=3 ? "nearest cloth" : wound.patch->onShotLine ? "shot line" : "close by",wound.attempts.count);
            else std::snprintf(message,sizeof(message),"Bullet wound %s: model %d part %u, %u/%u compatible meshes, attempt %u; bleeding retained.\r\n",wound.attempts.count<ragdoll::BulletPatchAttempts::slowLimit ? "pending" : "surface unavailable",owner->model,static_cast<unsigned>(wound.part),collection.compatible,collection.atomics,wound.attempts.count);
            if(owner->player && wound.patch && wound.patch->skin.active()) {
                std::snprintf(message,sizeof(message),"Player wound attached: model %d part %u, %s, %.1f cm correction, attempt %u/4.\r\n",
                    owner->model,static_cast<unsigned>(wound.part),wound.patch->onShotLine ? "shot line" : "surface fallback",
                    wound.patch->snapDistance*100.f,wound.attempts.count);
            }
            log(message);
            if(wound.patch && wound.patch->skin.active()) {
                static std::array<bool,2> reported{};auto& told=reported[owner->player ? 0 : 1];
                if(!told){log(owner->player ? "Player wound tracking: live skin triangles and drip origin active.\r\n" :
                    "NPC wound tracking: holes, stains and streams follow the live clothes.\r\n");told=true;}
            }
        }
        ragdoll::WoundLocation centre;
        bool tracked=wound.patch && wound.patch->skin.active();
        bool hidden=false;
        if(tracked) {
            auto& skin=wound.patch->skin;
            if(!skin.update(palette) || !skin.locate(skin.centre,centre)) {
                if(owner->player)continue;
                // A bone of this cloth is hidden (a shot-off head) or unreadable
                // in this frame: carry the wound on its body part as before.
                tracked=false;hidden=wound.part==ragdoll::Head;
            }
        }
        if(wound.patch && !tracked)centre={ragdoll::surfacePosition(wound.patch->centre,capture.pose),ragdoll::surfaceNormal(wound.patch->centre,capture.pose)};
        for(auto& stream:wound.streams)if(stream.skin.active())stream.skin.update(palette);
        const float woundAge=(now-wound.bleed.born)*.001f;
        if(streaming && wound.patch && woundAge<goreSettings.woundBleedSeconds && wound.streams.size()<5 && now-wound.streamTry>=900u &&
           (wound.streams.empty() || ragdoll::bloodStreamTurned(wound.streams.back(),capture.pose,wound.part)) &&
           ragdoll::bulletBindingVisible(wound.patch->centre,wound.part,cuts) && frameWork.buildWound()) {
            // It fell, rolled or sat down while still bleeding: run the new way.
            PerformanceScope cost(PerfArea::Wound);
            wound.streamTry=now;
            WoundSourceCollection collection{&capture,&skeleton,&wound,cuts};
            if(palette.count)collection.palette=&palette;
            if(wound.patch->skin.active())collection.fromRef=&wound.patch->centreRef;
            collection.from=&wound.patch->centre;collection.streamSeed=wound.seed+static_cast<std::uint32_t>(wound.streams.size()+1)*7919u;
            collection.streamLength=woundStreamLength(wound);
            visitWoundSources(ped,collection);
            if(const unsigned added=collection.store(wound,now)){liquidStats.streams+=added;liquidStats.redirected+=added;}
            else ++liquidStats.noStream;
        }
        std::optional<btVector3> tip;
        if(!wound.streams.empty() && !ragdoll::bloodStreamTurned(wound.streams.back(),capture.pose,wound.part))
            tip=ragdoll::bloodStreamTip(wound.streams.back(),capture.pose,(now-wound.streams.back().born)*.001f,cuts,wound.part);
        if(wound.pulse.active && wound.patch && !owner->player && fragmentRendererActive) {
            const auto from=centre.position;
            // How fast the wound itself is moving, so a rope trails behind.
            const float gap=(now-wound.lastPointAt)*.001f;
            const auto carried=wound.lastPointAt && gap>.004f && gap<.25f ? (from-wound.lastPoint)/gap : btVector3(0,0,0);
            if(now!=wound.lastPointAt){wound.lastPoint=from;wound.lastPointAt=now;}
            if(!ragdoll::bulletBindingVisible(wound.patch->centre,wound.part,cuts))wound.pulse.active=false;
            else if(const float strength=wound.pulse.beat(now,wound.seed);strength>0.f) {
                liquidDrops.spurt(from,centre.normal,carried,underfoot,strength,goreSettings.bloodAmount,wound.seed+now);
                ++liquidStats.beats;
            }
        }
        // A deferred/unsupported surface must not suppress the independent
        // wound clock. Draw no floating patch; keep its drops and ground pool.
        if(goreSettings.slowBleeding && (!wound.patch || ragdoll::bulletBindingVisible(wound.patch->centre,wound.patch->part,cuts)) &&
           wound.bleed.drip(now,goreSettings.woundBleedSeconds,goreSettings.bleedRatePercent,*limiter)) {
            if(tip)++liquidStats.fromTip;
            const auto p=tip ? *tip : wound.patch ? centre.position : capture.pose[wound.part]*wound.local;
            const auto n=tip ? btVector3(0,0,-1) : wound.patch ? centre.normal : capture.pose[wound.part].getBasis()*wound.normal;
            bleedAtWound(p+n*.003f,now,wound.seed|1u,owner->handle,resting);
        }
        if(!wound.patch || hidden)continue;
        if(showStreams)for(const auto& stream:wound.streams) {
            if(ribbon.size()>340)drawRibbons();   // stays below the index count the stains already draw
            ragdoll::buildBloodStream(stream,capture.pose,(now-stream.born)*.001f,cuts,wound.part,float(goreSettings.bloodDrySeconds),ribbon,ribbonIndices);
        }
        auto& patch=*wound.patch;const float age=(now-wound.bleed.born)*.001f;
        const auto drawLayer=[&](const std::vector<ragdoll::BulletPatchVertex>& vertices,
                                 const std::vector<std::uint16_t>& indices,bool detail) {
            if(vertices.empty() || indices.empty())return;
            const bool textured=detail && tissueRaster;
            auto& cache=wound.layers[detail ? 1 : 0];
            auto& drawn=wound.drawn[detail ? 1 : 0];
            const unsigned changed=ragdoll::updateBulletLayer(cache,vertices,indices,capture.pose,patch.part,cuts,age,patch.seed,detail,textured,goreSettings.liquidBlood,
                tracked ? &patch.skin : nullptr,patch.radius);
            if(cache.kept.empty())return;
            if((changed & 3u) || drawn.size()!=vertices.size() || wound.farStep[detail ? 1 : 0]!=farStep) {
                wound.farStep[detail ? 1 : 0]=farStep;
                drawn.clear();drawn.reserve(vertices.size());
                for(std::size_t i=0;i<vertices.size();++i) {
                    const auto& p=cache.positions[i];const auto& n=cache.normals[i];
                    if(!std::isfinite(p.length2()) || !std::isfinite(n.length2()) || n.length2()<.0001f){drawn.clear();return;}
                    const auto& c=cache.colours[i];
                    const std::uint32_t color=(static_cast<std::uint32_t>(c[3])<<24)|(static_cast<std::uint32_t>(c[0])<<16)|(static_cast<std::uint32_t>(c[1])<<8)|c[2];
                    drawn.push_back({toRwVector(p+n*(.002f*farStep)),toRwVector(n),color,vertices[i].u,vertices[i].v});
                }
            }
            if(drawn.empty())return;
            // All stains of a body go out together, then all its open tissue.
            auto& sink=detail ? tissue : stains;
            const auto first=sink.open(drawn.size());
            sink.vertices.insert(sink.vertices.end(),drawn.begin(),drawn.end());
            for(const auto i:cache.kept)sink.indices.push_back(static_cast<std::uint16_t>(first+i));
        };
        if(showStains)drawLayer(patch.vertices,patch.indices,false);
        if(showDetail)drawLayer(patch.detail,patch.detailIndices,true);
    }
    if(!stains.vertices.empty()){set(1,nullptr);woundLayersDrawn+=static_cast<unsigned>(stains.parts.size());stains.send(24u);}
    if(!tissue.vertices.empty()) {
        set(1,tissueRaster);
        if(tissueRaster){set(3,reinterpret_cast<void*>(3));set(4,reinterpret_cast<void*>(3));set(9,reinterpret_cast<void*>(2));}
        woundLayersDrawn+=static_cast<unsigned>(tissue.parts.size());tissue.send(tissueRaster ? 25u : 24u);
    }
    drawRibbons();
}
void renderNativeWounded(Ped* ped){originalRender(ped);drawBulletWounds(ped,nullptr);}
