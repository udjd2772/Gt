#pragma once
#include "Core/Common.h"
#include <thread>
#include <vector>

namespace sfim {

/** Raises the calling thread to the OS audio class for its lifetime. */
class ScopedAudioThreadPriority {
public:
    ScopedAudioThreadPriority();
    ~ScopedAudioThreadPriority();
private:
    void* handle = nullptr;
};

/**
    Persistent worker pool for the audio thread. Threads are created in start()
    (never in the callback). run() performs no allocation and takes no lock: items
    are claimed with a CAS on (epoch,index), so a late-waking worker can never
    claim work that belongs to a different block.
*/
class RealtimePool {
public:
    using Job = void (*)(void* context, int item, int worker);
    ~RealtimePool() { stop(); }

    void start(int workers) {
        stop();
        quit.store(false);
        for (int i = 0; i < workers; ++i)
            threads.emplace_back([this, i] { loop(i + 1); });
    }
    void stop() {
        quit.store(true);
        epoch.fetch_add(1);
        epoch.notify_all();
        for (auto& t : threads) t.join();
        threads.clear();
    }
    int size() const { return static_cast<int>(threads.size()); }

    /** Runs job(items 0..count-1); the caller participates as worker 0. */
    void run(Job job, void* context, int count) {
        if (count <= 0) return;
        const uint32_t e = epoch.load(std::memory_order_relaxed) + 1;
        fn.store(job, std::memory_order_relaxed);
        ctx.store(context, std::memory_order_relaxed);
        total.store(count, std::memory_order_relaxed);
        done.store(0, std::memory_order_relaxed);
        claim.store(static_cast<uint64_t>(e) << 32, std::memory_order_release);
        epoch.store(e, std::memory_order_release);
        epoch.notify_all();
        work(e, 0);
        int spins = 0;
        while (done.load(std::memory_order_acquire) < count)
            if (++spins > 2000) std::this_thread::yield();
    }

private:
    void work(uint32_t e, int worker) {
        for (;;) {
            uint64_t c = claim.load(std::memory_order_acquire);
            if (static_cast<uint32_t>(c >> 32) != e) return;
            const int item = static_cast<int>(c & 0xffffffffu);
            if (item >= total.load(std::memory_order_relaxed)) return;
            if (!claim.compare_exchange_weak(c, c + 1, std::memory_order_acq_rel)) continue;
            fn.load(std::memory_order_relaxed)(ctx.load(std::memory_order_relaxed), item, worker);
            done.fetch_add(1, std::memory_order_release);
        }
    }
    void loop(int worker);

    std::vector<std::thread> threads;
    std::atomic<uint32_t> epoch{0};
    std::atomic<uint64_t> claim{0};
    std::atomic<int> done{0}, total{0};
    std::atomic<Job> fn{nullptr};
    std::atomic<void*> ctx{nullptr};
    std::atomic<bool> quit{false};
};

} // namespace sfim
