#include "SkinPose.h"

namespace ragdoll {
namespace {

constexpr std::array<int, PartCount> iiiTags{0, 8, 9, 13, 14, 10, 11, 4, 5, 1, 2};
constexpr std::array<int, PartCount> vcTags{1, 3, 5, 32, 33, 22, 23, 41, 42, 51, 52};

int partIndex(const SkinNode* nodes, int count, SkinLayout layout, unsigned part) {
    const auto& tags = layout == SkinLayout::GtaIII ? iiiTags : vcTags;
    int index = skinNodeIndex(nodes, count, tags[part]);
    if (index < 0 && part == Chest)
        index = skinNodeIndex(nodes, count, layout == SkinLayout::GtaIII ? 7 : 2);
    return index;
}

btVector3 fallbackTip(const Pose& pose, Part part, Part parent, float length) {
    const auto origin = pose[part].getOrigin();
    const auto axis = origin - pose[parent].getOrigin();
    return origin + (axis.length2() > .001f ? axis.normalized() : btVector3(0, 0, -1)) * length;
}

}  // namespace

int skinNodeIndex(const SkinNode* nodes, int count, int tag) {
    if (!nodes || count <= 0 || count > MaxSkinBones) return -1;
    for (int i = 0; i < count; ++i) if (nodes[i].id == tag) return i;
    return -1;
}

bool matchesSkinLayout(const SkinNode* nodes, int count, SkinLayout layout) {
    if (!nodes || count < static_cast<int>(PartCount) || count > MaxSkinBones) return false;
    std::array<bool, MaxSkinBones> used{};
    for (unsigned part = 0; part < PartCount; ++part) {
        const int index = partIndex(nodes, count, layout, part);
        if (index < 0 || used[index]) return false;
        used[index] = true;
    }
    // IDs must identify a single bone and push/pop flags must be usable.
    for (int i = 0; i < count; ++i) {
        if (nodes[i].flags & ~3) return false;
        for (int j = 0; j < i; ++j) if (nodes[i].id == nodes[j].id) return false;
    }
    return true;
}

bool bindSkinPose(const SkinNode* nodes, int count, SkinLayout layout,
                  const SkinMatrices& world, const SkinValidity& valid,
                  Pose& pose, PoseTips& tips, SkinBindings& bindings, const char** reason) {
    const auto refuse = [&](const char* why) { if (reason) *reason = why; return false; };
    if (!matchesSkinLayout(nodes, count, layout)) return refuse("bone layout");
    std::array<Part, MaxSkinBones> parts{};
    std::array<bool, MaxSkinBones> simulated{};
    for (unsigned part = 0; part < PartCount; ++part) {
        const int index = partIndex(nodes, count, layout, part);
        if (valid[index]) pose[part] = world[index];
        else if (part == Head) {
            // A headshot can zero the head matrix. Simulate the joint without
            // restoring the hidden mesh when writing the palette back.
            const auto chest = pose[Chest];
            const auto origin = world[index].getOrigin();
            pose[part] = btTransform(chest.getRotation(),
                (origin - chest.getOrigin()).length2() < .49f ? origin :
                    chest.getOrigin() + btVector3(0, 0, .30f));
        } else return refuse("a collapsed bone matrix");
        parts[index] = static_cast<Part>(part);
        simulated[index] = true;
    }
    const auto hips = pose[Hips].getOrigin();
    for (const auto& bone : pose) if (!((bone.getOrigin() - hips).length2() < 9.f)) return refuse("a bone far from the pelvis");
    constexpr std::array<Part, PartCount> parentParts{
        Hips, Hips, Chest, Chest, LeftUpperArm, Chest, RightUpperArm, Hips, LeftThigh, Hips, RightThigh
    };
    for (unsigned part = 1; part < PartCount; ++part) {
        const auto length2 = (pose[part].getOrigin() - pose[parentParts[part]].getOrigin()).length2();
        if (!(length2 > .0001f && length2 < 2.25f)) return refuse("two joints in the same place or too far apart");
    }

    bindings = {};
    std::array<Part, MaxSkinBones> parents{};
    int depth = 0;
    auto parent = Hips;
    for (int i = 0; i < count; ++i) {
        const auto part = simulated[i] ? parts[i] : parent;
        // A hidden bone still belongs to its anatomical branch. Private cut
        // meshes must not mistake a zeroed head for a pelvis-weighted vertex.
        bindings[i].part=part;
        bindings[i].offset.setIdentity();
        if (valid[i]) bindings[i] = {part, pose[part].inverseTimes(world[i]), true};
        if (nodes[i].flags & 2) {
            if (depth == MaxSkinBones) return refuse("bone hierarchy depth");
            parents[depth++] = parent;
        }
        if (nodes[i].flags & 1) parent = depth > 0 ? parents[--depth] : Hips;
        else parent = part;
    }

    tips = {fallbackTip(pose, LeftForearm, LeftUpperArm, .25f),
            fallbackTip(pose, RightForearm, RightUpperArm, .25f),
            fallbackTip(pose, LeftCalf, LeftThigh, .40f),
            fallbackTip(pose, RightCalf, RightThigh, .40f)};
    constexpr std::array<int, 4> iiiTips{15, 12, 6, 3}, vcTips{34, 24, 43, 53};
    const auto& tags = layout == SkinLayout::GtaIII ? iiiTips : vcTips;
    std::array<btVector3*, 4> destinations{&tips.leftHand, &tips.rightHand, &tips.leftFoot, &tips.rightFoot};
    for (unsigned i = 0; i < tags.size(); ++i) {
        const int index = skinNodeIndex(nodes, count, tags[i]);
        if (index >= 0 && valid[index]) *destinations[i] = world[index].getOrigin();
    }
    return true;
}

void mapSkinPose(const Pose& pose, const SkinBindings& bindings, int count, SkinMatrices& world) {
    for (int i = 0; i < count && i < MaxSkinBones; ++i)
        if (bindings[i].drives) world[i] = pose[bindings[i].part] * bindings[i].offset;
}

}  // namespace ragdoll
