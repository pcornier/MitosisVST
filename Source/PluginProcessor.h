#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "dsp/SynthEngine.h"

class MitosisAudioProcessor : public juce::AudioProcessor
{
public:
    MitosisAudioProcessor();
    ~MitosisAudioProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "MITOSIS"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 8.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    mitosis::SynthEngine& getEngine() noexcept { return engine; }
    juce::AudioProcessorValueTreeState& getAPVTS() noexcept { return apvts; }

    mitosis::MasterAutomation getAutomation() const;
    void applyMasterSpecToParameters (const mitosis::MasterSpec& spec);
    void applyUiStateToParameters (const juce::String& json);
    void applyPatchSpecToParameters (const mitosis::VoiceSpec& spec);
    void setInstrumentSlot (int slot);
    void setPerformanceFromJson (const juce::String& json);
    std::shared_ptr<const mitosis::PerformanceState> getPerformanceState() const;

    void setUiState (const juce::String& json);
    juce::String getUiState() const;
    juce::String getUiStateForEditor() const;
    // Global user preferences (not saved in the DAW project state).
    juce::String getSettingsJson() const;
    void setSettingsJson (const juce::String& json);
    juce::var getSettings() const;
    // Unique per plugin instance: used to namespace the WebView localStorage.
    // The standalone keeps a stable id so its vault survives relaunches.
    juce::String getInstanceId() const;
    int getStateVersion() const noexcept { return stateVersion.load(); }
    // Incrémenté quand les paramètres patch/master sont synchronisés depuis un
    // patch (et non par l'automation de l'hôte). L'éditeur s'en sert pour ne
    // pas renvoyer ces valeurs vers l'UI : sinon un ancien patch écrasait
    // l'attaque du patch qu'on venait de charger.
    int getPatchSyncVersion() const noexcept { return patchSyncVersion.load(); }
    // Audio callback load (processing time / buffer duration) and the number of
    // callbacks that missed their deadline. Used by the editor diagnostics.
    double getBlockLoad() const noexcept { return blockLoad.load (std::memory_order_relaxed); }
    int getOverBudgetBlocks() const noexcept { return overBudgetBlocks.load (std::memory_order_relaxed); }

    void setUiActive (bool active) noexcept { uiActive.store (active); engine.setUiActive (active); }
    bool isUiActive() const noexcept { return uiActive.load(); }

    void enqueueMidiForUi (const juce::MidiBuffer& midi);
    juce::MidiBuffer takeMidiForUi();

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();
    void setParam (const juce::String& id, float value);

    mitosis::SynthEngine engine;
    juce::AudioProcessorValueTreeState apvts;

    std::atomic<float>* gainParam = nullptr;
    std::atomic<float>* chorusMixParam = nullptr;
    std::atomic<float>* phaserMixParam = nullptr;
    std::atomic<float>* delayMixParam = nullptr;
    std::atomic<float>* reverbMixParam = nullptr;
    std::atomic<float>* satDriveParam = nullptr;
    std::atomic<float>* satMixParam = nullptr;
    std::atomic<float>* eqLowParam = nullptr;
    std::atomic<float>* eqMidParam = nullptr;
    std::atomic<float>* eqHighParam = nullptr;
    std::atomic<float>* compThresholdParam = nullptr;
    std::atomic<float>* compRatioParam = nullptr;
    std::atomic<float>* compMakeupParam = nullptr;
    std::atomic<float>* widthAmountParam = nullptr;
    std::atomic<float>* patchCutoffParam = nullptr;
    std::atomic<float>* patchResParam = nullptr;
    std::atomic<float>* patchDriveParam = nullptr;
    std::atomic<float>* patchOsc1LevelParam = nullptr;
    std::atomic<float>* patchOsc2LevelParam = nullptr;
    std::atomic<float>* patchSubLevelParam = nullptr;
    std::atomic<float>* patchNoiseLevelParam = nullptr;
    std::atomic<float>* patchWtPosParam = nullptr;
    std::atomic<float>* patchAttackParam = nullptr;
    std::atomic<float>* patchDecayParam = nullptr;
    std::atomic<float>* patchSustainParam = nullptr;
    std::atomic<float>* patchReleaseParam = nullptr;
    std::atomic<float>* patchFilter2CutoffParam = nullptr;
    std::atomic<float>* patchFilter2ResParam = nullptr;
    std::atomic<float>* patchFilter2DriveParam = nullptr;
    std::atomic<float>* patchFilter2KeytrackParam = nullptr;
    std::atomic<float>* instrumentSlotParam = nullptr;

    mutable juce::CriticalSection stateLock;
    mutable juce::String instanceId;
    juce::String uiState;
    mutable juce::CriticalSection settingsLock;
    juce::var appSettings;
    void loadSettings();
    void saveSettings();
    std::atomic<int> stateVersion { 0 };
    std::atomic<int> patchSyncVersion { 0 };
    std::atomic<bool> uiActive { false };
    std::atomic<double> blockLoad { 0.0 };
    std::atomic<int> overBudgetBlocks { 0 };

    mutable juce::CriticalSection midiLock;
    juce::MidiBuffer uiMidi;

    mutable juce::SpinLock performanceLock;
    std::shared_ptr<const mitosis::PerformanceState> performanceState;
    juce::String performanceJson;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MitosisAudioProcessor)
};
