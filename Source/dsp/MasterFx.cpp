#include "MasterFx.h"

namespace mitosis
{

void MasterFx::prepare (double sampleRate, int maxBlockSize)
{
    sr = sampleRate;
    maxBlock = std::max (32, maxBlockSize);

    dcCoeff = std::exp (-2.0 * juce::MathConstants<double>::twoPi * 5.0 / std::max (1.0, sr));
    for (int ch = 0; ch < 2; ++ch) { dcX1[ch] = 0.0f; dcY1[ch] = 0.0f; }

    for (int ch = 0; ch < 2; ++ch)
    {
        for (auto& tap : chorusTaps[ch])
        {
            tap.delay.prepare ((int) std::ceil (0.08 * sr) + 8);
            tap.phase = 0.0;
            tap.offset = 0.0f;
        }
    }
    delayL.prepare ((int) std::ceil (6.5 * sr) + 8);
    delayR.prepare ((int) std::ceil (6.5 * sr) + 8);
    haasDelay.prepare ((int) std::ceil (0.05 * sr) + 8);
    haasLpf.setCoefficients (Biquad::Lowpass, 7000.0, 0.707, 0.0, sr);
    widthSmooth.setTime (sr, 0.02);
    widthSmooth.snap (1.0f);
    haasSmooth.setTime (sr, 0.02);
    haasSmooth.snap (0.0f);
    delayTimeSmooth.setTime (sr, 0.03);
    delayFeedbackSmooth.setTime (sr, 0.02);
    delayMixSmooth.setTime (sr, 0.02);
    chorusMixSmooth = 0.1f;
    phaserMixSmooth = 0.0f;
    reverbMixSmooth = 0.18f;

    delayToneL.setCoefficients (Biquad::Lowpass, 3400.0, 1.0, 0.0, sr);
    delayToneR.setCoefficients (Biquad::Lowpass, 3400.0, 1.0, 0.0, sr);
    delayDcL.setCoefficients (Biquad::Highpass, 22.0, 0.707, 0.0, sr);
    delayDcR.setCoefficients (Biquad::Highpass, 22.0, 0.707, 0.0, sr);

    for (int ch = 0; ch < 2; ++ch)
    {
        satDc[ch].setCoefficients (Biquad::Highpass, 20.0, 0.707, 0.0, sr);
        satTone[ch].setCoefficients (Biquad::Lowpass, 8000.0, 1.0, 0.0, sr);
    }

    reverbWork.setSize (2, maxBlock);
    reverbMixSmoothCoeff = 1.0f - (float) std::exp (-1.0 / (0.030 * sr));
    satOversampler.initProcessing ((size_t) maxBlock);
    satDriveSmoothCoeff = 1.0f - (float) std::exp (-1.0 / (0.020 * sr * 4.0));
    satMixSmoothCoeff = satDriveSmoothCoeff;
    satOutSmoothCoeff = 1.0f - (float) std::exp (-1.0 / (0.020 * sr));
    satDriveSmoothed = clampf (2.0f, 1.0f, 8.0f);
    satMixSmoothed = 0.1f;
    satOutSmoothed = 1.0f;
    satBypassed = false;
    {
        auto newConvolver = std::make_shared<juce::dsp::Convolution>(
            juce::dsp::Convolution::NonUniform { 1024 });
        juce::dsp::ProcessSpec spec { sr, (juce::uint32) maxBlock, 2 };
        newConvolver->prepare (spec);
        const juce::SpinLock::ScopedLockType lock (convolverLock);
        convolver = std::move (newConvolver);
    }

    for (auto& m : mods) m.assign ((size_t) maxBlock, 0.0f);

    sideBassLpf.setCoefficients (Biquad::Lowpass, 120.0, 0.707, 0.0, sr);
    comp.prepare (sr, 0.015f, 0.18f);
    compGainSmoothed = 1.0f;
    compGainSmoothCoeff = 1.0f - (float) std::exp (-1.0 / (0.020 * sr));
    limiterGainSmoothed = 1.0f;
    limiterGainSmoothCoeff = 1.0f - (float) std::exp (-1.0 / (0.002 * sr));
    comp.thresholdDb = -18.0f;
    comp.ratio = 2.5f;
    comp.kneeDb = 6.0f;
    comp.makeupGain = 1.0f;
    limiter.prepare (sr, 0.003f, 0.25f);
    limiter.thresholdDb = -8.0f;
    limiter.ratio = 12.0f;
    limiter.kneeDb = 6.0f;
    limiter.makeupGain = 1.0f;

    lastReverbType = -1;
    lastReverbSize = -1.0f;
    updateReverbImpulse (ReverbSpec {});
}

void MasterFx::reset()
{
    for (int ch = 0; ch < 2; ++ch)
    {
        for (auto& tap : chorusTaps[ch]) { tap.delay.clear(); tap.phase = 0.0; }
        for (auto& s : phaserStages[ch]) s.reset();
        satDc[ch].reset(); satTone[ch].reset();
        eqHpf[ch].reset(); eqLow[ch].reset(); eqMid[ch].reset(); eqHigh[ch].reset();
        for (auto& ps : phaseStages[ch]) ps.reset();
    }
    delayL.clear(); delayR.clear();
    haasDelay.clear();
    haasLpf.reset();
    widthSmooth.snap (1.0f);
    haasSmooth.snap (0.0f);
    delayToneL.reset(); delayToneR.reset(); delayDcL.reset(); delayDcR.reset();
    sideBassLpf.reset();
    comp.reset(); limiter.reset();
    for (int ch = 0; ch < 2; ++ch) { dcX1[ch] = 0.0f; dcY1[ch] = 0.0f; }
    compGainSmoothed = 1.0f;
    limiterGainSmoothed = 1.0f;
    satOversampler.reset();
    satDriveSmoothed = 2.0f;
    satMixSmoothed = 0.1f;
    satOutSmoothed = 1.0f;
    satBypassed = false;
    reverbWork.clear();
    {
        const juce::SpinLock::ScopedLockType lock (convolverLock);
        if (convolver != nullptr) convolver->reset();
    }
    peakL = peakR = 0.0f;
}

void MasterFx::updateReverbImpulse (const ReverbSpec& reverb)
{
    if (reverb.type == lastReverbType && std::abs (reverb.size - lastReverbSize) < 0.35f)
        return;
    lastReverbType = reverb.type;
    lastReverbSize = reverb.size;

    struct ReverbType { float lengthScale, decay, damp, predelay, attack, earlyGain; int earlyCount; };
    static const ReverbType types[4] = {
        { 1.15f, 2.15f, 0.84f, 0.022f, 0.045f, 0.30f, 5 },   // hall
        { 0.55f, 3.00f, 0.62f, 0.004f, 0.006f, 0.55f, 10 },  // room
        { 0.82f, 2.55f, 0.76f, 0.012f, 0.018f, 0.40f, 7 },   // chamber
        { 1.00f, 2.00f, 0.45f, 0.000f, 0.002f, 0.00f, 0 }    // plate
    };
    const auto& t = types[std::max (0, std::min (3, reverb.type))];
    const float totalSeconds = std::max (0.15f, reverb.size * t.lengthScale);
    const int length = std::max (1024, (int) (sr * totalSeconds));
    const int preSamples = std::min (length - 1, (int) (sr * t.predelay));
    const int attackSamples = std::max (1, (int) (sr * t.attack));
    const int tailLen = std::max (1, length - preSamples);

    juce::AudioBuffer<float> impulse (2, length);
    // Deterministic seeding keeps a given reverb type/size reproducible.
    juce::Random rng (0x5EED1234);
    for (int ch = 0; ch < 2; ++ch)
    {
        auto* data = impulse.getWritePointer (ch);
        std::fill (data, data + length, 0.0f);
        float lp = 0.0f;
        for (int i = preSamples; i < length; ++i)
        {
            const int u = i - preSamples;
            const float tt = (float) u / (float) tailLen;
            const float env = std::pow (1.0f - tt, t.decay) * (1.0f - std::exp (-(float) u / (float) attackSamples));
            const float white = rng.nextFloat() * 2.0f - 1.0f;
            lp = t.damp * lp + (1.0f - t.damp) * white;
            data[i] = lp * env;
        }
        for (int k = 0; k < t.earlyCount; ++k)
        {
            const float tapSec = 0.004f + ((float) (k + 0.5f) / (float) t.earlyCount) * 0.055f;
            const float jitter = (ch ? 0.0011f : 0.0f) + rng.nextFloat() * 0.0015f;
            const int idx = preSamples + (int) (sr * (tapSec + jitter));
            if (idx < length)
            {
                const float amp = t.earlyGain * std::exp (-(float) k / 3.0f) * (0.55f + rng.nextFloat() * 0.45f);
                data[idx] += (rng.nextFloat() < 0.5f ? -1.0f : 1.0f) * amp;
            }
        }
        double mean = 0.0;
        const int tailCount = length - preSamples;
        for (int i = preSamples; i < length; ++i) mean += data[i];
        mean /= std::max (1, tailCount);
        double sumSq = 0.0;
        for (int i = 0; i < length; ++i)
        {
            if (i < preSamples) { data[i] = 0.0f; continue; }
            data[i] -= (float) mean;
            sumSq += (double) data[i] * (double) data[i];
        }
        // Normalise the impulse to unit energy. Normalising to an RMS value
        // makes the convolution gain grow with the impulse length, which made
        // long reverbs dominate the dry signal (and swell on long notes).
        const float gain = sumSq > 1.0e-12 ? (float) (1.0 / std::sqrt (sumSq)) : 1.0f;
        for (int i = preSamples; i < length; ++i) data[i] *= gain;
    }

    // The two channels used to be independent noise, i.e. a fully
    // decorrelated stereo signal. Lossy Bluetooth links and earbud DSPs
    // (joint-stereo coding, adaptive processing) turn that into crackle on
    // quiet reverb tails. Keep a stereo image but strongly correlate the
    // channels: side = 0.4 * (L-R)/2. This is inaudible as "narrower" in
    // practice but removes most of the side energy that stresses the link.
    {
        auto* l = impulse.getWritePointer (0);
        auto* r = impulse.getWritePointer (1);
        // Mono reverb: independent L/R noise decorrelates the tail, and for a
        // tonal input the residual side can be strong at individual harmonics
        // (measured corr ~0.34 even with a 0.73 broadband IR correlation).
        // Lossy Bluetooth links turn that side into crackle. The stereo image
        // now comes from the correlated unison spread and the WIDTH control.
        constexpr float sideWidth = 0.0f;
        for (int i = 0; i < length; ++i)
        {
            const float mid = 0.5f * (l[i] + r[i]);
            const float side = 0.5f * (l[i] - r[i]) * sideWidth;
            l[i] = mid + side;
            r[i] = mid - side;
        }
        for (int ch = 0; ch < 2; ++ch)
        {
            auto* d = impulse.getWritePointer (ch);
            double ss = 0.0;
            for (int i = preSamples; i < length; ++i) ss += (double) d[i] * (double) d[i];
            const float g = ss > 1.0e-12 ? (float) (1.0 / std::sqrt (ss)) : 1.0f;
            for (int i = preSamples; i < length; ++i) d[i] *= g;
        }
    }

    // A 4.5 s IR cannot be processed efficiently by the zero-latency uniform
    // engine (one FFT partition per 512 samples -> >400 partitions per block,
    // which can starve the audio callback on Windows). The non-uniform engine
    // is the JUCE-recommended mode for reverb IRs and stays zero-latency.
    auto newConvolver = std::make_shared<juce::dsp::Convolution>(
        juce::dsp::Convolution::NonUniform { 1024 });
    juce::dsp::ProcessSpec spec { sr, (juce::uint32) maxBlock, 2 };
    // Per JUCE docs: load first, then prepare. prepare() flushes the pending
    // load synchronously, so the very first process() already hears the real IR
    // (no identity->IR crossfade after a size change).
    newConvolver->loadImpulseResponse (std::move (impulse), sr,
                                       juce::dsp::Convolution::Stereo::yes,
                                       juce::dsp::Convolution::Trim::no,
                                       juce::dsp::Convolution::Normalise::no);
    newConvolver->prepare (spec);
    {
        const juce::SpinLock::ScopedLockType lock (convolverLock);
        convolver = std::move (newConvolver);
    }
}

void MasterFx::buildModulation (const MasterSpec& spec, int n,
                                const float* envA, const float* envB, const float* env2, const float* env3,
                                const float* lfo1, const float* lfo2)
{
    for (int d = DstChorusMix; d < DstCount; ++d)
        std::fill (mods[d].begin(), mods[d].begin() + n, 0.0f);

    for (auto& slot : spec.modSlots)
    {
        if (! isGlobalDest (slot.dst) || std::abs (slot.amount) < 0.001f) continue;
        if (slot.dst == DstLfoRate || slot.dst == DstLfo2Rate) continue;
        const int src = std::max (0, std::min (5, slot.src));
        const float depth = modDepthFor (slot.dst, VoiceSpec {});
        auto& target = mods[slot.dst];
        for (int i = 0; i < n; ++i)
        {
            const float s = src == SrcEnvA ? envA[i] : src == SrcEnvB ? envB[i]
                          : src == SrcEnv2 ? env2[i] : src == SrcEnv3 ? env3[i]
                          : src == SrcLfo1 ? lfo1[i] : lfo2[i];
            target[(size_t) i] += slot.amount * (slot.offset + s) * depth;
        }
    }
}

void MasterFx::process (juce::AudioBuffer<float>& buffer, const MasterSpec& spec,
                        const float* envA, const float* envB, const float* env2, const float* env3,
                        const float* lfo1, const float* lfo2)
{
    const int n = buffer.getNumSamples();
    if (n <= 0) return;
    const int channels = std::min (2, buffer.getNumChannels());
    if (channels < 1) return;

    for (int d = DstChorusMix; d < DstCount; ++d)
        if ((int) mods[d].size() < n) mods[d].resize ((size_t) n, 0.0f);

    buildModulation (spec, n, envA, envB, env2, env3, lfo1, lfo2);

    for (int unit : spec.order)
    {
        switch (unit)
        {
            case 0: processPhase (buffer, spec, mods); break;
            case 1: processChorus (buffer, spec, mods); break;
            case 2: processPhaser (buffer, spec, mods); break;
            case 3: processDelay (buffer, spec, mods); break;
            case 4: processReverb (buffer, spec, mods); break;
            default: break;
        }
    }

    processSaturation (buffer, spec);
    processEq (buffer, spec);
    processCompressor (buffer, spec);
    processWidth (buffer, spec);
    processMonoBass (buffer);
    processDcBlock (buffer);
    processLimiter (buffer, spec, mods);
}

void MasterFx::processPhase (juce::AudioBuffer<float>& buffer, const MasterSpec& spec,
                             const std::vector<float>* mods)
{
    const int n = buffer.getNumSamples();
    const int channels = std::min (2, buffer.getNumChannels());
    const float f0 = spec.phase.direction < 0 ? 5000.0f : 200.0f;
    const float f1 = spec.phase.direction < 0 ? 500.0f : 2000.0f;
    const float d1 = clampf (spec.phase.mix1, 0.0f, 1.0f);
    const float d2 = clampf (spec.phase.mix2, 0.0f, 1.0f);
    const float pol = spec.phase.direction < 0 ? -1.0f : 1.0f;
    for (int ch = 0; ch < channels; ++ch)
    {
        phaseStages[ch][0].setCoefficients (Biquad::Allpass, f0, 0.7, 0.0, sr);
        phaseStages[ch][1].setCoefficients (Biquad::Allpass, f1, 0.7, 0.0, sr);
        phaseStages[ch][2].setCoefficients (Biquad::Allpass, f0, 0.7, 0.0, sr);
        phaseStages[ch][3].setCoefficients (Biquad::Allpass, f1, 0.7, 0.0, sr);
        auto* data = buffer.getWritePointer (ch);
        for (int i = 0; i < n; ++i)
        {
            const float x = data[i];
            float w1 = phaseStages[ch][0].process (x);
            w1 = phaseStages[ch][1].process (w1);
            const float y1 = x * (1.0f - d1) + w1 * d1 * pol;
            float w2 = phaseStages[ch][2].process (y1);
            w2 = phaseStages[ch][3].process (w2);
            data[i] = y1 * (1.0f - d2) + w2 * d2 * pol;
        }
    }
}

void MasterFx::processChorus (juce::AudioBuffer<float>& buffer, const MasterSpec& spec,
                              const std::vector<float>* mods)
{
    const int n = buffer.getNumSamples();
    const int channels = std::min (2, buffer.getNumChannels());
    if (channels < 1) return;

    const int mode = spec.chorus.mode;
    const int wave = spec.chorus.wave;
    if (mode != chorusMode || wave != chorusWave || std::abs (spec.chorus.spread - chorusSpread) > 1.0e-4f)
    {
        chorusMode = mode;
        chorusWave = wave;
        chorusSpread = spec.chorus.spread;
        for (int ch = 0; ch < 2; ++ch)
            for (int tap = 0; tap < 3; ++tap)
                chorusTaps[ch][tap].offset = mode == 1
                    ? (float) ((tap / 3.0 + ch * spec.chorus.spread * 0.5) - std::floor (tap / 3.0 + ch * spec.chorus.spread * 0.5))
                    : (float) ((ch * spec.chorus.spread * 0.5) - std::floor (ch * spec.chorus.spread * 0.5));
    }

    float baseDelays[3] = { 0.018f, 0.018f, 0.018f };
    int activeTaps = 1;
    float tapLevel = 1.0f;
    float baseDepth = 0.0006f;
    if (mode == 1) { baseDelays[0] = 0.011f; baseDelays[1] = 0.017f; baseDelays[2] = 0.024f; activeTaps = 3; tapLevel = 0.36f; }
    else if (mode == 2) { baseDelays[0] = baseDelays[1] = baseDelays[2] = 0.0012f; tapLevel = 0.9f; }

    for (int ch = 0; ch < channels; ++ch)
    {
        auto* data = buffer.getWritePointer (ch);
        for (int i = 0; i < n; ++i)
        {
            const float mix = clampf (spec.chorus.mix + mods[DstChorusMix][(size_t) i], 0.0f, 0.85f);
            const float wetGain = mix * 0.7f;
            const float dNorm = clampf (spec.chorus.depth, 0.0f, 1.0f);
            const float baseDepth = mode == 1 ? (0.0005f + dNorm * 0.006f)
                                  : mode == 2 ? (0.0002f + dNorm * 0.0024f)
                                              : (0.0006f + dNorm * 0.007f);
            const float depthSec = std::max (0.0f, baseDepth + mods[DstChorusDepth][(size_t) i]);
            const float rate = clampf (spec.chorus.rate + mods[DstChorusRate][(size_t) i], 0.02f, 40.0f);
            const float feedback = clampf (spec.chorus.feedback + mods[DstChorusFeedback][(size_t) i],
                                           0.0f, mode == 2 ? 0.85f : 0.55f);
            const float in = data[i];
            float wet = 0.0f;
            for (int tap = 0; tap < activeTaps; ++tap)
            {
                auto& t = chorusTaps[ch][tap];
                const float lfo = lfoShape (wave, t.phase + t.offset);
                const float delaySec = baseDelays[tap] + lfo * depthSec;
                const float read = t.delay.read (std::max (1.0f, delaySec * (float) sr));
                float write = in;
                if (tap == 0) write += read * feedback;
                t.delay.write (write);
                wet += read * tapLevel;
                t.phase += (double) (rate * (mode == 1 ? (1.0f + (tap - 1) * 0.06f) : 1.0f)) / sr;
                t.phase -= std::floor (t.phase);
            }
            data[i] = in + wet * wetGain;
        }
    }
}

void MasterFx::processPhaser (juce::AudioBuffer<float>& buffer, const MasterSpec& spec,
                              const std::vector<float>* mods)
{
    const int n = buffer.getNumSamples();
    const int channels = std::min (2, buffer.getNumChannels());
    const int stages = std::max (2, std::min (8, spec.phaser.stages));
    if (stages != phaserStageCount)
    {
        phaserStageCount = stages;
        for (int ch = 0; ch < 2; ++ch)
            for (auto& s : phaserStages[ch]) s.reset();
    }

    auto* l = buffer.getWritePointer (0);
    auto* r = channels > 1 ? buffer.getWritePointer (1) : nullptr;
    double phase = phaserPhase;

    for (int i = 0; i < n; ++i)
    {
        const float rate = clampf (spec.phaser.rate + mods[DstPhaserRate][(size_t) i], 0.02f, 20.0f);
        const float center = clampf (spec.phaser.center + mods[DstPhaserCenter][(size_t) i], 20.0f, 12000.0f);
        const float depthCents = spec.phaser.depth * 2400.0f + mods[DstPhaserDepth][(size_t) i];
        const float fb = clampf (spec.phaser.feedback + mods[DstPhaserFeedback][(size_t) i], 0.0f, 0.85f) * 0.65f;
        const float mix = clampf (spec.phaser.mix + mods[DstPhaserMix][(size_t) i], 0.0f, 1.0f);
        const float lfo = lfoShape (spec.phaser.wave, phase);

        for (int ch = 0; ch < channels; ++ch)
        {
            const float cents = (ch == 1 ? -1.0f : 1.0f) * depthCents * lfo;
            const float freq = clampf (center * std::pow (2.0f, cents / 1200.0f), 20.0f, 20000.0f);
            if ((i & 15) == 0)
                for (int s = 0; s < stages; ++s)
                    phaserStages[ch][s].setCoefficients (Biquad::Allpass, freq, 0.7, 0.0, sr);

            float in = ch == 0 ? l[i] : r[i];
            float x = in + phaserFeedbackState[ch] * fb;
            for (int s = 0; s < stages; ++s)
                x = phaserStages[ch][s].process (x);
            phaserFeedbackState[ch] = x;
            if (ch == 0) l[i] = in + x * mix * 0.65f;
            else r[i] = in + x * mix * 0.65f;
        }

        phase += (double) rate / sr;
        phase -= std::floor (phase);
    }
    phaserPhase = phase;
}

void MasterFx::processDelay (juce::AudioBuffer<float>& buffer, const MasterSpec& spec,
                             const std::vector<float>* mods)
{
    const int n = buffer.getNumSamples();
    if (buffer.getNumChannels() < 2) return;
    auto* l = buffer.getWritePointer (0);
    auto* r = buffer.getWritePointer (1);

    delayTimeSmooth.set (clampf (spec.delay.time + mods[DstDelayTime][0], 0.01f, 6.0f));
    delayFeedbackSmooth.set (clampf (spec.delay.feedback + mods[DstDelayFeedback][0], 0.0f, 0.85f));
    delayMixSmooth.set (clampf (spec.delay.mix + mods[DstDelayMix][0], 0.0f, 0.85f) * 0.65f);

    float timeSmoothed = delayTimeSmooth.value > 0.01f ? delayTimeSmooth.value
                                                        : clampf (spec.delay.time, 0.01f, 6.0f);
    float feedback = delayFeedbackSmooth.value > 0.0f ? delayFeedbackSmooth.value
                                                         : clampf (spec.delay.feedback, 0.0f, 0.85f);
    float wetGain = delayMixSmooth.value > 0.0f ? delayMixSmooth.value
                                                  : clampf (spec.delay.mix, 0.0f, 0.85f) * 0.65f;

    for (int i = 0; i < n; ++i)
    {
        timeSmoothed += (clampf (spec.delay.time + mods[DstDelayTime][(size_t) i], 0.01f, 6.0f) - timeSmoothed) * 0.003f;
        feedback += (clampf (spec.delay.feedback + mods[DstDelayFeedback][(size_t) i], 0.0f, 0.85f) - feedback) * 0.003f;
        wetGain += (clampf (spec.delay.mix + mods[DstDelayMix][(size_t) i], 0.0f, 0.85f) * 0.65f - wetGain) * 0.003f;

        const float inL = l[i], inR = r[i];
        const float dL = delayL.read (timeSmoothed * (float) sr);
        const float dR = delayR.read (timeSmoothed * (float) sr);
        const float wetL = delayDcL.process (delayToneL.process (dL));
        const float wetR = delayDcR.process (delayToneR.process (dR));
        const float fbL = wetL * feedback;
        const float fbR = wetR * feedback;

        if (spec.delay.pingPong)
        {
            const float mono = (inL + inR) * 0.5f;
            delayL.write (mono + fbR);
            delayR.write (fbL);
        }
        else
        {
            delayL.write (inL + fbL);
            delayR.write (inR + fbR);
        }
        // Compensate the feedback build-up: the steady-state echo level is
        // wetGain / (1 - feedback), so scale the wet by (1 - feedback) to keep
        // long notes from swelling above the dry signal.
        const float feedbackComp = 1.0f - clampf (feedback, 0.0f, 0.85f);
        const float wetOut = wetGain * feedbackComp;
        const float dry = 1.0f - wetOut;
        l[i] = inL * dry + wetL * wetOut;
        r[i] = inR * dry + wetR * wetOut;
    }
}

void MasterFx::processReverb (juce::AudioBuffer<float>& buffer, const MasterSpec& spec,
                              const std::vector<float>* mods)
{
    const int n = buffer.getNumSamples();
    if (buffer.getNumChannels() < 2) return;
    const float mixTarget = clampf (spec.reverb.mix + mods[DstReverbMix][0], 0.0f, 0.9f) * 0.75f;
    if (mixTarget < 0.0001f && reverbMixSmooth < 0.0001f)
    {
        reverbMixSmooth = 0.0f;
        return;
    }

    std::shared_ptr<juce::dsp::Convolution> conv;
    {
        const juce::SpinLock::ScopedLockType lock (convolverLock);
        conv = convolver;
    }
    if (conv == nullptr) return;

    if (reverbWork.getNumSamples() < n) reverbWork.setSize (2, n, false, false, true);
    reverbWork.copyFrom (0, 0, buffer, 0, 0, n);
    reverbWork.copyFrom (1, 0, buffer, 1, 0, n);
    juce::dsp::AudioBlock<float> block (reverbWork);
    block = block.getSubBlock (0, (size_t) n);
    juce::dsp::ProcessContextReplacing<float> ctx (block);
    conv->process (ctx);

    auto* l = buffer.getWritePointer (0);
    auto* r = buffer.getWritePointer (1);
    const auto* wl = reverbWork.getReadPointer (0);
    const auto* wr = reverbWork.getReadPointer (1);
    float mixSmoothed = reverbMixSmooth;
    for (int i = 0; i < n; ++i)
    {
        const float target = clampf (spec.reverb.mix + mods[DstReverbMix][(size_t) i], 0.0f, 0.9f) * 0.75f;
        mixSmoothed += (target - mixSmoothed) * reverbMixSmoothCoeff;
        const float dry = 1.0f - mixSmoothed;
        l[i] = l[i] * dry + wl[i] * mixSmoothed;
        r[i] = r[i] * dry + wr[i] * mixSmoothed;
    }
    reverbMixSmooth = mixSmoothed;
}

void MasterFx::processSaturation (juce::AudioBuffer<float>& buffer, const MasterSpec& spec)
{
    const int n = buffer.getNumSamples();
    if (n <= 0) return;
    const int channels = std::min (2, buffer.getNumChannels());
    if (channels < 1) return;

    const float driveTarget = clampf (spec.sat.drive, 1.0f, 8.0f);
    const float mixTarget = clampf (spec.sat.mix, 0.0f, 1.0f);
    // A zero mix must not pay for the 4x oversampled nonlinear stage. Reset
    // the oversampler on both edges so leaving bypass cannot replay stale state.
    if (mixTarget < 1.0e-5f && satMixSmoothed < 1.0e-5f)
    {
        satMixSmoothed = 0.0f;
        if (! satBypassed)
        {
            satOversampler.reset();
            satDc[0].reset(); satDc[1].reset();
            satTone[0].reset(); satTone[1].reset();
            satBypassed = true;
        }
        return;
    }
    if (satBypassed)
    {
        satOversampler.reset();
        satBypassed = false;
    }
    const float bias = spec.sat.type == 1 ? 0.05f : 0.0f;
    const float toneFreq = clampf (800.0f * std::pow (25.0f, clampf (spec.sat.tone, 0.0f, 1.0f)),
                                   100.0f, 20000.0f);
    const double osSr = sr * 4.0;

    // Process the nonlinear stage at 4x to match the Web Audio WaveShaper.
    auto block = juce::dsp::AudioBlock<float> (buffer)
                    .getSubsetChannelBlock (0, (size_t) channels)
                    .getSubBlock (0, (size_t) n);
    auto osBlock = satOversampler.processSamplesUp (block);
    const int osN = (int) osBlock.getNumSamples();

    for (int ch = 0; ch < channels; ++ch)
    {
        satDc[ch].setCoefficients (Biquad::Highpass, 20.0, 0.707, 0.0, osSr);
        satTone[ch].setCoefficients (Biquad::Lowpass, toneFreq, 1.0, 0.0, osSr);
    }

    for (int ch = 0; ch < channels; ++ch)
    {
        auto* data = osBlock.getChannelPointer ((size_t) ch);
        for (int i = 0; i < osN; ++i)
        {
            satDriveSmoothed += (driveTarget - satDriveSmoothed) * satDriveSmoothCoeff;
            satMixSmoothed += (mixTarget - satMixSmoothed) * satMixSmoothCoeff;
            const float pre = satDriveSmoothed / 10.0f;
            const float autoGain = 1.0f / std::sqrt (1.0f + satDriveSmoothed * 0.8f);
            const float dry = data[i];
            const float x = dry * pre + bias;
            float shaped = spec.sat.type == 2
                ? clampf (10.0f * x, -1.0f, 1.0f)
                : std::tanh (10.0f * x);
            shaped = satDc[ch].process (shaped);
            shaped = satTone[ch].process (shaped);
            data[i] = dry * (1.0f - satMixSmoothed) + shaped * satMixSmoothed * autoGain;
        }
    }

    satOversampler.processSamplesDown (block);
}

void MasterFx::processEq (juce::AudioBuffer<float>& buffer, const MasterSpec& spec)
{
    const int n = buffer.getNumSamples();
    const int channels = std::min (2, buffer.getNumChannels());
    const float hpf = clampf (spec.eq.hpfFreq, 20.0f, 300.0f);
    const float low = clampf (spec.eq.low, -15.0f, 15.0f);
    const float mid = clampf (spec.eq.mid, -15.0f, 15.0f);
    const float high = clampf (spec.eq.high, -15.0f, 15.0f);

    if (std::abs (hpf - lastEqHpf) > 0.01f || std::abs (low - lastEqLow) > 0.01f
        || std::abs (mid - lastEqMid) > 0.01f || std::abs (high - lastEqHigh) > 0.01f
        || spec.eq.enabled != lastEqEnabled || spec.eq.hpf != lastEqHpfOn)
    {
        lastEqHpf = hpf; lastEqLow = low; lastEqMid = mid; lastEqHigh = high;
        lastEqEnabled = spec.eq.enabled; lastEqHpfOn = spec.eq.hpf;
        for (int ch = 0; ch < channels; ++ch)
        {
            eqHpf[ch].setCoefficients (Biquad::Highpass, hpf, 0.707, 0.0, sr);
            eqLow[ch].setCoefficients (Biquad::LowShelf, 120.0, 0.7, low, sr);
            eqMid[ch].setCoefficients (Biquad::Peaking, 1000.0, 0.8, mid, sr);
            eqHigh[ch].setCoefficients (Biquad::HighShelf, 8000.0, 0.7, high, sr);
        }
    }

    if (! spec.eq.enabled) return;
    for (int ch = 0; ch < channels; ++ch)
    {
        auto* data = buffer.getWritePointer (ch);
        for (int i = 0; i < n; ++i)
        {
            float x = data[i];
            if (spec.eq.hpf) x = eqHpf[ch].process (x);
            x = eqLow[ch].process (x);
            x = eqMid[ch].process (x);
            x = eqHigh[ch].process (x);
            data[i] = x;
        }
    }
}

void MasterFx::processCompressor (juce::AudioBuffer<float>& buffer, const MasterSpec& spec)
{
    const int n = buffer.getNumSamples();
    if (buffer.getNumChannels() < 2) return;
    if (std::abs (spec.comp.threshold - lastCompThreshold) > 0.01f
        || std::abs (spec.comp.ratio - lastCompRatio) > 0.01f
        || std::abs (spec.comp.attack - lastCompAttack) > 0.0001f
        || std::abs (spec.comp.release - lastCompRelease) > 0.0001f
        || std::abs (spec.comp.knee - lastCompKnee) > 0.01f
        || std::abs (spec.comp.makeupDb - lastCompMakeup) > 0.01f)
    {
        lastCompThreshold = spec.comp.threshold;
        lastCompRatio = spec.comp.ratio;
        lastCompAttack = spec.comp.attack;
        lastCompRelease = spec.comp.release;
        lastCompKnee = spec.comp.knee;
        lastCompMakeup = spec.comp.makeupDb;
        comp.prepare (sr, spec.comp.attack, spec.comp.release);
        comp.thresholdDb = spec.comp.threshold;
        comp.ratio = spec.comp.ratio;
        comp.kneeDb = spec.comp.knee;
        comp.makeupGain = dbToGain (spec.comp.makeupDb);
    }
    const float mix = clampf (spec.comp.mix, 0.0f, 1.0f);
    auto* l = buffer.getWritePointer (0);
    auto* r = buffer.getWritePointer (1);
    for (int i = 0; i < n; ++i)
    {
        const float linked = std::max (std::abs (l[i]), std::abs (r[i]));
        const float targetGain = comp.gainFor (linked);
        compGainSmoothed += (targetGain - compGainSmoothed) * compGainSmoothCoeff;
        const float g = compGainSmoothed;
        l[i] = l[i] * (1.0f - mix) + l[i] * g * mix;
        r[i] = r[i] * (1.0f - mix) + r[i] * g * mix;
    }
}

void MasterFx::processWidth (juce::AudioBuffer<float>& buffer, const MasterSpec& spec)
{
    if (! spec.width.enabled) return;
    if (buffer.getNumChannels() < 2) return;

    const float width = clampf (spec.width.amount, 0.0f, 2.0f);
    widthSmooth.set (std::min (width, 1.0f));
    haasSmooth.set (std::max (0.0f, width - 1.0f));

    auto* l = buffer.getWritePointer (0);
    auto* r = buffer.getWritePointer (1);
    const int n = buffer.getNumSamples();
    const float delaySamples = 0.012f * (float) sr;

    for (int i = 0; i < n; ++i)
    {
        const float w = widthSmooth.next();
        const float h = haasSmooth.next();
        const float m = (l[i] + r[i]) * 0.5f;
        const float s = (l[i] - r[i]) * 0.5f;
        float outL = m + w * s;
        float outR = m - w * s;

        // True Haas: delay only the right channel, no feedback, lowpassed to
        // avoid the metallic comb resonance of the old cross-fed widener.
        haasDelay.write (outR);
        const float delayed = haasLpf.process (haasDelay.read (delaySamples));
        if (h > 0.0001f)
            outR = outR * (1.0f - h) + delayed * h;

        l[i] = outL;
        r[i] = outR;
    }
}

void MasterFx::processMonoBass (juce::AudioBuffer<float>& buffer)
{
    if (buffer.getNumChannels() < 2) return;
    const int n = buffer.getNumSamples();
    auto* l = buffer.getWritePointer (0);
    auto* r = buffer.getWritePointer (1);
    for (int i = 0; i < n; ++i)
    {
        const float mid = 0.5f * (l[i] + r[i]);
        float side = 0.5f * (l[i] - r[i]);
        const float sideLow = sideBassLpf.process (side);
        side -= sideLow; // keep only the side above the crossover
        l[i] = mid + side;
        r[i] = mid - side;
    }
}

void MasterFx::processDcBlock (juce::AudioBuffer<float>& buffer)
{
    if (! dcBlockEnabled.load (std::memory_order_relaxed))
        return;

    const int n = buffer.getNumSamples();
    const int channels = std::min (2, buffer.getNumChannels());
    const float r = (float) dcCoeff;
    for (int ch = 0; ch < channels; ++ch)
    {
        auto* data = buffer.getWritePointer (ch);
        float x1 = dcX1[ch];
        float y1 = dcY1[ch];
        for (int i = 0; i < n; ++i)
        {
            const float x = data[i];
            const float y = x - x1 + r * y1;
            x1 = x;
            y1 = y;
            data[i] = y;
        }
        dcX1[ch] = x1;
        dcY1[ch] = y1;
    }
}

void MasterFx::processLimiter (juce::AudioBuffer<float>& buffer, const MasterSpec& spec,
                               const std::vector<float>* mods)
{
    const int n = buffer.getNumSamples();
    const int channels = std::min (2, buffer.getNumChannels());
    const float satOutTarget = dbToGain (spec.sat.outputDb);
    for (int ch = 0; ch < channels; ++ch)
    {
        auto* data = buffer.getWritePointer (ch);
        for (int i = 0; i < n; ++i)
        {
            satOutSmoothed += (satOutTarget - satOutSmoothed) * satOutSmoothCoeff;
            const float vol = std::max (0.0f, spec.gain + mods[DstVolume][(size_t) i]) * satOutSmoothed;
            data[i] *= vol;
        }
    }
    if (channels < 2)
    {
        for (int i = 0; i < n; ++i)
        {
            const float g = limiter.gainFor (std::abs (buffer.getReadPointer (0)[i]));
            limiterGainSmoothed += (g - limiterGainSmoothed) * limiterGainSmoothCoeff;
            buffer.getWritePointer (0)[i] = softClip (buffer.getReadPointer (0)[i] * limiterGainSmoothed);
        }
        peakL = peakR = 0.0f;
        for (int i = 0; i < n; ++i) peakL = std::max (peakL, std::abs (buffer.getReadPointer (0)[i]));
        peakR = peakL;
        return;
    }

    auto* l = buffer.getWritePointer (0);
    auto* r = buffer.getWritePointer (1);
    float pkL = 0.0f, pkR = 0.0f;
    for (int i = 0; i < n; ++i)
    {
        const float linked = std::max (std::abs (l[i]), std::abs (r[i]));
        const float g = limiter.gainFor (linked);
        limiterGainSmoothed += (g - limiterGainSmoothed) * limiterGainSmoothCoeff;
        l[i] = softClip (l[i] * limiterGainSmoothed);
        r[i] = softClip (r[i] * limiterGainSmoothed);
        pkL = std::max (pkL, std::abs (l[i]));
        pkR = std::max (pkR, std::abs (r[i]));
    }
    peakL = pkL;
    peakR = pkR;
}

} // namespace mitosis
