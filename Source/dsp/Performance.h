#pragma once

#include "Spec.h"
#include <memory>
#include <array>
#include <string>
#include <vector>

namespace mitosis
{

struct PerfSettings
{
    bool arpEnabled = false;
    float arpRateSec = 0.105f;
    std::string arpPattern = "up";
    std::string arpSeqId;
    int arpOctaves = 1;
};

struct ArpSeq
{
    std::string id, name;
    int stepCount = 16;
    std::array<int, 64> notes {};
    ArpSeq() { notes.fill (5); } // 5 = offset 0 (base row of the JS grid)
};

struct PerfPatch
{
    std::shared_ptr<const VoiceSpec> spec;
    int playMidi = 48;
    PerfSettings perf;
    bool valid = false;
};

struct PerformanceState
{
    int mode = 0;            // 0 breeder, 1 instrument, 2 kit
    int activeSlot = -1;
    std::string activePatchId;
    PerfPatch breeder;
    std::array<PerfPatch, 12> vault;
    bool chordEnabled = false;
    int chordType = 0;       // index in chordIntervals()
    int voiceMode = 0;       // 0 poly, 1 mono, 2 legato
    bool retriggerAlways = true;
    double tempo = 120.0;
    int baseMidi = 48;
    int pitchBendRange = 2;
    bool pitchBendExp = false;
    std::vector<ArpSeq> arpSequences;
};

PerformanceState parsePerformanceState (const juce::var& v);

// Returns the chord intervals and their count (stack array, no allocation).
std::array<int, 4> chordIntervals (int type, int& count);

} // namespace mitosis
