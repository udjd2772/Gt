#include "MeasurementEngine/Analyzer.h"
#include "MeasurementEngine/Spectral.h"
#include "Core/Common.h"
#include <numeric>

namespace sfim {
namespace {

struct Line { double slope = 0, intercept = 0, sse = 1.0e300, r2 = 0; };

Line fitLine(const std::vector<double>& x, const std::vector<double>& y, size_t a, size_t b) {
    Line l;
    const double n = static_cast<double>(b - a);
    if (b - a < 3) return l;
    double sx = 0, sy = 0, sxx = 0, sxy = 0;
    for (size_t i = a; i < b; ++i) { sx += x[i]; sy += y[i]; sxx += x[i] * x[i]; sxy += x[i] * y[i]; }
    const double den = n * sxx - sx * sx;
    if (std::abs(den) < 1.0e-12) return l;
    l.slope = (n * sxy - sx * sy) / den;
    l.intercept = (sy - l.slope * sx) / n;
    double sse = 0, sst = 0;
    for (size_t i = a; i < b; ++i) {
        const double e = y[i] - (l.slope * x[i] + l.intercept);
        sse += e * e;
        sst += (y[i] - sy / n) * (y[i] - sy / n);
    }
    l.sse = sse;
    l.r2 = sst > 1.0e-9 ? std::max(0.0, 1.0 - sse / sst) : 1.0;
    return l;
}

size_t findOnset(const std::vector<float>& x) {
    float peak = 0;
    for (const float v : x) peak = std::max(peak, std::abs(v));
    if (peak < 1.0e-4f) return x.size();
    for (size_t i = 0; i < x.size(); ++i)
        if (std::abs(x[i]) > peak * 0.02f) return i;
    return x.size();
}

/** Peak search in an interpolated magnitude spectrum. */
struct Spectrum {
    std::vector<double> mag;
    double binHz = 1;
    bool peak(double lo, double hi, double& hz, double& amp) const {
        const auto a = static_cast<ptrdiff_t>(std::max(1.0, std::floor(lo / binHz)));
        const auto b = static_cast<ptrdiff_t>(std::min(double(mag.size()) - 2, std::ceil(hi / binHz)));
        ptrdiff_t best = -1;
        for (ptrdiff_t i = a; i <= b; ++i)
            if (mag[size_t(i)] >= mag[size_t(i - 1)] && mag[size_t(i)] > mag[size_t(i + 1)]
                && (best < 0 || mag[size_t(i)] > mag[size_t(best)])) best = i;
        if (best < 0) return false;
        const double l = std::log(mag[size_t(best - 1)] + 1e-20), c = std::log(mag[size_t(best)] + 1e-20),
                     r = std::log(mag[size_t(best + 1)] + 1e-20);
        const double d = (l - 2 * c + r) != 0 ? 0.5 * (l - r) / (l - 2 * c + r) : 0.0;
        hz = (double(best) + std::clamp(d, -0.5, 0.5)) * binHz;
        amp = mag[size_t(best)];
        return true;
    }
    double floorAround(double hz, double span) const {
        const auto a = static_cast<size_t>(std::max(0.0, (hz - span) / binHz));
        const auto b = std::min(mag.size() - 1, static_cast<size_t>((hz + span) / binHz));
        if (b <= a) return 0;
        std::vector<double> v(mag.begin() + ptrdiff_t(a), mag.begin() + ptrdiff_t(b));
        std::nth_element(v.begin(), v.begin() + ptrdiff_t(v.size() / 2), v.end());
        return v[v.size() / 2];
    }
};

Spectrum spectrumOf(const std::vector<float>& x, size_t start, size_t length, double sr) {
    const size_t n = std::max<size_t>(65536, nextPow2(length) * 2);
    std::vector<std::complex<double>> buf(n, 0.0);
    length = std::min(length, x.size() - std::min(start, x.size()));
    for (size_t i = 0; i < length; ++i)
        buf[i] = x[start + i] * (0.5 - 0.5 * std::cos(kTwoPi * double(i) / double(std::max<size_t>(1, length))));
    fft(buf);
    Spectrum s;
    s.binHz = sr / double(n);
    s.mag.resize(n / 2);
    for (size_t i = 0; i < n / 2; ++i) s.mag[i] = std::abs(buf[i]);
    return s;
}

/** Weighted fit of (f_h/h)^2 = a + a*B*h^2 with outlier rejection. */
bool fitStiffString(const std::vector<int>& h, const std::vector<double>& f, const std::vector<double>& w,
                    double& f1, double& B, double& r2) {
    std::vector<char> use(h.size(), 1);
    double a = 0, b = 0;
    for (int pass = 0; pass < 3; ++pass) {
        double sw = 0, sx = 0, sy = 0, sxx = 0, sxy = 0;
        int count = 0;
        for (size_t i = 0; i < h.size(); ++i) {
            if (!use[i]) continue;
            const double x = double(h[i]) * h[i], y = (f[i] / h[i]) * (f[i] / h[i]);
            sw += w[i]; sx += w[i] * x; sy += w[i] * y; sxx += w[i] * x * x; sxy += w[i] * x * y; ++count;
        }
        if (count == 0) return false;
        const double den = sw * sxx - sx * sx;
        if (count < 2 || std::abs(den) < 1e-12) { a = sy / sw; b = 0; }
        else { b = (sw * sxy - sx * sy) / den; a = (sy - b * sx) / sw; }
        if (a <= 0) return false;
        if (b < 0) { b = 0; a = sy / sw; }
        for (size_t i = 0; i < h.size(); ++i) {
            const double model = h[i] * std::sqrt(a + b * h[i] * h[i]);
            use[i] = std::abs(1200.0 * std::log2(f[i] / model)) < (pass == 0 ? 25.0 : 10.0);
        }
        use[0] = 1;
    }
    B = std::clamp(b / a, 0.0, 0.05);
    f1 = std::sqrt(a * (1.0 + B));
    double sse = 0, sst = 0, mean = 0;
    int count = 0;
    for (size_t i = 0; i < h.size(); ++i) if (use[i]) { mean += f[i] / h[i]; ++count; }
    mean /= std::max(1, count);
    for (size_t i = 0; i < h.size(); ++i)
        if (use[i]) {
            const double y = f[i] / h[i], m = std::sqrt(a + b * h[i] * h[i]);
            sse += (y - m) * (y - m); sst += (y - mean) * (y - mean);
        }
    r2 = sst > 1e-9 ? std::max(0.0, 1.0 - sse / sst) : 1.0;
    return true;
}

struct Envelope { std::vector<double> t, db; std::vector<double> phase; };

struct Decay { double amp = 0, t60Fast = 1, t60Slow = 1, mix = 1, r2 = 0; };

Decay fitDecay(const Envelope& e, double floorDb) {
    Decay d;
    size_t peak = 0;
    for (size_t i = 1; i < e.db.size() && e.t[i] < 0.25; ++i) if (e.db[i] > e.db[peak]) peak = i;
    size_t end = peak;
    const double stop = std::max(floorDb + 6.0, e.db.empty() ? 0.0 : e.db[peak] - 60.0);
    while (end < e.db.size() && e.db[end] > stop) ++end;
    if (e.db.empty() || end - peak < 5) {
        d.amp = e.db.empty() ? 0 : dbToGain(e.db[peak]);
        d.t60Fast = d.t60Slow = 0.15;
        d.r2 = 0.3;
        return d;
    }
    const Line single = fitLine(e.t, e.db, peak, end);
    Line first = single, second = single;
    double best = single.sse;
    const size_t step = std::max<size_t>(1, (end - peak) / 60);
    size_t split = 0;
    for (size_t k = peak + 4; k + 4 < end; k += step) {
        const Line a = fitLine(e.t, e.db, peak, k), b = fitLine(e.t, e.db, k, end);
        if (a.sse + b.sse < best) { best = a.sse + b.sse; first = a; second = b; split = k; }
    }
    const auto t60 = [](double slope) { return std::clamp(slope < -0.5 ? -60.0 / slope : 120.0, 0.02, 120.0); };
    // Two stages only when clearly better and physically ordered.
    const bool twoStage = split != 0 && best < 0.6 * single.sse && second.slope > first.slope && second.slope < -0.2;
    const double a0 = dbToGain(std::min(6.0, (twoStage ? first.intercept : single.intercept)));
    if (twoStage) {
        const double slow = std::min(a0 * 0.95, dbToGain(second.intercept));
        d.amp = a0;
        d.mix = std::clamp(slow / a0, 0.02, 0.95);
        d.t60Slow = t60(second.slope);
        d.t60Fast = std::min(d.t60Slow, t60(first.slope));
        const double sst = single.r2 < 1 ? single.sse / (1 - single.r2) : single.sse + 1e-9;
        d.r2 = sst > 1e-9 ? std::max(0.0, 1.0 - best / sst) : 1.0;
    } else {
        d.amp = a0;
        d.t60Fast = d.t60Slow = t60(single.slope);
        d.mix = 0.5;
        d.r2 = single.r2;
    }
    return d;
}

/** Dominant amplitude-modulation rate of a partial (unison beating). */
double beatFrequency(const Envelope& e, double floorDb) {
    size_t end = 0;
    while (end < e.db.size() && e.db[end] > floorDb + 10.0) ++end;
    if (end < 24 || e.t[end - 1] < 1.0) return 0;
    const Line l = fitLine(e.t, e.db, 0, end);
    const double span = e.t[end - 1] - e.t[0];
    double bestHz = 0, bestPower = 0, total = 0;
    int n = 0;
    for (double hz = std::max(0.4, 1.5 / span); hz <= 8.0; hz += 0.1, ++n) {
        std::complex<double> acc;
        for (size_t i = 0; i < end; ++i) acc += (e.db[i] - l.slope * e.t[i] - l.intercept) * std::polar(1.0, -kTwoPi * hz * e.t[i]);
        const double p = std::norm(acc) / double(end * end);
        total += p;
        if (p > bestPower) { bestPower = p; bestHz = hz; }
    }
    return (n > 0 && bestPower > 6.0 * total / n && bestPower > 0.25) ? bestHz : 0.0;
}

} // namespace

// YIN (cumulative mean normalised difference): robust against a weak fundamental.
double estimateMidiPitch(const AudioData& audio) {
    if (audio.frames() == 0 || audio.sampleRate < 8000) return -1;
    const double sr = audio.sampleRate;
    const std::vector<float> x = audio.mono();
    const size_t onset = findOnset(x);
    if (onset >= x.size()) return -1;
    size_t start = onset + static_cast<size_t>(0.05 * sr);
    size_t maxLag = static_cast<size_t>(sr / 25.0);
    if (start + 2 * maxLag > x.size()) start = onset;
    if (start + 2 * maxLag > x.size()) maxLag = (x.size() - start) / 2;
    const size_t window = maxLag, minLag = std::max<size_t>(2, static_cast<size_t>(sr / 4500.0));
    if (maxLag <= minLag + 2) return -1;
    std::vector<double> d(maxLag + 1, 1.0);
    double running = 0;
    for (size_t lag = 1; lag <= maxLag; ++lag) {
        double sum = 0;
        for (size_t i = 0; i < window; ++i) {
            const double e = double(x[start + i]) - double(x[start + i + lag]);
            sum += e * e;
        }
        running += sum;
        d[lag] = running > 0 ? sum * double(lag) / running : 1.0;
    }
    size_t best = 0;
    for (size_t lag = minLag; lag < maxLag; ++lag)
        if (d[lag] < 0.2) {
            while (lag + 1 < maxLag && d[lag + 1] < d[lag]) ++lag;
            best = lag;
            break;
        }
    if (best == 0) return -1;
    const double l = d[best - 1], m = d[best], r = d[best + 1], den = l - 2 * m + r;
    const double lag = double(best) + (den != 0 ? std::clamp(0.5 * (l - r) / den, -0.5, 0.5) : 0.0);
    return hzToMidi(sr / lag);
}

bool analyzeNote(const AudioData& audio, const SampleRef& ref, const AnalysisSettings& cfg, SampleAnalysis& out, std::string& error) {
    if (audio.frames() == 0 || audio.sampleRate < 8000) { error = "empty audio"; return false; }
    const double sr = audio.sampleRate;
    std::vector<float> x = audio.mono();
    if (double(x.size()) > cfg.maxSeconds * sr) x.resize(static_cast<size_t>(cfg.maxSeconds * sr));
    const size_t onset = findOnset(x);
    if (onset >= x.size() || x.size() - onset < static_cast<size_t>(0.1 * sr)) { error = "silent or shorter than 100 ms"; return false; }
    if (ref.midi < 0) { error = "no key mapping"; return false; }

    NoteModel& m = out.model;
    NoteReport& rep = out.report;
    m = {};
    rep = {};
    rep.file = ref.path;
    rep.midi = ref.midi;
    const double nominal = midiToHz(ref.midi);

    float peak = 0;
    size_t clipped = 0;
    for (const float v : x) { peak = std::max(peak, std::abs(v)); if (std::abs(v) >= 0.9999f) ++clipped; }
    if (clipped > 16) rep.warnings.push_back("clipping detected");

    // --- VQT: independent pitch check and brightness trajectory -----------------
    const VqtResult q = vqt(x, sr, onset, nominal * 0.5, std::min(nominal * 16.0, 14000.0),
                            std::clamp(cfg.binsPerOctave, 12, 96), 6.0, 0.25, 24);
    if (!q.frames.empty()) {
        const auto centroid = [&q](const std::vector<float>& f) {
            double a = 0, b = 0;
            for (size_t i = 0; i < f.size(); ++i) { const double p = double(f[i]) * f[i]; a += p * q.hz[i]; b += p; }
            return b > 0 ? float(a / b) : 0.0f;
        };
        rep.brightnessStart = centroid(q.frames.front());
        rep.brightnessEnd = centroid(q.frames.back());
        float maxBin = 0, nearNote = 0;
        for (const auto& f : q.frames)
            for (size_t i = 0; i < f.size(); ++i) {
                maxBin = std::max(maxBin, f[i]);
                const double r = q.hz[i] / nominal;
                const double h = std::round(r);
                if (h >= 1 && std::abs(1200.0 * std::log2(r / h)) < 80) nearNote = std::max(nearNote, f[i]);
            }
        if (nearNote < 0.5f * maxBin) rep.warnings.push_back("strongest VQT component does not fit the mapped key (check mapping)");
    }

    // --- Partial frequencies and inharmonicity ----------------------------------
    const size_t skip = static_cast<size_t>(0.04 * sr);
    const size_t want = static_cast<size_t>(std::clamp(120.0 / nominal, 0.25, 1.5) * sr);
    const size_t specStart = std::min(onset + skip, x.size() - 1);
    const Spectrum spec = spectrumOf(x, specStart, std::min(want, x.size() - specStart), sr);

    double f1 = 0, amp1 = 0;
    const bool hasFundamental = spec.peak(nominal * 0.955, nominal * 1.047, f1, amp1);
    if (!hasFundamental) f1 = nominal;
    double B = 0, inhR2 = 0;
    std::vector<int> hs;
    std::vector<double> fs, ws;
    double maxAmp = hasFundamental ? amp1 : 0;
    for (int h = 1; h <= cfg.maxPartials; ++h) {
        const double pred = h * f1 * std::sqrt((1.0 + B * h * h) / (1.0 + B));
        if (pred > std::min(sr * 0.45, 15000.0)) break;
        // Widen the search until inharmonicity has been estimated (short treble strings).
        const double frac = hs.size() < 3 ? 0.06 : (h < 6 ? 0.018 : 0.012);
        const double half = std::min(0.4 * f1, pred * frac + 2 * spec.binHz);
        double f = 0, a = 0;
        if (!spec.peak(pred - half, pred + half, f, a)) continue;
        if (a < 4.0 * spec.floorAround(pred, f1 * 1.5) || a < maxAmp * 3.0e-4) continue;
        maxAmp = std::max(maxAmp, a);
        hs.push_back(h); fs.push_back(f); ws.push_back(a / (maxAmp + 1e-20) + 0.02);
        if (hs.size() >= 2) {
            double nf = f1, nb = B, r2 = 0;
            if (fitStiffString(hs, fs, ws, nf, nb, r2) && std::abs(1200 * std::log2(nf / nominal)) < 90) { f1 = nf; B = nb; inhR2 = r2; }
        }
    }
    if (hs.empty()) { error = "no harmonic structure found near the mapped key"; return false; }
    if (hs.size() < 3) { rep.warnings.push_back("too few partials to estimate inharmonicity"); inhR2 = 0.3; f1 = fs[0] / hs[0]; B = 0; }

    // --- Per-partial envelopes and decay models ---------------------------------
    const int win = static_cast<int>(std::clamp(5.0 / f1, 0.02, 0.2) * sr);
    const int hop = std::max(1, win / 4);
    const ptrdiff_t first = ptrdiff_t(onset);
    const size_t frames = (x.size() - onset) > size_t(win) ? (x.size() - onset - size_t(win)) / size_t(hop) + 1 : 1;
    const size_t stride = std::max<size_t>(1, frames / 1200);

    const int strings = cfg.stringedKeyboard ? (ref.midi < 33 ? 1 : ref.midi < 45 ? 2 : 3) : 1;
    double r2Sum = 0, r2Weight = 0, beatCents = 0;
    int beatCount = 0, count = 0;
    double snr = 0;
    std::vector<double> partialHz;
    for (int h = 1; h <= cfg.maxPartials; ++h) {
        const double law = h * f1 * std::sqrt((1.0 + B * h * h) / (1.0 + B));
        if (law > std::min(sr * 0.45, 15000.0)) break;
        double f = law;
        for (size_t i = 0; i < hs.size(); ++i)
            if (hs[i] == h && std::abs(1200 * std::log2(fs[i] / law)) < 20) f = fs[i];
        Envelope env;
        const ProbeKernel partial(win, f, sr);
        for (size_t t = 0; t < frames; t += stride) {
            const auto c = partial.apply(x, first + ptrdiff_t(t) * hop);
            env.t.push_back((double(t) * hop + win * 0.5) / sr);
            env.db.push_back(gainToDb(std::abs(c)));
            env.phase.push_back(std::arg(c));
        }
        // Noise floor: same window, half way towards the neighbouring partial.
        std::vector<double> floorVals;
        const ProbeKernel between(win, f + 0.5 * f1, sr);
        for (size_t t = 0; t < frames; t += std::max<size_t>(1, frames / 9))
            floorVals.push_back(gainToDb(std::abs(between.apply(x, first + ptrdiff_t(t) * hop))));
        std::sort(floorVals.begin(), floorVals.end());
        const double floorDb = std::max(-140.0, floorVals[floorVals.size() / 3]);
        Decay d = fitDecay(env, floorDb);
        partialHz.push_back(f);
        auto& p = m.partials[size_t(h - 1)];
        const bool audible = gainToDb(d.amp) > floorDb + 8.0 && d.amp > 2.0e-5;
        p.amp = audible ? float(std::min(4.0, d.amp)) : 0.0f;
        p.cents = float(std::clamp(1200.0 * std::log2(f / law), -100.0, 100.0));
        p.t60Fast = float(d.t60Fast);
        p.t60Slow = float(d.t60Slow);
        p.slowMix = float(d.mix);
        // Phase of the demodulated partial referred back to the onset.
        p.phase = float(std::remainder(env.phase.front() - kTwoPi * f * (win / 2) / sr, kTwoPi));
        if (audible) {
            count = h;
            r2Sum += d.r2 * d.amp; r2Weight += d.amp;
            snr = std::max(snr, gainToDb(d.amp) - floorDb);
            if (strings > 1 && h <= 6) {
                const double beat = beatFrequency(env, floorDb);
                if (beat > 0) { beatCents += 1200.0 * std::log2((f + beat) / f); ++beatCount; }
            }
        }
    }
    if (count == 0) { error = "partials are below the noise floor"; return false; }

    m.midi = ref.midi;
    m.velocity = float((ref.loVel + ref.hiVel) * 0.5 / 127.0);
    m.roundRobin = ref.roundRobin;
    m.f0 = float(f1);
    m.inharmonicity = float(B);
    m.strings = strings;
    m.detuneCents = float(beatCount ? std::min(8.0, beatCents / beatCount) : 0.0);
    m.partialCount = count;

    // --- Attack time ------------------------------------------------------------
    const size_t block = std::max<size_t>(1, static_cast<size_t>(std::max(0.001, 1.0 / f1) * sr));
    std::vector<double> rms;
    for (size_t i = onset; i + block <= std::min(x.size(), onset + static_cast<size_t>(0.4 * sr)); i += block) {
        double e = 0;
        for (size_t k = 0; k < block; ++k) e += double(x[i + k]) * x[i + k];
        rms.push_back(std::sqrt(e / double(block)));
    }
    if (!rms.empty()) {
        const double top = *std::max_element(rms.begin(), rms.end());
        size_t i = 0;
        while (i < rms.size() && rms[i] < 0.8 * top) ++i;
        m.attackMs = float(std::clamp(1000.0 * double((i + 1) * block) / sr * 0.8, 0.3, 500.0));
    }
    m.releaseT60 = float(0.45 - 0.3 * std::clamp((ref.midi - 21) / 87.0, 0.0, 1.0));

    // --- Residual (HPSS): onset noise bands and decay ----------------------------
    const int nfft = 2048, shop = 512;
    const Spectrogram s = stft(x, onset, std::min(x.size() - onset, static_cast<size_t>(0.6 * sr)), nfft, shop, sr);
    Spectrogram harm, perc;
    hpss(s, harm, perc);
    const double binHz = sr / nfft;
    std::vector<char> tonal(size_t(s.bins), 0);
    for (const double f : partialHz) {
        const int c = int(std::lround(f / binHz));
        for (int k = std::max(0, c - 2); k <= std::min(s.bins - 1, c + 2); ++k) tonal[size_t(k)] = 1;
    }
    std::vector<double> frameEnergy(size_t(s.frames), 0.0);
    std::array<double, kNoiseBands> onsetPower{};
    for (int f = 0; f < s.frames; ++f)
        for (int b = 1; b < s.bins; ++b) {
            if (tonal[size_t(b)]) continue;
            const double mag = perc.at(f, b);
            const double power = 2.0 * mag * mag / (nfft * s.windowPower);
            frameEnergy[size_t(f)] += power;
            if (f < 4) {
                const int band = int(std::lround(std::log2(std::max(1.0, b * binHz) / kNoiseBandHz[0])));
                if (band >= 0 && band < kNoiseBands) onsetPower[size_t(band)] += power / 4.0;
            }
        }
    for (size_t b = 0; b < kNoiseBands; ++b) m.noiseAmp[b] = float(std::min(1.0, std::sqrt(onsetPower[b])));
    {
        size_t top = size_t(std::max_element(frameEnergy.begin(), frameEnergy.end()) - frameEnergy.begin());
        size_t i = top;
        while (i < frameEnergy.size() && frameEnergy[i] > frameEnergy[top] * 0.01) ++i; // -20 dB
        m.noiseT60 = float(std::clamp(3.0 * double(i - top + 1) * shop / sr, 0.01, 1.0));
    }

    // --- Long-window residual on a log grid (body/soundboard modes) --------------
    out.residualGrid.assign(kBodyGridSize, 0.0f);
    for (int g = 0; g < kBodyGridSize; ++g) {
        const double hz = 50.0 * std::pow(2.0, g / 24.0);
        bool nearPartial = false;
        for (const double f : partialHz) if (std::abs(hz - f) < std::max(8.0, f * 0.03)) nearPartial = true;
        double f = 0, a = 0;
        if (!nearPartial && hz < sr * 0.45 && spec.peak(hz * 0.985, hz * 1.015, f, a)) out.residualGrid[size_t(g)] = float(a / (maxAmp + 1e-20));
    }

    rep.f0 = m.f0;
    rep.inharmonicity = m.inharmonicity;
    rep.tuningCents = float(1200.0 * std::log2(f1 / nominal));
    rep.decayFit = float(r2Weight > 0 ? r2Sum / r2Weight : 0);
    rep.inharmonicityFit = float(inhR2);
    rep.noiseSnrDb = float(snr);
    rep.confidence = float(std::clamp(0.45 * rep.decayFit + 0.25 * inhR2 + 0.3 * std::clamp(snr / 50.0, 0.0, 1.0)
                                      - (hasFundamental ? 0.0 : 0.15), 0.0, 1.0));
    if (std::abs(rep.tuningCents) > 50) rep.warnings.push_back("pitch is more than 50 cents from the mapped key");
    if (rep.confidence < 0.5) rep.warnings.push_back("low confidence measurement");
    m.confidence = rep.confidence;
    return true;
}

bool analyzeNoise(const AudioData& audio, NoiseMeasurement& out, std::string& error) {
    if (audio.frames() == 0) { error = "empty audio"; return false; }
    const auto x = audio.mono();
    const size_t onset = findOnset(x);
    if (onset >= x.size()) { error = "silent"; return false; }
    const size_t block = static_cast<size_t>(0.01 * audio.sampleRate);
    std::vector<double> rms;
    for (size_t i = onset; i + block <= x.size() && rms.size() < 300; i += block) {
        double e = 0;
        for (size_t k = 0; k < block; ++k) e += double(x[i + k]) * x[i + k];
        rms.push_back(std::sqrt(e / double(block)));
    }
    if (rms.empty()) { error = "too short"; return false; }
    const size_t top = size_t(std::max_element(rms.begin(), rms.end()) - rms.begin());
    size_t i = top;
    while (i < rms.size() && rms[i] > rms[top] * 0.1) ++i;
    out.amp = float(std::min(1.0, rms[top]));
    out.t60 = float(std::clamp(3.0 * double(i - top + 1) * 0.01, 0.02, 3.0));
    const Spectrum s = spectrumOf(x, onset, std::min(x.size() - onset, size_t(0.1 * audio.sampleRate)), audio.sampleRate);
    double num = 0, den = 0;
    for (size_t k = 1; k < s.mag.size(); ++k) { const double p = s.mag[k] * s.mag[k]; num += p * std::log(double(k) * s.binHz); den += p; }
    out.hz = float(std::clamp(den > 0 ? std::exp(num / den) : 500.0, 40.0, 8000.0));
    return true;
}

} // namespace sfim
