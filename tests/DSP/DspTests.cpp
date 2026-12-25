#include "TestFramework.h"
#include "DSP/HammerModel.h"
#include "DSP/PartialKernel.h"
#include "DSP/Waveguide.h"
#include "Effects/FdnReverb.h"
#include "MeasurementEngine/Spectral.h"
#include <cstring>
#include <memory>

using namespace sfim;

static void fill(PartialState& s) {
    std::memset(&s, 0, sizeof s);
    Rng r(5);
    for (int i = 0; i < kMaxLanes; ++i) {
        const double w = 0.01 + 2.0 * r.uniform();
        s.c[i] = 1; s.rc[i] = float(std::cos(w)); s.rs[i] = float(std::sin(w));
        s.e1[i] = 0.005f; s.e2[i] = 0.003f; s.d1[i] = 0.9999f; s.d2[i] = 0.99999f; s.gl[i] = 1; s.gr[i] = 0.5f;
    }
}

TEST(DSP, KernelScalarAndAvx2Agree) {
    const KernelFn best = selectKernel(true);
    if (best == renderPartialsScalar) { std::printf("  (AVX2 unavailable: skipped comparison)\n"); return; }
    auto a = std::make_unique<PartialState>(), b = std::make_unique<PartialState>();
    fill(*a); fill(*b);
    alignas(32) static float al[kChunk * kSimd], ar[kChunk * kSimd], bl[kChunk * kSimd], br[kChunk * kSimd];
    double worst = 0;
    for (int block = 0; block < 100; ++block) {
        std::memset(al, 0, sizeof al); std::memset(ar, 0, sizeof ar); std::memset(bl, 0, sizeof bl); std::memset(br, 0, sizeof br);
        renderPartialsScalar(*a, kMaxLanes, al, ar, kChunk);
        best(*b, kMaxLanes, bl, br, kChunk);
        for (int i = 0; i < kChunk * kSimd; ++i) worst = std::max(worst, double(std::abs(al[i] - bl[i])));
    }
    CHECK(worst < 2e-4);
}

TEST(DSP, PhasorStaysStable) {
    auto s = std::make_unique<PartialState>();
    fill(*s);
    for (int i = 0; i < kMaxLanes; ++i) s->d1[i] = s->d2[i] = 1.0f;
    alignas(32) static float l[kChunk * kSimd], r[kChunk * kSimd];
    const KernelFn k = selectKernel(true);
    for (int block = 0; block < 40000; ++block) k(*s, kMaxLanes, l, r, kChunk); // ~53 s at 48 kHz
    for (int i = 0; i < kMaxLanes; ++i) CHECK_NEAR(std::hypot(s->c[i], s->s[i]), 1.0, 1e-3);
}

TEST(DSP, FftFindsSine) {
    std::vector<std::complex<double>> x(1024);
    for (size_t i = 0; i < x.size(); ++i) x[i] = std::sin(kTwoPi * 37.0 * double(i) / 1024.0);
    fft(x);
    size_t best = 1;
    for (size_t i = 1; i < 512; ++i) if (std::abs(x[i]) > std::abs(x[best])) best = i;
    CHECK(best == 37);
    CHECK_NEAR(std::abs(x[37]), 512.0, 1e-6);
}

TEST(DSP, VqtPeaksAtTone) {
    std::vector<float> x(48000);
    for (size_t i = 0; i < x.size(); ++i) x[i] = float(0.5 * std::sin(kTwoPi * 440.0 * double(i) / 48000.0));
    for (const int bpo : {36, 48}) {
        const auto v = vqt(x, 48000, 0, 110, 3520, bpo, 0.0, 0.1, 4);
        CHECK(v.frames.size() == 4);
        size_t best = 0;
        for (size_t i = 0; i < v.hz.size(); ++i) if (v.frames[2][i] > v.frames[2][best]) best = i;
        CHECK_NEAR(1200 * std::log2(v.hz[best] / 440.0), 0, 1200.0 / bpo);
        CHECK_NEAR(v.frames[2][best], 0.5, 0.05);
    }
}

TEST(DSP, HpssSeparatesClickFromTone) {
    std::vector<float> x(48000);
    for (size_t i = 0; i < x.size(); ++i) x[i] = float(0.3 * std::sin(kTwoPi * 1000.0 * double(i) / 48000.0));
    x[24000] = 1.0f;
    const auto s = stft(x, 0, x.size(), 1024, 256, 48000);
    Spectrogram h, p;
    hpss(s, h, p);
    const int tone = 21, clickFrame = 24000 / 256;
    CHECK(h.at(20, tone) > 5 * p.at(20, tone));
    CHECK(p.at(clickFrame, 200) > 5 * h.at(clickFrame, 200));
}

TEST(DSP, WaveguidePitchAndStability) {
    WaveguideString w;
    w.prepare(220.0, 48000, 5.0, 0.05);
    std::vector<float> y(48000);
    for (size_t i = 0; i < y.size(); ++i) y[i] = float(w.process(i == 0 ? 1.0 : 0.0));
    double best = 0, bestHz = 0;
    for (double hz = 210; hz <= 230; hz += 0.05) {
        const double a = std::abs(probe(y, 0, 40000, hz, 48000));
        if (a > best) { best = a; bestHz = hz; }
    }
    CHECK_NEAR(1200 * std::log2(bestHz / 220.0), 0, 6);
    double late = 0;
    for (size_t i = 40000; i < y.size(); ++i) late = std::max(late, double(std::abs(y[i])));
    CHECK(late < 1.0);
}

TEST(DSP, FdnEnergyDecays) {
    FdnReverb r;
    r.prepare(48000);
    r.set(1.0, 0.3);
    std::vector<double> l(48000 * 4, 0.0), rr(48000 * 4, 0.0);
    l[0] = rr[0] = 1.0;
    r.process(l.data(), rr.data(), int(l.size()), 1.0);
    const auto energy = [&](size_t a, size_t b) { double e = 0; for (size_t i = a; i < b; ++i) e += l[i] * l[i]; return e; };
    CHECK(energy(1000, 24000) > 100 * energy(96000, 120000));
    CHECK(energy(168000, 192000) < 1e-8);
}

TEST(DSP, HarderHammerIsBrighter) {
    HammerPulse soft, hard;
    soft.simulate(60, 0.15);
    hard.simulate(60, 1.0);
    CHECK(hard.contactSeconds() < soft.contactSeconds());
    CHECK(hard.response(2500) > soft.response(2500));
    CHECK_NEAR(hard.response(0), 1.0, 1e-9);
}

TEST(DSP, BaselineKernelMatchesReferenceResonators) {
    constexpr int lanes = 24, n = 64; // three groups of kSimd: accumulation wraps
    auto st = std::make_unique<PartialState>();
    *st = PartialState{};
    for (int i = 0; i < lanes; ++i) {
        const float w = 0.02f + 0.05f * float(i);
        st->c[i] = 1.0f; st->s[i] = 0.0f;
        st->rc[i] = std::cos(w); st->rs[i] = std::sin(w);
        st->e1[i] = 0.02f; st->e2[i] = 0.01f;
        st->d1[i] = 0.999f; st->d2[i] = 0.9999f;
        st->gl[i] = 0.7f; st->gr[i] = 0.3f;
    }
    alignas(32) float l[n * kSimd] = {}, r[n * kSimd] = {};
    renderPartialsScalar(*st, lanes, l, r, n);
    for (int k = 0; k < n; ++k)
        for (int j = 0; j < kSimd; ++j) {
            double wantL = 0, wantR = 0;
            for (int i = j; i < lanes; i += kSimd) {
                const double w = 0.02f + 0.05f * float(i);
                const double y = (0.02 * std::pow(double(0.999f), k) + 0.01 * std::pow(double(0.9999f), k)) * std::sin(w * k);
                wantL += y * 0.7f; wantR += y * 0.3f;
            }
            CHECK_NEAR(l[k * kSimd + j], wantL, 1e-5);
            CHECK_NEAR(r[k * kSimd + j], wantR, 1e-5);
        }
}
