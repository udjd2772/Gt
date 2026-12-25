#include "DSP/PartialKernel.h"
#include "Core/Common.h"

#if defined(_M_X64) || defined(__x86_64__)
 #define SFIM_BASELINE_SSE2 1
 #include <emmintrin.h>
#endif

namespace sfim {

#if defined(SFIM_BASELINE_SSE2)

// Used when AVX2 is unavailable. SSE2 is part of every x64 CPU, so no runtime check is needed.
// Same arithmetic per lane as the portable loop below, four lanes at a time.
void renderPartialsScalar(PartialState& v, int lanes, float* accL, float* accR, int n) {
    for (int i = 0; i < lanes; i += 4) {
        __m128 c = _mm_load_ps(v.c + i), s = _mm_load_ps(v.s + i);
        __m128 e1 = _mm_load_ps(v.e1 + i), e2 = _mm_load_ps(v.e2 + i);
        const __m128 rc = _mm_load_ps(v.rc + i), rs = _mm_load_ps(v.rs + i);
        const __m128 d1 = _mm_load_ps(v.d1 + i), d2 = _mm_load_ps(v.d2 + i);
        const __m128 gl = _mm_load_ps(v.gl + i), gr = _mm_load_ps(v.gr + i);
        float* l = accL + i % kSimd;
        float* r = accR + i % kSimd;
        for (int k = 0; k < n; ++k, l += kSimd, r += kSimd) {
            const __m128 y = _mm_mul_ps(_mm_add_ps(e1, e2), s);
            _mm_store_ps(l, _mm_add_ps(_mm_load_ps(l), _mm_mul_ps(y, gl)));
            _mm_store_ps(r, _mm_add_ps(_mm_load_ps(r), _mm_mul_ps(y, gr)));
            const __m128 nc = _mm_sub_ps(_mm_mul_ps(c, rc), _mm_mul_ps(s, rs));
            s = _mm_add_ps(_mm_mul_ps(s, rc), _mm_mul_ps(c, rs));
            c = nc;
            e1 = _mm_mul_ps(e1, d1);
            e2 = _mm_mul_ps(e2, d2);
        }
        const __m128 mag = _mm_add_ps(_mm_mul_ps(c, c), _mm_mul_ps(s, s));
        const __m128 g = _mm_sub_ps(_mm_set1_ps(1.5f), _mm_mul_ps(_mm_set1_ps(0.5f), mag)); // keep |phasor| = 1
        _mm_store_ps(v.c + i, _mm_mul_ps(c, g));
        _mm_store_ps(v.s + i, _mm_mul_ps(s, g));
        _mm_store_ps(v.e1 + i, e1);
        _mm_store_ps(v.e2 + i, e2);
    }
}

#else

void renderPartialsScalar(PartialState& v, int lanes, float* accL, float* accR, int n) {
    for (int i = 0; i < lanes; ++i) {
        float c = v.c[i], s = v.s[i], e1 = v.e1[i], e2 = v.e2[i];
        const float rc = v.rc[i], rs = v.rs[i], d1 = v.d1[i], d2 = v.d2[i], gl = v.gl[i], gr = v.gr[i];
        const int lane = i % kSimd;
        for (int k = 0; k < n; ++k) {
            const float y = (e1 + e2) * s;
            accL[k * kSimd + lane] += y * gl;
            accR[k * kSimd + lane] += y * gr;
            const float nc = c * rc - s * rs;
            s = s * rc + c * rs;
            c = nc;
            e1 *= d1; e2 *= d2;
        }
        const float g = 1.5f - 0.5f * (c * c + s * s); // keep |phasor| = 1
        v.c[i] = c * g; v.s[i] = s * g; v.e1[i] = e1; v.e2[i] = e2;
    }
}

#endif

KernelFn selectKernel(bool allowAvx2) {
#if defined(SFIM_HAVE_AVX2_TU)
    if (allowAvx2 && cpuHasAvx2()) return renderPartialsAvx2;
#else
    (void) allowAvx2;
#endif
    return renderPartialsScalar;
}

} // namespace sfim
