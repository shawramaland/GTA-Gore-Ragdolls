#pragma once
#include <cmath>
// v0.80. The game keeps the world in a grid of sectors, and several of its own
// searches accept one row and one column too many: asked for something within
// reach of the north or east edge, or beyond it, they read whatever lies behind
// the grid. Nothing is ever asked about places that are not on the map.
namespace ragdoll {
struct MapBounds {
    float minX, maxX, minY = -2000.f, maxY = 2000.f;
    bool holds(float x, float y, float reach = 0.f) const {
        // Written so that a coordinate that is not a number fails as well.
        const float edge = reach + 2.f;
        return x > minX + edge && x < maxX - edge && y > minY + edge && y < maxY - edge;
    }
};
// A body that has left the world: under everything there is, off the map, or
// falling for seconds with nothing below it.
struct LostBody {
    float airborne = 0.f;
    bool update(const MapBounds& map, float x, float y, float z, float fallSpeed, bool floorKnown, float seconds) {
        airborne = !floorKnown && fallSpeed > 6.f ? airborne + seconds : 0.f;
        return !map.holds(x, y, 12.f) || !(z > -100.f && z < 1500.f) || airborne > 4.f;
    }
};
}
