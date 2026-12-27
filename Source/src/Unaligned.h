#pragma once
// Included first in every C++ file of the MinGW build.
// The 32-bit Windows heap hands out memory aligned to 8 bytes. Bullet marks its
// vectors as aligned to 16, and with SSE switched on the compiler used that:
// v0.77 crashed on a heap object 8 bytes off. No type asks for 16 any more, so
// every load through a pointer is one that takes any address.
#include <LinearMath/btScalar.h>
#undef ATTRIBUTE_ALIGNED16
#undef ATTRIBUTE_ALIGNED64
#undef ATTRIBUTE_ALIGNED128
#define ATTRIBUTE_ALIGNED16(a) a
#define ATTRIBUTE_ALIGNED64(a) a
#define ATTRIBUTE_ALIGNED128(a) a
#include <LinearMath/btTransform.h>
static_assert(alignof(btVector3)<=8 && alignof(btTransform)<=8, "vectors must take any heap address");
