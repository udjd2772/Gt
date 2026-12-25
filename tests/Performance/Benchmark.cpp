// Voice-scaling benchmark. Figures describe only the machine that ran it.
#include "SynthesisEngine/Engine.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <memory>
#include <thread>
#include <vector>

using namespace sfim;

int main(int argc, char** argv) {
    const bool quick = argc > 1 && std::strcmp(argv[1], "--quick") == 0;
    constexpr int block = 256;
    constexpr double sr = 48000;
    const int blocks = quick ? 60 : 500;
    std::printf("hardware threads: %u, AVX2: %s\n", std::thread::hardware_concurrency(), cpuHasAvx2() ? "yes" : "no");
    std::printf("deadline per %d-sample block at 48 kHz: %.3f ms\n", block, 1000.0 * block / sr);
    std::printf("%-7s %-6s %-7s %-7s %9s %9s %9s\n", "simd", "poly", "voices", "workers", "mean_ms", "max_ms", "load_%");
    for (const bool avx : {false, true}) {
        if (avx && !cpuHasAvx2()) continue;
        const int hw = int(std::thread::hardware_concurrency());
        for (const int threads : {0, std::max(1, hw - 1)}) {
            for (const int poly : {64, 128, 256, 384}) {
                auto e = std::make_unique<Engine>();
                Engine::Options o;
                o.workerThreads = threads; o.allowAvx2 = avx;
                e->prepare(o);
                e->setPolyphony(poly);
                // Worst case: a piano whose partials never decay, pedal down,
                // re-strike tails filling the requested polyphony.
                auto piano = makeDefaultPiano();
                piano.sustaining = true; // keeps all resonators alive: worst case
                e->setProfile(std::make_unique<InstrumentProfile>(std::move(piano)));
                std::vector<MidiEvent> ev;
                ev.push_back(MidiEvent::controller(64, 127));
                for (int i = 0; i < poly; ++i) ev.push_back(MidiEvent::noteOn(21 + (i % 88), 100));
                std::vector<double> l(block), r(block);
                e->process(l.data(), r.data(), block, ev.data(), int(ev.size()));
                double sum = 0, worst = 0, voiceSum = 0;
                std::vector<MidiEvent> strikes(6);
                int key = 0;
                for (int b = 0; b < blocks; ++b) {
                    // Keep re-striking so the pool stays near the requested polyphony.
                    for (auto& s : strikes) s = MidiEvent::noteOn(21 + (key++ % 88), 100);
                    const auto t0 = std::chrono::steady_clock::now();
                    e->process(l.data(), r.data(), block, strikes.data(), int(strikes.size()));
                    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
                    sum += ms; worst = std::max(worst, ms); voiceSum += e->activeVoices();
                }
                std::printf("%-7s %-6d %-7d %-7d %9.3f %9.3f %8.1f%%\n", avx ? "avx2" : "scalar", poly, int(voiceSum / blocks),
                            e->workers(), sum / blocks, worst, 100.0 * sum / blocks / (1000.0 * block / sr));
            }
        }
    }
    return 0;
}
