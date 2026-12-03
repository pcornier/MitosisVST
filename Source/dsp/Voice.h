#pragma once

#include "Spec.h"
#include "Wavetable.h"
#include <juce_audio_basics/juce_audio_basics.h>
#include <memory>

namespace mitosis
{

class Voice
{
public:
    Voice() = default;

    void prepare (double sampleRate);
    void start (const VoiceSpec& spec, int midiNote, float velocity,
                std::shared_ptr<const Wavetable> wtA, std::shared_ptr<const Wavetable> wtB,
                int64_t absoluteStartSample);
    void release();
    void fastRelease();
    void kill();
    void setLiveWtPos (int role, float value) { if (role == 0) spec.osc1.wtPos = value; else spec.osc2.wtPos = value; }
    void applyPatchAutomation (const MasterAutomation& automation);
    std::string getPatchId() const { return spec.patchId; }
    void retune (int newMidi, float glideSec);
    void glideFrom (int fromMidi, float glideSec);

    bool isActive() const noexcept { return active; }
    bool isReleasing() const noexcept { return released; }
    bool isFinished() const noexcept { return finished; }
    int getMidi() const noexcept { return currentMidi; }
    int getVoiceId() const noexcept { return voiceId; }
    void setVoiceId (int id) noexcept { voiceId = id; }
    int64_t getAbsoluteStart() const noexcept { return absoluteStart; }
    float getReleaseTime() const noexcept { return std::max (ampAEnv.releaseTime, ampBEnv.releaseTime); }

    void render (juce::AudioBuffer<float>& bus, int startSample, int numSamples,
                 const float* lfo1, const float* lfo2, float pitchBendCents, float pitchBendRangeCents);

    // Telemetry (read on the message thread through a lock-free snapshot in SynthEngine)
    static constexpr int kNoiseTelemetrySamples = 64;

    struct Telemetry
    {
        float envA = 0.0f, envB = 0.0f, env2 = 0.0f, env3 = 0.0f;
        float cutoffA = 0.0f, cutoffB = 0.0f;
        float gain = 0.0f;
        // Derniers échantillons du bruit (avant bandpass), pour l'affichage.
        std::array<float, kNoiseTelemetrySamples> noise {};
        int noiseCount = 0;
    };
    Telemetry getTelemetry() const noexcept { return telemetry; }

private:
    struct UnisonOsc
    {
        double phase = 0.0;
        float detuneCents = 0.0f;
        // Equal-power stereo pan for the unison voice (Serum-style spread).
        float panL = 1.0f, panR = 1.0f;
    };

    float oscSample (int type, double phase, double dt) const noexcept;
    float customSample (const std::vector<float>& table, double phase) const noexcept;
    float wavetableSample (const Wavetable& wt, double phase, float posA, float posB) const noexcept;
    float subSample (SubType type, double phase, double dt) const noexcept;
    float noiseSample();
    float wavefold (float x, float amount) const noexcept;
    float polyBlep (double t, double dt) const noexcept;
    void updateNoteState (double glideStep);
    void configureEnvelope (Envelope& env, const EnvSpec& spec) const;
    // Liste compacte des slots utiles, construite au note-on : modValue est
    // appelée par échantillon et ne doit parcourir que les slots actifs.
    void rebuildActiveModSlots();
    void updateFilterCoefficients (Biquad& f, FilterType type, float cutoff, float res, float gainDb);
    void computeVoiceMod (int dest, float& value) const;
    float modValue (int dest, const std::array<float, 6>& sources) const;

    double sr = 48000.0;
    bool active = false, released = false, finished = false;
    int voiceId = 0;
    int64_t absoluteStart = 0;

    VoiceSpec spec;
    std::array<ModSlotSpec, kMaxModSlots> activeModSlots {};
    int activeModSlotCount = 0;
    int startMidi = 60;
    int currentMidi = 60;
    int targetMidi = 60;
    float currentMidiFloat = 60.0f;
    float glideSec = 0.0f;
    float glideProgress = 0.0f;
    float glideFromMidi = 60.0f;
    bool gliding = false;

    double baseFreq = 440.0;
    double osc2Freq = 440.0;
    double subFreq = 220.0;
    float voiceGain = 0.6f;

    std::array<UnisonOsc, 5> uniA {};
    // OSC B is now a full peer of OSC A: its own unison bank, detune and pan.
    std::array<UnisonOsc, 5> uniB {};
    int unisB = 1;
    double subPhase = 0.0;
    std::vector<float> customA, customB;
    std::shared_ptr<const Wavetable> tableA, tableB;
    // Wavetable position is smoothed so stepped modulation (random LFO,
    // automation, patch changes) cannot jump between frames and click.
    float wtPosSmoothA = 0.0f, wtPosSmoothB = 0.0f;
    float wtPosCoeff = 0.002f;

    Envelope ampAEnv, ampBEnv, modEnv, env3Env;
    float envNoiseGain = 0.0f;
    // Facteur de compensation appliqué au bruit (patchs sans oscillateurs).
    // La modulation de N.LVL doit utiliser la même échelle que le niveau de base.
    float noiseLevelBoost = 1.0f;
    double noiseDecayTime = 0.0;
    float noiseEnvGain = 0.0f;
    double noiseDecayPos = 0.0;
    // Ring buffer des échantillons de bruit pour la télémétrie.
    std::array<float, kNoiseTelemetrySamples> noiseTelRing {};
    int noiseTelPos = 0;
    int noiseTelFilled = 0;

    // One filter chain per stereo channel: the voice is no longer summed to
    // mono, so unison spread and the master WIDTH control have real side
    // content to work with.
    Biquad filterA1[2], filterA2[2], filterB1[2], filterB2[2];
    DelayLine combA[2], combB[2];
    Biquad noiseBandpass, combDampA[2], combDampB[2];
    // Karplus-Strong plucked string (one string per voice).
    DelayLine stringLine;
    float stringLpState = 0.0f;
    double stringPeriod = 100.0;
    bool stringActive = false;
    float drivePostA = 1.0f, drivePostB = 1.0f;
    float drivePreA = 1.0f, drivePreB = 1.0f;

    // noise state
    juce::Random rng;
    float pink0 = 0.0f, pink1 = 0.0f, pink2 = 0.0f, pink3 = 0.0f,
          pink4 = 0.0f, pink5 = 0.0f, pink6 = 0.0f;
    float brown = 0.0f;

    // FM envelope
    float fmEnvGain = 0.0f;
    float fmEnvTarget = 0.01f;
    double fmDecayPos = 0.0;
    float fmDecayTime = 0.1f;

    // osc2 custom-attack level decay
    float osc2LevelEnv = 1.0f;
    double osc2DecayPos = 0.0;
    float osc2DecayTime = 0.1f;
    float osc2LevelTarget = 0.0001f;

    // filter coefficient update counters
    int coeffCounter = 0;
    float lastCutoffA = -1.0f, lastCutoffB = -1.0f, lastResA = -1.0f, lastResB = -1.0f;

    Telemetry telemetry;
    float sampleDt = 1.0f / 48000.0f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Voice)
};

} // namespace mitosis
