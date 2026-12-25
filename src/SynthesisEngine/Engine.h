#pragma once
#include "Core/RealtimePool.h"
#include "DSP/ModalBank.h"
#include "DSP/NoiseBursts.h"
#include "DSP/Waveguide.h"
#include "Effects/FdnReverb.h"
#include "MIDI/MidiEvent.h"
#include "VoiceManager/Voice.h"
#include <memory>

namespace sfim {

/**
    Instrument-independent synthesis engine. All sound is computed from the
    numeric InstrumentProfile; there is no sample or wavetable storage.

    Threading: prepare()/release() from a non-realtime thread while process() is
    not running. setProfile()/collectGarbage() from one control thread at any time.
    process() is realtime safe (no allocation, no lock, no I/O).
*/
class Engine {
public:
    static constexpr int kMaxVoices = 384;
    static constexpr int kFadeSlots = 32;
    static constexpr int kTailsPerKey = 4;
    static constexpr float kRestrikeDamping = 0.12f;
    static constexpr int kMaxWorkers = 15;

    Engine();
    ~Engine();

    struct Options {
        double sampleRate = 48000;
        int workerThreads = -1;   ///< -1 = automatic, 0 = single threaded
        bool allowAvx2 = true;
        int parallelThreshold = 24; ///< minimum active voices before using workers
    };
    void prepare(const Options&);
    void release();

    void setProfile(std::unique_ptr<InstrumentProfile> profile);
    void collectGarbage();
    void setPolyphony(int voices);
    int polyphony() const { return limit.load(); }
    Parameters& parameters() { return params; }
    void setMidiChannel(int channel) { midiChannel.store(channel); } ///< 0 = omni, 1..16

    void process(double* left, double* right, int numSamples, const MidiEvent* events, int numEvents);
    void panic() { panicFlag.store(true); }

    int activeVoices() const { return activeCount.load(); }
    float peakLeft() const { return meterL.load(); }
    float peakRight() const { return meterR.load(); }
    bool usingAvx2() const { return avx2; }
    int workers() const { return pool.size(); }

private:
    struct Bus { alignas(32) double l[kChunk]; alignas(32) double r[kChunk]; uint32_t block = 0; };

    void adoptProfile();
    void handle(const MidiEvent&);
    void noteOn(int note, int velocity);
    void noteOff(int note);
    void refreshDampers();
    void allNotesOff();
    void renderChunk(double* l, double* r, int n);
    static void renderJob(void* self, int item, int worker);

    Parameters params;
    std::unique_ptr<Voice[]> voices;
    std::array<int, kMaxVoices + kFadeSlots> activeList{};
    std::atomic<InstrumentProfile*> pending{nullptr}, retired{nullptr};
    InstrumentProfile* current = nullptr;
    NoteModel scratch;
    const HammerTable* hammer = nullptr;
    NoiseBursts noise;
    ModalBank body;
    SympatheticBank sympathetic;
    FdnReverb reverb;
    DcBlocker dcL, dcR;
    RealtimePool pool;
    std::unique_ptr<std::array<Bus, kMaxWorkers + 1>> buses;
    KernelFn kernel = renderPartialsScalar;
    double sampleRate = 48000, bendRatio = 1.0, modPhase = 0;
    int jobSamples = 0, parallelThreshold = 24, maxLanes = kMaxLanes;
    uint32_t blockId = 0;
    uint64_t noteCounter = 0;
    unsigned roundRobin[128]{};
    float sustain = 0, expression = 1, volumeCc = 1, modWheel = 0, smoothedGain = 1;
    bool soft = false, avx2 = false;
    std::atomic<int> limit{128}, activeCount{0}, midiChannel{0};
    std::atomic<float> meterL{0}, meterR{0};
    std::atomic<bool> panicFlag{false};
};

} // namespace sfim
