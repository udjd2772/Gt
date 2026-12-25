#include "MeasurementEngine/Spectral.h"
#include "Core/Common.h"

namespace sfim {

size_t nextPow2(size_t n) { size_t p = 1; while (p < n) p <<= 1; return p; }

void fft(std::vector<std::complex<double>>& x) {
    const size_t n = x.size();
    if (n < 2 || (n & (n - 1)) != 0) return;
    for (size_t i = 1, j = 0; i < n; ++i) {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(x[i], x[j]);
    }
    std::vector<std::complex<double>> tw(n / 2);
    for (size_t i = 0; i < n / 2; ++i) tw[i] = std::polar(1.0, -kTwoPi * double(i) / double(n));
    for (size_t len = 2; len <= n; len <<= 1) {
        const size_t step = n / len;
        for (size_t i = 0; i < n; i += len)
            for (size_t k = 0; k < len / 2; ++k) {
                const auto v = x[i + k + len / 2] * tw[k * step];
                x[i + k + len / 2] = x[i + k] - v;
                x[i + k] += v;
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

std::complex<double> probe(const std::vector<float>& x, ptrdiff_t start, int length, double hz, double sr) {
    const double w = kTwoPi * hz / sr, ww = kTwoPi / length;
    const std::complex<double> rot = std::polar(1.0, -w), wrot = std::polar(1.0, ww);
    std::complex<double> ph = std::polar(1.0, w * (length / 2)), wp(1.0, 0.0), acc(0.0, 0.0);
    double norm = 0;
    for (int i = 0; i < length; ++i) {
        const double win = 0.5 - 0.5 * wp.real();
        const ptrdiff_t k = start + i;
        if (k >= 0 && k < static_cast<ptrdiff_t>(x.size())) acc += double(x[size_t(k)]) * win * ph;
        norm += win;
        ph *= rot;
        wp *= wrot;
    }
    return norm > 0 ? acc * (2.0 / norm) : std::complex<double>();
}

VqtResult vqt(const std::vector<float>& x, double sr, size_t start, double fMin, double fMax,
              int bpo, double gamma, double hopSeconds, int maxFrames) {
    VqtResult r;
    r.hopSeconds = hopSeconds;
    const double alpha = std::pow(2.0, 1.0 / bpo) - 1.0;
    for (double f = fMin; f <= std::min(fMax, sr * 0.45); f *= 1.0 + alpha) r.hz.push_back(f);
    const size_t hop = std::max<size_t>(1, static_cast<size_t>(hopSeconds * sr));
    for (int t = 0; t < maxFrames; ++t) {
        const size_t centre = start + static_cast<size_t>(t) * hop;
        if (centre >= x.size()) break;
        std::vector<float> frame(r.hz.size());
        for (size_t b = 0; b < r.hz.size(); ++b) {
            const int len = std::max(32, static_cast<int>(sr / (alpha * r.hz[b] + gamma)));
            // Window starts at the analysis origin while it would otherwise precede it.
            const ptrdiff_t first = std::max<ptrdiff_t>(ptrdiff_t(start), ptrdiff_t(centre) - len / 2);
            frame[b] = static_cast<float>(std::abs(probe(x, first, len, r.hz[b], sr)));
        }
        r.frames.push_back(std::move(frame));
    }
    return r;
}

} // namespace sfim
