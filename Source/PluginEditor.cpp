#include <juce_audio_formats/juce_audio_formats.h>
#include "PluginEditor.h"
#include "BinaryData.h"
#include "dsp/Spec.h"

#include <cstring>
#include <memory>
#include <cmath>
#include <algorithm>

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#endif

namespace
{
#if JUCE_WINDOWS
// In a VST3 the host executable is the current process, so the executable path
// does not identify the plugin. Resolve the directory of the module that
// contains this function instead; for the standalone it is the exe itself.
juce::File getCurrentModuleDirectory()
{
    HMODULE module = nullptr;
    if (GetModuleHandleExW (GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS
                            | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR> ((const void*) &getCurrentModuleDirectory),
                            &module))
    {
        wchar_t path[MAX_PATH] {};
        if (GetModuleFileNameW (module, path, (DWORD) std::size (path)) > 0)
            return juce::File (juce::String (path)).getParentDirectory();
    }

    return juce::File::getSpecialLocation (juce::File::currentExecutableFile)
               .getParentDirectory();
}
#endif

juce::String mimeFor (const juce::String& path)
{
    if (path.endsWithIgnoreCase (".html")) return "text/html; charset=utf-8";
    if (path.endsWithIgnoreCase (".css")) return "text/css; charset=utf-8";
    if (path.endsWithIgnoreCase (".js")) return "application/javascript; charset=utf-8";
    if (path.endsWithIgnoreCase (".json")) return "application/json; charset=utf-8";
    if (path.endsWithIgnoreCase (".woff2")) return "font/woff2";
    if (path.endsWithIgnoreCase (".woff")) return "font/woff";
    if (path.endsWithIgnoreCase (".svg")) return "image/svg+xml";
    if (path.endsWithIgnoreCase (".png")) return "image/png";
    if (path.endsWithIgnoreCase (".jpg") || path.endsWithIgnoreCase (".jpeg")) return "image/jpeg";
    if (path.endsWithIgnoreCase (".bin")) return "application/octet-stream";
    return "application/octet-stream";
}

int getInt (const juce::var& v, const char* key, int fallback = 0)
{
    if (auto* o = v.getDynamicObject())
        if (o->hasProperty (key))
            return (int) o->getProperty (key);
    return fallback;
}

float getFloat (const juce::var& v, const char* key, float fallback = 0.0f)
{
    if (auto* o = v.getDynamicObject())
        if (o->hasProperty (key))
            return (float) (double) o->getProperty (key);
    return fallback;
}

juce::String getString (const juce::var& v, const char* key, const juce::String& fallback = {})
{
    if (auto* o = v.getDynamicObject())
        if (o->hasProperty (key))
            return o->getProperty (key).toString();
    return fallback;
}
} // namespace

MitosisAudioProcessorEditor::MitosisAudioProcessorEditor (MitosisAudioProcessor& p)
    : AudioProcessorEditor (&p), processor (p)
{
    processor.setUiActive (true);
    const auto initialSettings = processor.getSettings();
    const double initialScale = juce::jlimit (0.8, 1.0,
        (double) initialSettings.getProperty ("uiScale", 1.0));
    setSize (juce::roundToInt (1240.0 * initialScale),
             juce::roundToInt (953.0 * initialScale));
    // No free resize at all. The UI scale presets change the editor size
    // programmatically; the host may accept or ignore the request.
    setResizable (false, false);

    devDir = juce::File (MITOSIS_UI_DIR);
    if (! devDir.isDirectory())
        devDir = juce::File();
    openEmbeddedZip();

    auto options = juce::WebBrowserComponent::Options {}
        .withKeepPageLoadedWhenBrowserIsHidden()
        .withNativeIntegrationEnabled()
        .withEventListener ("mitosis", [this] (const juce::var& payload) { handleBridgeEvent (payload); })
        .withResourceProvider ([this] (const juce::String& path) { return provideResource (path); });

   #if JUCE_WINDOWS
    // WebView2 (Edge) is the Windows backend. The loader DLL ships next to the
    // plugin/standalone; WebView2 itself is part of Windows 10/11.
    auto winWebView2 = juce::WebBrowserComponent::Options::WinWebView2 {}
        .withUserDataFolder (juce::File::getSpecialLocation (juce::File::tempDirectory)
                                 .getChildFile ("MITOSIS-WebView2"));

    const auto loader = getCurrentModuleDirectory().getChildFile ("WebView2Loader.dll");
    if (loader.existsAsFile())
        winWebView2 = winWebView2.withDLLLocation (loader);

    options = options
        .withBackend (juce::WebBrowserComponent::Options::Backend::webview2)
        .withWinWebView2Options (winWebView2);
   #endif

    if (! juce::WebBrowserComponent::areOptionsSupported (options)
        || (zip == nullptr && ! devDir.isDirectory()))
    {
        fallback.setText (
           #if JUCE_WINDOWS
            "MITOSIS needs the Microsoft Edge WebView2 Runtime to display its interface.\n"
            "It is included with Windows 10/11; otherwise install it from Microsoft.\n"
            "The audio engine is still active.",
           #else
            "MITOSIS needs the WebKitGTK 4.0 runtime (libwebkit2gtk-4.0) "
            "to display its interface.\nThe audio engine is still active.",
           #endif
                          juce::dontSendNotification);
        fallback.setJustificationType (juce::Justification::centred);
        fallback.setColour (juce::Label::textColourId, juce::Colours::white);
        addAndMakeVisible (fallback);
        startTimerHz (30);
        return;
    }

    browser = std::make_unique<juce::WebBrowserComponent> (options);
    addAndMakeVisible (*browser);
    browser->goToURL (juce::WebBrowserComponent::getResourceProviderRoot()
                      + "?v=" + juce::String (juce::Time::getMillisecondCounter())
                      + "&instance=" + processor.getInstanceId());
    layoutInitialized = true;
    applyLayout();

    startTimerHz (120);
}

MitosisAudioProcessorEditor::~MitosisAudioProcessorEditor()
{
    stopTimer();
    processor.setUiActive (false);
    // The WebView owns the JS state; do not leave voices hanging when the
    // editor is closed.
    processor.getEngine().panic();
}

void MitosisAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colour (0xff0f1115));
}

void MitosisAudioProcessorEditor::resized()
{
    if (browser == nullptr)
    {
        fallback.setBounds (getLocalBounds().reduced (40));
        return;
    }
    applyLayout();
    layoutInitialized = true;
}

void MitosisAudioProcessorEditor::applyLayout()
{
    if (browser == nullptr)
        return;

    constexpr double baseW = 1240.0;
    constexpr double baseH = 953.0;
    // Never zoom above 100%: if a host lets the window grow, keep the UI at
    // its native size and centre it.
    const double scale = std::min (1.0, std::min (getWidth() / baseW, getHeight() / baseH));
    const int cw = juce::roundToInt (baseW * scale);
    const int ch = juce::roundToInt (baseH * scale);
    browser->setBounds ((getWidth() - cw) / 2, (getHeight() - ch) / 2, cw, ch);

    const juce::String js = "window.__mitosisSetZoom && window.__mitosisSetZoom("
        + juce::String (scale, 6) + ");";
    browser->evaluateJavascript (js, nullptr);
}

bool MitosisAudioProcessorEditor::openEmbeddedZip()
{
    for (int i = 0; i < BinaryData::namedResourceListSize; ++i)
    {
        const juce::String name = BinaryData::namedResourceList[i];
        if (! name.containsIgnoreCase ("zip"))
            continue;
        int size = 0;
        const char* data = BinaryData::getNamedResource (BinaryData::namedResourceList[i], size);
        if (data != nullptr && size > 0)
        {
            zipStream = std::make_unique<juce::MemoryInputStream> (data, (size_t) size, false);
            zip = std::make_unique<juce::ZipFile> (zipStream.get(), false);
            return zip->getNumEntries() > 0;
        }
        break;
    }
    return false;
}

std::optional<juce::WebBrowserComponent::Resource>
MitosisAudioProcessorEditor::provideResource (const juce::String& requestedPath)
{
    juce::String path = requestedPath.upToFirstOccurrenceOf ("?", false, false);
    if (path.startsWithChar ('/'))
        path = path.substring (1);
    if (path.isEmpty())
        path = "index.html";
    if (path.contains (".."))
        return std::nullopt;

    auto makeResource = [&] (const void* data, size_t size) -> juce::WebBrowserComponent::Resource
    {
        std::vector<std::byte> bytes (size);
        if (size > 0)
            std::memcpy (bytes.data(), data, size);
        return { std::move (bytes), mimeFor (path) };
    };

    if (devDir.isDirectory())
    {
        const auto file = devDir.getChildFile (path);
        if (file.existsAsFile())
        {
            juce::MemoryBlock block;
            if (file.loadFileAsData (block))
                return makeResource (block.getData(), block.getSize());
        }
    }

    if (zip != nullptr)
    {
        if (const auto* entry = zip->getEntry (path))
        {
        std::unique_ptr<juce::InputStream> in (zip->createStreamForEntry (*entry));
        if (in != nullptr)
        {
            juce::MemoryBlock block;
            block.setSize ((size_t) in->getTotalLength());
            in->read (block.getData(), (int) block.getSize());
            return makeResource (block.getData(), block.getSize());
        }
        }
    }

    return std::nullopt;
}

void MitosisAudioProcessorEditor::timerCallback()
{
    ++tick;
    sendMidiBatch();
    if (uiReady && (tick % 4) == 0)
        sendTelemetry();
    if (uiReady && (tick % 60) == 0 && browser != nullptr)
    {
        const juce::String js = "window.__mitosisPerf={load:"
            + juce::String (processor.getBlockLoad(), 4)
            + ",xruns:" + juce::String (processor.getOverBudgetBlocks()) + "};";
        browser->evaluateJavascript (js, nullptr);
    }
    if (uiReady && processor.getStateVersion() != lastStateVersion)
    {
        lastStateVersion = processor.getStateVersion();
        sendState();
    }

    if (uiReady)
    {
        const auto a = processor.getAutomation();
        const std::array<float, 31> current {
            a.gain, a.chorusMix, a.phaserMix, a.delayMix, a.reverbMix,
            a.satDrive, a.satMix, a.eqLow, a.eqMid, a.eqHigh,
            a.compThreshold, a.compRatio, a.compMakeup, a.widthAmount,
            a.patchCutoff, a.patchRes, a.patchDrive, a.patchOsc1Level,
            a.patchOsc2Level, a.patchSubLevel, a.patchNoiseLevel, a.patchWtPos,
            a.patchAttack, a.patchDecay, a.patchSustain, a.patchRelease,
            a.patchFilter2Cutoff, a.patchFilter2Res, a.patchFilter2Drive,
            a.patchFilter2Keytrack, (float) a.instrumentSlot
        };
        if (! paramsInitialized)
        {
            lastParams = current;
            paramsInitialized = true;
        }
        else
        {
            bool changed = false;
            for (size_t i = 0; i < current.size(); ++i)
                if (std::abs (current[i] - lastParams[i]) > 1.0e-4f)
                    changed = true;

            const int syncVersion = processor.getPatchSyncVersion();
            const bool fromPatchSync = syncVersion != lastPatchSyncVersion;
            lastPatchSyncVersion = syncVersion;

            if (changed)
            {
                lastParams = current;
                // Les valeurs viennent d'être imposées par un patch (note-on,
                // changement de patch) : ne pas les renvoyer à l'UI, sinon elles
                // écrasent le patch fraîchement sélectionné. Seule une vraie
                // automation de l'hôte doit être répercutée.
                if (! fromPatchSync)
                    sendParams();
            }
        }
    }
}

void MitosisAudioProcessorEditor::syncLastParams()
{
    const auto a = processor.getAutomation();
    lastParams = { a.gain, a.chorusMix, a.phaserMix, a.delayMix, a.reverbMix,
                   a.satDrive, a.satMix, a.eqLow, a.eqMid, a.eqHigh,
                   a.compThreshold, a.compRatio, a.compMakeup, a.widthAmount,
                   a.patchCutoff, a.patchRes, a.patchDrive, a.patchOsc1Level,
                   a.patchOsc2Level, a.patchSubLevel, a.patchNoiseLevel, a.patchWtPos,
                   a.patchAttack, a.patchDecay, a.patchSustain, a.patchRelease,
                   a.patchFilter2Cutoff, a.patchFilter2Res, a.patchFilter2Drive,
                   a.patchFilter2Keytrack, (float) a.instrumentSlot };
    paramsInitialized = true;
}

void MitosisAudioProcessorEditor::sendParams()
{
    const auto a = processor.getAutomation();
    auto* values = new juce::DynamicObject();
    values->setProperty ("masterGain", a.gain);
    values->setProperty ("chorusMix", a.chorusMix);
    values->setProperty ("phaserMix", a.phaserMix);
    values->setProperty ("delayMix", a.delayMix);
    values->setProperty ("reverbMix", a.reverbMix);
    values->setProperty ("satDrive", a.satDrive);
    values->setProperty ("satMix", a.satMix);
    values->setProperty ("eqLow", a.eqLow);
    values->setProperty ("eqMid", a.eqMid);
    values->setProperty ("eqHigh", a.eqHigh);
    values->setProperty ("compThreshold", a.compThreshold);
    values->setProperty ("compRatio", a.compRatio);
    values->setProperty ("compMakeup", a.compMakeup);
    values->setProperty ("widthAmount", a.widthAmount);
    values->setProperty ("patchCutoff", a.patchCutoff);
    values->setProperty ("patchRes", a.patchRes);
    values->setProperty ("patchDrive", a.patchDrive);
    values->setProperty ("patchOsc1Level", a.patchOsc1Level);
    values->setProperty ("patchOsc2Level", a.patchOsc2Level);
    values->setProperty ("patchSubLevel", a.patchSubLevel);
    values->setProperty ("patchNoiseLevel", a.patchNoiseLevel);
    values->setProperty ("patchWtPos", a.patchWtPos);
    values->setProperty ("patchAttack", a.patchAttack);
    values->setProperty ("patchDecay", a.patchDecay);
    values->setProperty ("patchSustain", a.patchSustain);
    values->setProperty ("patchRelease", a.patchRelease);
    values->setProperty ("patchFilter2Cutoff", a.patchFilter2Cutoff);
    values->setProperty ("patchFilter2Res", a.patchFilter2Res);
    values->setProperty ("patchFilter2Drive", a.patchFilter2Drive);
    values->setProperty ("patchFilter2Keytrack", a.patchFilter2Keytrack);
    values->setProperty ("instrumentSlot", a.instrumentSlot);

    auto* obj = new juce::DynamicObject();
    obj->setProperty ("type", "params");
    obj->setProperty ("values", juce::var (values));
    sendEvent (juce::var (obj));
}

void MitosisAudioProcessorEditor::sendEvent (const juce::var& payload)
{
    if (browser == nullptr)
        return;
    const auto json = juce::JSON::toString (payload);
    browser->evaluateJavascript ("window.__mitosisReceive(" + json + ");", nullptr);
}

void MitosisAudioProcessorEditor::sendMidiBatch()
{
    auto midi = processor.takeMidiForUi();
    if (midi.getNumEvents() == 0)
        return;

    juce::Array<juce::var> events;
    for (const auto metadata : midi)
    {
        const auto msg = metadata.getMessage();
        juce::Array<juce::var> bytes;
        const auto size = msg.getRawDataSize();
        const auto* raw = msg.getRawData();
        for (int i = 0; i < size; ++i)
            bytes.add ((int) raw[i]);
        events.add (juce::var (bytes));
    }

    auto* obj = new juce::DynamicObject();
    obj->setProperty ("type", "midiBatch");
    obj->setProperty ("events", juce::var (events));
    sendEvent (juce::var (obj));
}

void MitosisAudioProcessorEditor::sendTelemetry()
{
    const auto snap = processor.getEngine().getSnapshot();

    auto* obj = new juce::DynamicObject();
    obj->setProperty ("type", "telemetry");

    juce::Array<juce::var> scope;
    scope.ensureStorageAllocated (256);
    for (int i = 0; i < 256; ++i)
        scope.add ((double) snap.scope[(size_t) (i * 2)]);
    obj->setProperty ("scope", juce::var (scope));
    obj->setProperty ("peakL", (double) snap.peakL);
    obj->setProperty ("peakR", (double) snap.peakR);
    obj->setProperty ("voicesActive", processor.getEngine().getActiveVoiceCount());
    obj->setProperty ("lfo1", (double) snap.lfo1);
    obj->setProperty ("lfo2", (double) snap.lfo2);
    obj->setProperty ("lfo1Phase", (double) snap.lfo1Phase);
    obj->setProperty ("lfo2Phase", (double) snap.lfo2Phase);

    juce::Array<juce::var> rand1, rand2;
    for (int i = 0; i < snap.rand1Count; ++i) rand1.add ((double) snap.rand1[(size_t) i]);
    for (int i = 0; i < snap.rand2Count; ++i) rand2.add ((double) snap.rand2[(size_t) i]);
    obj->setProperty ("rand1", juce::var (rand1));
    obj->setProperty ("rand2", juce::var (rand2));

    juce::Array<juce::var> voices;
    for (int i = 0; i < snap.voiceCount; ++i)
    {
        const auto& v = snap.voices[(size_t) i];
        auto* vo = new juce::DynamicObject();
        vo->setProperty ("id", v.id);
        vo->setProperty ("midi", v.midi);
        vo->setProperty ("envA", (double) v.envA);
        vo->setProperty ("envB", (double) v.envB);
        vo->setProperty ("env2", (double) v.env2);
        vo->setProperty ("env3", (double) v.env3);
        vo->setProperty ("gain", (double) v.gain);
        vo->setProperty ("released", v.released);
        if (v.noiseCount > 0)
        {
            juce::Array<juce::var> noise;
            noise.ensureStorageAllocated (v.noiseCount);
            for (int k = 0; k < v.noiseCount; ++k)
                noise.add ((double) v.noise[(size_t) k]);
            vo->setProperty ("noise", juce::var (noise));
        }
        voices.add (juce::var (vo));
    }
    obj->setProperty ("voices", juce::var (voices));

    sendEvent (juce::var (obj));
}

void MitosisAudioProcessorEditor::sendState()
{
    auto* obj = new juce::DynamicObject();
    obj->setProperty ("type", "state");
    obj->setProperty ("json", processor.getUiStateForEditor());
    sendEvent (juce::var (obj));
}

void MitosisAudioProcessorEditor::sendSettings()
{
    auto* obj = new juce::DynamicObject();
    obj->setProperty ("type", "settings");
    obj->setProperty ("json", processor.getSettingsJson());
    sendEvent (juce::var (obj));
}

void MitosisAudioProcessorEditor::sendMidiStatus()
{
    auto* obj = new juce::DynamicObject();
    obj->setProperty ("type", "midiStatus");
    obj->setProperty ("enabled", true);
    obj->setProperty ("text", "HOST");
    sendEvent (juce::var (obj));
}

void MitosisAudioProcessorEditor::handleBridgeEvent (const juce::var& payload)
{
    auto* obj = payload.getDynamicObject();
    if (obj == nullptr)
        return;
    const auto op = obj->getProperty ("op").toString();
    auto& engine = processor.getEngine();

    if (op == "uiReady")
    {
        uiReady = true;
        paramsInitialized = false;
        lastStateVersion = processor.getStateVersion();
        if (processor.getUiState().isNotEmpty())
            sendState();
        sendSettings();
        sendMidiStatus();
        return;
    }

    if (op == "noteOn")
    {
        auto spec = mitosis::SpecParser::voice (payload);
        // Live edits of the active patch (osc levels, cutoff, etc.) must update
        // the host parameters, otherwise SynthEngine::applyPatchAutomation
        // overwrites them with the previous host value on the next block.
        if ((bool) obj->getProperty ("updateHostPatch"))
            processor.applyPatchSpecToParameters (spec);
        engine.noteOn (spec, juce::String (spec.key), getInt (payload, "id", 0));
        return;
    }
    if (op == "noteOff")
    {
        engine.noteOff (getInt (payload, "id", 0), obj->getProperty ("immediate"));
        return;
    }
    if (op == "retune")
    {
        engine.retune (getInt (payload, "id", 0), getInt (payload, "midi", 60), getFloat (payload, "glide", 0.0f));
        return;
    }
    if (op == "glide")
    {
        engine.glideFrom (getInt (payload, "id", 0), getInt (payload, "fromMidi", 60), getFloat (payload, "glide", 0.0f));
        return;
    }
    if (op == "panic")
    {
        engine.panic();
        return;
    }
    if (op == "masterFade")
    {
        engine.setMasterFade (getFloat (payload, "target", 1.0f),
                              getFloat (payload, "seconds", 0.008f));
        return;
    }
    if (op == "master")
    {
        const auto master = mitosis::SpecParser::master (payload);
        engine.setMasterSpec (master);
        const bool updateHostParams = obj->hasProperty ("updateHostParams")
            ? (bool) obj->getProperty ("updateHostParams") : true;
        if (updateHostParams)
        {
            processor.applyMasterSpecToParameters (master);
            syncLastParams();
        }
        return;
    }
    if (op == "settings")
    {
        processor.setSettingsJson (getString (payload, "json"));
        const auto settings = processor.getSettings();
        const double scale = juce::jlimit (0.8, 1.0,
            (double) settings.getProperty ("uiScale", 1.0));
        setSize (juce::roundToInt (1240.0 * scale),
                 juce::roundToInt (953.0 * scale));
        sendSettings();
        return;
    }
    if (op == "pitchBend")
    {
        engine.setPitchBend (getFloat (payload, "norm", 0.0f), getFloat (payload, "range", 2.0f),
                             getString (payload, "curve", "lin") == "exp");
        return;
    }
    if (op == "wtPos")
    {
        engine.setLiveWtPos (getInt (payload, "role", 0), getFloat (payload, "value", 0.5f));
        return;
    }
    if (op == "patchTemplate")
    {
        auto spec = mitosis::SpecParser::voice (payload);
        processor.applyPatchSpecToParameters (spec);
        engine.setTemplate (spec);
        return;
    }
    if (op == "instrumentSlot")
    {
        processor.setInstrumentSlot (getInt (payload, "slot", 0));
        syncLastParams();
        return;
    }
    if (op == "state")
    {
        processor.setUiState (getString (payload, "json"));
        return;
    }
    if (op == "performance")
    {
        processor.setPerformanceFromJson (juce::JSON::toString (obj->getProperty ("state")));
        return;
    }
    if (op == "decodeAudio")
    {
        const int requestId = getInt (payload, "requestId", 0);
        juce::MemoryOutputStream decoded;
        if (! juce::Base64::convertFromBase64 (decoded, getString (payload, "data"))
            || decoded.getDataSize() == 0)
        {
            auto* err = new juce::DynamicObject();
            err->setProperty ("type", "decodedAudioError");
            err->setProperty ("requestId", requestId);
            err->setProperty ("message", "Empty or invalid audio data");
            sendEvent (juce::var (err));
            return;
        }

        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        auto stream = std::make_unique<juce::MemoryInputStream> (decoded.getData(), decoded.getDataSize(), false);
        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (std::move (stream)));
        if (reader == nullptr || reader->numChannels == 0 || reader->lengthInSamples <= 0)
        {
            auto* err = new juce::DynamicObject();
            err->setProperty ("type", "decodedAudioError");
            err->setProperty ("requestId", requestId);
            err->setProperty ("message", "Unsupported audio format");
            sendEvent (juce::var (err));
            return;
        }

        const int sampleRate = (int) std::round (reader->sampleRate);
        const int64_t total = reader->lengthInSamples;
        const int maxSamples = (int) std::max<int64_t> (1, std::min<int64_t> (total, (int64_t) sampleRate * 60));
        juce::AudioBuffer<float> buffer ((int) reader->numChannels, maxSamples);
        reader->read (&buffer, 0, maxSamples, 0, true, true);

        std::vector<int16_t> pcm ((size_t) maxSamples);
        for (int i = 0; i < maxSamples; ++i)
        {
            float sum = 0.0f;
            for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
                sum += buffer.getSample (ch, i);
            sum /= (float) std::max (1, buffer.getNumChannels());
            sum = std::max (-1.0f, std::min (1.0f, sum));
            pcm[(size_t) i] = (int16_t) std::round (sum * 32767.0f);
        }

        auto* obj = new juce::DynamicObject();
        obj->setProperty ("type", "decodedAudio");
        obj->setProperty ("requestId", requestId);
        obj->setProperty ("sampleRate", sampleRate);
        obj->setProperty ("length", maxSamples);
        obj->setProperty ("data", juce::Base64::toBase64 (pcm.data(), pcm.size() * sizeof (int16_t)));
        sendEvent (juce::var (obj));
        return;
    }

    if (op == "wavetable")
    {
        const auto name = getString (payload, "name");
        const int frameSize = getInt (payload, "frameSize", 0);
        const int frameCount = getInt (payload, "frameCount", 0);
        juce::MemoryOutputStream decoded;
        if (juce::Base64::convertFromBase64 (decoded, getString (payload, "data"))
            && frameSize > 1 && frameCount > 0)
        {
            const size_t samples = (size_t) frameSize * (size_t) frameCount;
            if (decoded.getDataSize() >= samples * 2)
            {
                const auto* raw = (const int16_t*) decoded.getData();
                std::vector<float> data (samples);
                for (size_t i = 0; i < samples; ++i)
                    data[i] = (float) raw[i] / 32768.0f;
                engine.addWavetable (name.toStdString(), frameSize, frameCount, data);
            }
        }
        return;
    }
    if (op == "midiEnable" || op == "midiDisable")
    {
        sendMidiStatus();
        return;
    }
    if (op == "log")
    {
        juce::Logger::writeToLog ("[MITOSIS UI] " + getString (payload, "message"));
        return;
    }
}
