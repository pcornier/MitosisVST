#include "PluginProcessor.h"
#include "PluginEditor.h"

#include "BinaryData.h"

juce::AudioProcessorValueTreeState::ParameterLayout MitosisAudioProcessor::createLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;
    auto add = [&] (const char* id, const char* name, float min, float max, float step,
                    float def, const char* label = "")
    {
        layout.add (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { id, 1 }, name,
            juce::NormalisableRange<float> (min, max, step), def,
            juce::AudioParameterFloatAttributes().withLabel (label)));
    };

    add ("masterGain", "Master Gain", 0.0f, 1.0f, 0.001f, 0.78f);
    add ("chorusMix", "Chorus Mix", 0.0f, 0.85f, 0.001f, 0.10f);
    add ("phaserMix", "Phaser Mix", 0.0f, 1.0f, 0.001f, 0.0f);
    add ("delayMix", "Delay Mix", 0.0f, 0.85f, 0.001f, 0.12f);
    add ("reverbMix", "Reverb Mix", 0.0f, 0.90f, 0.001f, 0.18f);
    add ("satDrive", "Saturation Drive", 1.0f, 8.0f, 0.01f, 2.0f);
    add ("satMix", "Saturation Mix", 0.0f, 1.0f, 0.001f, 0.12f);
    add ("eqLow", "EQ Low", -15.0f, 15.0f, 0.1f, 0.0f, "dB");
    add ("eqMid", "EQ Mid", -15.0f, 15.0f, 0.1f, 0.0f, "dB");
    add ("eqHigh", "EQ High", -15.0f, 15.0f, 0.1f, 0.0f, "dB");
    add ("compThreshold", "Comp Threshold", -60.0f, 0.0f, 1.0f, -18.0f, "dB");
    add ("compRatio", "Comp Ratio", 1.0f, 20.0f, 0.1f, 2.5f);
    add ("compMakeup", "Comp Makeup", 0.0f, 24.0f, 0.5f, 0.0f, "dB");
    add ("widthAmount", "Width", 0.0f, 2.0f, 0.01f, 1.0f);

    // Active-patch parameters ------------------------------------------------
    add ("patchCutoff", "Patch Cutoff", 20.0f, 14000.0f, 5.0f, 8000.0f, "Hz");
    add ("patchRes", "Patch Resonance", 0.5f, 14.0f, 0.1f, 1.0f);
    add ("patchDrive", "Patch Filter Drive", 0.0f, 0.8f, 0.01f, 0.0f);
    add ("patchOsc1Level", "OSC A Level", 0.0f, 1.0f, 0.01f, 0.8f);
    add ("patchOsc2Level", "OSC B Level", 0.0f, 1.0f, 0.01f, 0.0f);
    add ("patchSubLevel", "Sub Level", 0.0f, 1.0f, 0.01f, 0.0f);
    add ("patchNoiseLevel", "Noise Level", 0.0f, 1.0f, 0.01f, 0.0f);
    add ("patchWtPos", "OSC A WT Position", 0.0f, 1.0f, 0.01f, 0.5f);
    add ("patchAttack", "Amp Attack", 0.002f, 1.5f, 0.005f, 0.005f, "s");
    add ("patchDecay", "Amp Decay", 0.04f, 4.5f, 0.01f, 0.4f, "s");
    add ("patchSustain", "Amp Sustain", 0.0f, 1.0f, 0.01f, 0.7f);
    add ("patchRelease", "Amp Release", 0.04f, 4.5f, 0.01f, 0.35f, "s");
    add ("patchFilter2Cutoff", "Filter B Cutoff", 20.0f, 14000.0f, 5.0f, 2400.0f, "Hz");
    add ("patchFilter2Res", "Filter B Resonance", 0.5f, 14.0f, 0.1f, 1.2f);
    add ("patchFilter2Drive", "Filter B Drive", 0.0f, 0.8f, 0.01f, 0.05f);
    add ("patchFilter2Keytrack", "Filter B Keytrack", 0.0f, 1.0f, 0.01f, 0.0f);

    layout.add (std::make_unique<juce::AudioParameterInt> (
        juce::ParameterID { "instrumentSlot", 1 }, "Instrument", 0, 11, 0));

    return layout;
}

MitosisAudioProcessor::MitosisAudioProcessor()
    : AudioProcessor (BusesProperties()
                        .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createLayout())
{
    loadSettings();
    gainParam = apvts.getRawParameterValue ("masterGain");
    chorusMixParam = apvts.getRawParameterValue ("chorusMix");
    phaserMixParam = apvts.getRawParameterValue ("phaserMix");
    delayMixParam = apvts.getRawParameterValue ("delayMix");
    reverbMixParam = apvts.getRawParameterValue ("reverbMix");
    satDriveParam = apvts.getRawParameterValue ("satDrive");
    satMixParam = apvts.getRawParameterValue ("satMix");
    eqLowParam = apvts.getRawParameterValue ("eqLow");
    eqMidParam = apvts.getRawParameterValue ("eqMid");
    eqHighParam = apvts.getRawParameterValue ("eqHigh");
    compThresholdParam = apvts.getRawParameterValue ("compThreshold");
    compRatioParam = apvts.getRawParameterValue ("compRatio");
    compMakeupParam = apvts.getRawParameterValue ("compMakeup");
    widthAmountParam = apvts.getRawParameterValue ("widthAmount");
    patchCutoffParam = apvts.getRawParameterValue ("patchCutoff");
    patchResParam = apvts.getRawParameterValue ("patchRes");
    patchDriveParam = apvts.getRawParameterValue ("patchDrive");
    patchOsc1LevelParam = apvts.getRawParameterValue ("patchOsc1Level");
    patchOsc2LevelParam = apvts.getRawParameterValue ("patchOsc2Level");
    patchSubLevelParam = apvts.getRawParameterValue ("patchSubLevel");
    patchNoiseLevelParam = apvts.getRawParameterValue ("patchNoiseLevel");
    patchWtPosParam = apvts.getRawParameterValue ("patchWtPos");
    patchAttackParam = apvts.getRawParameterValue ("patchAttack");
    patchDecayParam = apvts.getRawParameterValue ("patchDecay");
    patchSustainParam = apvts.getRawParameterValue ("patchSustain");
    patchReleaseParam = apvts.getRawParameterValue ("patchRelease");
    patchFilter2CutoffParam = apvts.getRawParameterValue ("patchFilter2Cutoff");
    patchFilter2ResParam = apvts.getRawParameterValue ("patchFilter2Res");
    patchFilter2DriveParam = apvts.getRawParameterValue ("patchFilter2Drive");
    patchFilter2KeytrackParam = apvts.getRawParameterValue ("patchFilter2Keytrack");
    instrumentSlotParam = apvts.getRawParameterValue ("instrumentSlot");

    // Load the factory wavetable pack embedded in the binary. The generated
    // symbol name depends on the file name, so look it up by name.
    for (int i = 0; i < BinaryData::namedResourceListSize; ++i)
    {
        const juce::String name = BinaryData::namedResourceList[i];
        if (! name.containsIgnoreCase ("wavetables"))
            continue;
        int size = 0;
        const char* data = BinaryData::getNamedResource (BinaryData::namedResourceList[i], size);
        if (data != nullptr && size > 0)
            engine.loadFactoryWavetables (data, (size_t) size);
        break;
    }
}

MitosisAudioProcessor::~MitosisAudioProcessor() = default;

void MitosisAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    engine.prepare (sampleRate, samplesPerBlock);
    setLatencySamples (engine.getLatencySamples());
    const juce::ScopedLock sl (midiLock);
    uiMidi.clear();
}

void MitosisAudioProcessor::releaseResources()
{
}

bool MitosisAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    if (layouts.getMainInputChannelSet() != juce::AudioChannelSet::disabled())
        return false;
    return layouts.getMainOutputChannelSet() == juce::AudioChannelSet::stereo();
}

void MitosisAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    const auto perfTicks0 = juce::Time::getHighResolutionTicks();

    // Forward the host MIDI to the editor for the visual animations. The
    // engine already plays it; the UI must only create visual voices.
    if (midi.getNumEvents() > 0)
        enqueueMidiForUi (midi);

    const auto perf = getPerformanceState();
    if (perf)
        engine.handleHostMidi (midi, *perf, buffer.getNumSamples());
    else
        engine.handleMidiDirect (midi);

    auto automation = getAutomation();
    if (perf && perf->breeder.spec)
        automation.patchId = perf->breeder.spec->patchId;
    else
        automation.patchId = engine.getLastPatchId();

    engine.render (buffer, automation);

    for (int ch = 2; ch < buffer.getNumChannels(); ++ch)
        buffer.clear (ch, 0, buffer.getNumSamples());

    const auto perfTicks1 = juce::Time::getHighResolutionTicks();
    const double blockSeconds = (double) (perfTicks1 - perfTicks0)
                              / (double) juce::Time::getHighResolutionTicksPerSecond();
    const double bufferSeconds = getSampleRate() > 0.0
        ? (double) buffer.getNumSamples() / getSampleRate() : 0.0;
    const double load = bufferSeconds > 0.0 ? blockSeconds / bufferSeconds : 0.0;
    blockLoad.store (load, std::memory_order_relaxed);
    if (load > 1.0) overBudgetBlocks.fetch_add (1, std::memory_order_relaxed);
    midi.clear();
}

void MitosisAudioProcessor::enqueueMidiForUi (const juce::MidiBuffer& midi)
{
    const juce::ScopedLock sl (midiLock);
    for (const auto metadata : midi)
        uiMidi.addEvent (metadata.getMessage(), metadata.samplePosition);
    if (uiMidi.getNumEvents() > 4096)
        uiMidi.clear();
}

juce::MidiBuffer MitosisAudioProcessor::takeMidiForUi()
{
    juce::MidiBuffer result;
    const juce::ScopedLock sl (midiLock);
    result.swapWith (uiMidi);
    return result;
}

void MitosisAudioProcessor::setUiState (const juce::String& json)
{
    const juce::ScopedLock sl (stateLock);
    uiState = json;
}

namespace
{
juce::File mitosisSettingsFile()
{
    auto dir = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                   .getChildFile ("MITOSIS");
    dir.createDirectory();
    return dir.getChildFile ("settings.json");
}

juce::var mitosisDefaultSettings()
{
    auto* o = new juce::DynamicObject();
    o->setProperty ("theme", "cyan");
    o->setProperty ("uiScale", 1.0);
    o->setProperty ("customCss", "");
    o->setProperty ("dcBlock", true);
    return juce::var (o);
}

juce::var mitosisSanitizeSettings (const juce::var& v)
{
    auto out = mitosisDefaultSettings();
    if (! v.isObject())
        return out;

    auto* src = v.getDynamicObject();
    auto* dst = out.getDynamicObject();
    if (src == nullptr || dst == nullptr)
        return out;

    auto theme = src->getProperty ("theme").toString();
    if (theme != "amber" && theme != "violet" && theme != "cyan"
        && theme != "emerald" && theme != "blue" && theme != "rose")
        theme = "cyan";
    dst->setProperty ("theme", theme);

    auto scale = (double) src->getProperty ("uiScale");
    if (! std::isfinite (scale))
        scale = 1.0;
    dst->setProperty ("uiScale", juce::jlimit (0.8, 1.0, scale));

    auto css = src->getProperty ("customCss").toString();
    if (css.length() > 262144)
        css = css.substring (0, 262144);
    dst->setProperty ("customCss", css);

    const bool dc = src->hasProperty ("dcBlock")
        ? (bool) src->getProperty ("dcBlock") : true;
    dst->setProperty ("dcBlock", dc);
    return out;
}
} // namespace

void MitosisAudioProcessor::loadSettings()
{
    auto settings = mitosisDefaultSettings();
    const auto file = mitosisSettingsFile();
    if (file.existsAsFile())
    {
        const auto parsed = juce::JSON::parse (file.loadFileAsString());
        if (parsed.isObject())
            settings = mitosisSanitizeSettings (parsed);
    }
    {
        const juce::ScopedLock sl (settingsLock);
        appSettings = settings;
    }
    engine.setDcBlock ((bool) settings.getProperty ("dcBlock", true));
}

void MitosisAudioProcessor::saveSettings()
{
    juce::var settings;
    {
        const juce::ScopedLock sl (settingsLock);
        settings = appSettings;
    }
    mitosisSettingsFile().replaceWithText (juce::JSON::toString (settings));
}

juce::var MitosisAudioProcessor::getSettings() const
{
    const juce::ScopedLock sl (settingsLock);
    return mitosisSanitizeSettings (appSettings);
}

juce::String MitosisAudioProcessor::getSettingsJson() const
{
    auto settings = getSettings();
    if (auto* obj = settings.getDynamicObject())
    {
        obj->setProperty ("version", juce::String (MITOSIS_VERSION));
        obj->setProperty ("company", juce::String (MITOSIS_COMPANY));
        obj->setProperty ("buildId", juce::String (MITOSIS_BUILD_ID));
    }
    return juce::JSON::toString (settings);
}

void MitosisAudioProcessor::setSettingsJson (const juce::String& json)
{
    const auto parsed = juce::JSON::parse (json);
    if (! parsed.isObject())
        return;
    const auto settings = mitosisSanitizeSettings (parsed);
    {
        const juce::ScopedLock sl (settingsLock);
        appSettings = settings;
    }
    engine.setDcBlock ((bool) settings.getProperty ("dcBlock", true));
    saveSettings();
}

juce::String MitosisAudioProcessor::getInstanceId() const
{
    if (instanceId.isEmpty())
    {
        instanceId = (wrapperType == wrapperType_Standalone)
            ? juce::String ("standalone")
            : juce::Uuid().toString();
    }
    return instanceId;
}

juce::String MitosisAudioProcessor::getUiState() const
{
    const juce::ScopedLock sl (stateLock);
    return uiState;
}

mitosis::MasterAutomation MitosisAudioProcessor::getAutomation() const
{
    mitosis::MasterAutomation a;
    if (gainParam) a.gain = gainParam->load();
    if (chorusMixParam) a.chorusMix = chorusMixParam->load();
    if (phaserMixParam) a.phaserMix = phaserMixParam->load();
    if (delayMixParam) a.delayMix = delayMixParam->load();
    if (reverbMixParam) a.reverbMix = reverbMixParam->load();
    if (satDriveParam) a.satDrive = satDriveParam->load();
    if (satMixParam) a.satMix = satMixParam->load();
    if (eqLowParam) a.eqLow = eqLowParam->load();
    if (eqMidParam) a.eqMid = eqMidParam->load();
    if (eqHighParam) a.eqHigh = eqHighParam->load();
    if (compThresholdParam) a.compThreshold = compThresholdParam->load();
    if (compRatioParam) a.compRatio = compRatioParam->load();
    if (compMakeupParam) a.compMakeup = compMakeupParam->load();
    if (widthAmountParam) a.widthAmount = widthAmountParam->load();
    if (patchCutoffParam) a.patchCutoff = patchCutoffParam->load();
    if (patchResParam) a.patchRes = patchResParam->load();
    if (patchDriveParam) a.patchDrive = patchDriveParam->load();
    if (patchOsc1LevelParam) a.patchOsc1Level = patchOsc1LevelParam->load();
    if (patchOsc2LevelParam) a.patchOsc2Level = patchOsc2LevelParam->load();
    if (patchSubLevelParam) a.patchSubLevel = patchSubLevelParam->load();
    if (patchNoiseLevelParam) a.patchNoiseLevel = patchNoiseLevelParam->load();
    if (patchWtPosParam) a.patchWtPos = patchWtPosParam->load();
    if (patchAttackParam) a.patchAttack = patchAttackParam->load();
    if (patchDecayParam) a.patchDecay = patchDecayParam->load();
    if (patchSustainParam) a.patchSustain = patchSustainParam->load();
    if (patchReleaseParam) a.patchRelease = patchReleaseParam->load();
    if (patchFilter2CutoffParam) a.patchFilter2Cutoff = patchFilter2CutoffParam->load();
    if (patchFilter2ResParam) a.patchFilter2Res = patchFilter2ResParam->load();
    if (patchFilter2DriveParam) a.patchFilter2Drive = patchFilter2DriveParam->load();
    if (patchFilter2KeytrackParam) a.patchFilter2Keytrack = patchFilter2KeytrackParam->load();
    if (instrumentSlotParam) a.instrumentSlot = (int) std::lround (instrumentSlotParam->load());
    return a;
}

void MitosisAudioProcessor::setParam (const juce::String& id, float value)
{
    auto* p = apvts.getParameter (id);
    if (p == nullptr) return;
    const auto range = apvts.getParameterRange (id);
    const float norm = range.convertTo0to1 (value);
    if (std::abs (p->getValue() - norm) > 1.0e-5f)
        p->setValueNotifyingHost (norm);
}

void MitosisAudioProcessor::applyMasterSpecToParameters (const mitosis::MasterSpec& spec)
{
    setParam ("masterGain", spec.gain);
    setParam ("chorusMix", spec.chorus.mix);
    setParam ("phaserMix", spec.phaser.mix);
    setParam ("delayMix", spec.delay.mix);
    setParam ("reverbMix", spec.reverb.mix);
    setParam ("satDrive", spec.sat.drive);
    setParam ("satMix", spec.sat.mix);
    setParam ("eqLow", spec.eq.low);
    setParam ("eqMid", spec.eq.mid);
    setParam ("eqHigh", spec.eq.high);
    setParam ("compThreshold", spec.comp.threshold);
    setParam ("compRatio", spec.comp.ratio);
    setParam ("compMakeup", spec.comp.makeupDb);
    setParam ("widthAmount", spec.width.amount);
    setParam ("patchCutoff", spec.patchCutoff);
    setParam ("patchRes", spec.patchRes);
    setParam ("patchDrive", spec.patchDrive);
    setParam ("patchOsc1Level", spec.patchOsc1Level);
    setParam ("patchOsc2Level", spec.patchOsc2Level);
    setParam ("patchSubLevel", spec.patchSubLevel);
    setParam ("patchNoiseLevel", spec.patchNoiseLevel);
    setParam ("patchWtPos", spec.patchWtPos);
    setParam ("patchAttack", spec.patchAttack);
    setParam ("patchDecay", spec.patchDecay);
    setParam ("patchSustain", spec.patchSustain);
    setParam ("patchRelease", spec.patchRelease);
    setParam ("patchFilter2Cutoff", spec.patchFilter2Cutoff);
    setParam ("patchFilter2Res", spec.patchFilter2Res);
    setParam ("patchFilter2Drive", spec.patchFilter2Drive);
    setParam ("patchFilter2Keytrack", spec.patchFilter2Keytrack);
    ++patchSyncVersion;
}

static double varNumber (const juce::var& obj, const char* key, double fallback)
{
    if (auto* o = obj.getDynamicObject())
        if (o->hasProperty (key))
            return (double) o->getProperty (key);
    return fallback;
}

void MitosisAudioProcessor::applyPatchSpecToParameters (const mitosis::VoiceSpec& spec)
{
    setParam ("patchCutoff", spec.filterA.cutoff);
    setParam ("patchRes", spec.filterA.res);
    setParam ("patchDrive", spec.filterA.drive);
    setParam ("patchOsc1Level", spec.osc1.level);
    setParam ("patchOsc2Level", spec.osc2.level);
    setParam ("patchSubLevel", spec.sub.level);
    setParam ("patchNoiseLevel", spec.noise.level);
    setParam ("patchWtPos", spec.osc1.wtPos);
    setParam ("patchAttack", spec.ampA.attack);
    setParam ("patchDecay", spec.ampA.decay);
    setParam ("patchSustain", spec.ampA.sustain);
    setParam ("patchRelease", spec.ampA.release);
    setParam ("patchFilter2Cutoff", spec.filterB.cutoff);
    setParam ("patchFilter2Res", spec.filterB.res);
    setParam ("patchFilter2Drive", spec.filterB.drive);
    setParam ("patchFilter2Keytrack", spec.filterB.keytrack);
    ++patchSyncVersion;
}

void MitosisAudioProcessor::setInstrumentSlot (int slot)
{
    setParam ("instrumentSlot", (float) std::max (0, std::min (11, slot)));
}

void MitosisAudioProcessor::applyUiStateToParameters (const juce::String& json)
{
    if (json.isEmpty()) return;
    const auto state = juce::JSON::parse (json);
    if (! state.isObject()) return;
    auto* obj = state.getDynamicObject();
    if (obj == nullptr) return;

    // The UI state carries the patch values; apply them first.
    const int idx = (int) varNumber (state, "activeEditorIndex", 0);
    if (auto* pop = obj->getProperty ("population").getArray())
        if (idx >= 0 && idx < pop->size())
        {
            const auto& g = pop->getReference (idx);
            setParam ("chorusMix", (float) varNumber (g, "chorusMix", 0.1));
            setParam ("phaserMix", (float) varNumber (g, "phaserMix", 0.0));
            setParam ("delayMix", (float) varNumber (g, "delayMix", 0.12));
            setParam ("reverbMix", (float) varNumber (g, "reverbMix", 0.18));
            setParam ("satDrive", (float) varNumber (g, "satDrive", 2.0));
            setParam ("satMix", (float) varNumber (g, "satMix", 0.12));
            setParam ("eqLow", (float) varNumber (g, "eqLowGain", 0.0));
            setParam ("eqMid", (float) varNumber (g, "eqMidGain", 0.0));
            setParam ("eqHigh", (float) varNumber (g, "eqHighGain", 0.0));
            setParam ("compThreshold", (float) varNumber (g, "compThreshold", -18.0));
            setParam ("compRatio", (float) varNumber (g, "compRatio", 2.5));
            setParam ("compMakeup", (float) varNumber (g, "compMakeup", 0.0));
            setParam ("widthAmount", (float) varNumber (g, "widthAmount", 1.0));
            setParam ("patchCutoff", (float) varNumber (g, "filterCutoff", 8000.0));
            setParam ("patchRes", (float) varNumber (g, "filterRes", 1.0));
            setParam ("patchDrive", (float) varNumber (g, "filterDrive", 0.0));
            setParam ("patchOsc1Level", (float) varNumber (g, "osc1Level", 0.8));
            setParam ("patchOsc2Level", (float) varNumber (g, "osc2Level", 0.0));
            setParam ("patchSubLevel", (float) varNumber (g, "subLevel", 0.0));
            setParam ("patchNoiseLevel", (float) varNumber (g, "noiseLevel", 0.0));
            setParam ("patchWtPos", (float) varNumber (g, "osc1WtPos", 0.5));
            setParam ("patchAttack", (float) varNumber (g, "ampAttack", 0.005));
            setParam ("patchDecay", (float) varNumber (g, "ampDecay", 0.4));
            setParam ("patchSustain", (float) varNumber (g, "ampSustain", 0.4));
            setParam ("patchRelease", (float) varNumber (g, "ampRelease", 0.3));
            setParam ("patchFilter2Cutoff", (float) varNumber (g, "filter2Cutoff", 2400.0));
            setParam ("patchFilter2Res", (float) varNumber (g, "filter2Res", 1.2));
            setParam ("patchFilter2Drive", (float) varNumber (g, "filter2Drive", 0.05));
            setParam ("patchFilter2Keytrack", (float) varNumber (g, "filter2Keytrack", 0.0));
        }
    setParam ("masterGain", (float) varNumber (state, "masterGainValue", 0.78));
    setParam ("instrumentSlot", (float) varNumber (state, "vaultSelectedSlot", 0));

    // Then the host-automation values win: they may have changed while the
    // editor was closed and the UI state was not refreshed.
    if (const auto hostParams = obj->getProperty ("hostParams"); hostParams.isObject())
    {
        setParam ("masterGain", (float) varNumber (hostParams, "masterGain", 0.78));
        setParam ("chorusMix", (float) varNumber (hostParams, "chorusMix", 0.1));
        setParam ("phaserMix", (float) varNumber (hostParams, "phaserMix", 0.0));
        setParam ("delayMix", (float) varNumber (hostParams, "delayMix", 0.12));
        setParam ("reverbMix", (float) varNumber (hostParams, "reverbMix", 0.18));
        setParam ("satDrive", (float) varNumber (hostParams, "satDrive", 2.0));
        setParam ("satMix", (float) varNumber (hostParams, "satMix", 0.12));
        setParam ("eqLow", (float) varNumber (hostParams, "eqLow", 0.0));
        setParam ("eqMid", (float) varNumber (hostParams, "eqMid", 0.0));
        setParam ("eqHigh", (float) varNumber (hostParams, "eqHigh", 0.0));
        setParam ("compThreshold", (float) varNumber (hostParams, "compThreshold", -18.0));
        setParam ("compRatio", (float) varNumber (hostParams, "compRatio", 2.5));
        setParam ("compMakeup", (float) varNumber (hostParams, "compMakeup", 0.0));
        setParam ("widthAmount", (float) varNumber (hostParams, "widthAmount", 1.0));
        setParam ("patchCutoff", (float) varNumber (hostParams, "patchCutoff", 8000.0));
        setParam ("patchRes", (float) varNumber (hostParams, "patchRes", 1.0));
        setParam ("patchDrive", (float) varNumber (hostParams, "patchDrive", 0.0));
        setParam ("patchOsc1Level", (float) varNumber (hostParams, "patchOsc1Level", 0.8));
        setParam ("patchOsc2Level", (float) varNumber (hostParams, "patchOsc2Level", 0.0));
        setParam ("patchSubLevel", (float) varNumber (hostParams, "patchSubLevel", 0.0));
        setParam ("patchNoiseLevel", (float) varNumber (hostParams, "patchNoiseLevel", 0.0));
        setParam ("patchWtPos", (float) varNumber (hostParams, "patchWtPos", 0.5));
        setParam ("patchAttack", (float) varNumber (hostParams, "patchAttack", 0.005));
        setParam ("patchDecay", (float) varNumber (hostParams, "patchDecay", 0.4));
        setParam ("patchSustain", (float) varNumber (hostParams, "patchSustain", 0.7));
        setParam ("patchRelease", (float) varNumber (hostParams, "patchRelease", 0.35));
        setParam ("patchFilter2Cutoff", (float) varNumber (hostParams, "patchFilter2Cutoff", 2400.0));
        setParam ("patchFilter2Res", (float) varNumber (hostParams, "patchFilter2Res", 1.2));
        setParam ("patchFilter2Drive", (float) varNumber (hostParams, "patchFilter2Drive", 0.05));
        setParam ("patchFilter2Keytrack", (float) varNumber (hostParams, "patchFilter2Keytrack", 0.0));
        setParam ("instrumentSlot", (float) varNumber (hostParams, "instrumentSlot", 0.0));
    }
}

void MitosisAudioProcessor::setPerformanceFromJson (const juce::String& json)
{
    const auto v = juce::JSON::parse (json);
    auto state = std::make_shared<mitosis::PerformanceState> (mitosis::parsePerformanceState (v));
    {
        const juce::SpinLock::ScopedLockType lock (performanceLock);
        performanceState = state;
        performanceJson = json;
    }

    // Garde l'APVTS aligné sur le patch réellement joué par le host : sans ça,
    // applyPatchAutomation pouvait réappliquer d'anciennes valeurs (noise = 0).
    const mitosis::VoiceSpec* patchSpec = nullptr;
    if (state->mode == 0 && state->breeder.spec)
        patchSpec = state->breeder.spec.get();
    else if (state->mode == 1 && state->activeSlot >= 0 && state->activeSlot < 12
             && state->vault[(size_t) state->activeSlot].spec)
        patchSpec = state->vault[(size_t) state->activeSlot].spec.get();
    if (patchSpec != nullptr)
        applyPatchSpecToParameters (*patchSpec);
}

std::shared_ptr<const mitosis::PerformanceState> MitosisAudioProcessor::getPerformanceState() const
{
    const juce::SpinLock::ScopedLockType lock (performanceLock);
    return performanceState;
}

juce::String MitosisAudioProcessor::getUiStateForEditor() const
{
    juce::String text;
    {
        const juce::ScopedLock sl (stateLock);
        text = uiState.isNotEmpty() ? uiState : juce::String ("{}");
    }

    auto state = juce::JSON::parse (text);
    if (! state.isObject())
        state = juce::var (new juce::DynamicObject());

    auto* hostParams = new juce::DynamicObject();
    const auto a = getAutomation();
    hostParams->setProperty ("masterGain", a.gain);
    hostParams->setProperty ("chorusMix", a.chorusMix);
    hostParams->setProperty ("phaserMix", a.phaserMix);
    hostParams->setProperty ("delayMix", a.delayMix);
    hostParams->setProperty ("reverbMix", a.reverbMix);
    hostParams->setProperty ("satDrive", a.satDrive);
    hostParams->setProperty ("satMix", a.satMix);
    hostParams->setProperty ("eqLow", a.eqLow);
    hostParams->setProperty ("eqMid", a.eqMid);
    hostParams->setProperty ("eqHigh", a.eqHigh);
    hostParams->setProperty ("compThreshold", a.compThreshold);
    hostParams->setProperty ("compRatio", a.compRatio);
    hostParams->setProperty ("compMakeup", a.compMakeup);
    hostParams->setProperty ("widthAmount", a.widthAmount);
    hostParams->setProperty ("patchCutoff", a.patchCutoff);
    hostParams->setProperty ("patchRes", a.patchRes);
    hostParams->setProperty ("patchDrive", a.patchDrive);
    hostParams->setProperty ("patchOsc1Level", a.patchOsc1Level);
    hostParams->setProperty ("patchOsc2Level", a.patchOsc2Level);
    hostParams->setProperty ("patchSubLevel", a.patchSubLevel);
    hostParams->setProperty ("patchNoiseLevel", a.patchNoiseLevel);
    hostParams->setProperty ("patchWtPos", a.patchWtPos);
    hostParams->setProperty ("patchAttack", a.patchAttack);
    hostParams->setProperty ("patchDecay", a.patchDecay);
    hostParams->setProperty ("patchSustain", a.patchSustain);
    hostParams->setProperty ("patchRelease", a.patchRelease);
    hostParams->setProperty ("patchFilter2Cutoff", a.patchFilter2Cutoff);
    hostParams->setProperty ("patchFilter2Res", a.patchFilter2Res);
    hostParams->setProperty ("patchFilter2Drive", a.patchFilter2Drive);
    hostParams->setProperty ("patchFilter2Keytrack", a.patchFilter2Keytrack);
    hostParams->setProperty ("instrumentSlot", a.instrumentSlot);
    state.getDynamicObject()->setProperty ("hostParams", juce::var (hostParams));

    juce::String perfJson;
    {
        const juce::SpinLock::ScopedLockType lock (performanceLock);
        perfJson = performanceJson;
    }
    if (perfJson.isNotEmpty())
    {
        const auto perfVar = juce::JSON::parse (perfJson);
        if (! perfVar.isVoid())
            state.getDynamicObject()->setProperty ("performance", perfVar);
    }

    return juce::JSON::toString (state);
}

void MitosisAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    const auto out = getUiStateForEditor();
    destData.reset();
    destData.append (out.toRawUTF8(), out.getNumBytesAsUTF8());
}

void MitosisAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (data == nullptr || sizeInBytes <= 0) return;
    const auto text = juce::String::fromUTF8 ((const char*) data, sizeInBytes).trim();
    if (text.isEmpty()) return;
    {
        const juce::ScopedLock sl (stateLock);
        uiState = text;
    }
    applyUiStateToParameters (text);
    if (const auto state = juce::JSON::parse (text); state.isObject())
        if (auto* obj = state.getDynamicObject())
            if (const auto perf = obj->getProperty ("performance"); ! perf.isVoid())
                setPerformanceFromJson (juce::JSON::toString (perf));
    ++stateVersion;
}

juce::AudioProcessorEditor* MitosisAudioProcessor::createEditor()
{
    return new MitosisAudioProcessorEditor (*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MitosisAudioProcessor();
}
