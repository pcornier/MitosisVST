#pragma once

#include <juce_gui_extra/juce_gui_extra.h>
#include "PluginProcessor.h"

class MitosisAudioProcessorEditor : public juce::AudioProcessorEditor,
                                    private juce::Timer
{
public:
    explicit MitosisAudioProcessorEditor (MitosisAudioProcessor&);
    ~MitosisAudioProcessorEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;
    void handleBridgeEvent (const juce::var& payload);
    void sendEvent (const juce::var& payload);
    void sendTelemetry();
    void sendMidiBatch();
    void sendState();
    void sendSettings();
    void applyLayout();
    void sendMidiStatus();
    void sendParams();
    void syncLastParams();
    std::optional<juce::WebBrowserComponent::Resource> provideResource (const juce::String& path);
    bool openEmbeddedZip();

    MitosisAudioProcessor& processor;
    std::unique_ptr<juce::WebBrowserComponent> browser;
    juce::Label fallback;
    std::unique_ptr<juce::MemoryInputStream> zipStream;
    std::unique_ptr<juce::ZipFile> zip;
    juce::File devDir;

    bool uiReady = false;
    bool layoutInitialized = false;
    int lastStateVersion = -1;
    int lastPatchSyncVersion = 0;
    int tick = 0;
    std::array<float, 31> lastParams {};
    bool paramsInitialized = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MitosisAudioProcessorEditor)
};
