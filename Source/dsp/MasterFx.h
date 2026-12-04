#pragma once

#include "Spec.h"
#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_dsp/juce_dsp.h>
#include <memory>
#include <atomic>

namespace mitosis
{

class MasterFx
{
public:
    void prepare (double sampleRate, int maxBlockSize);
    void reset();

    // Called from the message thread when a new master spec arrives. The
    // convolution impulse is regenerated only when the reverb type/size changes.
    void updateReverbImpulse (const ReverbSpec& reverb);

    void process (juce::AudioBuffer<float>& buffer, const MasterSpec& spec,
                  const float* envA, const float* envB, const float* env2, const float* env3,
                  const float* lfo1, const float* lfo2);

    void setDcBlockEnabled (bool enabled) noexcept
    {
        dcBlockEnabled.store (enabled, std::memory_order_relaxed);
    }

    int getLatencySamples() const noexcept
    {
        int convLatency = 0;
        {
            const juce::SpinLock::ScopedLockType lock (convolverLock);
            if (convolver != nullptr) convLatency = convolver->getLatency();
        }
        return (int) std::lround (satOversampler.getLatencyInSamples()) + convLatency;
    }

    float getPeakL() const noexcept { return peakL; }
    float getPeakR() const noexcept { return peakR; }

private:
    struct Smooth
    {
        float value = 0.0f, target = 0.0f, coeff = 0.01f;
        void setTime (double sr, double seconds)
        {
            coeff = (float) (1.0 - std::exp (-1.0 / (std::max (0.001, seconds) * sr)));
        }
        void set (float v) noexcept { target = v; }
        void snap (float v) noexcept { value = target = v; }
        float next() noexcept { value += (target - value) * coeff; return value; }
    };

    struct ChorusTap
    {
        DelayLine delay;
        double phase = 0.0;
        float offset = 0.0f;
    };

    void processPhase (juce::AudioBuffer<float>& buffer, const MasterSpec& spec,
                       const std::vector<float>* mods);
    void processChorus (juce::AudioBuffer<float>& buffer, const MasterSpec& spec,
                        const std::vector<float>* mods);
    void processPhaser (juce::AudioBuffer<float>& buffer, const MasterSpec& spec,
                        const std::vector<float>* mods);
    void processDelay (juce::AudioBuffer<float>& buffer, const MasterSpec& spec,
                       const std::vector<float>* mods);
    void processReverb (juce::AudioBuffer<float>& buffer, const MasterSpec& spec,
                        const std::vector<float>* mods);
    void processSaturation (juce::AudioBuffer<float>& buffer, const MasterSpec& spec);
    void processEq (juce::AudioBuffer<float>& buffer, const MasterSpec& spec);
    void processCompressor (juce::AudioBuffer<float>& buffer, const MasterSpec& spec);
    void processWidth (juce::AudioBuffer<float>& buffer, const MasterSpec& spec);
    void processMonoBass (juce::AudioBuffer<float>& buffer);
    void processDcBlock (juce::AudioBuffer<float>& buffer);
    void processLimiter (juce::AudioBuffer<float>& buffer, const MasterSpec& spec,
                         const std::vector<float>* mods);

    void buildModulation (const MasterSpec& spec, int n,
                          const float* envA, const float* envB, const float* env2, const float* env3,
                          const float* lfo1, const float* lfo2);

    double sr = 48000.0;
    std::atomic<bool> dcBlockEnabled { true };
    double dcCoeff = 0.999;
    float dcX1[2] {}, dcY1[2] {};
    int maxBlock = 512;

    // phase rotator
    Biquad phaseStages[2][4];
    // chorus
    ChorusTap chorusTaps[2][3];
    float chorusFeedbackState[2] { 0.0f, 0.0f };
    int chorusMode = -1, chorusWave = -1;
    float chorusSpread = -1.0f;
    float chorusMixSmooth = 0.1f;
    // phaser
    Biquad phaserStages[2][8];
    double phaserPhase = 0.0;
    float phaserFeedbackState[2] { 0.0f, 0.0f };
    int phaserStageCount = 0;
    float phaserMixSmooth = 0.0f;
    // delay
    DelayLine delayL, delayR;
    Biquad delayToneL, delayToneR, delayDcL, delayDcR;
    Smooth delayTimeSmooth, delayFeedbackSmooth, delayMixSmooth;
    float delayWetL = 0.0f, delayWetR = 0.0f;
    // reverb
    // 4x oversampling for the saturator (the Web Audio prototype uses a
    // 4x-oversampled WaveShaper). Without it the tanh/hard clip aliases the
    // dense reverb/FX signal into audible crackle.
    juce::dsp::Oversampling<float> satOversampler {
        2, 2, juce::dsp::Oversampling<float>::filterHalfBandPolyphaseIIR, true, false };
    float satDriveSmoothed = 2.0f, satMixSmoothed = 0.1f;
    float satDriveSmoothCoeff = 0.001f, satMixSmoothCoeff = 0.001f;
    float satOutSmoothed = 1.0f, satOutSmoothCoeff = 0.001f;
    bool satBypassed = false;

    // The impulse is built on the message thread and swapped atomically so the
    // audio thread never calls loadImpulseResponse while processing.
    juce::SpinLock convolverLock;
    std::shared_ptr<juce::dsp::Convolution> convolver;
    juce::AudioBuffer<float> reverbWork;
    int lastReverbType = -1;
    float lastReverbSize = -1.0f;
    float reverbMixSmooth = 0.18f;
    float reverbMixSmoothCoeff = 0.001f;
    // Stereo widener (Serum-style): short cross-fed delays with different
    // lengths. The added component is side-only, so the mono sum is untouched
    // (unlike independent-noise reverb tails, which cancel/crackle on BT).
    DelayLine widthDelayL, widthDelayR;
    // Mono bass (M/S): low frequencies must be centred for lossy links,
    // earbud DSPs and club/PA compatibility.
    Biquad sideBassLpf;
    // saturation
    Biquad satDc[2], satTone[2];
    // eq
    Biquad eqHpf[2], eqLow[2], eqMid[2], eqHigh[2];
    float lastEqHpf = -1.0f, lastEqLow = 1e9f, lastEqMid = 1e9f, lastEqHigh = 1e9f;
    bool lastEqEnabled = false, lastEqHpfOn = false;
    // compressor / limiter
    SimpleCompressor comp;
    SimpleCompressor limiter;
    float lastCompThreshold = 1e9f, lastCompRatio = -1.0f, lastCompAttack = -1.0f, lastCompRelease = -1.0f;
    float lastCompKnee = -1.0f, lastCompMakeup = -1.0f;
    // meters
    float peakL = 0.0f, peakR = 0.0f;
    // The compressor gain is smoothed so its peak detector cannot modulate
    // the gain at audio rate on low notes / wavefolded waveforms (clicks).
    float compGainSmoothed = 1.0f;
    float limiterGainSmoothed = 1.0f;
    float limiterGainSmoothCoeff = 0.001f;
    float compGainSmoothCoeff = 0.001f;

    // Per-sample global modulation, one array per destination.
    std::vector<float> mods[DstCount];
};

} // namespace mitosis
