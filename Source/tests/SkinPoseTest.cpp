#include "SkinPose.h"

#include <cmath>
#include <iostream>

namespace {
using namespace ragdoll;

bool near(const btVector3& a, const btVector3& b) { return (a - b).length() < .0001f; }

bool checkPalette(SkinLayout layout, bool localSpace) {
    constexpr int count = 16;
    constexpr std::array<int, count> vcIds{1, 51, 52, 53, 41, 42, 43, 2, 3, 5, 22, 23, 24, 32, 33, 34};
    constexpr std::array<int, count> flags{0, 2, 0, 1, 2, 0, 1, 0, 0, 3, 2, 0, 1, 0, 0, 1};
    constexpr float positions[count][3]{
        {0,0,1}, {.1f,0,.94f}, {.1f,0,.52f}, {.1f,0,.12f},
        {-.1f,0,.94f}, {-.1f,0,.52f}, {-.1f,0,.12f}, {0,0,1.15f},
        {0,0,1.35f}, {0,0,1.67f}, {.21f,0,1.49f}, {.25f,0,1.23f},
        {.25f,0,.99f}, {-.21f,0,1.49f}, {-.25f,0,1.23f}, {-.25f,0,.99f}
    };
    std::array<SkinNode, count> nodes;
    SkinMatrices palette, world;
    SkinValidity valid{};
    // A translated and rotated pedestrian catches accidental world/local mixing.
    const btTransform entity(btQuaternion(btVector3(0, 0, 1), .8f), btVector3(37, -29, 3.2f));
    const auto space = localSpace ? entity : btTransform::getIdentity();
    for (int i = 0; i < count; ++i) {
        nodes[i] = {layout == SkinLayout::GtaIII ? i : vcIds[i], i, flags[i], nullptr};
        const btTransform bone(btQuaternion::getIdentity(),
            btVector3(positions[i][0], positions[i][1], positions[i][2]));
        world[i] = entity * bone;
        palette[i] = space.inverseTimes(world[i]);
        valid[i] = true;
    }
    const auto nativePalette = palette;
    // Dummy RwFrames are intentionally absent. Capture must use this palette.
    Pose pose;
    PoseTips tips;
    SkinBindings bindings;
    if (!bindSkinPose(nodes.data(), count, layout, world, valid, pose, tips, bindings) ||
        !near(pose[Hips].getOrigin(), world[0].getOrigin()) ||
        !near(pose[Chest].getOrigin(), world[8].getOrigin()) ||
        !near(pose[LeftCalf].getOrigin(), world[5].getOrigin()) ||
        !near(tips.leftFoot, world[6].getOrigin()) ||
        !near(tips.rightHand, world[12].getOrigin())) return false;
    mapSkinPose(pose, bindings, count, world);
    for (int i = 0; i < count; ++i)
        if (!near(space.inverseTimes(world[i]).getOrigin(), nativePalette[i].getOrigin())) return false;

    // Move the pelvis and rotate the forearm/calf independently of it. A bridge
    // that merely lowers the entity, leaving an idle/run palette, fails here.
    const btVector3 drop(.3f, -.2f, -.65f);
    for (auto& bone : pose) bone.getOrigin() += drop;
    pose[LeftForearm].setRotation(entity.getRotation() * btQuaternion(btVector3(1, 0, 0), 1.2f));
    pose[LeftCalf].setRotation(entity.getRotation() * btQuaternion(btVector3(1, 0, 0), .9f));
    mapSkinPose(pose, bindings, count, world);
    for (int i = 0; i < count; ++i) palette[i] = space.inverseTimes(world[i]);
    const auto hand = space * palette[15].getOrigin();
    const auto foot = space * palette[6].getOrigin();
    const auto elbow = pose[LeftForearm].getOrigin();
    const auto knee = pose[LeftCalf].getOrigin();
    const auto expectedHand = elbow + quatRotate(pose[LeftForearm].getRotation(), btVector3(0, 0, -.24f));
    const auto expectedFoot = knee + quatRotate(pose[LeftCalf].getRotation(), btVector3(0, 0, -.40f));
    if (!near(hand, expectedHand) || !near(foot, expectedFoot) ||
        near(hand, tips.leftHand + drop) || near(foot, tips.leftFoot + drop) ||
        !near(world[7].getOrigin(), entity * btVector3(0, 0, 1.15f) + drop)) return false;

    // Zeroed head bones stay hidden; missing required bones reject the model.
    valid[9] = false;
    world[9] = btTransform::getIdentity();
    if (!bindSkinPose(nodes.data(), count, layout, world, valid, pose, tips, bindings) || bindings[9].drives || bindings[9].part!=Head)
        return false;
    const auto hiddenHead = world[9];
    mapSkinPose(pose, bindings, count, world);
    if (!near(world[9].getOrigin(), hiddenHead.getOrigin())) return false;
    valid[5] = false;
    if (bindSkinPose(nodes.data(), count, layout, world, valid, pose, tips, bindings)) return false;
    valid.fill(true);
    for (int i = 0; i < count; ++i) world[i] = btTransform::getIdentity();
    if (bindSkinPose(nodes.data(), count, layout, world, valid, pose, tips, bindings)) return false;
    const int originalId = nodes[5].id;
    nodes[5].id = nodes[4].id;
    if (matchesSkinLayout(nodes.data(), count, layout)) return false;
    nodes[5].id = originalId;
    nodes[5].flags = 8;
    if (matchesSkinLayout(nodes.data(), count, layout)) return false;
    nodes[5].flags = flags[5];
    nodes[5].id = 900;
    if (matchesSkinLayout(nodes.data(), count, layout)) return false;
    return !matchesSkinLayout(nodes.data(), MaxSkinBones + 1, layout);
}
}  // namespace

int main() {
    bool passed = true;
    for (const auto layout : {SkinLayout::GtaIII, SkinLayout::ViceCity}) {
        for (bool local : {false, true}) {
            const bool result = checkPalette(layout, local);
            std::cout << (layout == SkinLayout::GtaIII ? "III" : "VC")
                      << (local ? " local" : " world") << " palette: " << result << '\n';
            passed &= result;
        }
    }
    return passed ? 0 : 1;
}
