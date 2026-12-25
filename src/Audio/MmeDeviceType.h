#pragma once
#include <juce_audio_devices/juce_audio_devices.h>
#include "Audio/WaveOutStream.h"

namespace sfim {
/** JUCE device type for Windows MME. The format applies to devices opened afterwards. */
std::unique_ptr<juce::AudioIODeviceType> createMmeDeviceType(std::function<PcmFormat()> format);
}
