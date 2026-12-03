#include "Voice.h"

namespace mitosis
{

static float softSat (float x, float k) noexcept
{
    return std::tanh (x * k) / std::max (0.0001f, std::tanh (k));
}

void Voice::prepare (double sampleRate)
{
    sr = sampleRate;
    sampleDt = (float) (1.0 / sr);
    // ~8 ms one-pole smoothing for wavetable position.
    wtPosCoeff = 1.0f - std::exp (-1.0f / (0.008f * (float) sr));
    const int maxComb = (int) std::ceil (0.06 * sr) + 8;
    for (int ch = 0; ch < 2; ++ch)
    {
        combA[ch].prepare (maxComb);
        combB[ch].prepare (maxComb);
    }
    stringLine.prepare ((int) std::ceil (sr / 18.0) + 8);
}

void Voice::configureEnvelope (Envelope& env, const EnvSpec& s) const
{
    env.hold = s.hold;
    env.holdDuration = std::max (0.005f, s.holdDuration);
    env.releaseTime = std::max (0.005f, s.release);
    env.releaseCurve = s.releaseCurve;
    env.sustain = s.useShape ? s.hold[(size_t) (kEnvSamples - 1)] : s.sustain;
    env.active = false;
    env.released = false;
    env.current = 0.0f;
    env.holdPos = 0.0;
    env.releasePos = 0.0;
}

void Voice::start (const VoiceSpec& s, int midiNote, float velocity,
                   std::shared_ptr<const Wavetable> wtA, std::shared_ptr<const Wavetable> wtB,
                   int64_t absoluteStartSample)
{
    spec = s;
    rebuildActiveModSlots();
    startMidi = currentMidi = targetMidi = midiNote;
    currentMidiFloat = (float) midiNote;
    gliding = false;
    glideSec = 0.0f;
    glideProgress = 0.0f;

    active = true;
    released = false;
    finished = false;
    absoluteStart = absoluteStartSample;

    baseFreq = midiToHz ((double) midiNote + spec.osc1.octave * 12.0);
    osc2Freq = midiToHz ((double) midiNote + spec.osc2.octave * 12.0 + spec.osc2.semi);

    stringActive = spec.osc1.type == OscType::String;
    if (stringActive)
    {
        stringLine.clear();
        stringLpState = 0.0f;
        stringPeriod = clampf ((float) ((double) sr / std::max (20.0, baseFreq)),
                               4.0f, (float) stringLine.buffer.size() - 2.0f);
        stringPeriod = std::max (4.0, stringPeriod);
        const int n = std::max (4, (int) stringPeriod);
        const float bright = 0.2f + (1.0f - clampf (spec.stringDamping, 0.0f, 1.0f)) * 0.7f;
        float lp = 0.0f;
        for (int i = 0; i < n; ++i)
        {
            const float w = rng.nextFloat() * 2.0f - 1.0f;
            lp += bright * (w - lp);
            stringLine.write (lp);
        }
    }
    subFreq = baseFreq * std::pow (2.0, (double) spec.sub.octave);

    tableA = wtA ? wtA : tableA;
    tableB = wtB ? wtB : tableB;
    if (! tableA) { static auto fallback = [] { WavetableBank b; return b.getDefault(); }(); tableA = fallback; }
    if (! tableB) tableB = tableA;

    for (auto& u : uniA) { u.phase = 0.0; u.detuneCents = 0.0f; }
    const int unis = spec.osc1.type == OscType::String
        ? 1 : std::max (1, std::min (5, spec.osc1.unison));
    for (int u = 0; u < unis; ++u)
    {
        const float offsetNorm = unis == 1 ? 0.0f : ((float) u / (float) (unis - 1)) * 2.0f - 1.0f;
        uniA[(size_t) u].detuneCents = offsetNorm * spec.osc1.detune;
        // Spread the unison voices across the stereo field (equal power, with
        // the centre voice at unity in both channels).
        const float pan = offsetNorm * 0.85f;
        const float ang = (pan + 1.0f) * (float) kPi * 0.25f;
        uniA[(size_t) u].panL = std::cos (ang) * 1.41421356f;
        uniA[(size_t) u].panR = std::sin (ang) * 1.41421356f;
    }
    for (auto& u : uniB) { u.phase = 0.0; u.detuneCents = 0.0f; u.panL = u.panR = 1.0f; }
    unisB = std::max (1, std::min (5, spec.osc2.unison));
    for (int u = 0; u < unisB; ++u)
    {
        const float offsetNorm = unisB == 1 ? 0.0f : ((float) u / (float) (unisB - 1)) * 2.0f - 1.0f;
        uniB[(size_t) u].detuneCents = offsetNorm * spec.osc2.detune;
        const float pan = offsetNorm * 0.85f;
        const float ang = (pan + 1.0f) * (float) kPi * 0.25f;
        uniB[(size_t) u].panL = std::cos (ang) * 1.41421356f;
        uniB[(size_t) u].panR = std::sin (ang) * 1.41421356f;
    }
    subPhase = 0.0;
    wtPosSmoothA = clampf (spec.osc1.wtPos, 0.0f, 1.0f);
    wtPosSmoothB = clampf (spec.osc2.wtPos, 0.0f, 1.0f);

    customA.clear();
    customB.clear();
    auto buildCustom = [&] (const OscSpec& osc, std::vector<float>& table)
    {
        if (osc.type != OscType::Custom && osc.type != OscType::CustomAttack)
            return;
        const bool attack = osc.type == OscType::CustomAttack;
        const float scale = attack ? 0.65f : 0.15f;
        const int n = 2048;
        table.assign ((size_t) n, 0.0f);
        float peak = 0.0f;
        const int maxH = std::min (32, (int) osc.harmonics.size() - 1);
        for (int i = 0; i < n; ++i)
        {
            const float p = (float) i / (float) n;
            float v = 0.0f;
            if (maxH >= 1)
            {
                for (int h = 1; h <= maxH; ++h)
                {
                    const float amp = h < (int) osc.harmonics.size() ? osc.harmonics[(size_t) h] : 0.0f;
                    if (std::abs (amp) < 1.0e-7f) continue;
                    v += amp * scale * std::cos (2.0f * (float) kPi * (float) h * p)
                       + amp * std::sin (2.0f * (float) kPi * (float) h * p);
                }
            }
            else
            {
                v = std::sin (2.0f * (float) kPi * p)
                  + 0.45f * std::sin (4.0f * (float) kPi * p)
                  + 0.25f * std::sin (6.0f * (float) kPi * p);
            }
            table[(size_t) i] = v;
            peak = std::max (peak, std::abs (v));
        }
        if (peak > 1.0e-6f)
            for (auto& x : table) x /= peak;
    };
    buildCustom (spec.osc1, customA);
    buildCustom (spec.osc2, customB);

    configureEnvelope (ampAEnv, spec.ampA);
    configureEnvelope (ampBEnv, spec.ampB);
    configureEnvelope (modEnv, spec.modEnv);
    configureEnvelope (env3Env, spec.env3);
    ampAEnv.trigger();
    ampBEnv.trigger();
    modEnv.trigger();
    env3Env.trigger();

    // ENV2 has no dedicated release in the original engine: it follows the
    // amplitude release of the voice.
    modEnv.releaseTime = std::max (modEnv.releaseTime,
                                   std::max (ampAEnv.releaseTime, ampBEnv.releaseTime));

    voiceGain = 0.6f * std::max (0.05f, std::min (1.0f, s.velocity));

    // Le bruit est normalement un simple layer. Quand les oscillateurs sont
    // faibles (shaker, hat, snare bruitée), il devient la source principale :
    // on compense pour qu'il reste audible.
    const float noiseTonal = spec.osc1.level + spec.osc2.level + spec.sub.level * 0.5f;
    const float noiseBoost = std::min (4.0f, 1.0f / std::max (0.15f, noiseTonal));
    noiseLevelBoost = noiseBoost;
    envNoiseGain = std::max (0.0001f, spec.noise.level * 0.8f * noiseBoost);
    // N.DEC = 0 : pas de décroissance, le bruit reste tenu.
    noiseDecayTime = std::max (0.0, (double) spec.noise.decay);
    noiseEnvGain = 1.0f;

    // True phase-modulation index (radians), independent of pitch/level.
    fmEnvGain = std::max (0.0f, spec.fmAmount * 12.0f);
    fmDecayTime = std::max (0.03f, spec.modEnv.decay);
    fmDecayPos = 0.0;
    osc2LevelEnv = 1.0f;
    osc2DecayTime = std::max (0.035f, spec.modEnv.decay);
    osc2DecayPos = 0.0;
    osc2LevelTarget = 0.0001f;

    for (int ch = 0; ch < 2; ++ch)
    {
        filterA1[ch].reset(); filterA2[ch].reset();
        filterB1[ch].reset(); filterB2[ch].reset();
        combA[ch].clear(); combB[ch].clear();
        combDampA[ch].reset(); combDampB[ch].reset();
    }
    noiseBandpass.reset();
    noiseTelPos = 0;
    noiseTelFilled = 0;
    telemetry.noiseCount = 0;
    pink0 = pink1 = pink2 = pink3 = pink4 = pink5 = pink6 = 0.0f;
    brown = 0.0f;
    coeffCounter = 0;
    lastCutoffA = lastCutoffB = lastResA = lastResB = -1.0f;

    drivePreA = 1.0f;
    drivePostA = 1.0f;
    drivePreB = 1.0f;
    drivePostB = 1.0f;

    const float noiseQ = spec.customAttack ? 1.8f : 0.9f;
    noiseBandpass.setCoefficients (Biquad::Bandpass, spec.noise.freq, noiseQ, 0.0, sr);

    telemetry = {};
}

void Voice::applyPatchAutomation (const MasterAutomation& a)
{
    // Voix UI complète (note-on du bridge) : le spec fait foi. Pour les voix
    // hôte, les paramètres patch sont synchronisés depuis le performance state.
    if (spec.uiOwned) return;
    spec.filterA.cutoff = clampf (a.patchCutoff, 20.0f, 20000.0f);
    spec.filterA.res = clampf (a.patchRes, 0.4f, 24.0f);
    spec.filterA.drive = clampf (a.patchDrive, 0.0f, 0.8f);
    spec.osc1.level = clampf (a.patchOsc1Level, 0.0f, 1.0f);
    spec.osc2.level = clampf (a.patchOsc2Level, 0.0f, 1.0f);
    spec.sub.level = clampf (a.patchSubLevel, 0.0f, 1.0f);
    spec.noise.level = clampf (a.patchNoiseLevel, 0.0f, 1.0f);
    spec.osc1.wtPos = clampf (a.patchWtPos, 0.0f, 1.0f);

    spec.filterB.cutoff = clampf (a.patchFilter2Cutoff, 20.0f, 20000.0f);
    spec.filterB.res = clampf (a.patchFilter2Res, 0.4f, 24.0f);
    spec.filterB.drive = clampf (a.patchFilter2Drive, 0.0f, 0.8f);
    spec.filterB.keytrack = clampf (a.patchFilter2Keytrack, 0.0f, 1.0f);

    spec.ampA.attack = a.patchAttack;
    spec.ampA.decay = a.patchDecay;
    spec.ampA.sustain = a.patchSustain;
    spec.ampA.release = a.patchRelease;
    ampAEnv.releaseTime = std::max (0.005f, a.patchRelease);

    lastCutoffA = -1.0f;
    lastResA = -1.0f;
    lastCutoffB = -1.0f;
    lastResB = -1.0f;
}

void Voice::release()
{
    if (! active || released) return;
    released = true;
    ampAEnv.release();
    ampBEnv.release();
    modEnv.release();
    env3Env.release();
}

void Voice::fastRelease()
{
    if (! active || released) return;
    released = true;
    // Long enough to avoid a click on low notes (15 ms was less than one
    // cycle at bass frequencies), still short enough for voice stealing.
    ampAEnv.releaseTime = 0.05f;
    ampBEnv.releaseTime = 0.05f;
    modEnv.releaseTime = 0.05f;
    env3Env.releaseTime = 0.05f;
    ampAEnv.release();
    ampBEnv.release();
    modEnv.release();
    env3Env.release();
}

void Voice::kill()
{
    active = false;
    finished = true;
    ampAEnv.kill();
    ampBEnv.kill();
    modEnv.kill();
    env3Env.kill();
}

void Voice::retune (int newMidi, float glide)
{
    if (! active) return;
    targetMidi = newMidi;
    if (glide > 0.0005f)
    {
        gliding = true;
        glideFromMidi = currentMidiFloat;
        glideSec = glide;
        glideProgress = 0.0f;
    }
    else
    {
        gliding = false;
        currentMidi = targetMidi;
        currentMidiFloat = (float) targetMidi;
        baseFreq = midiToHz ((double) currentMidi + spec.osc1.octave * 12.0);
        osc2Freq = midiToHz ((double) currentMidi + spec.osc2.octave * 12.0 + spec.osc2.semi);
        subFreq = baseFreq * std::pow (2.0, (double) spec.sub.octave);
    }
}

void Voice::glideFrom (int fromMidi, float glide)
{
    if (! active || glide <= 0.0005f) return;
    glideFromMidi = (float) fromMidi;
    currentMidiFloat = glideFromMidi;
    targetMidi = currentMidi;
    glideSec = glide;
    glideProgress = 0.0f;
    gliding = true;
}

void Voice::updateNoteState (double glideStep)
{
    if (! gliding) return;
    glideProgress += (float) glideStep;
    const float u = clampf (glideProgress / std::max (0.0001f, glideSec), 0.0f, 1.0f);
    currentMidiFloat = glideFromMidi + ((float) targetMidi - glideFromMidi) * u;
    if (u >= 1.0f)
    {
        gliding = false;
        currentMidi = targetMidi;
        currentMidiFloat = (float) currentMidi;
    }
    baseFreq = midiToHz ((double) currentMidiFloat + spec.osc1.octave * 12.0);
    osc2Freq = midiToHz ((double) currentMidiFloat + spec.osc2.octave * 12.0 + spec.osc2.semi);
    subFreq = baseFreq * std::pow (2.0, (double) spec.sub.octave);
}

float Voice::polyBlep (double t, double dt) const noexcept
{
    if (dt <= 0.0) return 0.0f;
    if (t < dt)
    {
        t /= dt;
        return (float) (t + t - t * t - 1.0);
    }
    if (t > 1.0 - dt)
    {
        t = (t - 1.0) / dt;
        return (float) (t * t + t + t + 1.0);
    }
    return 0.0f;
}

float Voice::wavefold (float x, float amount) const noexcept
{
    if (amount <= 0.0001f) return x;
    const float drive = 1.0f + amount * 4.0f;
    const float v = x * drive;
    float m = std::fmod (v - 1.0f, 4.0f);
    if (m < 0.0f) m += 4.0f;
    return std::abs (m - 2.0f) - 1.0f;
}

float Voice::oscSample (int type, double phase, double dt) const noexcept
{
    const double p = phase - std::floor (phase);
    switch (type)
    {
        case 1: // saw
            return (float) (2.0 * p - 1.0) - polyBlep (p, dt);
        case 2: // square
        {
            float s = p < 0.5 ? 1.0f : -1.0f;
            s += polyBlep (p, dt);
            s -= polyBlep (p < 0.5 ? p + 0.5 : p - 0.5, dt);
            return s;
        }
        case 3: // triangle
            return (float) ((2.0 / kPi) * std::asin (std::sin (2.0 * kPi * p)));
        default: // sine
            return (float) std::sin (2.0 * kPi * p);
    }
}

float Voice::customSample (const std::vector<float>& table, double phase) const noexcept
{
    if (table.empty()) return 0.0f;
    const double p = phase - std::floor (phase);
    const float x = (float) p * (float) table.size();
    const int i0 = (int) x % (int) table.size();
    const int i1 = (i0 + 1) % (int) table.size();
    const float frac = x - std::floor (x);
    return table[(size_t) i0] + (table[(size_t) i1] - table[(size_t) i0]) * frac;
}

float Voice::wavetableSample (const Wavetable& wt, double phase, float posA, float posB) const noexcept
{
    const float pos = clampf (posA + posB, 0.0f, 1.0f);
    const float exact = pos * (float) (wt.frameCount - 1);
    const int i0 = (int) exact;
    const int i1 = std::min (wt.frameCount - 1, i0 + 1);
    const float mix = exact - (float) i0;
    const float a = wt.sample (wt.frame (i0), (float) (phase - std::floor (phase)));
    const float b = wt.sample (wt.frame (i1), (float) (phase - std::floor (phase)));
    return a + (b - a) * mix;
}

float Voice::subSample (SubType type, double phase, double dt) const noexcept
{
    switch (type)
    {
        case SubType::Triangle: return oscSample (3, phase, dt);
        case SubType::Saw:      return oscSample (1, phase, dt);
        case SubType::Square:   return oscSample (2, phase, dt);
        default:                return (float) std::sin (2.0 * kPi * (phase - std::floor (phase)));
    }
}

float Voice::noiseSample()
{
    const float white = rng.nextFloat() * 2.0f - 1.0f;
    switch (spec.noise.type)
    {
        case NoiseType::Pink:
        {
            pink0 = 0.99886f * pink0 + white * 0.0555179f;
            pink1 = 0.99332f * pink1 + white * 0.0750759f;
            pink2 = 0.96900f * pink2 + white * 0.1538520f;
            pink3 = 0.86650f * pink3 + white * 0.3104856f;
            pink4 = 0.55000f * pink4 + white * 0.5329522f;
            pink5 = -0.7616f * pink5 - white * 0.0168980f;
            const float pink = pink0 + pink1 + pink2 + pink3 + pink4 + pink5 + pink6 + white * 0.5362f;
            pink6 = white * 0.115926f;
            return pink * 0.11f;
        }
        case NoiseType::Brown:
            brown = (brown + 0.02f * white) / 1.02f;
            return brown * 3.5f;
        default:
            return white;
    }
}

void Voice::rebuildActiveModSlots()
{
    activeModSlotCount = 0;
    for (auto& slot : spec.modSlots)
    {
        if (slot.dst == DstNone || std::abs (slot.amount) < 0.001f) continue;
        if (isGlobalDest (slot.dst)) continue;
        activeModSlots[(size_t) activeModSlotCount++] = slot;
    }
}

float Voice::modValue (int dest, const std::array<float, 6>& src) const
{
    float total = 0.0f;
    for (int i = 0; i < activeModSlotCount; ++i)
    {
        const auto& slot = activeModSlots[(size_t) i];
        if (slot.dst != dest) continue;
        const float v = src[(size_t) std::max (0, std::min (5, slot.src))];
        total += slot.amount * (slot.offset + v);
    }
    return total;
}

void Voice::updateFilterCoefficients (Biquad& f, FilterType type, float cutoff, float res, float gainDb)
{
    Biquad::Type bt = Biquad::Lowpass;
    switch (type)
    {
        case FilterType::Lowpass: bt = Biquad::Lowpass; break;
        case FilterType::Highpass: bt = Biquad::Highpass; break;
        case FilterType::Bandpass: bt = Biquad::Bandpass; break;
        case FilterType::Notch: bt = Biquad::Notch; break;
        case FilterType::Peaking: bt = Biquad::Peaking; break;
        default: bt = Biquad::Lowpass; break;
    }
    f.setCoefficients (bt, cutoff, res, gainDb, sr);
}

void Voice::render (juce::AudioBuffer<float>& bus, int startSample, int numSamples,
                    const float* lfo1, const float* lfo2,
                    float pitchBendCents, float)
{
    if (! active || numSamples <= 0) return;

    if (gliding)
        updateNoteState ((double) numSamples / sr);

    auto* outL = bus.getWritePointer (0);
    auto* outR = bus.getNumChannels() > 1 ? bus.getWritePointer (1) : outL;

    const int unis = std::max (1, std::min (5, spec.osc1.unison));
    const float osc1Level = spec.osc1.level * 0.85f / std::sqrt ((float) unis);
    const float osc2Level = spec.osc2.level;
    const float subLevel = spec.sub.level * 0.7f;
    const int maskA = spec.filterA.srcMask;
    const int rawMaskB = spec.filterB.srcMask;
    const bool aHasInput = (maskA & 0xF) != 0;
    const bool bHasInput = (rawMaskB & 0xF) != 0;
    // A filter with no assigned source must be a real bypass, not just an
    // "inactive" flag: the comb would otherwise keep processing/rining its
    // delay line and inject clicks (especially with a zero input).
    const bool filterAActive = spec.filterA.type != FilterType::Off && aHasInput;
    const bool filterBActive = spec.filterBActive && spec.filterB.type != FilterType::Off
        && (bHasInput || (spec.filterSerial && (filterAActive || aHasInput)));
    const int maskB = filterBActive ? rawMaskB : 0;
    const bool bitA = (maskA & 1) != 0, bitB = (maskA & 2) != 0, bitSub = (maskA & 4) != 0, bitNoise = (maskA & 8) != 0;
    const bool bitBA = (maskB & 1) != 0, bitBB = (maskB & 2) != 0, bitBSub = (maskB & 4) != 0, bitBNoise = (maskB & 8) != 0;
    const float ktA = std::pow (2.0f, ((currentMidiFloat - 60.0f) / 12.0f) * spec.filterA.keytrack);
    const float ktB = std::pow (2.0f, ((currentMidiFloat - 60.0f) / 12.0f) * spec.filterB.keytrack);
    const float baseCutA = clampf (spec.filterA.cutoff * ktA, 20.0f, 20000.0f);
    const float baseCutB = clampf (spec.filterB.cutoff * ktB, 20.0f, 20000.0f);

    for (int i = 0; i < numSamples; ++i)
    {
        const float dt = sampleDt;
        const float envA = ampAEnv.advance (dt);
        const float envB = ampBEnv.advance (dt);
        const float env2 = modEnv.advance (dt);
        const float env3 = env3Env.advance (dt);
        const std::array<float, 6> src { envA, envB, env2, env3, lfo1[i], lfo2[i] };

        const float modPitch = modValue (DstPitch, src) * 2400.0f + pitchBendCents;
        const float modOsc1 = modPitch + modValue (DstOsc1Octave, src) * 1200.0f
                                     + modValue (DstOsc1Detune, src) * 200.0f;
        const float modOsc2 = modPitch + modValue (DstOsc2Octave, src) * 1200.0f
                                     + modValue (DstOsc2Semi, src) * 1200.0f;

        const double f1 = baseFreq * std::pow (2.0, modOsc1 / 1200.0);
        const double f2 = osc2Freq * std::pow (2.0, modOsc2 / 1200.0);

        float stringSample = 0.0f;
        if (stringActive)
        {
            const double target = clampf ((float) ((double) sr / std::max (20.0, f1)),
                                          4.0f, (float) stringLine.buffer.size() - 2.0f);
            stringPeriod += (target - stringPeriod) * 0.002;
            const float y = stringLine.read ((float) stringPeriod);
            const float damp = clampf (spec.stringDamping, 0.0f, 0.95f);
            const float coeff = damp * 0.9f;
            stringLpState += (1.0f - coeff) * (y - stringLpState);
            const float fb = clampf (spec.stringFeedback, 0.9f, 0.9995f);
            stringLine.write (stringLpState * fb);
            stringSample = y * 2.0f;
        }

        // True phase modulation: OSC B's raw waveform modulates OSC A's
        // phase. fmAmount is a dimensionless PM index (radians); the index
        // decays with modEnv and DstFmAmount can add to it.
        float fmIndex = 0.0f;
        if (fmEnvGain > 0.001f || std::abs (modValue (DstFmAmount, src)) > 0.001f)
        {
            fmDecayPos += (double) dt;
            const float u = clampf ((float) (fmDecayPos / std::max (0.001f, fmDecayTime)), 0.0f, 1.0f);
            const float decay = std::exp (-4.0f * u);
            fmIndex = fmEnvGain * decay + modValue (DstFmAmount, src) * 12.0f;
        }

        // OSC B: full unison bank. The raw sum is the PM source; the audio
        // path applies level, warp and envelope per channel.
        float modL = 0.0f, modR = 0.0f;
        if (spec.osc2.type != OscType::Off)
        {
            const float wtTargetB = clampf (spec.osc2.wtPos + modValue (DstOsc2WtPos, src), 0.0f, 1.0f);
            wtPosSmoothB += (wtTargetB - wtPosSmoothB) * wtPosCoeff;
            for (int u = 0; u < unisB; ++u)
            {
                auto& osc = uniB[(size_t) u];
                const double f = f2 * std::pow (2.0, osc.detuneCents / 1200.0);
                const double d = f / sr;
                const double p = osc.phase;
                float s = 0.0f;
                switch (spec.osc2.type)
                {
                    case OscType::Wavetable:
                        s = tableB ? wavetableSample (*tableB, p, wtPosSmoothB, 0.0f)
                                   : oscSample (1, p, d);
                        break;
                    case OscType::Custom:
                    case OscType::CustomAttack:
                        s = customSample (customB, p);
                        break;
                    case OscType::Sine:     s = oscSample (0, p, d); break;
                    case OscType::Square:   s = oscSample (2, p, d); break;
                    case OscType::Triangle: s = oscSample (3, p, d); break;
                    case OscType::Saw:      s = oscSample (1, p, d); break;
                    default: break;
                }
                osc.phase = p + d;
                osc.phase -= std::floor (osc.phase);
                modL += s * osc.panL;
                modR += s * osc.panR;
            }
        }
        const float modSignal = clampf (0.5f * (modL + modR) / std::sqrt ((float) unisB), -1.0f, 1.0f);

        if (spec.customAttack && osc2DecayPos < osc2DecayTime)
        {
            osc2DecayPos += (double) dt;
            const float u = clampf ((float) (osc2DecayPos / osc2DecayTime), 0.0f, 1.0f);
            osc2LevelEnv = std::pow (osc2LevelTarget, u);
        }
        else if (spec.customAttack)
        {
            osc2LevelEnv = osc2LevelTarget;
        }

        const float warpB = clampf (spec.osc2.warp + modValue (DstOsc2Warp, src), 0.0f, 1.0f);
        const float osc2Gain = (osc2Level + modValue (DstOsc2Level, src) * 0.8f)
                             * osc2LevelEnv / std::sqrt ((float) unisB);
        const float envBGain = envB + modValue (DstOsc2AmpSustain, src) * 0.5f;
        const float osc2L = wavefold (modL * osc2Gain, warpB) * envBGain;
        const float osc2R = wavefold (modR * osc2Gain, warpB) * envBGain;

        // OSC A with unison (stereo-spread).
        float oscAL = 0.0f, oscAR = 0.0f;
        const float warpA = clampf (spec.osc1.warp + modValue (DstOsc1Warp, src), 0.0f, 1.0f);
        const float wtTargetA = clampf (spec.osc1.wtPos + modValue (DstOsc1WtPos, src), 0.0f, 1.0f);
        wtPosSmoothA += (wtTargetA - wtPosSmoothA) * wtPosCoeff;
        for (int u = 0; u < unis; ++u)
        {
            auto& osc = uniA[(size_t) u];
            const double f = f1 * std::pow (2.0, osc.detuneCents / 1200.0);
            const double d = f / sr;
            double p = osc.phase + (double) fmIndex * (double) modSignal;
            p -= std::floor (p);
            float s = 0.0f;
            switch (spec.osc1.type)
            {
                case OscType::Wavetable:
                    s = tableA ? wavetableSample (*tableA, p, wtPosSmoothA, 0.0f)
                               : oscSample (1, p, d);
                    break;
                case OscType::Custom:
                case OscType::CustomAttack:
                    s = customSample (customA, p);
                    break;
                case OscType::Sine:     s = oscSample (0, p, d); break;
                case OscType::Square:   s = oscSample (2, p, d); break;
                case OscType::Triangle: s = oscSample (3, p, d); break;
                case OscType::Saw:      s = oscSample (1, p, d); break;
                default: break;
            }
            osc.phase += d;
            osc.phase -= std::floor (osc.phase);
            oscAL += s * osc.panL;
            oscAR += s * osc.panR;
        }
        const float osc1MixGain = osc1Level + modValue (DstOsc1Level, src) * 0.8f;
        if (spec.osc1.type == OscType::String)
        {
            oscAL = stringSample;
            oscAR = stringSample;
        }
        // AM / ring modulation: OSC B modulates OSC A's amplitude. AM keeps
        // the carrier (1 + am*B); ring crossfades to A*B (carrier suppressed).
        const float amGain = 1.0f + clampf (spec.amAmount, 0.0f, 1.0f) * modSignal;
        const float ringGain = 1.0f - clampf (spec.ringAmount, 0.0f, 1.0f) * (1.0f - modSignal);
        const float envAGain = envA + modValue (DstAmpSustain, src) * 0.5f;
        oscAL = wavefold (oscAL * osc1MixGain, warpA) * amGain * ringGain * envAGain;
        oscAR = wavefold (oscAR * osc1MixGain, warpA) * amGain * ringGain * envAGain;

        // Sub oscillator.
        float subOut = 0.0f;
        if (subLevel > 0.0001f || std::abs (modValue (DstSubLevel, src)) > 0.001f)
        {
            const double f = subFreq * std::pow (2.0, modPitch / 1200.0);
            const double d = f / sr;
            subOut = subSample (spec.sub.type, subPhase, d)
                   * (subLevel + modValue (DstSubLevel, src) * 0.7f) * envA;
            subPhase += d;
            subPhase -= std::floor (subPhase);
        }

        // Noise / transient layer.
        float noiseOut = 0.0f;
        const float noiseMod = modValue (DstNoiseLevel, src);
        if (spec.noise.level > 0.0001f || std::abs (noiseMod) > 0.001f)
        {
            const float decay = noiseDecayTime <= 0.0
                ? 1.0f
                : (noiseDecayPos < noiseDecayTime
                    ? std::pow (0.0001f / std::max (0.0001f, envNoiseGain),
                                (float) (noiseDecayPos / noiseDecayTime))
                    : 0.0001f);
            noiseDecayPos += (double) dt;
            float n = noiseSample();
            // Capture du bruit brut (avant bandpass) pour l'affichage : la
            // couleur (white/pink/brown) est ainsi fidèle, sans le ring du filtre.
            if ((i & 7) == 0)
            {
                noiseTelRing[(size_t) noiseTelPos] = n;
                noiseTelPos = (noiseTelPos + 1) % kNoiseTelemetrySamples;
                if (noiseTelFilled < kNoiseTelemetrySamples) ++noiseTelFilled;
            }
            const float cutoff = clampf (spec.noise.freq + modValue (DstNoiseFreq, src) * 6000.0f, 120.0f, 12000.0f);
            if ((coeffCounter & 31) == 0)
                noiseBandpass.setCoefficients (Biquad::Bandpass, cutoff, spec.customAttack ? 1.8 : 0.9, 0.0, sr);
            n = noiseBandpass.process (n);
            // N.LVL est modulé dans le domaine du niveau (0..1), pas en absolu
            // sur le gain final : le montant reste lisible et ne part pas en
            // saturation quand la compensation de bruit est active.
            const float noiseLevelTotal = clampf (spec.noise.level + noiseMod, 0.0f, 1.0f);
            noiseOut = n * (noiseLevelTotal * 0.8f * noiseLevelBoost * decay) * envA;
        }

        // Source routing to filters / dry (stereo).
        float inAL = 0.0f, inAR = 0.0f, inBL = 0.0f, inBR = 0.0f;
        float dryL = 0.0f, dryR = 0.0f;
        auto route = [&] (float sl, float sr, bool a, bool b)
        {
            if (a) { inAL += sl; inAR += sr; }
            if (b) { inBL += sl; inBR += sr; }
            if (! a && ! b) { dryL += sl; dryR += sr; }
        };
        route (oscAL, oscAR, bitA, bitBA);
        route (osc2L, osc2R, bitB, bitBB);
        route (subOut, subOut, bitSub, bitBSub);
        route (noiseOut, noiseOut, bitNoise, bitBNoise);

        // Filter coefficients: refreshed every 32 samples (a-rate modulation is
        // still smooth enough at 48 kHz, and trig is kept off the sample path).
        if ((coeffCounter & 31) == 0)
        {
            if (filterAActive)
            {
                const float cutMod = modValue (DstFilterCutoff, src);
                const float resMod = std::max (0.0f, modValue (DstFilterRes, src)) * 6.0f;
                const float cut = clampf (baseCutA + cutMod * 8500.0f, 20.0f, 20000.0f);
                const float res = clampf (spec.filterA.res + resMod, 0.4f, 24.0f);
                if (std::abs (cut - lastCutoffA) > 0.5f || std::abs (res - lastResA) > 0.01f || lastCutoffA < 0.0f)
                {
                    lastCutoffA = cut; lastResA = res;
                    const float q = spec.filterA.stages > 1 ? res * 0.7f : res;
                    const float gdb = spec.filterA.type == FilterType::Peaking ? clampf (res * 3.0f, 6.0f, 24.0f) : 0.0f;
                    for (int ch = 0; ch < 2; ++ch)
                    {
                        updateFilterCoefficients (filterA1[ch], spec.filterA.type, cut, q, gdb);
                        if (spec.filterA.stages > 1)
                            updateFilterCoefficients (filterA2[ch], spec.filterA.type, cut, q, gdb);
                    }
                }
                if (spec.filterA.type == FilterType::CombPlus || spec.filterA.type == FilterType::CombMinus)
                    for (int ch = 0; ch < 2; ++ch)
                        combDampA[ch].setCoefficients (Biquad::Lowpass, clampf (baseCutA * 6.0f, 3000.0f, 16000.0f), 0.5f, 0.0f, sr);
            }
            if (filterBActive)
            {
                const float cutMod = modValue (DstFilter2Cutoff, src);
                const float resMod = std::max (0.0f, modValue (DstFilter2Res, src)) * 6.0f;
                const float cut = clampf (baseCutB + cutMod * 8500.0f, 20.0f, 20000.0f);
                const float res = clampf (spec.filterB.res + resMod, 0.4f, 24.0f);
                if (std::abs (cut - lastCutoffB) > 0.5f || std::abs (res - lastResB) > 0.01f || lastCutoffB < 0.0f)
                {
                    lastCutoffB = cut; lastResB = res;
                    const float q = spec.filterB.stages > 1 ? res * 0.7f : res;
                    const float gdb = spec.filterB.type == FilterType::Peaking ? clampf (res * 3.0f, 6.0f, 24.0f) : 0.0f;
                    for (int ch = 0; ch < 2; ++ch)
                    {
                        updateFilterCoefficients (filterB1[ch], spec.filterB.type, cut, q, gdb);
                        if (spec.filterB.stages > 1)
                            updateFilterCoefficients (filterB2[ch], spec.filterB.type, cut, q, gdb);
                    }
                }
                if (spec.filterB.type == FilterType::CombPlus || spec.filterB.type == FilterType::CombMinus)
                    for (int ch = 0; ch < 2; ++ch)
                        combDampB[ch].setCoefficients (Biquad::Lowpass, clampf (baseCutB * 6.0f, 3000.0f, 16000.0f), 0.5f, 0.0f, sr);
            }
        }
        ++coeffCounter;

        auto processFilter = [&] (const FilterSpec& fs, Biquad& f1, Biquad& f2,
                                   DelayLine& comb, Biquad& damp, float in, float baseCut,
                                   int dstCut, bool isA) -> float
        {
            if (fs.type == FilterType::Off) return in;
            float x = in;
            if (fs.drive > 0.01f)
            {
                const float pre = 1.0f + fs.drive * 4.0f;
                const float post = 1.0f / (1.0f + fs.drive * 2.0f);
                x = softSat (x * pre, 1.0f + fs.drive * 7.0f) * post;
            }
            if (fs.type == FilterType::CombPlus || fs.type == FilterType::CombMinus)
            {
                const float modCut = modValue (dstCut, src);
                const float delaySec = clampf (1.0f / std::max (20.0f, baseCut)
                                             + modCut * (0.7f / std::max (20.0f, baseCut)),
                                             0.00005f, 0.05f);
                const float fb = clampf (fs.res / 15.0f, 0.0f, 0.94f)
                               * (fs.type == FilterType::CombMinus ? -1.0f : 1.0f);
                float d = comb.read (delaySec * (float) sr);
                if (! std::isfinite (d))
                {
                    comb.clear();
                    damp.reset();
                    d = 0.0f;
                }
                float damped = damp.process (d);
                if (! std::isfinite (damped))
                {
                    damp.reset();
                    damped = 0.0f;
                }
                // Gate the comb's ringing tail with the amp envelope release.
                // The input is already enveloped; only the stored ring needs it,
                // otherwise a fast retrigger/voice steal cuts a loud comb tail.
                const auto releaseGate = [] (const Envelope& e)
                {
                    if (! e.released) return 1.0f;
                    return clampf (e.current / std::max (1.0e-5f, e.releaseStart), 0.0f, 1.0f);
                };
                const float ringGate = std::max (releaseGate (ampAEnv), releaseGate (ampBEnv));
                float w = x + damped * fb;
                if (! std::isfinite (w))
                {
                    comb.clear();
                    w = 0.0f;
                }
                w = clampf (w, -4.0f, 4.0f);
                comb.write (w);
                float r = x * 0.72f + d * 0.72f * ringGate;
                if (! std::isfinite (r))
                {
                    comb.clear();
                    r = 0.0f;
                }
                return r;
            }
            float y = f1.process (x);
            if (fs.stages > 1) y = f2.process (y);
            return y;
        };

        float filteredL = 0.0f, filteredR = 0.0f;
        for (int ch = 0; ch < 2; ++ch)
        {
            const float inA = ch == 0 ? inAL : inAR;
            const float inB = ch == 0 ? inBL : inBR;
            const float outA = filterAActive
                ? processFilter (spec.filterA, filterA1[ch], filterA2[ch], combA[ch], combDampA[ch],
                                 inA, baseCutA, DstFilterCutoff, true)
                : inA;
            float filtered = 0.0f;
            if (spec.filterSerial)
            {
                const float bIn = outA + inB;
                filtered = filterBActive ? processFilter (spec.filterB, filterB1[ch], filterB2[ch],
                                                           combB[ch], combDampB[ch],
                                                           bIn, baseCutB, DstFilter2Cutoff, false)
                                         : bIn;
            }
            else
            {
                const float outB = filterBActive ? processFilter (spec.filterB, filterB1[ch], filterB2[ch],
                                                                  combB[ch], combDampB[ch],
                                                                  inB, baseCutB, DstFilter2Cutoff, false)
                                                 : inB;
                if (filterAActive && filterBActive)
                {
                    const float mix = clampf (spec.filterMix, 0.0f, 1.0f);
                    filtered = outA * std::cos (mix * (float) kPi * 0.5f)
                             + outB * std::sin (mix * (float) kPi * 0.5f);
                }
                else if (filterAActive) filtered = outA;
                else if (filterBActive) filtered = outB;
                else filtered = inA + inB;
            }
            if (ch == 0) filteredL = filtered; else filteredR = filtered;
        }

        const float gain = voiceGain + modValue (DstAmpLevel, src) * 0.6f;
        float sampleL = (filteredL + dryL) * gain;
        float sampleR = (filteredR + dryR) * gain;
        if (! std::isfinite (sampleL) || ! std::isfinite (sampleR))
        {
            sampleL = sampleR = 0.0f;
            for (int ch = 0; ch < 2; ++ch)
            {
                filterA1[ch].reset(); filterA2[ch].reset();
                filterB1[ch].reset(); filterB2[ch].reset();
                combA[ch].clear(); combB[ch].clear();
                combDampA[ch].reset(); combDampB[ch].reset();
            }
        }
        if (outR != outL)
        {
            outL[startSample + i] += sampleL;
            outR[startSample + i] += sampleR;
        }
        else
        {
            outL[startSample + i] += 0.5f * (sampleL + sampleR);
        }
    }

    telemetry.envA = ampAEnv.current;
    telemetry.envB = ampBEnv.current;
    telemetry.env2 = modEnv.current;
    telemetry.env3 = env3Env.current;
    telemetry.gain = voiceGain;
    telemetry.noiseCount = noiseTelFilled;
    const int noiseStart = (noiseTelPos - noiseTelFilled + kNoiseTelemetrySamples) % kNoiseTelemetrySamples;
    for (int k = 0; k < noiseTelFilled; ++k)
        telemetry.noise[(size_t) k] = noiseTelRing[(size_t) ((noiseStart + k) % kNoiseTelemetrySamples)];

    if (released && ! ampAEnv.active && ! ampBEnv.active && ! modEnv.active && ! env3Env.active)
        finished = true;
}

} // namespace mitosis
