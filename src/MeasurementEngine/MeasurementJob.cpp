#include "MeasurementEngine/MeasurementJob.h"
#include "Core/Common.h"
#include <map>
#include <set>
#include <cstdio>
#include <sstream>
#include <utility>

namespace sfim {

bool MeasurementJob::start(std::vector<SampleRef> s, AnalysisSettings cfg, std::string profileName, AudioLoader l) {
    if (running.load() || s.empty()) return false;
    wait();
    samples = std::move(s);
    settings = cfg;
    name = std::move(profileName);
    loader = std::move(l);
    keysResolved = false;
    {
        std::lock_guard lock(mutex);
        measured.clear(); releases.clear(); pedals.clear(); messages.clear(); failed.clear(); reasons.clear(); rejection.clear(); haveProfile = false;
    }
    std::vector<size_t> all(samples.size());
    for (size_t i = 0; i < all.size(); ++i) all[i] = i;
    launch(std::move(all));
    return true;
}

bool MeasurementJob::retryFailed() {
    if (running.load()) return false;
    wait();
    std::vector<size_t> todo;
    { std::lock_guard lock(mutex); todo.swap(failed); reasons.clear(); rejection.clear(); }
    if (todo.empty()) return false;
    launch(std::move(todo));
    return true;
}

void MeasurementJob::launch(std::vector<size_t> todo) {
    queue = std::move(todo);
    next = 0;
    total = queue.size();
    done.store(0);
    cancelled.store(false);
    paused.store(false);
    running.store(true);
    int n = settings.threads > 0 ? settings.threads : int(std::thread::hardware_concurrency()) - 1;
    n = std::clamp(n, 1, 32);
    alive.store(n);
    log("measuring " + std::to_string(total) + " files on " + std::to_string(n) + " threads");
    for (int i = 0; i < n; ++i) threads.emplace_back([this] { worker(); });
}

void MeasurementJob::pause(bool p) { { std::lock_guard lock(mutex); paused.store(p); } cv.notify_all(); }
void MeasurementJob::cancel() { { std::lock_guard lock(mutex); cancelled.store(true); } cv.notify_all(); }
void MeasurementJob::wait() { for (auto& t : threads) if (t.joinable()) t.join(); threads.clear(); }
void MeasurementJob::log(const std::string& m) {
    std::lock_guard lock(mutex);
    if (messages.size() < 5000) messages.push_back(m);
}
std::vector<std::string> MeasurementJob::takeLog() { std::lock_guard lock(mutex); return std::exchange(messages, {}); }
int MeasurementJob::failedCount() const { std::lock_guard lock(mutex); return int(failed.size()); }

// Runs once, before any analysis: other workers wait, then only read `samples`.
void MeasurementJob::resolveKeys() {
    std::lock_guard once(keyMutex);
    if (keysResolved || !settings.detectKeys) return;
    const auto pitchOf = [this](const SampleRef& ref) {
        AudioData audio;
        std::string error;
        try {
            return loader(ref.path, audio, error) ? estimateMidiPitch(audio) : -1.0;
        } catch (const std::exception&) {
            return -1.0;
        }
    };

    // Octave convention: many libraries call middle C "C3", others "C4".
    std::vector<size_t> named;
    for (size_t i = 0; i < samples.size(); ++i)
        if (samples[i].keyFromName && !samples[i].release && !samples[i].pedal && samples[i].midi >= 0) named.push_back(i);
    const size_t probes = std::min<size_t>(named.size(), 15);
    std::map<int, int> votes;
    int counted = 0;
    for (size_t p = 0; p < probes && !cancelled.load(); ++p) {
        const SampleRef& ref = samples[named[p * named.size() / probes]];
        const double pitch = pitchOf(ref);
        if (pitch < 0) continue;
        const double octaves = (pitch - ref.midi) / 12.0;
        ++counted;
        if (std::abs(octaves - std::round(octaves)) * 12.0 < 0.8) ++votes[int(std::lround(octaves))];
    }
    for (const auto& [shift, n] : votes)
        if (shift != 0 && std::abs(shift) <= 2 && counted >= 3 && n * 4 >= counted * 3) {
            for (auto& s : samples)
                if (s.keyFromName && s.midi >= 0) s.midi = std::clamp(s.midi + 12 * shift, 0, 127);
            log("note names are " + std::to_string(std::abs(shift)) + " octave(s) " + (shift > 0 ? "below" : "above")
                + " the sounding pitch: keys shifted to match the audio");
        }

    for (auto& s : samples) {
        if (cancelled.load()) return;
        if (s.midi >= 0 || s.pedal || s.release) continue;
        const double pitch = pitchOf(s);
        const int key = pitch < 0 ? -1 : int(std::lround(pitch));
        if (key < 0 || key > 127) continue; // stays unmapped and is reported as failed
        s.midi = key;
        log("key " + std::to_string(key) + " detected from audio: " + s.path);
    }
    keysResolved = true;
}

void MeasurementJob::worker() {
    ScopedNoDenormals noDenormals;
    resolveKeys();
    for (;;) {
        size_t index = 0;
        {
            std::unique_lock lock(mutex);
            cv.wait(lock, [this] { return !paused.load() || cancelled.load(); });
            if (cancelled.load() || next >= queue.size()) break;
            index = queue[next++];
        }
        const SampleRef& ref = samples[index];
        std::string error;
        bool ok = false;
        try {
            AudioData audio;
            if (loader(ref.path, audio, error)) {
                if (ref.release || ref.pedal) {
                    NoiseMeasurement n;
                    ok = analyzeNoise(audio, n, error);
                    if (ok) { std::lock_guard lock(mutex); (ref.pedal ? pedals : releases).push_back(n); }
                } else {
                    SampleAnalysis a;
                    ok = analyzeNote(audio, ref, settings, a, error);
                    if (ok) {
                        for (const auto& w : a.report.warnings) log(ref.path + ": " + w);
                        std::lock_guard lock(mutex);
                        measured.push_back(std::move(a));
                    }
                }
            }
        } catch (const std::exception& e) {
            error = e.what();
            ok = false;
        }
        if (!ok) {
            log("FAILED " + ref.path + ": " + error);
            // Loader messages end in the path; drop it so identical causes are counted together.
            std::string reason = error.empty() ? "unknown error" : error;
            if (const auto at = reason.find(ref.path); at != std::string::npos) reason.erase(at);
            while (!reason.empty() && (reason.back() == ' ' || reason.back() == ':')) reason.pop_back();
            std::lock_guard lock(mutex);
            failed.push_back(index);
            auto& entry = reasons[reason];
            if (entry.first++ == 0) entry.second = ref.path;
        }
        done.fetch_add(1);
    }
    if (alive.fetch_sub(1) == 1) {
        if (!cancelled.load()) assemble();
        else log("measurement cancelled");
        running.store(false);
    }
}

void MeasurementJob::assemble() {
    std::lock_guard lock(mutex);
    haveProfile = false;
    qualityWarnings.clear();
    if (measured.empty()) {
        rejection = "no note could be measured (" + std::to_string(failed.size()) + " files failed)";
        messages.push_back(rejection);
        return;
    }
    std::sort(measured.begin(), measured.end(), [](const auto& a, const auto& b) {
        if (a.model.midi != b.model.midi) return a.model.midi < b.model.midi;
        if (a.model.velocity != b.model.velocity) return a.model.velocity < b.model.velocity;
        if (a.model.roundRobin != b.model.roundRobin) return a.model.roundRobin < b.model.roundRobin;
        return a.report.file < b.report.file;
    });

    InstrumentProfile p;
    p.name = name;
    p.category = "Measured";
    p.library = measured.front().report.file;
    // Keep one microphone perspective: mixing perspectives would average timbres.
    std::map<std::tuple<int, float, int>, const SampleAnalysis*> unique;
    for (const auto& a : measured) {
        const auto key = std::make_tuple(a.model.midi, a.model.velocity, a.model.roundRobin);
        if (!unique.count(key)) unique[key] = &a;
        else qualityWarnings.push_back("duplicate key/velocity/round robin ignored (other mic?): " + a.report.file);
    }
    double loudest = 0, confidence = 0;
    for (const auto& [k, a] : unique) {
        p.notes.push_back(a->model);
        double e = 0;
        for (int i = 0; i < a->model.partialCount; ++i) e += std::pow(double(a->model.partials[size_t(i)].amp), 2);
        loudest = std::max(loudest, std::sqrt(e));
        confidence += a->model.confidence;
    }
    // One common gain keeps the library's relative dynamics intact.
    const float gain = float(loudest > 0 ? std::min(8.0, 0.2 / loudest) : 1.0);
    for (auto& n : p.notes) {
        for (auto& q : n.partials) q.amp = std::min(4.0f, q.amp * gain);
        for (auto& q : n.noiseAmp) q = std::min(2.0f, q * gain);
    }
    p.qualityScore = float(confidence / double(unique.size()));

    // Outliers: inharmonicity against neighbouring keys.
    for (size_t i = 0; i < p.notes.size(); ++i) {
        std::vector<float> near;
        for (const auto& n : p.notes) if (std::abs(n.midi - p.notes[i].midi) <= 4) near.push_back(n.inharmonicity);
        if (near.size() < 5) continue;
        std::nth_element(near.begin(), near.begin() + ptrdiff_t(near.size() / 2), near.end());
        const float med = near[near.size() / 2];
        if (med > 1e-5f && (p.notes[i].inharmonicity > 3 * med || p.notes[i].inharmonicity < med / 3)) {
            qualityWarnings.push_back("inharmonicity outlier at key " + std::to_string(p.notes[i].midi) + " replaced by neighbourhood median");
            p.notes[i].inharmonicity = med;
        }
    }
    std::set<int> keys;
    std::set<float> layers;
    for (const auto& n : p.notes) { keys.insert(n.midi); layers.insert(n.velocity); }
    if (*keys.rbegin() - *keys.begin() < 48) qualityWarnings.push_back("narrow key coverage: distant keys are extrapolated");
    if (layers.size() < 2) qualityWarnings.push_back("single velocity layer: dynamics come from the hammer model only");
    if (!failed.empty()) qualityWarnings.push_back(std::to_string(failed.size()) + " files could not be measured");

    // Body modes: residual peaks that persist across many different keys.
    std::vector<double> avg(kBodyGridSize, 0.0);
    for (const auto& a : measured)
        for (size_t g = 0; g < avg.size() && g < a.residualGrid.size(); ++g) avg[g] += a.residualGrid[g] / double(measured.size());
    std::vector<std::pair<double, size_t>> peaks;
    for (size_t g = 2; g + 2 < avg.size(); ++g) {
        std::vector<double> local(avg.begin() + ptrdiff_t(g >= 12 ? g - 12 : 0), avg.begin() + ptrdiff_t(std::min(avg.size(), g + 13)));
        std::nth_element(local.begin(), local.begin() + ptrdiff_t(local.size() / 2), local.end());
        if (keys.size() >= 6 && avg[g] > avg[g - 1] && avg[g] >= avg[g + 1] && avg[g] > 3 * local[local.size() / 2] && avg[g] > 0.002)
            peaks.emplace_back(avg[g], g);
    }
    std::sort(peaks.rbegin(), peaks.rend());
    for (size_t i = 0; i < std::min<size_t>(32, peaks.size()); ++i)
        p.body.push_back({float(50.0 * std::pow(2.0, double(peaks[i].second) / 24.0)), 30.0f,
                          float(std::min(0.3, peaks[i].first * 3.0))});
    if (p.body.empty()) {
        p.body = makeDefaultPiano().body;
        qualityWarnings.push_back("body modes not identifiable; designed soundboard modes used");
    }

    const auto average = [](const std::vector<NoiseMeasurement>& v) {
        NoiseMeasurement m{0, 0, 0};
        for (const auto& n : v) { m.amp += n.amp / float(v.size()); m.hz += n.hz / float(v.size()); m.t60 += n.t60 / float(v.size()); }
        return m;
    };
    p.mechanical.thumpAmp = 0; // the measured onset residual already contains the key thump
    if (!releases.empty()) {
        const auto r = average(releases);
        p.mechanical.keyOffAmp = std::min(1.0f, r.amp * gain); p.mechanical.keyOffHz = r.hz; p.mechanical.keyOffT60 = r.t60;
    } else qualityWarnings.push_back("no release samples: key-off noise and damper times are designed defaults");
    if (!pedals.empty()) {
        const auto r = average(pedals);
        p.mechanical.pedalAmp = std::min(1.0f, r.amp * gain); p.mechanical.pedalHz = r.hz; p.mechanical.pedalT60 = r.t60;
    }
    qualityWarnings.push_back("room reverberation is not measured; default space model used");

    p.sortNotes();
    std::string error;
    if (!p.validate(error)) { rejection = "profile rejected: " + error; messages.push_back(rejection); return; }
    profile = std::move(p);
    haveProfile = true;
    messages.push_back("profile ready: " + std::to_string(profile.notes.size()) + " note models");
}

bool MeasurementJob::result(InstrumentProfile& out) const {
    std::lock_guard lock(mutex);
    if (!haveProfile) return false;
    out = profile;
    return true;
}

std::vector<NoteReport> MeasurementJob::reports() const {
    std::lock_guard lock(mutex);
    std::vector<NoteReport> r;
    for (const auto& a : measured) r.push_back(a.report);
    return r;
}

std::string MeasurementJob::failureSummary() const {
    std::lock_guard lock(mutex);
    std::ostringstream o;
    if (!rejection.empty()) o << rejection << "\n";
    for (const auto& [reason, entry] : reasons)
        o << "  " << entry.first << " x " << reason << "\n      e.g. " << entry.second << "\n";
    return o.str();
}

std::string MeasurementJob::qualityReport() const {
    const std::string failures = failureSummary(); // takes the lock itself
    std::lock_guard lock(mutex);
    std::ostringstream o;
    if (!failures.empty()) o << "WHY FILES FAILED\n" << failures << "\n";
    o << "Measured notes: " << measured.size() << "   failed files: " << failed.size() << "\n";
    if (haveProfile) o << "Mean confidence: " << profile.qualityScore << "   body modes: " << profile.body.size() << "\n";
    for (const auto& w : qualityWarnings) o << "* " << w << "\n";
    o << "\nkey  f0[Hz]    B         tune[ct] decayR2 SNR[dB] conf   file\n";
    for (const auto& a : measured) {
        const auto& r = a.report;
        char line[200];
        std::snprintf(line, sizeof line, "%3d  %8.2f  %.6f  %+6.1f   %.2f    %5.1f   %.2f   ", r.midi, r.f0, r.inharmonicity,
                      r.tuningCents, r.decayFit, r.noiseSnrDb, r.confidence);
        o << line << r.file << "\n";
    }
    return o.str();
}

} // namespace sfim
