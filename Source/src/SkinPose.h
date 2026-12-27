#pragma once

#include "Ragdoll.h"

namespace ragdoll {

constexpr int MaxSkinBones = 64;

// RpHAnimNodeInfo. The frame is optional; skinned vertices use the palette.
struct SkinNode { int id, index, flags; void* frame; };
enum class SkinLayout { GtaIII, ViceCity };
struct SkinBinding {
    Part part = Hips;
    btTransform offset;
    bool drives = false;
};
using SkinBindings = std::array<SkinBinding, MaxSkinBones>;
using SkinMatrices = std::array<btTransform, MaxSkinBones>;
using SkinValidity = std::array<bool, MaxSkinBones>;

int skinNodeIndex(const SkinNode* nodes, int count, int tag);
bool matchesSkinLayout(const SkinNode* nodes, int count, SkinLayout layout);
bool bindSkinPose(const SkinNode* nodes, int count, SkinLayout layout,
                  const SkinMatrices& world, const SkinValidity& valid,
                  Pose& pose, PoseTips& tips, SkinBindings& bindings, const char** reason = nullptr);
// Leaves unbound and deliberately hidden bones untouched.
void mapSkinPose(const Pose& pose, const SkinBindings& bindings, int count, SkinMatrices& world);

}  // namespace ragdoll
