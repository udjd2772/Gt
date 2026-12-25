#pragma once
#include <cstddef>

namespace sfim {

inline constexpr int kMaxLanes = 192;   ///< 64 partials x 3 strings
inline constexpr int kChunk = 64;       ///< internal processing block
inline constexpr int kSimd = 8;

/**
    Structure-of-arrays state of one voice's resonator bank. Each lane is a
    complex phasor (c,s) rotated by (rc,rs) per sample with a two-stage
    exponential envelope e1 (prompt) + e2 (aftersound).
*/
struct alignas(32) PartialState {
    float c[kMaxLanes], s[kMaxLanes], rc[kMaxLanes], rs[kMaxLanes];
    float e1[kMaxLanes], e2[kMaxLanes], d1[kMaxLanes], d2[kMaxLanes];
    float gl[kMaxLanes], gr[kMaxLanes];
};

/** accL/accR hold n x kSimd floats (32-byte aligned) and are added into. lanes is a multiple of kSimd. */
using KernelFn = void (*)(PartialState&, int lanes, float* accL, float* accR, int n);
void renderPartialsScalar(PartialState&, int lanes, float* accL, float* accR, int n);
void renderPartialsAvx2(PartialState&, int lanes, float* accL, float* accR, int n);
KernelFn selectKernel(bool allowAvx2);

} // namespace sfim
