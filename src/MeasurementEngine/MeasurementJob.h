#pragma once
#include "MeasurementEngine/Analyzer.h"
#include <atomic>
#include <condition_variable>
#include <map>
#include <mutex>
#include <thread>

namespace sfim {

/** Background, multithreaded library measurement with pause, cancel and retry. */
class MeasurementJob {
public:
    ~MeasurementJob() { cancel(); wait(); }

    bool start(std::vector<SampleRef> samples, AnalysisSettings settings, std::string profileName,
               AudioLoader loader = loadWavOrAiff);
    /** Re-measures only the samples that failed. */
    bool retryFailed();
    void pause(bool shouldPause);
    bool isPaused() const { return paused.load(); }
    void cancel();
    void wait();

    bool isRunning() const { return running.load(); }
    float progress() const { return total ? float(done.load()) / float(total) : 0.0f; }
    int failedCount() const;
    std::vector<std::string> takeLog();
    /** Why files failed: one line per distinct reason, with a count and an example. Empty if none failed. */
    std::string failureSummary() const;
    /** Valid after completion: returns false if no note could be measured. */
    bool result(InstrumentProfile&) const;
    std::vector<NoteReport> reports() const;
    std::string qualityReport() const;

private:
    void launch(std::vector<size_t> todo);
    void worker();
    void resolveKeys();
    void assemble();
    void log(const std::string&);

    std::vector<SampleRef> samples;
    AnalysisSettings settings;
    std::string name;
    AudioLoader loader;

    mutable std::mutex mutex;
    std::mutex keyMutex;
    bool keysResolved = false;
    std::condition_variable cv;
    std::vector<size_t> queue, failed;
    std::vector<SampleAnalysis> measured;
    std::vector<NoiseMeasurement> releases, pedals;
    std::vector<std::string> messages;
    std::vector<std::string> qualityWarnings;
    std::map<std::string, std::pair<int, std::string>> reasons; ///< reason -> count, example file
    std::string rejection;
    InstrumentProfile profile;
    bool haveProfile = false;
    size_t next = 0, total = 0;
    std::atomic<size_t> done{0};
    std::atomic<int> alive{0};
    std::atomic<bool> running{false}, cancelled{false}, paused{false};
    std::vector<std::thread> threads;
};

} // namespace sfim
