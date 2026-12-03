// Loads the built VST3 bundle through JUCE's plugin format manager, exactly the
// way a DAW would, and verifies that it instantiates and produces valid audio
// with host MIDI (no editor opened).

#include <juce_audio_processors/juce_audio_processors.h>
#include <iostream>
#include <cmath>


int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI juceInit;

    const juce::String path = argc > 1
        ? juce::String (argv[1])
        : juce::String ("build/Mitosis_artefacts/Release/VST3/MITOSIS.vst3");

    juce::AudioPluginFormatManager formats;
    formats.addFormat (new juce::VST3PluginFormat());

    juce::OwnedArray<juce::PluginDescription> types;
    for (auto* format : formats.getFormats())
        if (format->getName().containsIgnoreCase ("VST3"))
            format->findAllTypesForFile (types, path);

    if (types.isEmpty())
    {
        std::cerr << "FAIL: no VST3 plugin found at " << path << '\n';
        return 1;
    }

    const auto& desc = *types[0];
    std::cout << "Found VST3: " << desc.name << "  vendor=" << desc.manufacturerName
              << "  version=" << desc.version << '\n';

    juce::String error;
    std::unique_ptr<juce::AudioPluginInstance> instance (
        formats.createPluginInstance (desc, 48000.0, 512, error));

    if (instance == nullptr)
    {
        std::cerr << "FAIL: could not instantiate: " << error << '\n';
        return 1;
    }

    instance->enableAllBuses();
    instance->setPlayConfigDetails (0, 2, 48000.0, 512);
    instance->prepareToPlay (48000.0, 512);

    std::cout << "  inputs=" << instance->getTotalNumInputChannels()
              << " outputs=" << instance->getTotalNumOutputChannels()
              << " parameters=" << instance->getParameters().size() << '\n';

    int failures = 0;
    juce::AudioBuffer<float> buffer (2, 512);
    juce::MidiBuffer midi;

    double energy = 0.0;
    bool finite = true;
    int measured = 0;

    for (int block = 0; block < 220; ++block)
    {
        buffer.clear();
        midi.clear();
        if (block == 0)
            midi.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 0);
        if (block == 140)
            midi.addEvent (juce::MidiMessage::noteOff (1, 60), 0);

        instance->processBlock (buffer, midi);

        if (block > 5 && block < 135)
        {
            for (int i = 0; i < 512; ++i)
            {
                const float v = buffer.getSample (0, i);
                if (! std::isfinite (v))
                    finite = false;
                energy += (double) v * v;
                ++measured;
            }
        }
    }

    const double rms = std::sqrt (energy / juce::jmax (1, measured));
    std::cout << "  output RMS=" << rms << '\n';

    if (finite && rms > 0.01 && rms < 2.0)
        std::cout << "  PASS  host MIDI produces finite, non-silent audio\n";
    else
    {
        std::cout << "  FAIL  audio output invalid\n";
        ++failures;
    }

    // ---- Host parameter automation -----------------------------------------
    juce::AudioProcessorParameter* gainParam = nullptr;
    for (auto* p : instance->getParameters())
    {
        std::cout << "  param: " << p->getName (64) << '\n';
        if (p->getName (64).containsIgnoreCase ("Master Gain"))
            gainParam = p;
    }

    if (gainParam != nullptr)
    {
        gainParam->setValueNotifyingHost (0.0f);
        double muteEnergy = 0.0;
        int muteCount = 0;
        for (int block = 0; block < 80; ++block)
        {
            buffer.clear();
            midi.clear();
            instance->processBlock (buffer, midi);
            if (block > 40)
                for (int i = 0; i < 512; ++i)
                {
                    muteEnergy += (double) buffer.getSample (0, i) * buffer.getSample (0, i);
                    ++muteCount;
                }
        }
        const double muteRms = std::sqrt (muteEnergy / juce::jmax (1, muteCount));

        gainParam->setValueNotifyingHost (0.78f);
        double restoreEnergy = 0.0;
        int restoreCount = 0;
        for (int block = 0; block < 80; ++block)
        {
            buffer.clear();
            midi.clear();
            if (block == 0)
                midi.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 0);
            instance->processBlock (buffer, midi);
            if (block > 40)
                for (int i = 0; i < 512; ++i)
                {
                    restoreEnergy += (double) buffer.getSample (0, i) * buffer.getSample (0, i);
                    ++restoreCount;
                }
        }
        const double restoreRms = std::sqrt (restoreEnergy / juce::jmax (1, restoreCount));
        std::cout << "  automation RMS muted=" << muteRms << " restored=" << restoreRms << '\n';
        if (muteRms < 0.005 && restoreRms > 0.01)
            std::cout << "  PASS  Master Gain automation is applied\n";
        else
        {
            std::cout << "  FAIL  Master Gain automation\n";
            ++failures;
        }
    }
    else
    {
        std::cout << "  FAIL  Master Gain parameter not exposed\n";
        ++failures;
    }

    juce::MemoryBlock state;
    if (gainParam != nullptr) gainParam->setValueNotifyingHost (0.33f);
    instance->getStateInformation (state);
    if (state.getSize() > 0)
        std::cout << "  PASS  plugin state serialises (" << state.getSize() << " bytes)\n";
    else
    {
        std::cout << "  FAIL  empty plugin state\n";
        ++failures;
    }

    if (gainParam != nullptr)
    {
        gainParam->setValueNotifyingHost (0.9f);
        instance->setStateInformation (state.getData(), (int) state.getSize());
        const float restored = gainParam->getValue();
        std::cout << "  restored Master Gain=" << restored << '\n';
        if (std::abs (restored - 0.33f) < 0.02f)
            std::cout << "  PASS  automatable parameters restored from state\n";
        else
        {
            std::cout << "  FAIL  parameter state restore\n";
            ++failures;
        }
    }

    instance->releaseResources();

    std::cout << '\n' << (failures == 0 ? "VST3 HOST TEST PASSED" : "VST3 HOST TEST FAILED")
              << " (" << failures << " failure(s))\n";
    return failures == 0 ? 0 : 1;
}
