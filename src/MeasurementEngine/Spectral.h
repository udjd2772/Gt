#pragma once
#include <complex>
#include <vector>

namespace sfim {

/** In-place radix-2 FFT; size must be a power of two. */
void fft(std::vector<std::complex<double>>& x);
size_t nextPow2(size_t n);

struct Spectrogram {
    int frames = 0, bins = 0, fftSize = 0, hop = 0;
    double sampleRate = 0, windowPower = 0;
    std::vector<float> mag; ///< frames x bins
    float at(int f, int b) const { return mag[static_cast<size_t>(f) * static_cast<size_t>(bins) + static_cast<size_t>(b)]; }
    float& at(int f, int b) { return mag[static_cast<size_t>(f) * static_cast<size_t>(bins) + static_cast<size_t>(b)]; }
};

/** Hann-windowed STFT magnitude; frames are centred, signal is zero padded. */
Spectrogram stft(const std::vector<float>& x, size_t start, size_t length, int fftSize, int hop, double sampleRate);

/** Median-filter harmonic/percussive separation with Wiener-style soft masks. */
void hpss(const Spectrogram& in, Spectrogram& harmonic, Spectrogram& percussive, int timeSpan = 17, int freqSpan = 17);

struct VqtResult {
    std::vector<double> hz;               ///< bin centre frequencies
    std::vector<std::vector<float>> frames; ///< linear amplitude
    double hopSeconds = 0;
};
/**
    Variable-Q transform (gamma = 0 gives constant Q) evaluated directly with
    per-bin windows; binsPerOctave is typically 36 or 48.
*/
VqtResult vqt(const std::vector<float>& x, double sampleRate, size_t start, double fMin, double fMax,
              int binsPerOctave, double gammaHz, double hopSeconds, int maxFrames);

/** Hann-windowed single-frequency correlator, precomputed so it can be slid over many frames. */
class ProbeKernel {
public:
    ProbeKernel(int length, double hz, double sampleRate);
    std::complex<double> apply(const std::vector<float>& x, ptrdiff_t start) const;
    int length() const { return static_cast<int>(re.size()); }
private:
    std::vector<double> re, im;
    double scale = 0;
};

/** Complex amplitude of one frequency in a Hann window starting at `start` (peak amplitude, phase at window centre). */
std::complex<double> probe(const std::vector<float>& x, ptrdiff_t start, int length, double hz, double sampleRate);

} // namespace sfim
