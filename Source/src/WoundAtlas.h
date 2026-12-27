#pragma once
#include <array>
#include <cstdint>
namespace ragdoll {
constexpr unsigned WoundAtlasSize=512;
std::array<unsigned char,4> woundAtlasPixel(unsigned x,unsigned y);
}
