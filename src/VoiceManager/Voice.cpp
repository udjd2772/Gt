#include "VoiceManager/Voice.h"
#include <cstring>

namespace sfim {

void Voice::start(const NoteOnContext& ctx, const NoteModel& m) {
    const auto& pr = *ctx.params;
    const auto& prof = *ctx.profile;
    const double sr = ctx.sampleRate;
    const float brightness = pr.get(Param::Brightness), decayKnob = pr.get(Param::Decay);
    const float releaseKnob = pr.get(Param::Release), inhKnob = pr.get(Param::Inharmonicity);
    const float detuneKnob = pr.get(Param::Detune), width = pr.get(Param::Width) * prof.space.width;
    const double decayScale = std::pow(4.0, decayKnob - 0.5);
    const double release = m.releaseT60 * std::pow(8.0, releaseKnob - 0.5);
    const double B = std::clamp(double(m.inharmonicity) * inhKnob, 0.0, 0.05);
    const double tilt = (brightness - 0.5) * 1.2; // dB-per-octave style exponent
    const int strings = std::clamp(m.strings, 1, 3);
    const int partials = std::min(m.partialCount, std::max(1, std::min(ctx.maxLanes, kMaxLanes) / strings));
    const double pan = std::clamp(0.5 + (m.midi - 64) / 128.0 * width, 0.08, 0.92);
    // Amplitude relative to the dynamic at which the model was taken.
    const double dyn = std::pow(std::max(0.02f, ctx.velocity) / std::max(0.02f, m.velocity), 1.3);

    std::memset(&bank, 0, sizeof bank);
    lanes = 0;
    for (int h = 1; h <= partials; ++h) {
        const auto& p = m.partials[size_t(h - 1)];
        if (p.amp <= 1.0e-6f) continue;
        const double f = h * m.f0 * std::sqrt((1.0 + B * h * h) / (1.0 + B)) * std::pow(2.0, p.cents / 1200.0);
        if (f >= sr * 0.47) break;
        double amp = p.amp * dyn * std::pow(f / std::max(20.0, double(m.f0)), tilt);
        if (prof.hammered && ctx.hammer != nullptr) {
            const double struck = ctx.soft ? ctx.velocity * 0.85 : ctx.velocity;
            const double a = ctx.hammer->response(m.midi, struck, f) + 0.02;
            const double b = ctx.hammer->response(m.midi, m.velocity, f) + 0.02;
            amp *= std::clamp(a / b, 0.25, 4.0);
        }
        for (int s = 0; s < strings; ++s) {
            const int i = lanes++;
            const double offset = strings == 1 ? 0.0 : (strings == 2 ? (s ? 0.5 : -0.5) : double(s - 1));
            const double cents = offset * m.detuneCents * detuneKnob;
            omega[i] = float(kTwoPi * f * std::pow(2.0, cents / 1200.0) / sr);
            double share = amp / strings;
            double mix = p.slowMix;
            if (ctx.soft) { share *= (strings == 3 && s == 2) ? 0.25 : 0.85; mix = std::min(1.0, mix * 1.4); }
            bank.c[i] = float(std::cos(p.phase));
            bank.s[i] = float(std::sin(p.phase));
            bank.e1[i] = float(share * (1.0 - mix));
            bank.e2[i] = float(share * mix);
            base1[i] = prof.sustaining ? 1.0f : float(decayPerSample(p.t60Fast * decayScale, sr));
            base2[i] = prof.sustaining ? 1.0f : float(decayPerSample(p.t60Slow * decayScale, sr));
            // Dampers remove high partials faster than low ones.
            releaseRate[i] = float(decayPerSample(release / (1.0 + 0.04 * (h - 1)), sr));
            const double sp = std::clamp(pan + offset * 0.04 * width, 0.0, 1.0);
            bank.gl[i] = float(std::cos(sp * kPi * 0.5) * 1.414);
            bank.gr[i] = float(std::sin(sp * kPi * 0.5) * 1.414);
        }
    }
    note = m.midi;
    state = State::Held;
    keyDown = true;
    sostenutoHeld = false;
    restruck = false;
    damping = 0;
    gain = 1;
    stealStep = 0;
    bendRatio = 0; // force rotation update
    const double attack = std::max(0.3, double(m.attackMs) * std::pow(6.0, pr.get(Param::Attack) - 0.5));
    attackGain = 0;
    attackStep = float(1.0 / (attack * 0.001 * sr));
    lastLevel = 1;
    setBend(1.0);
    updateDecays();
}

void Voice::setBend(double ratio) {
    if (ratio == bendRatio) return;
    bendRatio = ratio;
    for (int i = 0; i < lanes; ++i) {
        const double w = std::min(omega[i] * ratio, kPi * 0.98);
        bank.rc[i] = float(std::cos(w));
        bank.rs[i] = float(std::sin(w));
    }
}

void Voice::updateDecays() {
    for (int i = 0; i < lanes; ++i) {
        const float r = damping <= 0 ? 1.0f : std::pow(releaseRate[i], damping);
        bank.d1[i] = base1[i] * r;
        bank.d2[i] = base2[i] * r;
    }
}

void Voice::setDamping(float amount) {
    amount = std::clamp(amount, 0.0f, 1.0f);
    if (amount == damping) return;
    damping = amount;
    updateDecays();
}

void Voice::steal() {
    if (state == State::Idle || state == State::Stolen) return;
    state = State::Stolen;
    keyDown = false;
    stealStep = 1.0f / 192.0f; // ~4 ms fade
}

void Voice::render(KernelFn kernel, double* left, double* right, int n) {
    if (state == State::Idle) return;
    alignas(32) float accL[kChunk * kSimd], accR[kChunk * kSimd];
    std::memset(accL, 0, sizeof(float) * size_t(n) * kSimd);
    std::memset(accR, 0, sizeof(float) * size_t(n) * kSimd);
    const int rounded = (lanes + kSimd - 1) / kSimd * kSimd;
    kernel(bank, rounded, accL, accR, n);
    for (int k = 0; k < n; ++k) {
        float l = 0, r = 0;
        for (int j = 0; j < kSimd; ++j) { l += accL[k * kSimd + j]; r += accR[k * kSimd + j]; }
        attackGain = std::min(1.0f, attackGain + attackStep);
        gain = std::max(0.0f, gain - stealStep);
        const float g = attackGain * gain;
        left[k] += double(l * g);
        right[k] += double(r * g);
    }
    // Retire silent lanes from the top (high partials die first).
    float total = 0;
    int lastAudible = 0;
    for (int i = 0; i < lanes; ++i) {
        const float e = bank.e1[i] + bank.e2[i];
        total += e;
        if (e > 2.0e-6f) lastAudible = i + 1;
    }
    lastLevel = total * gain;
    for (int i = lastAudible; i < lanes; ++i) bank.e1[i] = bank.e2[i] = 0;
    lanes = lastAudible;
    if (lanes == 0 || gain <= 0.0f || total < 2.0e-5f) kill();
}

} // namespace sfim
