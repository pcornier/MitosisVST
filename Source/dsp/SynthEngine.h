#pragma once

#include "Voice.h"
#include "MasterFx.h"
#include "Performance.h"
#include <juce_audio_basics/juce_audio_basics.h>
#include <atomic>
#include <array>
#include <vector>
#include <string>

namespace mitosis
{

class SynthEngine
{
public:
    SynthEngine();
    ~SynthEngine();

    void prepare (double sampleRate, int maxBlockSize);
    void reset();
    void setDcBlock (bool enabled) noexcept { masterFx.setDcBlockEnabled (enabled); }

    // ---- Control API (message thread) -------------------------------------
    void noteOn (const VoiceSpec& spec, const juce::String& key, int voiceId);
    void noteOff (int voiceId, bool immediate);
    void retune (int voiceId, int midi, float glideSeconds);
    void glideFrom (int voiceId, int fromMidi, float glideSeconds);
    void panic();
    void setMasterSpec (const MasterSpec& spec);
    void setMasterFade (float target, float seconds);
    void setPitchBend (float norm, float rangeSemitones, bool exponential);
    void setLiveWtPos (int role, float value);
    void addWavetable (const std::string& name, int frameSize, int frameCount,
                       const std::vector<float>& data);
    void loadFactoryWavetables (const void* data, size_t size);
    int getLatencySamples() const noexcept { return masterFx.getLatencySamples(); }
    void setUiActive (bool active) noexcept { uiActive.store (active); }
    void setTemplate (const VoiceSpec& spec);
    std::string getLastPatchId() const { return lastTemplate.patchId; }
    void handleMidiDirect (const juce::MidiBuffer& midi);
    void handleHostMidi (const juce::MidiBuffer& midi, const PerformanceState& perf, int blockSize);

    // ---- Audio thread -----------------------------------------------------
    void render (juce::AudioBuffer<float>& buffer);
    void render (juce::AudioBuffer<float>& buffer, const MasterAutomation& automation);

    // ---- Telemetry (message thread) ---------------------------------------
    struct VoiceInfo
    {
        int id = 0;
        int midi = 60;
        float envA = 0.0f, envB = 0.0f, env2 = 0.0f, env3 = 0.0f, gain = 0.0f;
        std::array<float, Voice::kNoiseTelemetrySamples> noise {};
        int noiseCount = 0;
        bool released = false;
    };

    struct Snapshot
    {
        std::array<float, 512> scope {};
        float peakL = 0.0f, peakR = 0.0f;
        float lfo1 = 0.0f, lfo2 = 0.0f;
        float lfo1Phase = 0.0f, lfo2Phase = 0.0f;
        std::array<float, 16> rand1 {}, rand2 {};
        int rand1Count = 0, rand2Count = 0;
        std::array<VoiceInfo, 16> voices {};
        int voiceCount = 0;
    };

    Snapshot getSnapshot() const;
    int getActiveVoiceCount() const noexcept { return activeVoiceCount.load(); }

private:
    enum class EventType { NoteOn, NoteOff, Retune, Glide, Panic, Master, LiveWtPos, Template };

    struct Event
    {
        EventType type = EventType::NoteOn;
        VoiceSpec spec;
        MasterSpec master;
        int voiceId = 0;
        int midi = 0;
        float glide = 0.0f;
        bool immediate = false;
        int wtRole = 0;
        float wtValue = 0.0f;
    };

    struct Slot
    {
        std::unique_ptr<Voice> voice;
        VoiceSpec spec;
        int id = 0;
        int64_t startAt = 0;
        int64_t releaseAt = -1;
        bool pendingGlobal = false;
    };

    struct HostRoot
    {
        bool active = false;
        bool arp = false;
        int root = 60;
        int baseMidi = 60;
        // Base de l'arpégiateur : toujours la touche jouée, même en KIT où
        // baseMidi est la note assignée au slot.
        int arpBaseMidi = 60;
        int order = 0;
        float velocity = 1.0f;
        std::shared_ptr<const VoiceSpec> spec;
        PerfSettings perf;
        std::array<int, 8> voiceIds {};
        std::array<int, 8> notes {};
        int voiceCount = 0;
    };

    struct ArpNote
    {
        int midi = 60;
        std::shared_ptr<const VoiceSpec> spec;
    };

    HostRoot* findHostRoot (int note);
    HostRoot* addHostRoot (int note, int baseMidi, float velocity,
                           std::shared_ptr<const VoiceSpec> spec, const PerfSettings& perf);
    void removeHostRoot (HostRoot& root);
    void stopHostRoot (HostRoot& root, bool immediate);
    void hostNoteOn (int note, float velocity, int64_t offset, const PerformanceState& perf);
    void hostNoteOff (int note, bool immediate, const PerformanceState& perf);
    void hostReleaseSustained();
    const PerformanceState* m_currentHostPerf = nullptr;
    void hostAllNotesOff();
    void hostArpSchedule (const PerformanceState& perf, int blockSize);
    int64_t hostArpStep (const PerformanceState& perf, int64_t offset);
    void hostStartMonoGroup (int root, int baseMidi, float velocity,
                             std::shared_ptr<const VoiceSpec> spec, const PerfSettings& perf,
                             int previousRoot, int64_t offset);
    void hostRetuneMonoGroup (int root, int baseMidi,
                              std::shared_ptr<const VoiceSpec> spec);
    void hostStopMonoGroup (bool immediate);
    const ArpSeq* findArpSeq (const PerformanceState& perf, const std::string& id) const;

    struct LfoRuntime
    {
        double phase = 0.0;
        float fadeGain = 1.0f;
        float fadePos = 0.0f;
        float randomCurrent = 0.0f, randomNext = 0.0f;
        std::array<float, 16> history {};
        int historyCount = 0;
        bool resetPending = false;
    };

    void pushEvent (Event&& e);
    void processEvents();
    void applyPatchAutomation (const MasterAutomation& automation);
    void renderInternal (juce::AudioBuffer<float>& buffer, const MasterAutomation* automation);
    void startVoice (Event& e);
    void triggerGlobalEnvelopes (const VoiceSpec& spec);
    void releaseGlobalEnvelopes();
    void prepareBlockBuffers (int n);
    float lfoRateFor (int idx, const float* envA, const float* envB, const float* env2, const float* env3) const;
    void renderLfos (int n, float* lfo1, float* lfo2);
    void renderGlobalEnvelopes (int n, float* envA, float* envB, float* env2, float* env3);
    void updateScope (const juce::AudioBuffer<float>& buffer, int n);
    Slot* findSlotById (int id);
    Slot* findFreeSlot();

    double sr = 48000.0;
    int maxBlock = 512;
    int64_t samplePos = 0;

    std::array<Slot, 32> slots {};
    std::atomic<int> activeVoiceCount { 0 };

    WavetableBank bank;
    MasterFx masterFx;
    MasterSpec currentMaster;
    LfoSpec lfo1Spec, lfo2Spec;
    // Fondu court autour des changements de patch (évite les clics de FX).
    std::atomic<float> masterFadeTarget { 1.0f };
    std::atomic<float> masterFadeCoeff { 0.01f };
    float masterFadeGain = 1.0f;

    juce::SpinLock eventLock;
    std::vector<Event> pendingEvents, incomingEvents;

    juce::SpinLock telemetryLock;
    mutable Snapshot snapshot;

    std::array<LfoRuntime, 2> lfoRuntime {};
    Envelope gEnvA, gEnvB, gEnv2, gEnv3;

    std::vector<float> lfo1Buf, lfo2Buf, gEnvABuf, gEnvBBuf, gEnv2Buf, gEnv3Buf;

    std::array<float, 1024> scopeRing {};
    juce::Random lfoRandom;
    int scopeWrite = 0;

    std::atomic<float> pitchBendNorm { 0.0f };
    std::atomic<float> pitchBendRange { 2.0f };
    std::atomic<bool> pitchBendExp { false };
    std::atomic<bool> uiActive { false };

    VoiceSpec lastTemplate;
    bool hasTemplate = false;
    int directVoiceId = 100000;

    std::array<HostRoot, 16> hostRoots {};
    int nextHostVoiceId = 300000;
    int hostOrderCounter = 0;
    bool hostSustain = false;
    std::array<bool, 128> hostSustained {};

    int monoRoot = -1;
    std::array<int, 8> monoVoiceIds {};
    std::array<int, 8> monoNotes {};
    int monoVoiceCount = 0;
    std::shared_ptr<const VoiceSpec> monoSpec;

    int64_t arpNextSample = 0;
    int arpCursor = 0;
    int arpLastMidi = -1;
    bool arpRunning = false;
    std::string arpLastSignature;
    std::array<ArpNote, 128> arpNotes {};
    int arpNoteCount = 0;
    juce::Random arpRandom;

    // Sustain pedal state for direct host MIDI (editor closed).
    std::array<bool, 128> heldNotes {};
    std::array<bool, 128> sustainedNotes {};
    bool sustainDown = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SynthEngine)
};

} // namespace mitosis
