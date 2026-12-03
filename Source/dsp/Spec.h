#pragma once

#include "DspCommon.h"
#include <juce_data_structures/juce_data_structures.h>
#include <string>
#include <vector>

namespace mitosis
{

enum class OscType { Sine, Saw, Square, Triangle, Wavetable, Custom, CustomAttack, Off, String };
enum class SubType { Sine, Triangle, Saw, Square };
enum class NoiseType { White, Pink, Brown };
enum class FilterType { Off, Lowpass, Highpass, Bandpass, Notch, Peaking, CombPlus, CombMinus };
enum class LfoType { Sine, Triangle, Saw, Square, Random, Step };

enum ModSrc { SrcEnvA = 0, SrcEnvB, SrcEnv2, SrcEnv3, SrcLfo1, SrcLfo2 };
enum ModDst
{
    DstNone = 0, DstPitch, DstOsc1Octave, DstOsc1Detune, DstOsc2Octave, DstOsc2Semi,
    DstOsc1Level, DstOsc1WtPos, DstOsc1Warp, DstOsc2Level, DstOsc2WtPos, DstOsc2Warp,
    DstFmAmount, DstSubLevel, DstNoiseLevel, DstNoiseFreq,
    DstFilterCutoff, DstFilterRes, DstFilter2Cutoff, DstFilter2Res,
    DstAmpLevel, DstAmpSustain, DstOsc2AmpSustain,
    DstChorusMix, DstChorusRate, DstChorusDepth, DstChorusFeedback,
    DstPhaserRate, DstPhaserDepth, DstPhaserMix, DstPhaserFeedback, DstPhaserCenter,
    DstDelayTime, DstDelayFeedback, DstDelayMix, DstReverbMix,
    DstLfoRate, DstLfo2Rate, DstVolume, DstCount
};

inline bool isGlobalDest (int dst) noexcept { return dst >= DstChorusMix; }

struct EnvSpec
{
    float attack = 0.005f;
    float decay = 0.4f;
    float sustain = 0.4f;
    float release = 0.3f;
    float holdDuration = 0.4f;
    int releaseCurve = CurveExp;
    bool useShape = false;
    std::array<float, kEnvSamples> hold {};
};

struct OscSpec
{
    OscType type = OscType::Saw;
    int octave = 0;
    int semi = 0;
    int unison = 1;
    float detune = 0.0f;
    float warp = 0.0f;
    float wtPos = 0.5f;
    float level = 0.75f;
    std::string wavetable;
    std::vector<float> harmonics;
};

struct SubSpec
{
    SubType type = SubType::Sine;
    int octave = -1;
    float level = 0.0f;
};

struct NoiseSpec
{
    NoiseType type = NoiseType::White;
    float level = 0.0f;
    float decay = 0.18f;
    float freq = 2200.0f;
};

struct FilterSpec
{
    FilterType type = FilterType::Off;
    float cutoff = 2400.0f;
    float res = 1.2f;
    float drive = 0.05f;
    float keytrack = 0.0f;
    int stages = 1;
    int srcMask = 0;
};

struct LfoSpec
{
    LfoType type = LfoType::Sine;
    float rate = 1.5f;
    float phase = 0.0f;
    float fade = 0.0f;
    bool retrigger = false;
    bool randHold = true;
    // Serum v1-style staircase LFO: stepCount values in -1..1, scanned over
    // one LFO cycle. Used for pitch sequences (SEQ) instead of a sequencer.
    std::array<float, 16> steps {};
    int stepCount = 8;
};

struct ModSlotSpec
{
    int src = SrcEnv2;
    int dst = DstNone;
    float amount = 0.0f;
    // Décalage de la fenêtre de modulation, en unités de montant.
    // 0 = bipolaire (centré sur la valeur du paramètre), +1 = unipolaire
    // (la valeur du paramètre devient le bas de la plage).
    float offset = 0.0f;
};

struct VoiceSpec
{
    std::string patchId;
    // Voix déclenchée par l'UI : son spec est complet et fait foi ; l'automation
    // hôte ne doit pas l'écraser (sinon le bruit peut être remis à 0).
    bool uiOwned = false;
    int midi = 60;
    float velocity = 1.0f;
    float delaySec = 0.0f;
    float autoReleaseSec = -1.0f;
    std::string key;
    OscSpec osc1, osc2;
    SubSpec sub;
    NoiseSpec noise;
    EnvSpec ampA, ampB, modEnv, env3;
    FilterSpec filterA, filterB;
    bool filterBActive = false;
    bool filterSerial = true;
    float filterMix = 0.5f;
    std::array<ModSlotSpec, kMaxModSlots> modSlots {};
    LfoSpec lfo1, lfo2;
    float glide = 0.0f;
    float fmAmount = 0.0f;
    float amAmount = 0.0f;
    float ringAmount = 0.0f;
    // Karplus-Strong plucked-string model (OscType::String).
    float stringDamping = 0.55f;
    float stringFeedback = 0.996f;
    float stringPick = 0.35f;
    bool customAttack = false;
    bool transient = false;
    float transientRate = 1.0f;
};

struct ChorusSpec
{
    float mix = 0.1f, rate = 1.35f, depth = 0.45f, feedback = 0.15f, spread = 0.7f;
    int mode = 0;   // 0 chorus, 1 ensemble, 2 flanger
    int wave = 0;   // 0 sine, 1 triangle
};

struct PhaserSpec
{
    float mix = 0.0f, rate = 0.35f, depth = 0.5f, feedback = 0.2f, center = 1200.0f;
    int stages = 4;
    int wave = 0;
};

struct DelaySpec
{
    float time = 0.28f, feedback = 0.32f, mix = 0.12f;
    bool pingPong = false;
};

struct PhaseSpec
{
    float mix1 = 0.0f, mix2 = 0.0f;
    int direction = 1;
};

struct ReverbSpec
{
    float size = 2.2f, mix = 0.18f;
    int type = 0;   // hall, room, chamber, plate
};

struct SatSpec
{
    int type = 0;   // warm, tube, hard
    float drive = 2.0f, tone = 0.65f, mix = 0.12f, outputDb = 0.0f;
};

struct EqSpec
{
    bool enabled = true, hpf = false;
    float hpfFreq = 20.0f, low = 0.0f, mid = 0.0f, high = 0.0f;
};

struct CompSpec
{
    float threshold = -18.0f, ratio = 2.5f, attack = 0.015f, release = 0.18f;
    float knee = 6.0f, makeupDb = 0.0f, mix = 1.0f;
};

struct WidthSpec
{
    bool enabled = true;
    float amount = 1.0f;
};

// Values driven by the host's automatable parameters. The UI still owns the
// full patch/master spec, but these fields are authoritative on the audio
// thread so DAW automation and the visible controls cannot drift apart.
struct MasterAutomation
{
    float gain = 0.78f;
    float chorusMix = 0.1f;
    float phaserMix = 0.0f;
    float delayMix = 0.12f;
    float reverbMix = 0.18f;
    float satDrive = 2.0f;
    float satMix = 0.12f;
    float eqLow = 0.0f;
    float eqMid = 0.0f;
    float eqHigh = 0.0f;
    float compThreshold = -18.0f;
    float compRatio = 2.5f;
    float compMakeup = 0.0f;
    float widthAmount = 1.0f;

    // Active-patch parameters (Option 1: they apply to the patch currently
    // selected in the editor, not to every slot of the breeder/vault).
    std::string patchId;
    float patchCutoff = 8000.0f;
    float patchRes = 1.0f;
    float patchDrive = 0.0f;
    float patchOsc1Level = 0.8f;
    float patchOsc2Level = 0.0f;
    float patchSubLevel = 0.0f;
    float patchNoiseLevel = 0.0f;
    float patchWtPos = 0.5f;
    float patchAttack = 0.005f;
    float patchDecay = 0.4f;
    float patchSustain = 0.7f;
    float patchRelease = 0.35f;
    float patchFilter2Cutoff = 2400.0f;
    float patchFilter2Res = 1.2f;
    float patchFilter2Drive = 0.05f;
    float patchFilter2Keytrack = 0.0f;
    int instrumentSlot = -1;
};

struct MasterSpec
{
    float gain = 0.78f;
    std::array<int, 5> order {{ 0, 1, 2, 3, 4 }};   // phase, chorus, phaser, delay, reverb
    ChorusSpec chorus;
    PhaserSpec phaser;
    DelaySpec delay;
    PhaseSpec phase;
    ReverbSpec reverb;
    SatSpec sat;
    EqSpec eq;
    CompSpec comp;
    WidthSpec width;
    std::array<ModSlotSpec, kMaxModSlots> modSlots {};
    LfoSpec lfo1, lfo2;
    double tempo = 120.0;

    std::string patchId;
    float patchCutoff = 8000.0f;
    float patchRes = 1.0f;
    float patchDrive = 0.0f;
    float patchOsc1Level = 0.8f;
    float patchOsc2Level = 0.0f;
    float patchSubLevel = 0.0f;
    float patchNoiseLevel = 0.0f;
    float patchWtPos = 0.5f;
    float patchAttack = 0.005f;
    float patchDecay = 0.4f;
    float patchSustain = 0.7f;
    float patchRelease = 0.35f;
    float patchFilter2Cutoff = 2400.0f;
    float patchFilter2Res = 1.2f;
    float patchFilter2Drive = 0.05f;
    float patchFilter2Keytrack = 0.0f;
};

//==============================================================================
struct SpecParser
{
    static VoiceSpec voice (const juce::var& v);
    static MasterSpec master (const juce::var& v);
    static std::array<ModSlotSpec, kMaxModSlots> modSlots (const juce::var& v);
    static EnvSpec env (const juce::var& v);
    static LfoSpec lfo (const juce::var& v);
    static std::array<float, kEnvSamples> holdPoints (const juce::var& v);
};

int modSrcFromString (const juce::String& s);
int modDstFromString (const juce::String& s);
FilterType filterTypeFromString (const juce::String& s);
OscType oscTypeFromString (const juce::String& s);
SubType subTypeFromString (const juce::String& s);
NoiseType noiseTypeFromString (const juce::String& s);
LfoType lfoTypeFromString (const juce::String& s);
float modDepthFor (int dst, const VoiceSpec& spec);

} // namespace mitosis
