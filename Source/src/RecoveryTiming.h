#pragma once
#include <cstdint>

namespace ragdoll {
// The renderer and the record pool must agree about the last blend frame.
inline constexpr std::uint32_t recoveryBlendMs = 350;
inline constexpr float recoveryBlendSeconds = recoveryBlendMs / 1000.f;
}
