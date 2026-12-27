#pragma once
namespace ragdoll {
// GTA III defaults to private effects, even if the old INI requested native
// texture changes. The optional physics-only profile isolates rendering faults.
struct GraphicsPolicy {
    bool enabled, sharedTextures, particleHooks, lazyScene, privateBlood;
};
constexpr GraphicsPolicy graphicsPolicy(bool iii,unsigned mode,bool enabled,bool blood,
                                         bool textures,bool particles) {
    const bool effects=enabled && !(iii && mode==2);
    const bool shared=effects && blood && (!iii || mode==0);
    return {effects,shared && textures,shared && particles,iii && effects,
            iii && mode==1 && effects && blood && textures};
}
constexpr bool needScenePass(bool allowed,bool active,bool tried,bool pendingBlood,bool pendingCuts) {
    return allowed && !active && !tried && (pendingBlood || pendingCuts);
}
}
