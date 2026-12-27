#pragma once
#include <LinearMath/btVector3.h>
#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

// v0.75: blood on the ground as a liquid, not as pictures. A thin film lives on
// a grid that follows the real ground: it spreads while it is thick, stops
// where it gets thin, runs downhill, drops off a kerb, and two pools that meet
// become one. What is drawn is a mesh of its surface. Drops leave their own
// marks. Plain arithmetic, no game code.
namespace ragdoll {
struct FluidGround { btVector3 point{0,0,0}, normal{0,0,1}; };
using FluidProbe = std::function<std::optional<FluidGround>(const btVector3& from, const btVector3& to)>;
// Drawn in three layers: a stain soaked into the grain of the ground, the dark
// liquid standing on it, and a reflection only where it stands deep enough.
struct FluidVertex {
    btVector3 position, normal;   // position already lifted off the ground
    std::array<unsigned char,4> color;   // alpha: the liquid
    float soak;                   // 0..1, the stain
    float wet;                    // 0 dry .. 1 mirror
};

class FluidBlood {
public:
    static constexpr float cell = .03f;               // metres
    static constexpr int side = 16;                   // cells along a tile
    static constexpr unsigned capacity = 340;         // tiles, 0.48 m each
    static constexpr float perUnit = .46e-3f;         // cubic metres in one unit of mod blood
    FluidBlood();
    void clear();
    // Blood arriving at a spot over a while.
    void pour(const btVector3& point, float volume, float seconds, std::uint32_t seed);
    // A thin film wiped along the ground, streaky towards the end.
    void smear(const btVector3& from, const btVector3& to, float width, float film, std::uint32_t seed);
    // Ground heights are measured a few at a time. Returns the probes used.
    unsigned survey(const FluidProbe& probe, unsigned budget, const btVector3& eye);
    // Pools far from the eye keep still: nobody sees them run.
    void advance(float seconds, float drySeconds, float lifeSeconds, const btVector3* eye = nullptr);
    // Film thickness in metres under a point, 0 where it is dry.
    float depth(const btVector3& point) const;
    // Same, but nothing once it has dried too far to come off on a shoe.
    float wetDepth(const btVector3& point, float drySeconds) const;
    float volumeNear(const btVector3& point, float radius) const;
    unsigned tiles() const;
    unsigned moving() const { return moving_; }
    float volume() const;
    struct Mesh {
        std::vector<FluidVertex> vertices;
        std::vector<std::uint16_t> indices;
        btVector3 center{0,0,0};
        bool valid = false;
    };
    // Rebuilds what changed, a limited number of tiles per call.
    unsigned rebuild(unsigned limit, float drySeconds, const btVector3& eye);
    const Mesh* mesh(unsigned tile) const;            // null when there is nothing to draw
private:
    static constexpr int nodes = side / 4 + 1;
    static constexpr int span = side + 3;             // one cell before, two after
    struct Tile {
        bool used = false, awake = false, dirty = false, ready = false;
        int x = 0, y = 0;
        float base = 0;                               // height it was started at
        float touched = 0, built = 0;
        unsigned char stage = 0;                      // nodes measured so far
        std::array<float, nodes * nodes> node{};      // NaN where there is no ground
        std::array<unsigned char, 16> fine{};         // 1 needs a fine survey, 2 done
        unsigned char fineStep = 0;
        std::array<float, side * side> ground{};      // NaN = no ground
        std::array<float, side * side> stays{}, rough{};   // what the stones hold, how hard they are to wet
        bool far_ = false;
        std::array<float, side * side> h{}, dh{}, age{};
        std::array<Tile*, 9> next{};                  // neighbours, [4] is itself
        Mesh mesh;
    };
    struct Key { int x = 0, y = 0; float base = 0; bool used = false; };   // what find() needs, packed
    struct Source { bool active = false; btVector3 point{0,0,0}; float left = 0, rate = 0; std::uint32_t seed = 0; };
    std::vector<Tile> tiles_;
    std::vector<Key> keys_;
    std::array<Source, 72> sources_{};
    float clock_ = 0, debt_ = 0;
    unsigned moving_ = 0;
    Tile* find(int x, int y, float z) const;
    Tile* open(int x, int y, float z);
    void close(Tile& t);
    void link(Tile& t);
    void shape(Tile& t);
    void step(float dt, float drySeconds, float lifeSeconds, const btVector3* eye);
    void drop(float x, float y, float z, float volume);
    static bool cellAt(const Tile& t, int i, int j, const Tile*& owner, int& index);
    void build(Tile& t, float drySeconds);
};

// One drop that hit something: a real outline, stretched the way it flew.
struct Fleck {
    static constexpr unsigned rim = 9, vertices = 1 + 2 * rim, indices = 9 * rim;
    static constexpr unsigned farRim = 5, farVertices = 1 + farRim, farIndices = 3 * farRim;   // a few pixels wide
    bool used = false;
    btVector3 center{0,0,0}, normal{0,0,1};
    std::array<btVector3, rim> outline{};             // from the centre, on the surface
    float size = 0, due = 0;                          // seconds on the caller's clock
    float thin = 0;                                   // 0 thick .. 1 a mere stain
};
class FleckField {
public:
    static constexpr unsigned capacity = 3200;
    void clear() { for (auto& f : flecks_) f.used = false; cursor_ = 0; }
    // travel: direction of flight. length/width in metres.
    void add(const btVector3& point, const btVector3& normal, const btVector3& travel, float width, float stretch, float due, float thin, std::uint32_t seed);
    unsigned count() const { unsigned n = 0; for (const auto& f : flecks_) n += f.used; return n; }
    // Appends visible flecks: near ones with a soft rim, then far ones as plain
    // small shapes. The caller splits batches.
    struct Count { unsigned near_ = 0, far_ = 0; };
    using Seen = std::function<bool(const btVector3&, float)>;
    Count build(const btVector3& eye, const Seen& seen, float now, float drySeconds, float lifeSeconds, float light,
        std::vector<FluidVertex>& out, std::vector<std::uint16_t>& pattern, std::vector<FluidVertex>& farOut, std::vector<std::uint16_t>& farPattern);
private:
    std::array<Fleck, capacity> flecks_{};
    unsigned cursor_ = 0;
};
// Runs down a wall from where it was hit.
struct WallRun {
    bool used = false;
    btVector3 top{0,0,0}, normal{0,0,1}, down{0,0,-1};
    float length = 0, width = 0, born = 0, speed = 0;
    std::uint32_t seed = 0;
    static constexpr unsigned rings = 12, across = 4;
    static constexpr unsigned vertices = rings * across, indices = (rings - 1) * (across - 1) * 6;
    bool build(float now, float drySeconds, float light, std::vector<FluidVertex>& out, std::vector<std::uint16_t>& index) const;
};

// A shoe that stepped in it. Four stages of wear share one picture.
struct ShoePrint {
    bool used = false, left = false;
    btVector3 center{0,0,0}, normal{0,0,1}, along{1,0,0};
    float strength = 1, born = 0;
    static constexpr float halfLength = .150f, halfWidth = .056f;
    static constexpr unsigned vertices = 4, indices = 6;
    bool build(float now, float drySeconds, float lifeSeconds, float light, std::array<FluidVertex, 4>& out, std::array<float, 8>& uv) const;
};
void fillShoe(unsigned char* rgba, unsigned size, unsigned stride);
struct FilmShade { std::array<unsigned char,4> color; float soak; };
FilmShade filmShade(float depth, float dry, float light);
// Pores and grit of asphalt, tileable. Alpha is how much blood each spot takes.
constexpr float grainMetres = .55f;
void fillGrain(unsigned char* rgba, unsigned size, unsigned stride);
// A picture of the sky, a horizon and a few lamps, looked up by the reflected ray.
void fillSheen(unsigned char* rgba, unsigned size, unsigned stride);
struct Sheen { float u, v, strength; };
Sheen sheenAt(const btVector3& position, const btVector3& normal, const btVector3& eye, float wet, float light);
// How bright the street is at this hour, 0..1.
float streetLight(int hour);
}  // namespace ragdoll
