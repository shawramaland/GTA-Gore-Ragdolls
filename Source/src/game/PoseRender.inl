ragdoll::PoseTips fallbackTips(const ragdoll::Pose& pose) {
    const auto tip = [&](ragdoll::Part part, ragdoll::Part parent, float distance) {
        const auto origin = pose[part].getOrigin();
        const auto axis = origin - pose[parent].getOrigin();
        return origin + (axis.length2() > .001f ? axis.normalized() : btVector3(0, 0, -1)) * distance;
    };
    using namespace ragdoll;
    return {tip(LeftForearm, LeftUpperArm, .25f), tip(RightForearm, RightUpperArm, .25f),
            tip(LeftCalf, LeftThigh, .40f), tip(RightCalf, RightThigh, .40f)};
}

void drawBulletWounds(Ped* ped,const ragdoll::Pose* displayed=nullptr);
#ifdef CLASSIC_GTA3
Frame* rigidRoot(Clump* clump) {
    if (!accessible(clump, 8) || *reinterpret_cast<const unsigned char*>(clump) != 2) return nullptr;
    Frame* root;
    std::memcpy(&root, reinterpret_cast<const std::byte*>(clump) + 4, sizeof(root));
    return root;
}

bool collectFrames(ActivePed& target, Frame* frame, int parent) {
    if (!accessible(frame, sizeof(*frame), true) || frame->header[0] != std::byte{0} ||
        target.count == maxBones ||
        frame->parent != (parent >= 0 ? target.frames[parent].frame : nullptr)) return false;

    const int index = target.count++;
    target.frames[index] = {frame, parent, -1, frame->modelling, false};
    for (auto* child = frame->child; child; child = child->next) {
        if (!collectFrames(target, child, index)) return false;
    }
    return true;
}

bool readRigidSkeleton(ActivePed& target) {
    constexpr std::array<const char*, ragdoll::PartCount> names{
        "Swaist", "Smid", "Shead", "Supperarml", "Slowerarml", "Supperarmr", "Slowerarmr",
        "Supperlegl", "Slowerlegl", "Supperlegr", "Slowerlegr"
    };
    const auto getName = address<const char* __cdecl(Frame*)>(0x527150);
    const auto getWorld = address<const RwMatrix* __cdecl(Frame*)>(0x5A1CE0);
    target.count = 0;
    if (!collectFrames(target, rigidRoot(target.clump), -1)) {
        log("GTA III frame capture failed: invalid root or incompatible frame tree.\r\n");
        return false;
    }
    std::array<int, ragdoll::PartCount> indices;
    indices.fill(-1);
    int torso = -1;
    for (int i = 0; i < target.count; ++i) {
        const auto* name = getName(target.frames[i].frame);
        if (!accessible(name, 24)) continue;
        for (unsigned part = 0; part < names.size(); ++part) {
            if (indices[part] < 0 && _strnicmp(name, names[part], 24) == 0) indices[part] = i;
        }
        if (_strnicmp(name, "Storso", 24) == 0) torso = i;
    }
    if (indices[ragdoll::Chest] < 0) indices[ragdoll::Chest] = torso;
    for (unsigned part = 0; part < names.size(); ++part) {
        const int index = indices[part];
        if (index < 0) {
            char message[96];
            std::snprintf(message, sizeof(message), "Ragdoll skipped: GTA III frame %s is missing.\r\n", names[part]);
            log(message);
            return false;
        }
        const auto* world = getWorld(target.frames[index].frame);
        if (!accessible(world, sizeof(*world)) || !readTransform(*world, target.pose[part])) return false;
        target.frames[index].part = static_cast<int>(part);
    }
    for (int i = 0; i < target.count; ++i) {
        auto& node = target.frames[i];
        node.attached = node.part >= 0 || (node.parent >= 0 && target.frames[node.parent].attached);
    }
    const auto hips = target.pose[ragdoll::Hips].getOrigin();
    for (const auto& bone : target.pose) {
        if (!((bone.getOrigin() - hips).length2() < 9.f)) return false;
    }
    target.tips = fallbackTips(target.pose);
    constexpr std::array<const char*, 4> tips{"SLhand", "SRhand", "Sfootl", "Sfootr"};
    std::array<btVector3*, 4> destinations{&target.tips.leftHand, &target.tips.rightHand,
                                           &target.tips.leftFoot, &target.tips.rightFoot};
    for (int i = 0; i < target.count; ++i) {
        const auto* name = getName(target.frames[i].frame);
        if (!accessible(name, 24)) continue;
        for (unsigned n = 0; n < tips.size(); ++n) {
            if (_strnicmp(name, tips[n], 24) != 0) continue;
            const auto* world = getWorld(target.frames[i].frame);
            if (accessible(world, sizeof(*world))) *destinations[n] = toVector(world->pos);
        }
    }
    static bool reported = false;
    if (!reported) {
        char message[96];
        std::snprintf(message, sizeof(message), "GTA III rigid frame driver: %d frames.\r\n", target.count);
        log(message);
        reported = true;
    }
    return true;
}

bool drawRigidPose(ActivePed& target) {
    NativePhase phase("rigid pose update",target.ped,target.handle,target.player);
    if(!ownsNativePed(target))return false;
    if (rigidRoot(target.clump) != target.frames[0].frame) return false;
    std::array<btTransform, maxBones> world;
    std::array<RwMatrix, maxBones> saved;
    std::array<RwMatrix, maxBones> updated;
    for (int i = 0; i < target.count; ++i) {
        const auto& node = target.frames[i];
        if (!accessible(node.frame, sizeof(*node.frame), true) || *reinterpret_cast<unsigned char*>(node.frame)!=0 ||
            (node.parent >= 0 && node.frame->parent != target.frames[node.parent].frame)) return false;

        const auto parentWorld = node.parent < 0 ? btTransform::getIdentity() : world[node.parent];
        if (node.attached) saved[i] = node.frame->modelling;
        if (node.part >= 0) {
            updated[i] = saved[i];
            world[i] = target.pose[node.part];
            writeTransform(updated[i], parentWorld.inverseTimes(world[i]));
        } else {
            btTransform local;
            // Hands, shoes and other children keep their captured attachment
            // to the physical limb, rather than playing a separate walk cycle.
            const auto& matrix = node.attached ? node.local : node.frame->modelling;
            if (!readTransform(matrix, local)) return false;
            world[i] = parentWorld * local;
            if (node.attached) updated[i] = matrix;
        }
    }
    const auto update = address<Frame* __cdecl(Frame*)>(0x5A1C60);
    const auto getWorld = address<const RwMatrix* __cdecl(Frame*)>(0x5A1CE0);
    if (target.goreGraphics && !target.goreGraphics->updateMeshes(target.pose,target.bindings)) return false;
    if (target.goreGraphics && !target.goreGraphics->beginDraw()) return false;
    for (int i = 0; i < target.count; ++i) {
        const auto& node = target.frames[i];
        if (node.attached) {
            node.frame->modelling = updated[i];
            update(node.frame);
        }
    }
    for (int i = 0; i < target.count && !target.player; ++i) {
        const auto* name = address<const char* __cdecl(Frame*)>(0x527150)(target.frames[i].frame);
        if (accessible(name, 24) && _strnicmp(name, "SRhand", 24) == 0) {
            drawnGuns.remember(target.ped,target.handle,world[i],*address<const std::uint32_t>(gameTime));break;
        }
    }
    // Force the edited subtree LTMs to be available to atomic render callbacks.
    // Updating the entity root alone is not an explicit update of each limb.
    for (int i = 0; i < target.count; ++i)
        if (target.frames[i].attached) getWorld(target.frames[i].frame);
    originalRender(target.ped);
    phase.set("native rigid frame restoration");
    if(!ownsNativePed(target) || rigidRoot(target.clump)!=target.frames[0].frame) {
        if(target.goreGraphics)target.goreGraphics->abandonDraw();
        log("Native rigid owner changed during render; stale frame restoration skipped.\r\n");return false;
    }
    for(int i=0;i<target.count;++i) {
        const auto& node=target.frames[i];
        if(!accessible(node.frame,sizeof(Frame),true) || *reinterpret_cast<unsigned char*>(node.frame)!=0 ||
            (node.parent>=0 && node.frame->parent!=target.frames[node.parent].frame)) {
            if(target.goreGraphics)target.goreGraphics->abandonDraw();return false;
        }
    }
    if (target.goreGraphics) { target.goreGraphics->endDraw(); target.goreGraphics->drawMeshes(); target.goreGraphics->drawCaps(target.pose); }
    drawBulletWounds(target.ped,&target.pose);
    for (int i = 0; i < target.count; ++i) {
        const auto& node = target.frames[i];
        if (node.attached) {
            node.frame->modelling = saved[i];
            update(node.frame);
        }
    }
    return true;
}
#endif

bool readSkeleton(ActivePed& target, const SkeletonView& skeleton, const btTransform& space) {
    ragdoll::SkinMatrices world;
    ragdoll::SkinValidity valid{};
    for (int i = 0; i < skeleton.count; ++i) {
        btTransform bone;
        valid[i] = readTransform(skeleton.matrices[i], bone);
        if (!valid[i]) {
            const auto position = toVector(skeleton.matrices[i].pos);
            if (!std::isfinite(position.x()) || !std::isfinite(position.y()) || !std::isfinite(position.z()))
                return false;
            bone = btTransform(btQuaternion::getIdentity(), position);
        }
        world[i] = space * bone;
    }
    const char* reason_ = "unknown";
    if (!ragdoll::bindSkinPose(skeleton.nodes, skeleton.count, skeleton.layout, world, valid,
                               target.pose, target.tips, target.bindings, &reason_)) {
        // v0.57: once per model per session. The v0.56 log supplied with the
        // request held about 25,800 copies of this line for four models.
        static std::array<std::uint8_t,2048> reported{};
        const unsigned model=static_cast<unsigned>(field<short>(target.ped,0x5C))&16383u;
        if(!(reported[model>>3]&(1u<<(model&7u)))) {
            reported[model>>3]|=static_cast<std::uint8_t>(1u<<(model&7u));
            char reason[220];std::snprintf(reason,sizeof(reason),"Skin pose unusable for one frame: model %d, %s (%d bones, %s tags). Wounds, reactions and ragdolls all read it. Not repeated for this model.\r\n",field<short>(target.ped,0x5C),reason_,skeleton.count,skeleton.layout==ragdoll::SkinLayout::GtaIII ? "III" : "VC");log(reason);
        }
        return false;
    }
    target.hierarchy = skeleton.hierarchy;
    target.count = skeleton.count;
#ifdef CLASSIC_GTA3
    static bool reportedIII = false, reportedVC = false;
    auto& reported = skeleton.layout == ragdoll::SkinLayout::GtaIII ? reportedIII : reportedVC;
    if (!reported) {
        char message[128];
        std::snprintf(message, sizeof(message), "GTA III skin palette driver: %d bones (%s tags).\r\n",
            skeleton.count, skeleton.layout == ragdoll::SkinLayout::GtaIII ? "Skin and Bones" : "Vice City");
        log(message);
        reported = true;
    }
#endif
    return true;
}

bool ownsNativeSkeleton(const ActivePed& target,const SkeletonView& skeleton) {
    if(!ownsNativePed(target))return false;
    const auto current=getSkeleton(target.clump);
    return current.hierarchy==skeleton.hierarchy && current.matrices==skeleton.matrices && current.count==skeleton.count &&
        accessible(skeleton.matrices,skeleton.count*sizeof(RwMatrix),true);
}
bool drawSkinPose(ActivePed& target, const SkeletonView& skeleton, const btTransform& space) {
    NativePhase phase("skin pose update",target.ped,target.handle,target.player);
    if(!ownsNativeSkeleton(target,skeleton))return false;
    if (target.goreGraphics && !target.goreGraphics->beginDraw()) return false;
    std::array<RwMatrix, maxBones> saved;
    const auto bytes = static_cast<std::size_t>(skeleton.count) * sizeof(RwMatrix);
    std::memcpy(saved.data(), skeleton.matrices, bytes);
    const auto inverseSpace = space.inverse();
    ragdoll::SkinMatrices world;
    ragdoll::mapSkinPose(target.pose, target.bindings, skeleton.count, world);
    for (int i = 0; i < skeleton.count; ++i) {
        if (target.bindings[i].drives) writeTransform(skeleton.matrices[i], inverseSpace * world[i]);
    }
    if (!target.player) {
        const int hand = ragdoll::skinNodeIndex(skeleton.nodes, skeleton.count, skeleton.layout == ragdoll::SkinLayout::GtaIII ? 12 : 24);
        if (hand >= 0 && target.bindings[hand].drives)
            drawnGuns.remember(target.ped,target.handle,world[hand],*address<const std::uint32_t>(gameTime));
    }
    if (target.goreGraphics && !target.goreGraphics->updateMeshes(target.pose,target.bindings)) {
        phase.set("rejected gore pose restoration");
        if(ownsNativeSkeleton(target,skeleton)){target.goreGraphics->endDraw();std::memcpy(skeleton.matrices,saved.data(),bytes);}
        else target.goreGraphics->abandonDraw();
        return false;
    }
#ifndef CLASSIC_GTA3
    int handIndex = -1;
    RwMatrix weaponHand{};
    if (weaponDraw && weaponDraw->ped == target.ped && !weaponDraw->hand &&
        field<Atomic*>(target.ped, 0x1F0)) {
        const auto index = ragdoll::skinNodeIndex(skeleton.nodes, skeleton.count, 24);
        if (index >= 0 && index < skeleton.count && target.bindings[index].drives) {
            handIndex = index;
            weaponHand = skeleton.matrices[index];
        }
    }
#endif
    // The GTA III entry trampoline includes Skin and Bones' separate head,
    // hands and held-weapon draws, so keep the palette overridden throughout.
    phase.set("native render with temporary skin pose");
    originalRender(target.ped);
    phase.set("native skin palette restoration");
    if(!ownsNativeSkeleton(target,skeleton)) {
        if(target.goreGraphics)target.goreGraphics->abandonDraw();
        log("Native skin owner changed during render; stale palette restoration skipped.\r\n");return false;
    }
    if (target.goreGraphics) {
        target.goreGraphics->endDraw(); target.goreGraphics->drawMeshes(); target.goreGraphics->drawCaps(target.pose);
    }
    drawBulletWounds(target.ped,&target.pose);
    std::memcpy(skeleton.matrices, saved.data(), bytes);
#ifndef CLASSIC_GTA3
    if (handIndex >= 0) {
        // CPed::Render draws the held atomic after this body call returns.
        weaponDraw->hand = &skeleton.matrices[handIndex];
        weaponDraw->saved = saved[handIndex];
        weaponDraw->handle=target.handle;weaponDraw->count=skeleton.count;weaponDraw->clump=target.clump;
        weaponDraw->hierarchy=skeleton.hierarchy;weaponDraw->matrices=skeleton.matrices;
        *weaponDraw->hand = weaponHand;
    }
#endif
    return true;
}

bool captureModelPose(ActivePed& target, const SkeletonView& skeleton, btTransform& space) {
    if (skeleton.skinned) {
        return skeleton.hierarchy && matrixSpace(skeleton, space) && readSkeleton(target, skeleton, space);
    }
#ifdef CLASSIC_GTA3
    space.setIdentity();
    return readRigidSkeleton(target);
#else
    return false;
#endif
}

bool drawModelPoseUntimed(ActivePed& target, const SkeletonView& skeleton, btTransform& space);
bool drawModelPose(ActivePed& target, const SkeletonView& skeleton, btTransform& space) {
    FrameCostScope frameCost(FrameCost::PoseDraw);
    ++framePedsDrawn;
    return drawModelPoseUntimed(target, skeleton, space);
}
bool drawModelPoseUntimed(ActivePed& target, const SkeletonView& skeleton, btTransform& space) {
    if (target.hierarchy) {
        if (target.hierarchy != skeleton.hierarchy || target.count != skeleton.count ||
            !matrixSpace(skeleton, space)) return false;
        return drawSkinPose(target, skeleton, space);
    }
#ifdef CLASSIC_GTA3
    return !skeleton.skinned && drawRigidPose(target);
#else
    return false;
#endif
}
