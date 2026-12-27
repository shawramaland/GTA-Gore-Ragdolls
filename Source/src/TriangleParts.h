#pragma once
#include <algorithm>

namespace ragdoll {
// The most indices one immediate-mode call may carry. GTA III's renderer has an
// index buffer of 10000. A larger call takes a fallback there (0x5D7B4B) that
// hands over vertices with a normal under a vertex format without one, so the
// card reads the normal as the colour. Vice City's buffer holds 65535.
constexpr int gtaThreeIndices = 9999, viceCityIndices = 65535;
#ifdef CLASSIC_GTA3
constexpr int mostIndices = gtaThreeIndices;
#else
constexpr int mostIndices = viceCityIndices;
#endif
// Whole triangles only, all of them, in order.
template<int most = mostIndices, class Draw>
void inTriangleParts(int count, Draw draw) {
    static_assert(most > 0 && most % 3 == 0);
    for (int first = 0; first < count; first += most) draw(first, std::min(most, count - first));
}
}
