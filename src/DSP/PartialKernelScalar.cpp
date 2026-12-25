#include "DSP/PartialKernel.h"
#include "Core/Common.h"

namespace sfim {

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

KernelFn selectKernel(bool allowAvx2) {
#if defined(SFIM_HAVE_AVX2_TU)
    if (allowAvx2 && cpuHasAvx2()) return renderPartialsAvx2;
#else
    (void) allowAvx2;
#endif
    return renderPartialsScalar;
}

} // namespace sfim
