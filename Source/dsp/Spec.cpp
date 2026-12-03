#include "Spec.h"

namespace mitosis
{

static double asNumber (const juce::var& v, double fallback = 0.0)
{
    if (v.isDouble() || v.isInt() || v.isInt64()) return (double) v;
    if (v.isBool()) return (bool) v ? 1.0 : 0.0;
    if (v.isString()) return v.toString().getDoubleValue();
    return fallback;
}

static double getNum (const juce::var& obj, const char* key, double fallback = 0.0)
{
    if (auto* o = obj.getDynamicObject())
        if (o->hasProperty (key))
            return asNumber (o->getProperty (key), fallback);
    return fallback;
}

static bool getBool (const juce::var& obj, const char* key, bool fallback = false)
{
    if (auto* o = obj.getDynamicObject())
        if (o->hasProperty (key))
            return (bool) o->getProperty (key);
    return fallback;
}

static juce::String getString (const juce::var& obj, const char* key, const juce::String& fallback = {})
{
    if (auto* o = obj.getDynamicObject())
        if (o->hasProperty (key))
            return o->getProperty (key).toString();
    return fallback;
}

static juce::var getProp (const juce::var& obj, const char* key)
{
    if (auto* o = obj.getDynamicObject())
        if (o->hasProperty (key))
            return o->getProperty (key);
    return {};
}

int modSrcFromString (const juce::String& s)
{
    if (s == "ENVA") return SrcEnvA;
    if (s == "ENVB") return SrcEnvB;
    if (s == "ENV3") return SrcEnv3;
    if (s == "LFO1" || s == "LFO") return SrcLfo1;
    if (s == "LFO2") return SrcLfo2;
    return SrcEnv2;
}

int modDstFromString (const juce::String& s)
{
    static const std::pair<const char*, int> map[] = {
        { "pitch", DstPitch }, { "osc1Octave", DstOsc1Octave }, { "osc1Detune", DstOsc1Detune },
        { "osc2Octave", DstOsc2Octave }, { "osc2Semi", DstOsc2Semi },
        { "osc1Level", DstOsc1Level }, { "osc1WtPos", DstOsc1WtPos }, { "osc1Warp", DstOsc1Warp },
        { "osc2Level", DstOsc2Level }, { "osc2WtPos", DstOsc2WtPos }, { "osc2Warp", DstOsc2Warp },
        { "fmAmount", DstFmAmount }, { "subLevel", DstSubLevel }, { "noiseLevel", DstNoiseLevel },
        { "noiseFreq", DstNoiseFreq }, { "filterCutoff", DstFilterCutoff }, { "filterRes", DstFilterRes },
        { "filter2Cutoff", DstFilter2Cutoff }, { "filter2Res", DstFilter2Res },
        { "ampLevel", DstAmpLevel }, { "ampSustain", DstAmpSustain }, { "osc2AmpSustain", DstOsc2AmpSustain },
        { "chorusMix", DstChorusMix }, { "chorusRate", DstChorusRate }, { "chorusDepth", DstChorusDepth },
        { "chorusFeedback", DstChorusFeedback }, { "phaserRate", DstPhaserRate },
        { "phaserDepth", DstPhaserDepth }, { "phaserMix", DstPhaserMix },
        { "phaserFeedback", DstPhaserFeedback }, { "phaserCenter", DstPhaserCenter },
        { "delayTime", DstDelayTime }, { "delayFeedback", DstDelayFeedback }, { "delayMix", DstDelayMix },
        { "reverbMix", DstReverbMix }, { "lfoRate", DstLfoRate }, { "lfo2Rate", DstLfo2Rate },
        { "volume", DstVolume }
    };
    for (auto& e : map)
        if (s == e.first) return e.second;
    return DstNone;
}

FilterType filterTypeFromString (const juce::String& s)
{
    if (s == "off") return FilterType::Off;
    if (s.startsWith ("lowpass")) return FilterType::Lowpass;
    if (s.startsWith ("highpass")) return FilterType::Highpass;
    if (s.startsWith ("bandpass")) return FilterType::Bandpass;
    if (s.startsWith ("notch")) return FilterType::Notch;
    if (s.startsWith ("peaking")) return FilterType::Peaking;
    if (s == "comb+") return FilterType::CombPlus;
    if (s == "comb-") return FilterType::CombMinus;
    return FilterType::Off;
}

OscType oscTypeFromString (const juce::String& s)
{
    if (s == "sine") return OscType::Sine;
    if (s == "square") return OscType::Square;
    if (s == "triangle") return OscType::Triangle;
    if (s == "wavetable") return OscType::Wavetable;
    if (s == "custom") return OscType::Custom;
    if (s == "custom_attack") return OscType::CustomAttack;
    if (s == "off") return OscType::Off;
    if (s == "string") return OscType::String;
    return OscType::Saw;
}

SubType subTypeFromString (const juce::String& s)
{
    if (s == "triangle") return SubType::Triangle;
    if (s == "sawtooth") return SubType::Saw;
    if (s == "square") return SubType::Square;
    return SubType::Sine;
}

NoiseType noiseTypeFromString (const juce::String& s)
{
    if (s == "pink") return NoiseType::Pink;
    if (s == "brown") return NoiseType::Brown;
    return NoiseType::White;
}

LfoType lfoTypeFromString (const juce::String& s)
{
    if (s == "triangle") return LfoType::Triangle;
    if (s == "sawtooth") return LfoType::Saw;
    if (s == "square") return LfoType::Square;
    if (s == "random") return LfoType::Random;
    if (s == "step") return LfoType::Step;
    return LfoType::Sine;
}

float modDepthFor (int dst, const VoiceSpec&)
{
    switch (dst)
    {
        case DstPitch:          return 2400.0f;
        case DstOsc1Octave:     return 1200.0f;
        case DstOsc1Detune:     return 200.0f;
        case DstOsc2Octave:     return 1200.0f;
        case DstOsc2Semi:       return 1200.0f;
        case DstOsc1Level:      return 0.8f;
        case DstOsc1WtPos:      return 1.0f;
        case DstOsc1Warp:       return 0.8f;
        case DstOsc2Level:      return 0.8f;
        case DstOsc2WtPos:      return 1.0f;
        case DstOsc2Warp:       return 0.8f;
        case DstFmAmount:       return 500.0f;
        case DstSubLevel:       return 0.7f;
        case DstNoiseLevel:     return 0.8f;
        case DstNoiseFreq:      return 6000.0f;
        case DstFilterCutoff:   return 8500.0f;
        case DstFilterRes:      return 6.0f;
        case DstFilter2Cutoff:  return 8500.0f;
        case DstFilter2Res:     return 6.0f;
        case DstAmpLevel:       return 0.6f;
        case DstAmpSustain:     return 0.5f;
        case DstOsc2AmpSustain: return 0.5f;
        case DstChorusMix:      return 0.4f;
        case DstChorusRate:     return 4.0f;
        case DstChorusDepth:    return 0.006f;
        case DstChorusFeedback: return 0.3f;
        case DstPhaserRate:     return 4.0f;
        case DstPhaserDepth:    return 1600.0f;
        case DstPhaserMix:      return 0.5f;
        case DstPhaserFeedback: return 0.3f;
        case DstPhaserCenter:   return 4000.0f;
        case DstDelayTime:      return 0.3f;
        case DstDelayFeedback:  return 0.3f;
        case DstDelayMix:       return 0.5f;
        case DstReverbMix:      return 0.5f;
        case DstLfoRate:        return 1.0f;
        case DstLfo2Rate:       return 1.0f;
        case DstVolume:         return 0.5f;
        default:                return 0.0f;
    }
}

std::array<float, kEnvSamples> SpecParser::holdPoints (const juce::var& v)
{
    std::array<float, kEnvSamples> out {};
    out.fill (0.0f);
    if (auto* arr = v.getArray())
        for (int i = 0; i < std::min (kEnvSamples, arr->size()); ++i)
            out[(size_t) i] = clampf ((float) asNumber (arr->getReference (i)), 0.0f, 1.0f);
    return out;
}

EnvSpec SpecParser::env (const juce::var& v)
{
    EnvSpec e;
    e.attack = (float) getNum (v, "attack", 0.005);
    e.decay = (float) getNum (v, "decay", 0.4);
    e.sustain = (float) getNum (v, "sustain", 0.4);
    e.release = (float) getNum (v, "release", 0.3);
    e.holdDuration = (float) getNum (v, "holdDuration", e.attack + e.decay);
    const auto rc = getString (v, "relCurve", "exp");
    e.releaseCurve = rc == "lin" ? CurveLin : rc == "log" ? CurveLog : rc == "s" ? CurveS : CurveExp;
    e.useShape = getBool (v, "useShape", false);
    if (auto* o = v.getDynamicObject())
        e.hold = holdPoints (o->getProperty ("holdPoints"));
    return e;
}

LfoSpec SpecParser::lfo (const juce::var& v)
{
    LfoSpec l;
    l.type = lfoTypeFromString (getString (v, "wave", "sine"));
    l.rate = (float) getNum (v, "rate", 1.5);
    l.phase = (float) getNum (v, "phase", 0.0);
    l.fade = (float) getNum (v, "fade", 0.0);
    l.retrigger = getBool (v, "retrigger", false);
    l.randHold = getBool (v, "randHold", true);
    if (auto* arr = getProp (v, "steps").getArray())
    {
        l.stepCount = std::max (1, std::min (16, (int) getNum (v, "stepCount", (double) arr->size())));
        for (int i = 0; i < std::min (16, arr->size()); ++i)
            l.steps[(size_t) i] = clampf ((float) asNumber (arr->getReference (i)), -1.0f, 1.0f);
    }
    return l;
}

std::array<ModSlotSpec, kMaxModSlots> SpecParser::modSlots (const juce::var& v)
{
    std::array<ModSlotSpec, kMaxModSlots> slots {};
    if (auto* arr = v.getArray())
    {
        for (int i = 0; i < std::min (kMaxModSlots, arr->size()); ++i)
        {
            const auto& s = arr->getReference (i);
            slots[(size_t) i].src = modSrcFromString (getString (s, "src", "ENV2"));
            slots[(size_t) i].dst = modDstFromString (getString (s, "dst", "NONE"));
            slots[(size_t) i].amount = (float) getNum (s, "amt", 0.0);
            slots[(size_t) i].offset = clampf ((float) getNum (s, "offset", 0.0), -1.0f, 1.0f);
        }
    }
    return slots;
}

VoiceSpec SpecParser::voice (const juce::var& v)
{
    VoiceSpec s;
    s.patchId = getString (v, "patchId", "").toStdString();
    s.uiOwned = getBool (v, "uiOwned", false);
    s.midi = (int) getNum (v, "midi", 60);
    s.velocity = (float) getNum (v, "velocity", 1.0);
    s.delaySec = (float) getNum (v, "delaySec", 0.0);
    s.autoReleaseSec = (float) getNum (v, "autoReleaseSec", -1.0);
    s.key = getString (v, "key", "").toStdString();

    auto parseOsc = [&] (const char* key, OscSpec& osc)
    {
        const auto o = [&]() -> juce::var {
            if (auto* d = v.getDynamicObject()) return d->getProperty (key);
            return {};
        }();
        osc.type = oscTypeFromString (getString (o, "type", "sawtooth"));
        osc.octave = (int) getNum (o, "octave", 0);
        osc.semi = (int) getNum (o, "semi", 0);
        osc.unison = (int) getNum (o, "unison", 1);
        osc.detune = (float) getNum (o, "detune", 0.0);
        osc.warp = (float) getNum (o, "warp", 0.0);
        osc.wtPos = (float) getNum (o, "wtPos", 0.5);
        osc.level = (float) getNum (o, "level", 0.5);
        osc.wavetable = getString (o, "wt", "").toStdString();
        if (auto* h = getProp(o, "harmonics").getArray())
            for (auto& x : *h)
                osc.harmonics.push_back ((float) asNumber (x));
    };
    parseOsc ("osc1", s.osc1);
    parseOsc ("osc2", s.osc2);

    {
        auto o = getProp(v, "sub");
        s.sub.type = subTypeFromString (getString (o, "type", "sine"));
        s.sub.octave = (int) getNum (o, "octave", -1) == -2 ? -2 : -1;
        s.sub.level = (float) getNum (o, "level", 0.0);
    }
    {
        auto o = getProp(v, "noise");
        s.noise.type = noiseTypeFromString (getString (o, "type", "white"));
        s.noise.level = (float) getNum (o, "level", 0.0);
        s.noise.decay = (float) getNum (o, "decay", 0.18);
        s.noise.freq = (float) getNum (o, "freq", 2200.0);
    }

    s.ampA = env (getProp(v, "ampA"));
    s.ampB = env (getProp(v, "ampB"));
    s.modEnv = env (getProp(v, "modEnv"));
    s.env3 = env (getProp(v, "env3"));

    auto parseFilter = [&] (const char* key, FilterSpec& f)
    {
        auto o = getProp (v, key);
        f.type = filterTypeFromString (getString (o, "type", "off"));
        f.cutoff = (float) getNum (o, "cutoff", 2400.0);
        f.res = (float) getNum (o, "res", 1.2);
        f.drive = (float) getNum (o, "drive", 0.05);
        f.keytrack = (float) getNum (o, "keytrack", 0.0);
        f.stages = (int) getNum (o, "stages", 1) == 2 ? 2 : 1;
        f.srcMask = (int) getNum (o, "srcMask", 0);
    };
    parseFilter ("filterA", s.filterA);
    parseFilter ("filterB", s.filterB);

    s.filterBActive = getBool (v, "filterBActive", false);
    s.filterSerial = getBool (v, "filterSerial", true);
    s.filterMix = (float) getNum (v, "filterMix", 0.5);
    s.modSlots = modSlots (getProp(v, "modSlots"));
    s.lfo1 = lfo (getProp(v, "lfo1"));
    s.lfo2 = lfo (getProp(v, "lfo2"));
    s.glide = (float) getNum (v, "glide", 0.0);
    s.fmAmount = (float) getNum (v, "fmAmount", 0.0);
    s.amAmount = (float) getNum (v, "amAmount", 0.0);
    s.ringAmount = (float) getNum (v, "ringAmount", 0.0);
    s.stringDamping = (float) getNum (v, "stringDamping", 0.55);
    s.stringFeedback = (float) getNum (v, "stringFeedback", 0.996);
    s.stringPick = (float) getNum (v, "stringPick", 0.35);
    s.customAttack = getBool (v, "customAttack", false);
    s.transient = getBool (v, "transient", false);
    s.transientRate = (float) getNum (v, "transientRate", 1.0);
    return s;
}

MasterSpec SpecParser::master (const juce::var& v)
{
    MasterSpec m;
    m.gain = (float) getNum (v, "gain", 0.78);
    if (auto* o = getProp(v, "order").getArray())
    {
        int i = 0;
        for (auto& x : *o)
            if (i < 5) m.order[(size_t) i++] = (int) asNumber (x);
    }
    {
        auto o = getProp(v, "chorus");
        m.chorus.mix = (float) getNum (o, "mix", 0.1);
        m.chorus.rate = (float) getNum (o, "rate", 1.35);
        m.chorus.depth = (float) getNum (o, "depth", 0.45);
        m.chorus.feedback = (float) getNum (o, "feedback", 0.15);
        m.chorus.spread = (float) getNum (o, "spread", 0.7);
        const auto mode = getString (o, "mode", "chorus");
        m.chorus.mode = mode == "ensemble" ? 1 : mode == "flanger" ? 2 : 0;
        m.chorus.wave = getString (o, "wave", "sine") == "triangle" ? 1 : 0;
    }
    {
        auto o = getProp(v, "phaser");
        m.phaser.mix = (float) getNum (o, "mix", 0.0);
        m.phaser.rate = (float) getNum (o, "rate", 0.35);
        m.phaser.depth = (float) getNum (o, "depth", 0.5);
        m.phaser.feedback = (float) getNum (o, "feedback", 0.2);
        m.phaser.center = (float) getNum (o, "center", 1200.0);
        m.phaser.stages = (int) getNum (o, "stages", 4);
        m.phaser.wave = getString (o, "wave", "sine") == "triangle" ? 1 : 0;
    }
    {
        auto o = getProp(v, "delay");
        m.delay.time = (float) getNum (o, "time", 0.28);
        m.delay.feedback = (float) getNum (o, "feedback", 0.32);
        m.delay.mix = (float) getNum (o, "mix", 0.12);
        m.delay.pingPong = getBool (o, "pingPong", false);
    }
    {
        auto o = getProp(v, "phase");
        m.phase.mix1 = (float) getNum (o, "mix1", 0.0);
        m.phase.mix2 = (float) getNum (o, "mix2", 0.0);
        m.phase.direction = (int) getNum (o, "direction", 1) < 0 ? -1 : 1;
    }
    {
        auto o = getProp(v, "reverb");
        m.reverb.size = (float) getNum (o, "size", 2.2);
        m.reverb.mix = (float) getNum (o, "mix", 0.18);
        const auto t = getString (o, "type", "hall");
        m.reverb.type = t == "room" ? 1 : t == "chamber" ? 2 : t == "plate" ? 3 : 0;
    }
    {
        auto o = getProp(v, "sat");
        const auto t = getString (o, "type", "warm");
        m.sat.type = t == "tube" ? 1 : t == "hard" ? 2 : 0;
        m.sat.drive = (float) getNum (o, "drive", 2.0);
        m.sat.tone = (float) getNum (o, "tone", 0.65);
        m.sat.mix = (float) getNum (o, "mix", 0.12);
        m.sat.outputDb = (float) getNum (o, "output", 0.0);
    }
    {
        auto o = getProp(v, "eq");
        m.eq.enabled = getBool (o, "enabled", true);
        m.eq.hpf = getBool (o, "hpf", false);
        m.eq.hpfFreq = (float) getNum (o, "hpfFreq", 20.0);
        m.eq.low = (float) getNum (o, "low", 0.0);
        m.eq.mid = (float) getNum (o, "mid", 0.0);
        m.eq.high = (float) getNum (o, "high", 0.0);
    }
    {
        auto o = getProp(v, "comp");
        m.comp.threshold = (float) getNum (o, "threshold", -18.0);
        m.comp.ratio = (float) getNum (o, "ratio", 2.5);
        m.comp.attack = (float) getNum (o, "attack", 0.015);
        m.comp.release = (float) getNum (o, "release", 0.18);
        m.comp.knee = (float) getNum (o, "knee", 6.0);
        m.comp.makeupDb = (float) getNum (o, "makeup", 0.0);
        m.comp.mix = (float) getNum (o, "mix", 1.0);
    }
    {
        auto o = getProp(v, "width");
        m.width.enabled = getBool (o, "enabled", true);
        m.width.amount = (float) getNum (o, "amount", 1.0);
    }
    m.modSlots = modSlots (getProp(v, "modSlots"));
    m.lfo1 = lfo (getProp(v, "lfo1"));
    m.lfo2 = lfo (getProp(v, "lfo2"));
    m.tempo = getNum (v, "tempo", 120.0);
    return m;
}

} // namespace mitosis
