#include "SynthesisEngine/Engine.h"

namespace sfim {

Engine::Engine() : voices(new Voice[kMaxVoices + kFadeSlots]), buses(new std::array<Bus, kMaxWorkers + 1>()) {}

Engine::~Engine() {
    release();
    delete pending.exchange(nullptr);
    delete retired.exchange(nullptr);
    delete current;
}

void Engine::prepare(const Options& o) {
    release();
    sampleRate = std::clamp(o.sampleRate, 8000.0, 384000.0);
    int w = o.workerThreads;
    if (w < 0) w = std::max(0, static_cast<int>(std::thread::hardware_concurrency()) / 2 - 1);
    pool.start(std::min(w, kMaxWorkers));
    parallelThreshold = o.parallelThreshold;
    kernel = selectKernel(o.allowAvx2);
    avx2 = kernel != renderPartialsScalar;
    hammer = &HammerTable::get();
    noise.prepare(sampleRate);
    sympathetic.prepare(sampleRate);
    reverb.prepare(sampleRate);
    dcL.prepare(sampleRate);
    dcR.prepare(sampleRate);
    for (int i = 0; i < kMaxVoices + kFadeSlots; ++i) voices[i].kill();
    if (current) {
        body.configure(current->body, sampleRate);
        reverb.set(current->space.reverbT60, current->space.reverbDamping);
    }
    sustain = 0; soft = false; bendRatio = 1; expression = volumeCc = 1; modWheel = 0;
    smoothedGain = float(dbToGain(params.get(Param::MasterVolume)));
}

void Engine::release() { pool.stop(); }

void Engine::setProfile(std::unique_ptr<InstrumentProfile> profile) {
    if (!profile) return;
    profile->sortNotes();
    delete pending.exchange(profile.release());
    collectGarbage();
}

void Engine::collectGarbage() { delete retired.exchange(nullptr); }

void Engine::setPolyphony(int v) { limit.store(std::clamp(v, 1, kMaxVoices)); }

void Engine::adoptProfile() {
    // Only take a new profile when the previous one has somewhere to go.
    if (pending.load(std::memory_order_relaxed) == nullptr || retired.load() != nullptr) return;
    InstrumentProfile* next = pending.exchange(nullptr);
    if (!next) return;
    for (int i = 0; i < kMaxVoices + kFadeSlots; ++i) voices[i].kill();
    retired.store(current);
    current = next;
    body.configure(current->body, sampleRate); // body mode count is bounded: no allocation
    reverb.set(current->space.reverbT60, current->space.reverbDamping);
    sympathetic.clear();
    noise.clear();
}

void Engine::noteOn(int note, int velocity) {
    if (!current) return;
    const float curve = params.get(Param::Velocity);
    const float vel = std::pow(velocity / 127.0f, std::pow(3.0f, 0.5f - curve));
    current->build(note, vel, roundRobin[note]++, scratch);
    if (scratch.partialCount == 0) return;

    // Re-strike: the hammer partly damps the previous vibration, whose tail keeps
    // ringing as its own voice (at most kTailsPerKey per key).
    int tails = 0, oldestTail = -1;
    for (int i = 0; i < kMaxVoices + kFadeSlots; ++i) {
        Voice& v = voices[i];
        if (!v.active() || v.note != note || v.state == Voice::State::Stolen) continue;
        v.keyDown = false;
        v.sostenutoHeld = false;
        v.restruck = true;
        v.setDamping(std::max(sustain >= 0.75f ? kRestrikeDamping : 1.0f, kRestrikeDamping));
        v.state = Voice::State::Released;
        ++tails;
        if (oldestTail < 0 || v.age < voices[oldestTail].age) oldestTail = i;
    }
    if (tails > kTailsPerKey) voices[oldestTail].steal();

    const int poly = limit.load();
    int count = 0, freeSlot = -1, victim = -1;
    double victimScore = 1.0e300;
    for (int i = 0; i < kMaxVoices + kFadeSlots; ++i) {
        Voice& v = voices[i];
        if (!v.active()) { if (freeSlot < 0) freeSlot = i; continue; }
        if (v.state == Voice::State::Stolen) continue;
        ++count;
        const double score = (v.keyDown ? 1.0e6 : (v.state == Voice::State::Sustained ? 1.0e3 : 0.0))
                             + v.level() * 100.0 + double(v.age) * 1.0e-9;
        if (score < victimScore) { victimScore = score; victim = i; }
    }
    if (count >= poly && victim >= 0) voices[victim].steal();
    if (freeSlot < 0) { // every fade slot busy: reuse the quietest stolen voice
        float quietest = 1.0e30f;
        for (int i = 0; i < kMaxVoices + kFadeSlots; ++i)
            if (voices[i].state == Voice::State::Stolen && voices[i].level() < quietest) {
                quietest = voices[i].level(); freeSlot = i;
            }
    }
    if (freeSlot < 0) return;

    NoteOnContext ctx;
    ctx.sampleRate = sampleRate;
    ctx.profile = current;
    ctx.params = &params;
    ctx.velocity = vel;
    ctx.soft = soft;
    ctx.maxLanes = maxLanes;
    ctx.hammer = hammer;
    Voice& v = voices[freeSlot];
    v.start(ctx, scratch);
    v.age = ++noteCounter;
    v.setBend(bendRatio);

    const double pan = std::clamp(0.5 + (note - 64) / 160.0, 0.15, 0.85);
    const double hammerAmt = params.get(Param::HammerNoise);
    for (size_t b = 0; b < kNoiseBands; ++b)
        noise.trigger(kNoiseBandHz[b], 1.4, scratch.noiseAmp[b] * hammerAmt, scratch.noiseT60, pan);
    const auto& m = current->mechanical;
    noise.trigger(m.thumpHz, 2.0, m.thumpAmp * vel * params.get(Param::MechanicalNoise), m.thumpT60, pan);
    sympathetic.setDamper(note, true);
}

void Engine::noteOff(int note) {
    if (!current) return;
    for (int i = 0; i < kMaxVoices + kFadeSlots; ++i) {
        Voice& v = voices[i];
        if (!v.active() || v.note != note || !v.keyDown) continue;
        v.keyDown = false;
        const auto& m = current->mechanical;
        noise.trigger(m.keyOffHz, 1.5, m.keyOffAmp * params.get(Param::MechanicalNoise), m.keyOffT60,
                      std::clamp(0.5 + (note - 64) / 160.0, 0.15, 0.85));
    }
    refreshDampers();
}

void Engine::refreshDampers() {
    if (!current) return;
    const float pedalDamping = std::clamp((0.75f - sustain) / 0.6f, 0.0f, 1.0f); // half pedal
    bool lifted[128]{};
    for (int i = 0; i < kMaxVoices + kFadeSlots; ++i) {
        Voice& v = voices[i];
        if (!v.active() || v.state == Voice::State::Stolen) continue;
        float d = 0;
        if (!v.keyDown && !v.sostenutoHeld && v.note < current->lowestUndamped) d = pedalDamping;
        if (v.restruck) d = std::max(d, kRestrikeDamping);
        v.setDamping(d);
        v.state = v.keyDown ? Voice::State::Held : (d < 0.5f ? Voice::State::Sustained : Voice::State::Released);
        if (v.keyDown || v.sostenutoHeld) lifted[v.note] = true;
    }
    for (int k = SympatheticBank::kLow; k < SympatheticBank::kLow + SympatheticBank::kCount; ++k)
        sympathetic.setDamper(k, current->hammered && (lifted[k] || pedalDamping < 0.5f || k >= current->lowestUndamped));
}

void Engine::allNotesOff() {
    for (int i = 0; i < kMaxVoices + kFadeSlots; ++i) { voices[i].keyDown = false; voices[i].sostenutoHeld = false; }
    sustain = 0;
    refreshDampers();
}

void Engine::handle(const MidiEvent& e) {
    const int type = e.status & 0xF0, channel = (e.status & 0x0F) + 1;
    const int wanted = midiChannel.load(std::memory_order_relaxed);
    if (wanted != 0 && channel != wanted) return;
    const int d1 = e.data1 & 127, d2 = e.data2 & 127;
    if (type == 0x90 && d2 > 0) noteOn(d1, d2);
    else if (type == 0x80 || type == 0x90) noteOff(d1);
    else if (type == 0xE0) bendRatio = std::pow(2.0, ((d1 | (d2 << 7)) - 8192) / 8192.0 * 2.0 / 12.0);
    else if (type == 0xB0) {
        switch (d1) {
            case 1: modWheel = d2 / 127.0f; break;
            case 7: volumeCc = (d2 / 127.0f) * (d2 / 127.0f) * 1.61f; break;
            case 11: expression = (d2 / 127.0f) * (d2 / 127.0f); break;
            case 64: {
                const float v = d2 / 127.0f;
                if (current && (v >= 0.5f) != (sustain >= 0.5f)) {
                    const auto& m = current->mechanical;
                    noise.trigger(m.pedalHz, 1.0, m.pedalAmp * params.get(Param::PedalNoise) * (v >= 0.5f ? 1.0 : 0.6), m.pedalT60, 0.45);
                }
                sustain = v;
                refreshDampers();
                break;
            }
            case 66:
                for (int i = 0; i < kMaxVoices + kFadeSlots; ++i)
                    voices[i].sostenutoHeld = d2 >= 64 && voices[i].active() && voices[i].keyDown;
                refreshDampers();
                break;
            case 67: soft = d2 >= 64; break;
            case 120: for (int i = 0; i < kMaxVoices + kFadeSlots; ++i) voices[i].kill();
                      noise.clear(); sympathetic.clear(); reverb.clear(); body.clear(); break;
            case 121: sustain = 0; soft = false; bendRatio = 1; expression = 1; modWheel = 0; refreshDampers(); break;
            case 123: allNotesOff(); break;
            default: break;
        }
    }
}

void Engine::renderJob(void* self, int item, int worker) {
    auto& e = *static_cast<Engine*>(self);
    Bus& bus = (*e.buses)[size_t(worker)];
    if (bus.block != e.blockId) {
        std::fill_n(bus.l, e.jobSamples, 0.0);
        std::fill_n(bus.r, e.jobSamples, 0.0);
        bus.block = e.blockId;
    }
    e.voices[e.activeList[size_t(item)]].render(e.kernel, bus.l, bus.r, e.jobSamples);
}

void Engine::renderChunk(double* l, double* r, int n) {
    // Vibrato from the modulation wheel.
    modPhase = std::fmod(modPhase + kTwoPi * 5.5 * n / sampleRate, kTwoPi);
    const double bend = bendRatio * (1.0 + 0.006 * modWheel * std::sin(modPhase));
    int count = 0;
    for (int i = 0; i < kMaxVoices + kFadeSlots; ++i)
        if (voices[i].active()) { voices[i].setBend(bend); activeList[size_t(count++)] = i; }
    // Under heavy load newly started voices use fewer resonators.
    const int target = limit.load();
    maxLanes = count > 256 ? 48 : (count > 128 ? 96 : (target > 256 ? 144 : kMaxLanes));

    double dryL[kChunk] = {}, dryR[kChunk] = {};
    ++blockId;
    jobSamples = n;
    if (pool.size() > 0 && count >= parallelThreshold && n >= 16) {
        pool.run(&Engine::renderJob, this, count);
        for (const Bus& bus : *buses)
            if (bus.block == blockId)
                for (int i = 0; i < n; ++i) { dryL[i] += bus.l[i]; dryR[i] += bus.r[i]; }
    } else {
        for (int i = 0; i < count; ++i) voices[activeList[size_t(i)]].render(kernel, dryL, dryR, n);
    }
    activeCount.store(count, std::memory_order_relaxed);

    double bridge[kChunk];
    for (int i = 0; i < n; ++i) bridge[i] = (dryL[i] + dryR[i]) * 0.5;
    std::copy_n(dryL, n, l);
    std::copy_n(dryR, n, r);
    body.process(bridge, l, r, n, 0.35 * params.get(Param::Resonance));
    sympathetic.process(bridge, l, r, n, double(params.get(Param::Sympathetic)));
    noise.process(l, r, n);
    reverb.process(l, r, n, double(current ? current->space.reverbMix : 0.1f) * params.get(Param::Reverb));

    const float targetGain = float(dbToGain(params.get(Param::MasterVolume))) * volumeCc * expression;
    const double width = params.get(Param::Width);
    for (int i = 0; i < n; ++i) {
        smoothedGain += 0.002f * (targetGain - smoothedGain);
        const double mid = 0.5 * (l[i] + r[i]), side = 0.5 * (l[i] - r[i]) * width;
        double a = dcL.process(mid + side) * smoothedGain, b = dcR.process(mid - side) * smoothedGain;
        // Transparent below -1.4 dBFS, smooth saturation above.
        const auto limitSample = [](double x) {
            const double m = std::abs(x);
            if (m <= 0.85) return x;
            return std::copysign(0.85 + 0.15 * std::tanh((m - 0.85) / 0.15), x);
        };
        a = limitSample(a); b = limitSample(b);
        if (!std::isfinite(a) || !std::isfinite(b)) { // fail safe: mute and reset
            panicFlag.store(true); a = b = 0;
        }
        l[i] = a; r[i] = b;
    }
}

void Engine::process(double* left, double* right, int numSamples, const MidiEvent* events, int numEvents) {
    ScopedNoDenormals noDenormals;
    adoptProfile();
    if (panicFlag.exchange(false)) {
        for (int i = 0; i < kMaxVoices + kFadeSlots; ++i) voices[i].kill();
        noise.clear(); sympathetic.clear(); reverb.clear(); body.clear();
        dcL.prepare(sampleRate); dcR.prepare(sampleRate);
        sustain = 0; refreshDampers();
    }
    int pos = 0, ev = 0;
    float pl = 0, pr = 0;
    while (pos < numSamples) {
        while (ev < numEvents && events[ev].offset <= pos) handle(events[ev++]);
        int n = std::min(kChunk, numSamples - pos);
        if (ev < numEvents) n = std::min(n, std::max(1, events[ev].offset - pos));
        renderChunk(left + pos, right + pos, n);
        for (int i = 0; i < n; ++i) {
            pl = std::max(pl, float(std::abs(left[pos + i])));
            pr = std::max(pr, float(std::abs(right[pos + i])));
        }
        pos += n;
    }
    while (ev < numEvents) handle(events[ev++]);
    meterL.store(pl, std::memory_order_relaxed);
    meterR.store(pr, std::memory_order_relaxed);
}

} // namespace sfim
