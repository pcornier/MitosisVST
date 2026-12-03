#include "Performance.h"

namespace mitosis
{

static double num (const juce::var& v, double fallback = 0.0)
{
    if (v.isDouble() || v.isInt() || v.isInt64()) return (double) v;
    if (v.isBool()) return (bool) v ? 1.0 : 0.0;
    if (v.isString()) return v.toString().getDoubleValue();
    return fallback;
}

static juce::var prop (const juce::var& obj, const char* key)
{
    if (auto* o = obj.getDynamicObject())
        if (o->hasProperty (key))
            return o->getProperty (key);
    return {};
}

static double propNum (const juce::var& obj, const char* key, double fallback = 0.0)
{
    return num (prop (obj, key), fallback);
}

static juce::String propString (const juce::var& obj, const char* key, const juce::String& fallback = {})
{
    return prop (obj, key).toString();
}

static PerfSettings parsePerf (const juce::var& v)
{
    PerfSettings p;
    p.arpEnabled = (bool) prop (v, "arpEnabled");
    p.arpRateSec = (float) std::max (0.02, std::min (2.0, propNum (v, "arpRateSec", 0.105)));
    p.arpPattern = propString (v, "arpPattern", "up").toStdString();
    p.arpSeqId = propString (v, "arpSeqId", "").toStdString();
    p.arpOctaves = (int) std::max (1.0, std::min (4.0, propNum (v, "arpOctaves", 1.0)));
    return p;
}

static PerfPatch parsePatch (const juce::var& v)
{
    PerfPatch p;
    if (! v.isObject()) return p;
    const auto specVar = prop (v, "spec");
    if (! specVar.isObject()) return p;
    p.spec = std::make_shared<const VoiceSpec> (SpecParser::voice (specVar));
    p.playMidi = (int) std::max (0.0, std::min (127.0, propNum (v, "playMidi", 48.0)));
    p.perf = parsePerf (prop (v, "perf"));
    p.valid = p.spec != nullptr;
    return p;
}

PerformanceState parsePerformanceState (const juce::var& v)
{
    PerformanceState s;
    if (! v.isObject()) return s;

    const auto mode = propString (v, "mode", "breeder");
    s.mode = mode == "instrument" ? 1 : mode == "kit" ? 2 : 0;
    s.activeSlot = (int) propNum (v, "activeSlot", -1.0);
    s.activePatchId = propString (v, "activePatchId", "").toStdString();
    s.breeder = parsePatch (prop (v, "breeder"));

    if (auto* arr = prop (v, "vault").getArray())
        for (int i = 0; i < std::min (12, arr->size()); ++i)
            s.vault[(size_t) i] = parsePatch (arr->getReference (i));

    s.chordEnabled = (bool) prop (v, "chordEnabled");
    const auto chord = propString (v, "chordType", "maj");
    s.chordType = chord == "min" ? 1 : chord == "sus" ? 2 : chord == "maj7" ? 3
                : chord == "min7" ? 4 : chord == "dom7" ? 5 : chord == "pow" ? 6
                : chord == "oct" ? 7 : chord == "uni" ? 8 : 0;

    const auto vm = propString (v, "voiceMode", "poly");
    s.voiceMode = vm == "mono" ? 1 : vm == "legato" ? 2 : 0;
    s.retriggerAlways = propString (v, "voiceRetrigger", "always") != "legato";
    s.tempo = std::max (20.0, std::min (400.0, propNum (v, "tempo", 120.0)));
    s.baseMidi = (int) std::max (0.0, std::min (127.0, propNum (v, "baseMidi", 48.0)));
    s.pitchBendRange = (int) std::max (0.0, std::min (24.0, propNum (v, "pitchBendRange", 2.0)));
    s.pitchBendExp = propString (v, "pitchBendCurve", "lin") == "exp";

    if (auto* seqs = prop (v, "arpSequences").getArray())
    {
        for (auto& item : *seqs)
        {
            if (! item.isObject()) continue;
            ArpSeq seq;
            seq.id = propString (item, "id").toStdString();
            seq.name = propString (item, "name").toStdString();
            if (seq.id.empty()) continue;
            seq.stepCount = (int) std::max (1.0, std::min (64.0, propNum (item, "stepCount", 16.0)));
            if (auto* notes = prop (item, "notes").getArray())
                for (int i = 0; i < std::min (64, notes->size()); ++i)
                    seq.notes[(size_t) i] = (int) std::max (0.0, std::min (11.0, num (notes->getReference (i), 5.0)));
            s.arpSequences.push_back (std::move (seq));
        }
    }

    return s;
}

std::array<int, 4> chordIntervals (int type, int& count)
{
    switch (type)
    {
        case 1: count = 3; return { 0, 3, 7, 0 };          // min
        case 2: count = 3; return { 0, 5, 7, 0 };          // sus4
        case 3: count = 4; return { 0, 4, 7, 11 };         // maj7
        case 4: count = 4; return { 0, 3, 7, 10 };         // min7
        case 5: count = 4; return { 0, 4, 7, 10 };         // dom7
        case 6: count = 3; return { 0, 7, 12, 0 };         // 5th
        case 7: count = 2; return { 0, 12, 0, 0 };         // octave
        case 8: count = 1; return { 0, 0, 0, 0 };          // unison
        default: count = 3; return { 0, 4, 7, 0 };         // maj
    }
}

} // namespace mitosis
