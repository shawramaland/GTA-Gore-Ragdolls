struct SkeletonView {
    HAnimHierarchy* hierarchy = nullptr;
    RwMatrix* matrices = nullptr;
    const HAnimNode* nodes = nullptr;
    Frame* parent = nullptr;
    int count = 0;
    bool skinned = false;
    ragdoll::SkinLayout layout = ragdoll::SkinLayout::ViceCity;
};

Atomic* __cdecl findSkeleton(Atomic* atomic, void* data) {
#ifdef CLASSIC_GTA3
    const auto getHierarchy = address<HAnimHierarchy* __cdecl(const Atomic*)>(0x5B1070);
#else
    const auto getHierarchy = address<HAnimHierarchy* __cdecl(const Atomic*)>(0x649950);
    const auto getMatrices = address<RwMatrix* __cdecl(HAnimHierarchy*)>(0x646370);
#endif
    if (!accessible(atomic, 0x70) || *reinterpret_cast<const unsigned char*>(atomic) != 1) return atomic;
    auto* hierarchy = getHierarchy(atomic);
    auto& result = *static_cast<SkeletonView*>(data);
    if (hierarchy) result.skinned = true;
    if (!accessible(hierarchy, 0x2C) ||
        hierarchy->count < static_cast<int>(ragdoll::PartCount) || hierarchy->count > maxBones) {
        return atomic;
    }

    const auto count = hierarchy->count;
#ifdef CLASSIC_GTA3
    // GTA III's RW 3.3 hierarchy contains the legacy interpolator fields.
    // Skin and Bones uses this native palette rather than the dummy frames.
    if (!accessible(hierarchy, 0x38)) return atomic;
    RwMatrix* matrices;
    std::memcpy(&matrices, reinterpret_cast<const std::byte*>(hierarchy) + 0x28, sizeof(matrices));
#else
    auto* matrices = getMatrices(hierarchy);
#endif
    if (reinterpret_cast<std::uintptr_t>(matrices) % alignof(RwMatrix) ||
        !accessible(matrices, count * sizeof(RwMatrix), true)) return atomic;

    // The bundled SDK header includes legacy animation fields that may be
    // absent in the game. Anchor the node and frame fields to the matrix
    // pointer returned by RenderWare before reading either layout.
    const auto* base = reinterpret_cast<const std::byte*>(hierarchy);
    for (std::size_t offset : {0x08u, 0x28u}) {
        if (!accessible(hierarchy, offset + 4 * sizeof(void*))) continue;
        RwMatrix* fieldMatrices;
        std::memcpy(&fieldMatrices, base + offset, sizeof(fieldMatrices));
        if (fieldMatrices != matrices) continue;
        const HAnimNode* nodes;
        Frame* parent;
        std::memcpy(&nodes, base + offset + 2 * sizeof(void*), sizeof(nodes));
        std::memcpy(&parent, base + offset + 3 * sizeof(void*), sizeof(parent));
        if (!accessible(nodes, count * sizeof(HAnimNode))) continue;
        auto layout = ragdoll::SkinLayout::ViceCity;
#ifdef CLASSIC_GTA3
        if (ragdoll::matchesSkinLayout(nodes, count, ragdoll::SkinLayout::GtaIII))
            layout = ragdoll::SkinLayout::GtaIII;
        else
#endif
        if (!ragdoll::matchesSkinLayout(nodes, count, layout)) continue;
        result = {hierarchy, matrices, nodes, parent, count, true, layout};
        return nullptr;
    }
    return atomic;
}

SkeletonView getSkeleton(Clump* clump) {
    SkeletonView skeleton;
    // RwObject.type is the first byte; only a RenderWare clump has type 2.
    if (accessible(clump, 0x28) && *reinterpret_cast<const unsigned char*>(clump) == 2) {
#ifdef CLASSIC_GTA3
        const auto visit = address<Clump* __cdecl(Clump*, AtomicVisitor, void*)>(0x59EDD0);
#else
        const auto visit = address<Clump* __cdecl(Clump*, AtomicVisitor, void*)>(0x640D00);
#endif
        visit(clump, findSkeleton, &skeleton);
    }
    return skeleton;
}

bool matrixSpace(const SkeletonView& skeleton, btTransform& space) {
    if (!(skeleton.hierarchy->flags & localSpaceMatrices)) {
        space.setIdentity();
        return true;
    }
    if (!accessible(skeleton.parent, 0x90) ||
        *reinterpret_cast<const unsigned char*>(skeleton.parent) != 0) return false;
#ifdef CLASSIC_GTA3
    const auto getLtm = address<const RwMatrix* __cdecl(Frame*)>(0x5A1CE0);
#else
    const auto getLtm = address<const RwMatrix* __cdecl(Frame*)>(0x644D80);
#endif
    const auto* matrix = getLtm(skeleton.parent);
    return accessible(matrix, sizeof(*matrix)) && readTransform(*matrix, space);
}

#ifndef CLASSIC_GTA3
struct WeaponDrawScope {
    Ped* ped;
    RwMatrix* hand = nullptr;
    RwMatrix saved{};
    int handle=-1,count=0;
    Clump* clump=nullptr;
    HAnimHierarchy* hierarchy=nullptr;
    RwMatrix* matrices=nullptr;
};
thread_local WeaponDrawScope* weaponDraw = nullptr;

void __fastcall pedRenderScopeHook(Ped* ped, void*) {
    if (!customPoseAllowed(ped)) { originalPedRender(ped); return; }
    WeaponDrawScope scope{ped};
    auto* previous = weaponDraw;
    weaponDraw = &scope;
    originalPedRender(ped);
    if (scope.hand && *address<void*>(pedPool) && address<Ped* __cdecl(int)>(getPedByHandle)(scope.handle)==ped &&
        accessible(ped,0x50) && field<Clump*>(ped,0x4C)==scope.clump) {
        const auto current=getSkeleton(scope.clump);
        if(current.hierarchy==scope.hierarchy && current.matrices==scope.matrices && current.count==scope.count &&
            accessible(scope.hand,sizeof(*scope.hand),true))*scope.hand=scope.saved;
    }
    weaponDraw = previous;
}

void ensureWeaponScope(Ped* ped) {
    if (weaponScopeActive) return;
    const auto* vtable = field<const std::uintptr_t*>(ped, 0);
    if (!accessible(vtable, 14 * sizeof(*vtable))) return;
    const auto entry = vtable[13];
    // CPed's existing render call is inside this method. Reject a player's or
    // another plugin's different override instead of hooking an unrelated slot.
    if (entry >= renderCall || renderCall - entry > 0x180 || !imageCode(entry, 5)) return;
    static std::uintptr_t attempted = 0;
    if (attempted == entry) return;
    attempted = entry;
    void* trampoline = nullptr;
    if (MH_CreateHook(address<void>(entry), reinterpret_cast<void*>(&pedRenderScopeHook), &trampoline) != MH_OK) return;
    originalPedRender = reinterpret_cast<Render>(trampoline);
    weaponScopeActive = enableHook(address<void>(entry)) == MH_OK;
    if (weaponScopeActive) log("Pedestrian and weapon render share the ragdoll pose.\r\n");
}
#else
// v0.84. Skin and Bones (iii_anim) skins only the body. Head and hands are plain
// atomics in its model info, one for every man of that model, put on their bone
// and drawn after the body. A ped's own clump does not know them.
struct SeparatePiece {Atomic** slot=nullptr;Atomic* atomic=nullptr;int node=-1;};
SeparatePiece separatePiece(int model,const SkeletonView& skeleton,unsigned field,int tag) {
    constexpr std::uintptr_t bodyDraw=0x4D0484,stockDraw=0x474BD0;
    if(!skeleton.hierarchy || skeleton.layout!=ragdoll::SkinLayout::GtaIII || model<0 || model>=6000)return {};
    if(!imageCode(bodyDraw,5) || *address<const unsigned char>(bodyDraw)!=0xE8)return {};
    std::int32_t jump;std::memcpy(&jump,address<const void>(bodyDraw+1),4);
    if(bodyDraw+5+jump==stockDraw)return {};              // no such mod: these fields mean something else
    const std::byte* const* models=nullptr;std::memcpy(&models,address<const void>(modelInfoTableOperand),4);
    if(!accessible(models+model,4))return {};
    const auto* info=models[model];
    if(!accessible(info,0x54,true))return {};
    SeparatePiece piece;piece.slot=reinterpret_cast<Atomic**>(const_cast<std::byte*>(info)+field);piece.atomic=*piece.slot;
    piece.node=ragdoll::skinNodeIndex(skeleton.nodes,skeleton.count,tag);
    if(piece.node<0 || !accessible(piece.atomic,0x70,true) || *reinterpret_cast<const unsigned char*>(piece.atomic)!=1)return {};
    return piece;
}
SeparatePiece separateHead(int model,const SkeletonView& skeleton){return separatePiece(model,skeleton,0x48,9);}
struct RigidNode {
    Frame* frame;
    int parent;
    int part = -1;
    RwMatrix local;
    bool attached = false;
};
#endif
