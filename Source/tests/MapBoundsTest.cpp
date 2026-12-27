// v0.80: no question about places off the map, and no body falling for ever.
#include "MapBounds.h"
#include <iostream>
#include <limits>
int main() {
    bool ok = true;
    const auto check = [&](bool v, const char* m) { if (!v) { ok = false; std::cerr << "FAIL: " << m << '\n'; } };
    // The game's own sector numbers, with its missing "minus one".
    const ragdoll::MapBounds city{-2400.f, 1600.f}, liberty{-2000.f, 2000.f};
    const auto rows = [](float v, float r, float size, float half, int count) { const int n = int((v + r) / size + half); return n >= count ? count : n; };
    int asked = 0;
    for (float x = -2500; x < 1700; x += 7) for (float y = -2100; y < 2100; y += 7) for (float r : {0.f, 1.f, 3.f, 10.f}) {
        if (city.holds(x, y, r)) { ++asked; check(rows(x, r, 50, 48, 80) < 80 && rows(y, r, 50, 40, 80) < 80 && x - r > -2400 && y - r > -2000, "Vice City stays inside the grid"); }
        if (liberty.holds(x, y, r)) check(rows(x, r, 40, 50, 100) < 100 && rows(y, r, 40, 50, 100) < 100, "Liberty City stays inside the grid");
    }
    check(asked > 100000, "The map itself is still asked about");
    check(!city.holds(1320.f, 2003.f, 10.f), "The place of the crash");
    const float nan = std::numeric_limits<float>::quiet_NaN();
    check(!city.holds(nan, 0) && !city.holds(0, nan), "Not a number is not a place");
    ragdoll::LostBody high;   // off a tall roof, floor known: nine seconds are fine
    for (int i = 0; i < 540; ++i) check(!high.update(city, 0, 0, 100, 30, true, 1 / 60.f), "A long fall is a fall");
    ragdoll::LostBody lost; int frames = 0;
    while (frames < 900 && !lost.update(city, 490, -70, 10.f - frames, 20, false, 1 / 60.f)) ++frames;
    check(frames > 100 && frames < 260, "No floor for seconds: let go");
    ragdoll::LostBody lying;
    for (int i = 0; i < 3000; ++i) check(!lying.update(city, 0, 0, 5, 0, false, 1 / 60.f), "Lying on a roof edge without a floor probe is fine");
    ragdoll::LostBody nowhere; check(nowhere.update(city, nan, 0, 5, 0, true, .016f), "A broken position is let go");
    if (ok) std::cout << "OK\n";
    return ok ? 0 : 1;
}
