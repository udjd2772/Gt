#include "Core/RealtimePool.h"
#if defined(_WIN32)
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
 #include <avrt.h>
#endif

namespace sfim {

ScopedAudioThreadPriority::ScopedAudioThreadPriority() {
#if defined(_WIN32)
    DWORD taskIndex = 0;
    handle = AvSetMmThreadCharacteristicsW(L"Pro Audio", &taskIndex);
#endif
}
ScopedAudioThreadPriority::~ScopedAudioThreadPriority() {
#if defined(_WIN32)
    if (handle != nullptr) AvRevertMmThreadCharacteristics(handle);
#endif
}

void RealtimePool::loop(int worker) {
    ScopedNoDenormals noDenormals;
    ScopedAudioThreadPriority priority;
    uint32_t seen = 0;
    while (!quit.load()) {
        epoch.wait(seen, std::memory_order_acquire);
        seen = epoch.load(std::memory_order_acquire);
        if (quit.load()) break;
        work(seen, worker);
    }
}

} // namespace sfim
