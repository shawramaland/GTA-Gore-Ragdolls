#pragma once
#include <array>
#include <cstdint>
#include <optional>
namespace ragdoll {
enum class BloodArt { Pool,Smear,Splatter,Droplet };
constexpr unsigned BloodArtSize=256;
std::array<unsigned char,4> bloodArtPixel(BloodArt frame,unsigned x,unsigned y,unsigned width,unsigned height,bool liquid=true);
std::array<unsigned char,4> stockBloodPixel(BloodArt frame,unsigned x,unsigned y,unsigned width,unsigned height,bool liquid,bool growing);
// v0.63: world blood decals (floors and walls), 256px each. +x is the way
// the blood travelled; the wall run's runs point toward row 0.
enum class BloodDecal : unsigned char {PoolRound,PoolLobed,PoolFlowing,Spatter,SpatterWide,Splash,Mist,WallRun,Drops,Smear,PoolFork,PoolChannel,PoolFan,Count};
constexpr unsigned BloodDecalCount=static_cast<unsigned>(BloodDecal::Count);
constexpr unsigned BloodDecalSize=256;
const char* bloodDecalName(BloodDecal decal);
// Decodes one decal into 256x256 RGBA rows of `stride` bytes. False for an
// invalid decal or corrupt data (nothing is then guaranteed about `rgba`).
bool decodeBloodDecal(BloodDecal decal,unsigned char* rgba,unsigned stride,bool liquid=true);
inline bool bloodDecalIsPool(BloodDecal d){return d==BloodDecal::PoolRound || d==BloodDecal::PoolLobed || d==BloodDecal::PoolFlowing ||
    d==BloodDecal::PoolFork || d==BloodDecal::PoolChannel || d==BloodDecal::PoolFan;}
// Attenuate the bright outline where two fronts overlap. Keep the
// transparency mask, deep tones, and a few sharp wet glints.
void gradeWetPool(unsigned char* rgba,unsigned stride);
struct NativeBloodStyle {float size=.01f;std::array<unsigned char,4> color{100,8,14,220};};
std::optional<NativeBloodStyle> nativeBloodStyle(bool iii,unsigned type,float size,std::uint32_t seed,bool authoredSprite);
}
