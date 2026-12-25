#pragma once
#include <cstdint>

namespace sfim {

struct MidiEvent {
    int offset = 0;       ///< sample position inside the current block
    uint8_t status = 0, data1 = 0, data2 = 0;
    static MidiEvent noteOn(int note, int vel, int offset = 0) { return {offset, 0x90, uint8_t(note), uint8_t(vel)}; }
    static MidiEvent noteOff(int note, int offset = 0) { return {offset, 0x80, uint8_t(note), 0}; }
    static MidiEvent controller(int cc, int value, int offset = 0) { return {offset, 0xB0, uint8_t(cc), uint8_t(value)}; }
    static MidiEvent pitchBend(int value14, int offset = 0) { return {offset, 0xE0, uint8_t(value14 & 127), uint8_t(value14 >> 7)}; }
};

} // namespace sfim
