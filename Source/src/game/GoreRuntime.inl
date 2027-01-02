struct GoreAtomicCollection {
    const SkeletonView* skeleton;
    std::vector<Atomic*> atomics;
    bool overflow=false;
};
Atomic* __cdecl collectGoreAtomic(Atomic* atomic,void* data) {
    auto& collection=*static_cast<GoreAtomicCollection*>(data);
#ifdef CLASSIC_GTA3
    constexpr std::uintptr_t hierarchyGetter=0x5B1070;
#else
    constexpr std::uintptr_t hierarchyGetter=0x649950;
#endif
    if (accessible(atomic,0x70) && address<HAnimHierarchy* __cdecl(const Atomic*)>(hierarchyGetter)(atomic)==collection.skeleton->hierarchy) {
        if (collection.atomics.size()<4) collection.atomics.push_back(atomic);
        else collection.overflow=true;
    }
    return atomic;
}

#ifdef CLASSIC_GTA3
struct RigidGoreCollection {
    ActivePed* target;ragdoll::CutMask cuts;
    struct Item{Atomic* atomic;ragdoll::SkinBinding binding;};std::vector<Item> items;
};
Atomic* __cdecl collectRigidGoreAtomic(Atomic* atomic,void* data) {
    auto& collection=*static_cast<RigidGoreCollection*>(data);auto& target=*collection.target;
    if(!accessible(atomic,0x70))return atomic;
    Frame* frame=nullptr;std::memcpy(&frame,reinterpret_cast<const std::byte*>(atomic)+4,4);
    int node=-1;for(int i=0;i<target.count;++i)if(target.frames[i].frame==frame){node=i;break;}
    std::vector<int> path;
    while(node>=0 && target.frames[node].part<0){path.push_back(node);node=target.frames[node].parent;}
    if(node<0)return atomic;
    const auto part=static_cast<ragdoll::Part>(target.frames[node].part);
    // Retain the parent-side geometry too: its real joint opening needs a
    // wound surface just as the detached rigid atomic does.
    btTransform offset=btTransform::getIdentity();
    for(auto i=path.rbegin();i!=path.rend();++i){btTransform local;if(!readTransform(target.frames[*i].local,local))return atomic;offset*=local;}
    if(collection.items.size()<32)collection.items.push_back({atomic,{part,offset,true}});
    return atomic;
}
#endif

struct WoundBloodSource {btVector3 point,normal;};
WoundBloodSource woundBloodSource(const ActivePed& target,ragdoll::Part root,bool fragment) {
    if(target.goreGraphics)for(const auto& cap:target.goreGraphics->caps)if(cap->root==root && cap->fragment==fragment) {
        const auto& transform=target.pose[cap->anchor];const auto normal=transform.getBasis()*cap->normalInAnchor;
        return {transform*cap->offset.getOrigin()+normal*.0015f,normal};
    }
    const auto parent=ragdoll::boneParents[root];
    return fragment ? WoundBloodSource{target.pose[root].getOrigin(),target.pose[root].getBasis()*target.cutLimbNormals[root]} :
        WoundBloodSource{target.pose[parent]*target.cutSockets[root],target.pose[parent].getBasis()*target.cutBodyNormals[root]};
}
void prepareGore(ActivePed& target,const SkeletonView& skeleton) {
    const auto cuts=static_cast<ragdoll::CutMask>((target.requestedCuts|target.cuts)&ragdoll::allowedCuts);
    const auto added=static_cast<ragdoll::CutMask>(cuts&~target.cuts);
    if (!added || target.living || target.player || !goreEligible(target.ped) ||
        !goreSettings.dismember || !goreNativeReady || !goreRwLive()) return;
    unsigned bodies=0;
    for (const auto& active:activePeds) if (active && active->goreGraphics) ++bodies;
    if (!target.goreGraphics && bodies>=goreSettings.maxBodies) {
        target.requestedCuts=target.cuts;
        log("Gore body budget reached; keeping blood and the intact ragdoll.\r\n");
        return;
    }
    if(!frameWork.buildGore())return;
#ifdef CLASSIC_GTA3
    if(ragdoll::needScenePass(goreSettings.lazyScene,fragmentRendererActive,fragmentRendererTried,false,true))
        installFragmentRenderer();
#endif
    PerformanceScope cost(PerfArea::Gore);
    const auto originalHead=target.pose[ragdoll::Head];
    ragdoll::SkinBinding originalHeadBinding;
    int headIndex=-1;
    if (added&ragdoll::cutBit(ragdoll::Head)) {
        if (!target.hasCalibration && target.goreHead) {
            target.pose[ragdoll::Head]=*target.goreHead;
            target.pose[ragdoll::Head].getOrigin()+=toVector(field<Vec3>(target.ped,0x34))-target.goreHeadRoot;
        }
        if (skeleton.hierarchy) {
            headIndex=ragdoll::skinNodeIndex(skeleton.nodes,skeleton.count,
                skeleton.layout==ragdoll::SkinLayout::GtaIII ? 9 : 5);
            if (headIndex>=0) {
                originalHeadBinding=target.bindings[headIndex];
                target.bindings[headIndex]={ragdoll::Head,btTransform::getIdentity(),true};
            }
        }
    }
    const auto fail=[&] {
        target.requestedCuts=target.cuts;
        target.pose[ragdoll::Head]=originalHead;
        if (headIndex>=0) target.bindings[headIndex]=originalHeadBinding;
        log("Gore mesh unsupported or allocation failed; retaining the intact ragdoll.\r\n");
    };
    auto graphics=std::make_unique<GoreGraphics>();
    if (skeleton.hierarchy) {
        GoreAtomicCollection collection{&skeleton};
#ifdef CLASSIC_GTA3
        constexpr std::uintptr_t visit=0x59EDD0;
#else
        constexpr std::uintptr_t visit=0x640D00;
#endif
        address<Clump* __cdecl(Clump*,AtomicVisitor,void*)>(visit)(target.clump,collectGoreAtomic,&collection);
        if (collection.overflow || collection.atomics.empty()) {
            log("Gore collection rejected: no matching skin atomics or more than four atomics.\r\n"); fail(); return;
        }
        bool openNeck=false;
#ifdef CLASSIC_GTA3
        // Head and hands of Skin and Bones: fields of its model info, bones and cuts.
        struct Piece {ragdoll::Part cut;unsigned field;int tag;SeparatePiece found{};};
        std::array<Piece,3> separate{{{ragdoll::Head,0x48,9},{ragdoll::LeftUpperArm,0x4C,15},{ragdoll::RightUpperArm,0x50,12}}};
        for(auto& piece:separate)if(cuts&ragdoll::cutBit(piece.cut))
            piece.found=separatePiece(field<short>(target.ped,0x5C),skeleton,piece.field,piece.tag);
        openNeck=separate[0].found.atomic!=nullptr;
#endif
        for (auto* atomic:collection.atomics) {
            const GoreSkinMesh* previous=nullptr;
            if(target.goreGraphics)for(const auto& old:target.goreGraphics->meshes)if(old->atomic==atomic){previous=old.get();break;}
            auto mesh=buildGoreSkinMesh(atomic,field<short>(target.ped,0x5C),skeleton,target.bindings,target.pose,cuts,previous,nullptr,openNeck);
            if (!mesh) { fail(); return; }
            graphics->meshes.push_back(std::move(mesh));
        }
#ifdef CLASSIC_GTA3
        for(const auto& piece:separate)if(piece.found.atomic) {
            const GoreSkinMesh* previous=nullptr;
            if(target.goreGraphics)for(const auto& old:target.goreGraphics->meshes)if(old->atomic==piece.found.atomic){previous=old.get();break;}
            const auto binding=target.bindings[piece.found.node];
            // A cut hand is worth less than the whole cut: without it the arm still comes off.
            const bool head=piece.cut==ragdoll::Head;
            if(!head && !binding.drives)continue;
            auto mesh=buildGoreSkinMesh(piece.found.atomic,field<short>(target.ped,0x5C),skeleton,target.bindings,target.pose,cuts,previous,&binding);
            if(!mesh){if(!head)continue;fail();return;}
            mesh->slot=piece.found.slot;graphics->meshes.push_back(std::move(mesh));
            log(head ? "Separate head of Skin and Bones used for the cut.\r\n" : "Separate hand of Skin and Bones goes with the arm.\r\n");
        }
#endif
        if((graphics->visibleParts()&added)!=added) {
            log("Cut cancelled: the model has no visible faces for a requested fragment.\r\n");fail();return;
        }
    }
#ifdef CLASSIC_GTA3
    else if(fragmentRendererActive) {
        RigidGoreCollection collection{&target,cuts};
        address<Clump* __cdecl(Clump*,AtomicVisitor,void*)>(0x59EDD0)(target.clump,collectRigidGoreAtomic,&collection);
        for(const auto& item:collection.items) {
            const GoreSkinMesh* previous=nullptr;
            if(target.goreGraphics)for(const auto& old:target.goreGraphics->meshes)if(old->atomic==item.atomic){previous=old.get();break;}
            auto mesh=buildGoreSkinMesh(item.atomic,field<short>(target.ped,0x5C),skeleton,target.bindings,target.pose,cuts,previous,&item.binding);
            if(!mesh){fail();return;}graphics->meshes.push_back(std::move(mesh));
        }
        if((graphics->visibleParts()&added)!=added){log("Rigid cut cancelled: no retained fragment faces.\r\n");fail();return;}
    }
#endif
    for(const auto root:ragdoll::severRoots)if(added&ragdoll::cutBit(root)) {
        const auto parent=ragdoll::boneParents[root];
        auto axis=root==ragdoll::Head ? target.pose[root].getOrigin()-target.pose[parent].getOrigin() :
            target.pose[static_cast<ragdoll::Part>(root+1)].getOrigin()-target.pose[root].getOrigin();
        if(axis.length2()<.0001f)axis=btVector3(0,0,1);else axis.normalize();
        target.cutSockets[root]=target.pose[parent].inverse()*target.pose[root].getOrigin();
        target.cutBodyNormals[root]=target.pose[parent].getBasis().transpose()*axis;
        target.cutLimbNormals[root]=target.pose[root].getBasis().transpose()*(-axis);
    }
    std::vector<ragdoll::WoundSite> sites;
    for(const auto root:ragdoll::severRoots)if(cuts&ragdoll::cutBit(root)) {
        const auto parent=ragdoll::boneParents[root];
        sites.push_back({root,target.pose[parent]*target.cutSockets[root],target.pose[root].getOrigin(),
            target.pose[parent].getBasis()*target.cutBodyNormals[root],target.pose[root].getBasis()*target.cutLimbNormals[root],
            root==ragdoll::Head ? 0.f : (target.pose[static_cast<ragdoll::Part>(root+1)].getOrigin()-target.pose[root].getOrigin()).length()});
    }
    unsigned modelFills=0,rejectedOpenings=0;
    if(goreSettings.woundCaps)for(const auto& mesh:graphics->meshes)for(const auto& loop:mesh->boundaries) {
        if(graphics->caps.size()>=24)break;
        std::vector<btVector3> rim;for(const auto index:loop.vertices)rim.push_back(mesh->positionInPose(index,target.pose,target.bindings));
        const auto matched=ragdoll::matchWoundBoundary(rim,loop.island,loop.modelOpening,sites);
        if(!matched){rejectedOpenings+=loop.modelOpening;continue;}
        const auto root=*matched;
        auto cap=std::make_unique<GoreCap>();cap->skin=mesh.get();cap->boundary=loop.vertices;
        cap->root=root;cap->fragment=loop.island>0;
        cap->detailSeed=static_cast<std::uint32_t>(target.handle)^(static_cast<unsigned>(root)*0x85ebca6bu)^(cap->fragment ? 0x9e3779b9u : 0u);
        cap->anchor=loop.island>0 ? root : ragdoll::boneParents[root];
        cap->normalInAnchor=loop.island>0 ? target.cutLimbNormals[root] : target.cutBodyNormals[root];
        if(cap->build(target.pose)){modelFills+=loop.modelOpening;graphics->caps.push_back(std::move(cap));}
        else log("Wound rim could not be filled; leaving that seam open.\r\n");
    }
    ragdoll::CutMask bodyCaps=0,fragmentCaps=0;
    for(const auto& cap:graphics->caps)(cap->fragment ? fragmentCaps : bodyCaps)|=ragdoll::cutBit(cap->root);
    char capMessage[240];std::snprintf(capMessage,sizeof(capMessage),"Mesh-bound wound fills: %u; %u recovered model openings; %u unrelated openings skipped; layered flesh and bone. Model %d cuts 0x%X body caps 0x%X fragment caps 0x%X.\r\n",static_cast<unsigned>(graphics->caps.size()),modelFills,rejectedOpenings,field<short>(target.ped,0x5C),static_cast<unsigned>(cuts),static_cast<unsigned>(bodyCaps),static_cast<unsigned>(fragmentCaps));
    log(capMessage);
    if(goreSettings.woundCaps && ((bodyCaps&cuts)!=cuts || (fragmentCaps&cuts)!=cuts))
        log("Wound coverage incomplete: a severed branch still has no supported body or fragment rim.\r\n");
    target.goreGraphics=std::move(graphics);
    target.cuts=target.requestedCuts=cuts;
    target.fragmentTouched=*address<const std::uint32_t>(gameTime);
    target.bleedClock={}; target.bleedAt=*address<const std::uint32_t>(gameTime);
    if (target.physics) target.physics->detach(cuts);
    else target.pendingCutKick|=added;
    for(const auto root:ragdoll::severRoots)if(added&ragdoll::cutBit(root)) {
        for(const bool fragment:{false,true}){const auto source=woundBloodSource(target,root,fragment);emitGoreBlood(source.point,source.normal*.65f+target.impact.direction*.35f,
            // A blast tears several bodies at once and they share one budget of particles.
            (goreSettings.tornBlood && target.impact.kind==ragdoll::ImpactKind::Explosion ? 2u : 4u)*goreSettings.multiplier);}
    }
    beginTornBlood(target,added,*address<const std::uint32_t>(gameTime));
    log("Gore committed: separated mesh, broken physical joints, and wound caps.\r\n");
}

void tickGoreBlood(ActivePed& target,std::uint32_t now) {
    tickTornBlood(target,now);
    const auto rate=goreSettings.bleedRatePercent;
    if(!goreSettings.blood || !rate)return;
    const auto key=static_cast<std::uint32_t>(target.handle)*2654435761u;
    for(unsigned i=0;i<target.shotWounds.size();++i) {
        auto& wound=target.shotWounds[i];
        if(!wound.valid)continue;
        if(now-wound.bleed.born>=goreSettings.bleedSeconds*1000) {wound.valid=false;continue;}
        if(target.orphan && (!target.goreGraphics || !ragdoll::goreIsland(wound.part,target.goreGraphics->visibleParts())))continue;
        if(wound.bleed.drip(now,goreSettings.bleedSeconds,rate,target.dripLimiter))
            bleedAtWound(target.pose[wound.part]*wound.local,now,(key^((i+1u)*0x85ebca6bu))|1u,target.handle,target.stage==Stage::Retained);
    }
    if(!target.cuts || target.bleedClock.age>=goreSettings.bleedSeconds)return;
    // Resolve only the selected source when a drop is due. This avoids sampling
    // every wound surface and allocating a source list on every simulation tick.
    unsigned sources=0;
    for(const auto root:ragdoll::severRoots)if(target.cuts&ragdoll::cutBit(root))sources+=goreSettings.tornBlood ? (target.orphan ? 0u : 1u) : target.orphan ? 1u : 2u;   // torn pieces bleed by themselves
    const auto elapsed=now-target.bleedAt;target.bleedAt=now;
    if(!sources || !target.bleedClock.advance(elapsed*.001f,sources,goreSettings.bleedSeconds,8,rate*.01f) ||
       !target.dripLimiter.admit(now,rate))return;
    const unsigned which=target.nextCutDrip++%sources;
    unsigned index=0;
    for(const auto root:ragdoll::severRoots)if(target.cuts&ragdoll::cutBit(root)) {
        for(bool fragment:{false,true}) {
            if((target.orphan && !fragment) || (goreSettings.tornBlood && fragment))continue;
            if(index++!=which)continue;
            const auto source=woundBloodSource(target,root,fragment);
            const auto trail=key^((which+1u)*0x9e3779b9u);
            bleedAtWound(source.point,now,trail|1u,target.handle,target.stage==Stage::Retained);
            return;
        }
    }
}

std::optional<btTransform> goreBoneAtHit(Ped* ped,ragdoll::Part part) {
    for (const auto& active:activePeds) if (active && active->ped==ped && active->simulationStarted)
        return active->pose[part];
    ActivePed snapshot;
    snapshot.ped=ped; snapshot.clump=field<Clump*>(ped,0x4C);
    const auto skeleton=getSkeleton(snapshot.clump); btTransform space;
    if (captureModelPose(snapshot,skeleton,space)) return snapshot.pose[part];
    return std::nullopt;
}
