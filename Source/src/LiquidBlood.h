#pragma once
#include "BallisticWounds.h"

// v0.73: blood that moves. Streams run over the clothes under gravity, drops
// hang, fall and streak through the air, and a bad wound pulses. Everything
// here is plain arithmetic on the CPU; the game code only draws the result.
namespace ragdoll {

// --- a stream on the body -------------------------------------------------
struct BloodStreamPoint { SurfaceBinding binding; float along = 0; };
struct BloodStream {
    std::vector<BloodStreamPoint> path;   // from the wound downhill
    std::uint32_t born = 0, seed = 1;
    float speed = .08f;                   // metres per second while fresh
    float width = .013f;
    float delay = 0.f;                    // seconds before it starts to run
    bool drips = false;                   // the path ends at an edge blood falls from
    // v0.81: the same path on the live skin (`stains` holds one sample a point),
    // so a run stays on the cloth while the man under it runs.
    PlayerWoundSkin skin;
    btVector3 downLocal{0,0,-1};          // gravity in the struck bone's space when traced
    float length() const { return path.empty() ? 0.f : path.back().along; }
    // How far the front has run after `age` seconds; slows down as it goes.
    float front(float age) const;
};
// Walks over the skinned triangles from the wound centre in the direction
// gravity pulls along the surface. Empty when there is nowhere to run.
std::optional<BloodStream> traceBloodStream(const std::vector<SurfaceBinding>& vertices, const std::vector<SurfaceFace>& faces,
    const Pose& pose, const SurfaceBinding& start, Part part, float maximum, std::uint32_t seed, CutMask cuts = 0,
    const std::vector<WoundSkinVertex>* skin = nullptr, const WoundSampleRef* startRef = nullptr);
struct BloodStreamVertex { btVector3 position, normal; std::array<unsigned char,4> color; };
constexpr unsigned maxStreamPoints = 34;
constexpr unsigned streamWidth = 5;       // vertices across: damp cloth, blood, crest, blood, damp cloth
// Appends a ribbon with a bead at its front. False if nothing shows.
bool buildBloodStream(const BloodStream& stream, const Pose& pose, float age, CutMask cuts, Part part, float drySeconds,
    std::vector<BloodStreamVertex>& vertices, std::vector<std::uint16_t>& indices);
// Where a drop leaves the stream now; empty until the front gets there.
std::optional<btVector3> bloodStreamTip(const BloodStream& stream, const Pose& pose, float age, CutMask cuts, Part part);
// The body has turned enough that a wound still bleeding would run elsewhere.
bool bloodStreamTurned(const BloodStream& stream, const Pose& pose, Part part);

// --- a wound that pulses ----------------------------------------------------
struct ArterialPulse {
    bool active = false;
    std::uint32_t started = 0, next = 0;
    unsigned beats = 0;
    static bool chosen(Part part, bool heavy, std::uint32_t seed);
    // Strength 0..1 of a beat due now, 0 when there is none.
    float beat(std::uint32_t now, std::uint32_t seed);
};

// --- drops in the air --------------------------------------------------------
struct LiquidDrop {
    bool active = false, lead = false;
    btVector3 position{0,0,0}, velocity{0,0,0};
    float radius = .004f, age = 0, hang = 0, floor = -1e9f;
    std::uint32_t seed = 1;
};
struct LiquidLanding { btVector3 point{0,0,0}, velocity{0,0,0}; float radius = 0; };
class LiquidDrops {
public:
    static constexpr unsigned capacity = 460, maxLandings = 16;
    void clear() { for (auto& d : drops_) d.active = false; landed_ = 0; }
    // A drop gathers at the wound for a moment, then falls.
    void drip(const btVector3& point, float floor, float scale, std::uint32_t seed);
    // A burst along `direction`: ropes and beads, a few thrown back.
    void burst(const btVector3& point, const btVector3& direction, float floor, float strength, float scale, std::uint32_t seed);
    // One heartbeat of an arterial wound.
    void spurt(const btVector3& point, const btVector3& outward, const btVector3& carried, float floor, float strength, float scale, std::uint32_t seed);
    // One drop that a flying piece leaves behind, already moving.
    void shed(const btVector3& point, const btVector3& velocity, float floor, float scale, std::uint32_t seed);
    void advance(float seconds);
    unsigned active() const;
    unsigned landings() const { return landed_; }
    const LiquidLanding& landing(unsigned i) const { return landings_[i]; }
    void clearLandings() { landed_ = 0; }
    static constexpr unsigned dropVertices = 7, dropIndices = 18;
    // Seven vertices per drop, facing `eye` and stretched along its flight.
    unsigned build(const btVector3& eye, float distance, std::vector<BloodStreamVertex>& vertices, std::vector<std::uint16_t>& indices) const;
private:
    LiquidDrop* take();
    std::array<LiquidDrop, capacity> drops_{};
    std::array<LiquidLanding, maxLandings> landings_{};
    unsigned landed_ = 0, cursor_ = 0;
};
}  // namespace ragdoll
