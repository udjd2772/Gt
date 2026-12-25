#include "TestFramework.h"
#include <atomic>
#include <cstdlib>
#include <new>

std::vector<TestCase>& registry() { static std::vector<TestCase> r; return r; }
int gFailures = 0;

// Global allocation counter used by the realtime-safety test.
std::atomic<long> gAllocations{0};
#if !defined(__SANITIZE_ADDRESS__) // sanitizers own the allocator
void* operator new(std::size_t n) {
    gAllocations.fetch_add(1, std::memory_order_relaxed);
    if (void* p = std::malloc(n ? n : 1)) return p;
    throw std::bad_alloc();
}
void* operator new(std::size_t n, const std::nothrow_t&) noexcept {
    gAllocations.fetch_add(1, std::memory_order_relaxed);
    return std::malloc(n ? n : 1);
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, const std::nothrow_t&) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
#endif

int main(int argc, char** argv) {
    const std::string filter = argc > 1 ? argv[1] : "";
    int run = 0, failedTests = 0;
    for (const auto& t : registry()) {
        if (!filter.empty() && filter != t.suite) continue;
        const int before = gFailures;
        std::printf("[ RUN  ] %s.%s\n", t.suite, t.name);
        std::fflush(stdout);
        try { t.fn(); }
        catch (const std::exception& e) { ++gFailures; std::printf("  exception: %s\n", e.what()); }
        ++run;
        if (gFailures != before) { ++failedTests; std::printf("[ FAIL ] %s.%s\n", t.suite, t.name); }
    }
    std::printf("\n%d tests, %d failed\n", run, failedTests);
    return (run == 0 || failedTests) ? 1 : 0;
}
