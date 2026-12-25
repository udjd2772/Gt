#include "MeasurementEngine/Spectral.h"
#include "Core/Common.h"

namespace sfim {

size_t nextPow2(size_t n) { size_t p = 1; while (p < n) p <<= 1; return p; }

namespace {
/** Twiddles for the last size used on this thread: analysis repeats a few sizes many times. */
const std::vector<std::complex<double>>& twiddles(size_t n) {
    thread_local std::vector<std::complex<double>> table;
    if (table.size() != n / 2) {
        table.resize(n / 2);
        for (size_t i = 0; i < n / 2; ++i) table[i] = std::polar(1.0, -kTwoPi * double(i) / double(n));
    }
    return table;
}
} // namespace

void fft(std::vector<std::complex<double>>& x) {
    const size_t n = x.size();
    if (n < 2 || (n & (n - 1)) != 0) return;
    for (size_t i = 1, j = 0; i < n; ++i) {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(x[i], x[j]);
    }
    const auto& tw = twiddles(n);
    for (size_t len = 2; len <= n; len <<= 1) {
        const size_t step = n / len;
        for (size_t i = 0; i < n; i += len)
            for (size_t k = 0; k < len / 2; ++k) {
                // Written out: std::complex multiplication adds costly NaN recovery on some compilers.
                const auto w = tw[k * step], b = x[i + k + len / 2], a = x[i + k];
                const double re = b.real() * w.real() - b.imag() * w.imag();
                const double im = b.real() * w.imag() + b.imag() * w.real();
                x[i + k + len / 2] = {a.real() - re, a.imag() - im};
                x[i + k] = {a.real() + re, a.imag() + im};
            }
    }
}

Spectrogram stft(const std::vector<float>& x, size_t start, size_t length, int fftSize, int hop, double sr) {
    Spectrogram s;
    s.fftSize = fftSize; s.hop = hop; s.sampleRate = sr; s.bins = fftSize / 2 + 1;
    s.frames = static_cast<int>(length / static_cast<size_t>(hop)) + 1;
    s.mag.assign(static_cast<size_t>(s.frames) * static_cast<size_t>(s.bins), 0.0f);
    std::vector<double> window(static_cast<size_t>(fftSize));
    for (int i = 0; i < fftSize; ++i) {
        window[size_t(i)] = 0.5 - 0.5 * std::cos(kTwoPi * i / fftSize);
        s.windowPower += window[size_t(i)] * window[size_t(i)];
    }
    std::vector<std::complex<double>> buf(static_cast<size_t>(fftSize));
    for (int f = 0; f < s.frames; ++f) {
        const ptrdiff_t first = static_cast<ptrdiff_t>(start) + ptrdiff_t(f) * hop - fftSize / 2;
        for (int i = 0; i < fftSize; ++i) {
            const ptrdiff_t k = first + i;
            buf[size_t(i)] = (k >= 0 && k < static_cast<ptrdiff_t>(x.size())) ? x[size_t(k)] * window[size_t(i)] : 0.0;
        }
        fft(buf);
        for (int b = 0; b < s.bins; ++b) s.at(f, b) = static_cast<float>(std::abs(buf[size_t(b)]));
    }
    return s;
}

static float median(std::vector<float>& v) {
    const auto mid = v.begin() + static_cast<ptrdiff_t>(v.size() / 2);
    std::nth_element(v.begin(), mid, v.end());
    return *mid;
}

void hpss(const Spectrogram& in, Spectrogram& h, Spectrogram& p, int timeSpan, int freqSpan) {
    h = in; p = in;
    std::vector<float> window;
    for (int f = 0; f < in.frames; ++f) {
        for (int b = 0; b < in.bins; ++b) {
            window.clear();
            for (int k = std::max(0, f - timeSpan / 2); k <= std::min(in.frames - 1, f + timeSpan / 2); ++k) window.push_back(in.at(k, b));
            const float hm = median(window);
            window.clear();
            for (int k = std::max(0, b - freqSpan / 2); k <= std::min(in.bins - 1, b + freqSpan / 2); ++k) window.push_back(in.at(f, k));
            const float pm = median(window);
            const float denom = hm * hm + pm * pm + 1.0e-20f;
            h.at(f, b) = in.at(f, b) * hm * hm / denom;
            p.at(f, b) = in.at(f, b) * pm * pm / denom;
        }
    }
}

ProbeKernel::ProbeKernel(int length, double hz, double sr) {
    const size_t n = static_cast<size_t>(std::max(0, length));
    re.resize(n);
    im.resize(n);
    const double w = kTwoPi * hz / sr, ww = kTwoPi / length;
    const double cr = std::cos(w), ci = -std::sin(w), wr = std::cos(ww), wi = std::sin(ww);
    double pr = std::cos(w * (length / 2)), pi = std::sin(w * (length / 2)), hr = 1.0, hi = 0.0, norm = 0;
    for (size_t i = 0; i < n; ++i) {
        const double win = 0.5 - 0.5 * hr;
        re[i] = win * pr;
        im[i] = win * pi;
        norm += win;
        const double nr = pr * cr - pi * ci;
        pi = pr * ci + pi * cr;
        pr = nr;
        const double mr = hr * wr - hi * wi;
        hi = hr * wi + hi * wr;
        hr = mr;
    }
    scale = norm > 0 ? 2.0 / norm : 0.0;
}

std::complex<double> ProbeKernel::apply(const std::vector<float>& x, ptrdiff_t start) const {
    // Samples outside the signal count as silence.
    const ptrdiff_t n = static_cast<ptrdiff_t>(re.size());
    ptrdiff_t i = std::max<ptrdiff_t>(0, -start);
    const ptrdiff_t end = std::min(n, static_cast<ptrdiff_t>(x.size()) - start);
    double ar = 0, ai = 0;
#if defined(SFIM_X64)
    __m128d r0 = _mm_setzero_pd(), r1 = _mm_setzero_pd(), i0 = _mm_setzero_pd(), i1 = _mm_setzero_pd();
    for (; i + 4 <= end; i += 4) {
        const __m128 v = _mm_loadu_ps(x.data() + start + i);
        const __m128d lo = _mm_cvtps_pd(v), hi = _mm_cvtps_pd(_mm_movehl_ps(v, v));
        r0 = _mm_add_pd(r0, _mm_mul_pd(lo, _mm_loadu_pd(re.data() + i)));
        r1 = _mm_add_pd(r1, _mm_mul_pd(hi, _mm_loadu_pd(re.data() + i + 2)));
        i0 = _mm_add_pd(i0, _mm_mul_pd(lo, _mm_loadu_pd(im.data() + i)));
        i1 = _mm_add_pd(i1, _mm_mul_pd(hi, _mm_loadu_pd(im.data() + i + 2)));
    }
    r0 = _mm_add_pd(r0, r1);
    i0 = _mm_add_pd(i0, i1);
    ar = _mm_cvtsd_f64(_mm_add_sd(r0, _mm_unpackhi_pd(r0, r0)));
    ai = _mm_cvtsd_f64(_mm_add_sd(i0, _mm_unpackhi_pd(i0, i0)));
#endif
    for (; i < end; ++i) {
        const double v = x[static_cast<size_t>(start + i)];
        ar += v * re[static_cast<size_t>(i)];
        ai += v * im[static_cast<size_t>(i)];
    }
    return {ar * scale, ai * scale};
}

std::complex<double> probe(const std::vector<float>& x, ptrdiff_t start, int length, double hz, double sr) {
    return ProbeKernel(length, hz, sr).apply(x, start);
}

VqtResult vqt(const std::vector<float>& x, double sr, size_t start, double fMin, double fMax,
              int bpo, double gamma, double hopSeconds, int maxFrames) {
    VqtResult r;
    r.hopSeconds = hopSeconds;
    const double alpha = std::pow(2.0, 1.0 / bpo) - 1.0;
    for (double f = fMin; f <= std::min(fMax, sr * 0.45); f *= 1.0 + alpha) r.hz.push_back(f);
    const size_t hop = std::max<size_t>(1, static_cast<size_t>(hopSeconds * sr));
    std::vector<ProbeKernel> kernels;
    kernels.reserve(r.hz.size());
    for (const double hz : r.hz)
        kernels.emplace_back(std::max(32, static_cast<int>(sr / (alpha * hz + gamma))), hz, sr);
    for (int t = 0; t < maxFrames; ++t) {
        const size_t centre = start + static_cast<size_t>(t) * hop;
        if (centre >= x.size()) break;
        std::vector<float> frame(r.hz.size());
        for (size_t b = 0; b < r.hz.size(); ++b) {
            const int len = kernels[b].length();
            // Window starts at the analysis origin while it would otherwise precede it.
            const ptrdiff_t first = std::max<ptrdiff_t>(ptrdiff_t(start), ptrdiff_t(centre) - len / 2);
            frame[b] = static_cast<float>(std::abs(kernels[b].apply(x, first)));
        }
        r.frames.push_back(std::move(frame));
    }
    return r;
}

} // namespace sfim
