// Compiled with AVX2/FMA code generation; only called after a runtime check.
#include "DSP/PartialKernel.h"
#include <immintrin.h>

namespace sfim {

void renderPartialsAvx2(PartialState& v, int lanes, float* accL, float* accR, int n) {
    const __m256 half = _mm256_set1_ps(0.5f), threeHalves = _mm256_set1_ps(1.5f);
    for (int i = 0; i < lanes; i += kSimd) {
        __m256 c = _mm256_load_ps(v.c + i), s = _mm256_load_ps(v.s + i);
        __m256 e1 = _mm256_load_ps(v.e1 + i), e2 = _mm256_load_ps(v.e2 + i);
        const __m256 rc = _mm256_load_ps(v.rc + i), rs = _mm256_load_ps(v.rs + i);
        const __m256 d1 = _mm256_load_ps(v.d1 + i), d2 = _mm256_load_ps(v.d2 + i);
        const __m256 gl = _mm256_load_ps(v.gl + i), gr = _mm256_load_ps(v.gr + i);
        for (int k = 0; k < n; ++k) {
            const __m256 y = _mm256_mul_ps(_mm256_add_ps(e1, e2), s);
            float* l = accL + k * kSimd;
            float* r = accR + k * kSimd;
            _mm256_store_ps(l, _mm256_fmadd_ps(y, gl, _mm256_load_ps(l)));
            _mm256_store_ps(r, _mm256_fmadd_ps(y, gr, _mm256_load_ps(r)));
            const __m256 nc = _mm256_fmsub_ps(c, rc, _mm256_mul_ps(s, rs));
            s = _mm256_fmadd_ps(s, rc, _mm256_mul_ps(c, rs));
            c = nc;
            e1 = _mm256_mul_ps(e1, d1);
            e2 = _mm256_mul_ps(e2, d2);
        }
        const __m256 g = _mm256_fnmadd_ps(half, _mm256_fmadd_ps(c, c, _mm256_mul_ps(s, s)), threeHalves);
        _mm256_store_ps(v.c + i, _mm256_mul_ps(c, g));
        _mm256_store_ps(v.s + i, _mm256_mul_ps(s, g));
        _mm256_store_ps(v.e1 + i, e1);
        _mm256_store_ps(v.e2 + i, e2);
    }
}

} // namespace sfim
