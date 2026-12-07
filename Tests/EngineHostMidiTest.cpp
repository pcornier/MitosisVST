// Direct test of the native host-MIDI performance engine (no VST host, no
// editor): breeder patch, chord, arpeggiator, instrument/kit routing and
// release. This exercises the same code path the DAW uses now.

#include <juce_audio_basics/juce_audio_basics.h>
#include "dsp/SynthEngine.h"
#include <iostream>
#include <cmath>

using namespace mitosis;

static VoiceSpec makeSpec()
{
    VoiceSpec s;
    s.osc1.type = OscType::Saw;
    s.osc1.level = 0.8f;
    s.ampA.attack = 0.005f;
    s.ampA.decay = 0.2f;
    s.ampA.sustain = 0.8f;
    s.ampA.release = 0.25f;
    s.ampA.holdDuration = 0.205f;
    s.ampA.releaseCurve = CurveExp;
    const float atk = s.ampA.attack / (s.ampA.attack + s.ampA.decay);
    for (int i = 0; i < kEnvSamples; ++i)
    {
        const float t = (float) i / (float) (kEnvSamples - 1);
        const float v = t <= atk
            ? (atk > 1.0e-5f ? t / atk : 1.0f)
            : 1.0f + (s.ampA.sustain - 1.0f) * curveTransform (CurveExp,
                    (t - atk) / std::max (1.0e-5f, 1.0f - atk));
        s.ampA.hold[(size_t) i] = clampf (v, 0.0f, 1.0f);
    }
    s.ampB = s.ampA;
    s.osc2.type = OscType::Off;
    s.filterA.type = FilterType::Lowpass;
    s.filterA.cutoff = 8000.0f;
    s.filterA.res = 1.0f;
    s.filterA.srcMask = 7;
    s.filterB.type = FilterType::Off;
    s.filterBActive = false;
    return s;
}

static PerformanceState makePerf (bool arp, bool chord)
{
    PerformanceState p;
    p.mode = 0;
    p.breeder.spec = std::make_shared<const VoiceSpec> (makeSpec());
    p.breeder.valid = true;
    p.breeder.playMidi = 60;
    p.breeder.perf.arpEnabled = arp;
    p.breeder.perf.arpRateSec = 0.1f;
    p.breeder.perf.arpPattern = "up";
    p.breeder.perf.arpOctaves = 1;
    p.chordEnabled = chord;
    p.chordType = 0;
    p.voiceMode = 0;
    p.retriggerAlways = true;
    p.tempo = 120.0;
    return p;
}

static double renderSeconds (SynthEngine& engine, double seconds, juce::MidiBuffer* firstMidi,
                             const PerformanceState& perf, int& maxVoices,
                             const MasterAutomation* automation = nullptr)
{
    const int block = 512;
    const int blocks = (int) std::ceil (seconds * 48000.0 / block);
    juce::AudioBuffer<float> buffer (2, block);
    double energy = 0.0;
    int count = 0;
    for (int b = 0; b < blocks; ++b)
    {
        buffer.clear();
        juce::MidiBuffer empty;
        juce::MidiBuffer& midi = (b == 0 && firstMidi != nullptr) ? *firstMidi : empty;
        engine.handleHostMidi (midi, perf, block);
        if (automation != nullptr) engine.render (buffer, *automation);
        else engine.render (buffer);
        const auto snap = engine.getSnapshot();
        maxVoices = std::max (maxVoices, snap.voiceCount);
        if (b > 1)
            for (int i = 0; i < block; ++i)
            {
                energy += (double) buffer.getSample (0, i) * buffer.getSample (0, i);
                ++count;
            }
    }
    return std::sqrt (energy / std::max (1, count));
}

int main()
{
    int failures = 0;
    SynthEngine engine;
    engine.prepare (48000.0, 512);

    auto check = [&] (bool ok, const char* name, double value)
    {
        std::cout << (ok ? "  PASS  " : "  FAIL  ") << name << " (" << value << ")\n";
        if (! ok) ++failures;
    };

    {
        auto perf = makePerf (false, false);
        juce::MidiBuffer midi;
        midi.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 0);
        int voices = 0;
        const double rms = renderSeconds (engine, 0.6, &midi, perf, voices);
        check (rms > 0.01 && voices >= 1, "host note (breeder) is audible", rms);
        engine.handleHostMidi (juce::MidiBuffer(), perf, 512);
        engine.panic();
        engine.reset();
        engine.prepare (48000.0, 512);
    }

    {
        auto run = [&] (float cutoff)
        {
            auto perf = makePerf (false, false);
            juce::MidiBuffer midi;
            midi.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 0);
            MasterAutomation a;
            a.patchId = "";
            a.patchCutoff = cutoff;
            int voices = 0;
            const double rms = renderSeconds (engine, 0.4, &midi, perf, voices, &a);
            engine.panic();
            engine.reset();
            engine.prepare (48000.0, 512);
            return rms;
        };
        const double low = run (40.0f);
        const double high = run (8000.0f);
        check (low < high * 0.75, "Patch Cutoff automation is applied", low);
        std::cout << "        (low=" << low << " high=" << high << ")\n";
    }

    {
        auto perfB = makePerf (false, false);
        auto specB = makeSpec();
        specB.filterA.type = FilterType::Off;
        specB.filterB.type = FilterType::Lowpass;
        specB.filterB.cutoff = 2400.0f;
        specB.filterB.res = 1.0f;
        specB.filterB.srcMask = 7;
        specB.filterBActive = true;
        specB.filterSerial = true;
        perfB.breeder.spec = std::make_shared<const VoiceSpec> (specB);

        auto run = [&] (float cutoff)
        {
            juce::MidiBuffer midi;
            midi.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 0);
            MasterAutomation a;
            a.patchId = "";
            a.patchFilter2Cutoff = cutoff;
            int voices = 0;
            const double rms = renderSeconds (engine, 0.4, &midi, perfB, voices, &a);
            engine.panic();
            engine.reset();
            engine.prepare (48000.0, 512);
            return rms;
        };
        const double low = run (40.0f);
        const double high = run (8000.0f);
        check (low < high * 0.75, "Filter B cutoff automation is applied", low);
        std::cout << "        (low=" << low << " high=" << high << ")\n";
    }

    {
        auto perf = makePerf (false, true);
        juce::MidiBuffer midi;
        midi.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 0);
        int voices = 0;
        const double rms = renderSeconds (engine, 0.3, &midi, perf, voices);
        check (voices >= 3, "chord starts three voices", (double) voices);
        check (rms > 0.01, "chord is audible", rms);
        engine.panic();
        engine.reset();
        engine.prepare (48000.0, 512);
    }

    {
        auto perf = makePerf (true, false);
        juce::MidiBuffer midi;
        midi.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 0);
        int voices = 0;
        const double rms = renderSeconds (engine, 0.8, &midi, perf, voices);
        check (rms > 0.005, "arpeggiator is audible", rms);
        check (voices >= 1, "arpeggiator starts voices", (double) voices);
        engine.panic();
        engine.reset();
        engine.prepare (48000.0, 512);
    }

    {
        auto perf = makePerf (false, false);
        perf.mode = 1;
        perf.activeSlot = 0;
        perf.vault[0] = perf.breeder;
        juce::MidiBuffer midi;
        midi.addEvent (juce::MidiMessage::noteOn (1, 64, (juce::uint8) 100), 0);
        int voices = 0;
        const double rms = renderSeconds (engine, 0.4, &midi, perf, voices);
        check (rms > 0.01, "instrument vault slot is audible", rms);
        engine.panic();
    }

    // Factory wavetables must actually load and produce different timbres.
    {
        juce::File bin (juce::String (MITOSIS_UI_DIR) + "/wavetables.bin");
        juce::MemoryBlock data;
        const bool loaded = bin.loadFileAsData (data);
        check (loaded, "factory wavetables file is readable", (double) data.getSize());
        if (loaded)
            engine.loadFactoryWavetables (data.getData(), data.getSize());

        auto renderWt = [&] (const char* name)
        {
            auto spec = makeSpec();
            spec.osc1.type = OscType::Wavetable;
            spec.osc1.wavetable = name;
            spec.osc1.wtPos = 0.5f;
            spec.osc1.level = 0.8f;
            auto perf = makePerf (false, false);
            perf.breeder.spec = std::make_shared<const VoiceSpec> (spec);
            juce::MidiBuffer midi;
            midi.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 0);
            int voices = 0;
            const double rms = renderSeconds (engine, 0.3, &midi, perf, voices);
            engine.panic();
            engine.reset();
            engine.prepare (48000.0, 512);
            return rms;
        };

        const double rp3 = renderWt ("FFT RP3");
        const double saw = renderWt ("SAW FORMANT");
        const double hybrid = renderWt ("3WAY HYBRID");
        std::cout << "        wavetable RMS: FFT RP3=" << rp3 << " SAW FORMANT=" << saw
                  << " 3WAY HYBRID=" << hybrid << "\n";
        check (std::abs (rp3 - saw) > 0.002 || std::abs (rp3 - hybrid) > 0.002,
               "different wavetables produce different timbres", rp3);
    }

    // Diagnose the GLASS_43 level swell with the real patch specs.
    {
        const auto tempDir = juce::File::getSpecialLocation (juce::File::tempDirectory);
        juce::File vf (tempDir.getChildFile ("glass_voice.json"));
        juce::File mf (tempDir.getChildFile ("glass_master.json"));
        if (vf.existsAsFile() && mf.existsAsFile())
        {
            auto voice = SpecParser::voice (juce::JSON::parse (vf.loadFileAsString()));
            auto master = SpecParser::master (juce::JSON::parse (mf.loadFileAsString()));

            auto renderEnv = [&] (const MasterSpec& ms, const VoiceSpec& vs, const char* label, const char* savePath = nullptr)
            {
                SynthEngine e;
                e.prepare (48000.0, 512);
                e.setMasterSpec (ms);
                auto perf = makePerf (false, false);
                perf.breeder.spec = std::make_shared<const VoiceSpec> (vs);
                juce::AudioBuffer<float> buffer (2, 512);
                std::vector<float> env;
                std::vector<float> all;
                const int note = vs.midi > 0 ? vs.midi : 60;
                for (int b = 0; b < 300; ++b)
                {
                    juce::MidiBuffer m;
                    if (b == 0) m.addEvent (juce::MidiMessage::noteOn (1, note, (juce::uint8) 100), 0);
                    e.handleHostMidi (m, perf, 512);
                    e.render (buffer);
                    for (int i2 = 0; i2 < 512; ++i2)
                    {
                        all.push_back (buffer.getReadPointer (0)[i2]);
                        all.push_back (buffer.getReadPointer (1)[i2]);
                    }
                    double sum = 0.0;
                    for (int ch = 0; ch < 2; ++ch)
                        for (int i = 0; i < 512; ++i)
                        {
                            const float x = buffer.getReadPointer (ch)[i];
                            sum += (double) x * x;
                        }
                    env.push_back ((float) std::sqrt (sum / (2.0 * 512.0)));
                }
                auto avg = [&] (int a, int b)
                {
                    double s = 0.0;
                    for (int i = a; i < b; ++i) s += env[(size_t) i];
                    return s / std::max (1, b - a);
                };
                float maxRatio = 0.0f; int maxAt = 0;
                for (int i = 50; i < 150; ++i)
                {
                    const float r = env[(size_t) i] / std::max (1.0e-9f, env[(size_t) i - 5]);
                    if (r > maxRatio) { maxRatio = r; maxAt = i; }
                }
                if (savePath != nullptr)
                {
                    juce::File f (savePath);
                    juce::FileOutputStream os (f);
                    os.write (all.data(), (int) (all.size() * sizeof (float)));
                }
                std::cout << "        " << label << ": rms0.5=" << avg (45, 50)
                          << " rms1.0=" << avg (90, 95) << " rms1.2=" << avg (110, 115)
                          << " maxStep=" << maxRatio << " at " << (maxAt * 512 / 48000.0) << "s\n";
            };

            const auto afterPath = tempDir.getChildFile ("glass_after.f32").getFullPathName();
            renderEnv (master, voice, "full", afterPath.toRawUTF8());
            auto m2 = master; m2.comp.mix = 0.0f; renderEnv (m2, voice, "no comp");
            auto m3 = master; m3.delay.mix = 0.0f; renderEnv (m3, voice, "no delay");
            auto m4 = master; m4.reverb.mix = 0.0f; renderEnv (m4, voice, "no reverb");
            auto m5 = master; m5.sat.mix = 0.0f; renderEnv (m5, voice, "no sat");
            auto m6 = master; m6.gain = 0.5f; renderEnv (m6, voice, "gain 0.5");
            auto m7 = master; m7.sat.outputDb = 6.0f; renderEnv (m7, voice, "sat out +6");
            auto m8 = master; m8.sat.outputDb = 6.0f; m8.comp.mix = 0.0f; renderEnv (m8, voice, "sat out +6 no comp");
            auto v2 = voice;
            for (auto& slot : v2.modSlots) if (slot.dst == DstOsc1WtPos) slot.amount = 0.0f;
            renderEnv (master, v2, "no wt LFO");
            auto v3 = voice; v3.lfo1.fade = 0.0f; renderEnv (master, v3, "no LFO fade");
        }
    }

    // Configuration matrix: reverb at high mix across sample rates, block sizes,
    // single notes and overlapping notes (voice stealing). Prints only the
    // worst sample jump for each case.
    {
        auto specBase = makeSpec();
        specBase.osc1.type = OscType::Sine;
        specBase.osc1.level = 0.8f;
        specBase.midi = 48;
        specBase.ampA.attack = 1.5f;
        specBase.ampA.decay = 1.9f;
        specBase.ampA.sustain = 0.9f;
        specBase.ampA.release = 4.5f;

        MasterSpec ms;
        ms.gain = 0.78f;
        ms.chorus.mix = 0.0f; ms.phaser.mix = 0.0f;
        ms.delay.mix = 0.0f; ms.sat.mix = 0.0f; ms.comp.mix = 0.0f;
        ms.eq.enabled = false; ms.width.enabled = false;
        ms.reverb.size = 3.9f; ms.reverb.type = 0; ms.reverb.mix = 0.9f;

        const double rates[] = { 44100.0, 48000.0, 96000.0 };
        const int sizes[] = { 256, 480, 512, 1024 };
        for (double sr : rates)
        {
            for (int block : sizes)
            {
                for (int noteCount : { 1, 8 })
                {
                    SynthEngine e;
                    e.prepare (sr, block);
                    e.setMasterSpec (ms);
                    auto perf = makePerf (false, false);
                    perf.breeder.spec = std::make_shared<const VoiceSpec> (specBase);
                    juce::AudioBuffer<float> buffer (2, block);
                    float maxDelta = 0.0f, prev = 0.0f;
                    bool finite = true;
                    const int totalBlocks = (int) (3.0 * sr / block);
                    for (int b = 0; b < totalBlocks; ++b)
                    {
                        buffer.clear();
                        juce::MidiBuffer m;
                        if (noteCount == 1)
                        {
                            if (b == 0) m.addEvent (juce::MidiMessage::noteOn (1, 48, (juce::uint8) 100), 0);
                        }
                        else
                        {
                            const int step = (int) (0.25 * sr / block);
                            if (b % std::max (1, step) == 0)
                                m.addEvent (juce::MidiMessage::noteOn (1, 40 + (b / std::max (1, step)) % 24,
                                                                       (juce::uint8) 100), 0);
                        }
                        e.handleHostMidi (m, perf, block);
                        e.render (buffer);
                        for (int i = 0; i < block; ++i)
                        {
                            const float x = buffer.getReadPointer (0)[i];
                            if (! std::isfinite (x)) finite = false;
                            if (b > 2) maxDelta = std::max (maxDelta, std::abs (x - prev));
                            prev = x;
                        }
                    }
                    std::cout << "        matrix sr=" << (int) sr << " block=" << block
                              << " notes=" << noteCount << " maxDelta=" << maxDelta
                              << (finite ? "" : " NONFINITE") << "\n";
                }
            }
        }
    }

    // Stereo features: unison must spread, WIDTH must act on real side content,
    // and the reverb must stay mono-compatible (for lossy/BT links).
    {
        auto renderStereo = [&] (const VoiceSpec& vs, const MasterSpec& ms,
                                 double& sideRms, double& corr)
        {
            SynthEngine e;
            e.prepare (48000.0, 480);
            e.setMasterSpec (ms);
            auto perf = makePerf (false, false);
            perf.breeder.spec = std::make_shared<const VoiceSpec> (vs);
            juce::AudioBuffer<float> buffer (2, 480);
            double midE = 0.0, sideE = 0.0, lr = 0.0, ll = 0.0, rr = 0.0;
            for (int b = 0; b < 250; ++b)
            {
                buffer.clear();
                juce::MidiBuffer m;
                if (b == 0) m.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 0);
                e.handleHostMidi (m, perf, 480);
                e.render (buffer);
                if (b < 40) continue;
                const auto* l = buffer.getReadPointer (0);
                const auto* r = buffer.getReadPointer (1);
                for (int i = 0; i < 480; ++i)
                {
                    const double mid = 0.5 * (l[i] + r[i]);
                    const double side = 0.5 * (l[i] - r[i]);
                    midE += mid * mid; sideE += side * side;
                    lr += (double) l[i] * r[i]; ll += (double) l[i] * l[i]; rr += (double) r[i] * r[i];
                }
            }
            sideRms = std::sqrt (sideE / std::max (1.0, midE));
            corr = lr / std::sqrt (std::max (1e-20, ll * rr));
            return std::sqrt (midE);
        };

        MasterSpec ms;
        ms.gain = 0.78f;
        ms.reverb.mix = 0.0f; ms.delay.mix = 0.0f; ms.chorus.mix = 0.0f;
        ms.phaser.mix = 0.0f; ms.sat.mix = 0.0f; ms.comp.mix = 0.0f;
        ms.eq.enabled = false; ms.width.enabled = false;

        auto monoSpec = makeSpec();
        monoSpec.osc1.type = OscType::Saw;
        monoSpec.osc1.unison = 1;
        monoSpec.osc1.detune = 0.0f;
        double sideMono = 0.0, corrMono = 0.0;
        renderStereo (monoSpec, ms, sideMono, corrMono);

        auto uniSpec = monoSpec;
        uniSpec.osc1.unison = 5;
        uniSpec.osc1.detune = 22.0f;
        double sideUni = 0.0, corrUni = 0.0;
        renderStereo (uniSpec, ms, sideUni, corrUni);

        check (sideMono < 0.02, "single unison voice stays effectively mono", (float) sideMono);
        check (sideUni > 0.05, "unison creates real stereo side content", (float) sideUni);

        auto w0 = ms; w0.width.enabled = true; w0.width.amount = 0.0f;
        auto w1 = ms; w1.width.enabled = true; w1.width.amount = 1.0f;
        auto w2 = ms; w2.width.enabled = true; w2.width.amount = 1.8f;
        double s0 = 0.0, c0 = 0.0, s1 = 0.0, c1 = 0.0, s2 = 0.0, c2 = 0.0;
        renderStereo (uniSpec, w0, s0, c0);
        renderStereo (uniSpec, w1, s1, c1);
        renderStereo (uniSpec, w2, s2, c2);
        check (s0 < 0.02, "WIDTH=0 collapses the mix to mono", (float) s0);
        check (s2 > s1 * 1.3, "WIDTH widens real stereo content", (float) s2);

        double sm0 = 0.0, cm0 = 0.0, sm2 = 0.0, cm2 = 0.0;
        renderStereo (monoSpec, w0, sm0, cm0);
        renderStereo (monoSpec, w2, sm2, cm2);
        check (sm2 > 0.03, "WIDTH creates side from a mono source", (float) sm2);

        // Reverb-only stereo compatibility: its L/R must stay well correlated.
        auto rv = ms; rv.reverb.mix = 0.9f; rv.reverb.size = 3.9f; rv.reverb.type = 0;
        double sideRv = 0.0, corrRv = 0.0;
        renderStereo (monoSpec, rv, sideRv, corrRv);
        check (corrRv > 0.9, "reverb stays mono-compatible", (float) corrRv);
    }

    // P1: true phase modulation and full OSC B parity.
    {
        auto renderVoice = [&] (const VoiceSpec& vs, const MasterSpec& ms, std::vector<float>& out)
        {
            SynthEngine e;
            e.prepare (48000.0, 480);
            e.setMasterSpec (ms);
            auto perf = makePerf (false, false);
            perf.breeder.spec = std::make_shared<const VoiceSpec> (vs);
            juce::AudioBuffer<float> buffer (2, 480);
            out.clear();
            for (int b = 0; b < 250; ++b)
            {
                buffer.clear();
                juce::MidiBuffer m;
                if (b == 0) m.addEvent (juce::MidiMessage::noteOn (1, vs.midi, (juce::uint8) 100), 0);
                e.handleHostMidi (m, perf, 480);
                e.render (buffer);
                if (b >= 120)
                    for (int i = 0; i < 480; ++i) out.push_back (buffer.getReadPointer (0)[i]);
            }
        };

        auto offHarmonicRatio = [] (const std::vector<float>& x, double sr, double f0)
        {
            const int order = 13;
            const int N = 1 << order;
            if ((int) x.size() < N) return 1.0;
            juce::dsp::FFT fft (order);
            std::vector<float> data ((size_t) N * 2, 0.0f);
            for (int i = 0; i < N; ++i)
            {
                const float w = 0.5f - 0.5f * std::cos (2.0f * juce::MathConstants<float>::pi
                                                        * (float) i / (float) (N - 1));
                data[(size_t) i] = x[(size_t) (x.size() - (size_t) N + (size_t) i)] * w;
            }
            fft.performFrequencyOnlyForwardTransform (data.data());
            double total = 0.0, off = 0.0;
            const double binHz = sr / (double) N;
            for (int k = 1; k < N / 2; ++k)
            {
                const double f = binHz * (double) k;
                const double mag2 = (double) data[(size_t) k] * (double) data[(size_t) k];
                total += mag2;
                bool harmonic = false;
                for (int h = 1; h <= 24; ++h)
                    if (std::abs (f - f0 * (double) h) < 3.0 * binHz) { harmonic = true; break; }
                if (! harmonic && f > 80.0) off += mag2;
            }
            return total > 1.0e-20 ? off / total : 0.0;
        };

        VoiceSpec base;
        base.midi = 60;
        base.osc1.type = OscType::Sine;
        base.osc1.level = 0.8f;
        base.osc2.type = OscType::Sine;
        base.osc2.level = 0.0f;      // B is only the modulator here
        base.osc2.semi = 6;          // ratio 1.414 -> inharmonic sidebands
        base.fmAmount = 0.0f;
        base.ampA.attack = 0.005f;
        base.ampA.decay = 0.2f;
        base.ampA.sustain = 1.0f;
        base.ampA.release = 0.2f;
        base.modEnv.attack = 0.005f;
        base.modEnv.decay = 3.0f;
        base.modEnv.sustain = 1.0f;
        base.filterA.type = FilterType::Off;
        base.filterB.type = FilterType::Off;
        base.filterBActive = false;

        MasterSpec ms;
        ms.gain = 0.5f;
        ms.reverb.mix = 0.0f; ms.delay.mix = 0.0f; ms.chorus.mix = 0.0f;
        ms.phaser.mix = 0.0f; ms.sat.mix = 0.0f; ms.comp.mix = 0.0f;
        ms.eq.enabled = false; ms.width.enabled = false;

        std::vector<float> noFm, withFm;
        auto specNoFm = base;
        renderVoice (specNoFm, ms, noFm);
        auto specFm = base;
        specFm.fmAmount = 0.6f;
        renderVoice (specFm, ms, withFm);
        const double f0 = 261.625565;
        const double offNoFm = offHarmonicRatio (noFm, 48000.0, f0);
        const double offFm = offHarmonicRatio (withFm, 48000.0, f0);
        std::cout << "        PM off-harmonic ratio: noFM=" << offNoFm
                  << " FM=" << offFm << "\n";
        check (offNoFm < 0.05, "pure sine has no off-harmonic energy", (float) offNoFm);
        check (offFm > offNoFm * 4.0 + 0.02, "true PM creates inharmonic sidebands", (float) offFm);

        auto amSpec = base;
        amSpec.fmAmount = 0.0f;
        amSpec.amAmount = 0.8f;
        amSpec.ringAmount = 0.0f;
        std::vector<float> amOut;
        renderVoice (amSpec, ms, amOut);
        const double offAm = offHarmonicRatio (amOut, 48000.0, f0);
        check (offAm > offNoFm * 4.0 + 0.01, "AM creates inharmonic sidebands", (float) offAm);

        auto ringSpec = base;
        ringSpec.fmAmount = 0.0f;
        ringSpec.amAmount = 0.0f;
        ringSpec.ringAmount = 1.0f;
        std::vector<float> ringOut;
        renderVoice (ringSpec, ms, ringOut);
        const double offRing = offHarmonicRatio (ringOut, 48000.0, f0);
        check (offRing > offNoFm * 4.0 + 0.01, "ring modulation creates inharmonic sidebands", (float) offRing);

        // OSC B parity: unison/detune gives stereo, level controls its loudness.
        auto bSpec = base;
        bSpec.osc1.type = OscType::Off;
        bSpec.osc1.level = 0.0f;
        bSpec.osc2.type = OscType::Sine;
        bSpec.osc2.level = 0.6f;
        bSpec.osc2.semi = 0;
        bSpec.osc2.unison = 5;
        bSpec.osc2.detune = 20.0f;
        bSpec.fmAmount = 0.0f;

        SynthEngine e;
        e.prepare (48000.0, 480);
        e.setMasterSpec (ms);
        auto perf = makePerf (false, false);
        perf.breeder.spec = std::make_shared<const VoiceSpec> (bSpec);
        juce::AudioBuffer<float> buffer (2, 480);
        double sideE = 0.0, midE = 0.0, rmsB = 0.0;
        for (int b = 0; b < 200; ++b)
        {
            buffer.clear();
            juce::MidiBuffer m;
            if (b == 0) m.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 0);
            e.handleHostMidi (m, perf, 480);
            e.render (buffer);
            if (b < 30) continue;
            const auto* l = buffer.getReadPointer (0);
            const auto* r = buffer.getReadPointer (1);
            for (int i = 0; i < 480; ++i)
            {
                const double mid = 0.5 * (l[i] + r[i]);
                const double side = 0.5 * (l[i] - r[i]);
                midE += mid * mid; sideE += side * side; rmsB += mid * mid;
            }
        }
        const double bSide = std::sqrt (sideE / std::max (1.0, midE));
        check (bSide > 0.05, "OSC B unison creates stereo width", (float) bSide);

        auto quietB = bSpec;
        quietB.osc2.level = 0.15f;
        std::vector<float> loud, quiet;
        renderVoice (bSpec, ms, loud);
        renderVoice (quietB, ms, quiet);
        double eLoud = 0.0, eQuiet = 0.0;
        for (float v : loud) eLoud += (double) v * v;
        for (float v : quiet) eQuiet += (double) v * v;
        check (eLoud > eQuiet * 4.0, "OSC B level has a real effect",
               (float) (eLoud / std::max (1.0, eQuiet)));
    }

    // Step LFO (Serum v1 SEQ style): two opposite steps must transpose the
    // note, producing two different pitches in the two halves of the cycle.
    {
        auto zeroCrossings = [] (const float* x, int n)
        {
            int z = 0;
            for (int i = 1; i < n; ++i)
                if ((x[i - 1] <= 0.0f && x[i] > 0.0f) || (x[i - 1] >= 0.0f && x[i] < 0.0f)) ++z;
            return z;
        };

        auto run = [&] (bool step)
        {
            VoiceSpec vs = makeSpec();
            vs.midi = 60;
            vs.osc1.type = OscType::Sine;
            vs.osc1.level = 0.8f;
            vs.osc2.type = OscType::Off;
            vs.osc2.level = 0.0f;
            vs.sub.level = 0.0f;
            vs.noise.level = 0.0f;
            vs.ampA.sustain = 1.0f;
            vs.filterA.type = FilterType::Off;
            vs.filterB.type = FilterType::Off;
            vs.filterBActive = false;
            vs.modSlots[0] = ModSlotSpec { SrcLfo1, DstPitch, step ? 0.1f : 0.0f };

            auto perf = makePerf (false, false);
            perf.breeder.spec = std::make_shared<const VoiceSpec> (vs);

            MasterSpec ms;
            ms.gain = 0.5f;
            ms.reverb.mix = 0.0f; ms.delay.mix = 0.0f; ms.chorus.mix = 0.0f;
            ms.phaser.mix = 0.0f; ms.sat.mix = 0.0f; ms.comp.mix = 0.0f;
            ms.eq.enabled = false; ms.width.enabled = false;
            ms.lfo1.type = step ? LfoType::Step : LfoType::Sine;
            ms.lfo1.rate = 1.0f;
            ms.lfo1.retrigger = true;
            ms.lfo1.stepCount = 2;
            ms.lfo1.steps[0] = -1.0f;
            ms.lfo1.steps[1] = 1.0f;

            SynthEngine e;
            e.prepare (48000.0, 480);
            e.setMasterSpec (ms);
            juce::AudioBuffer<float> buffer (2, 480);
            std::vector<float> out;
            for (int b = 0; b < 150; ++b)
            {
                buffer.clear();
                if (b == 0) e.noteOn (vs, juce::String ("step-test"), 1);
                e.render (buffer);
                for (int i = 0; i < 480; ++i) out.push_back (buffer.getReadPointer (0)[i]);
            }
            const int sr = 48000;
            const int a0 = (int) (0.20 * sr), a1 = (int) (0.45 * sr);
            const int b0 = (int) (0.55 * sr), b1 = (int) (0.80 * sr);
            const int za = zeroCrossings (out.data() + a0, a1 - a0);
            const int zb = zeroCrossings (out.data() + b0, b1 - b0);
            double ra = 0.0, rb = 0.0;
            for (int i = a0; i < a1; ++i) ra += (double) out[(size_t) i] * out[(size_t) i];
            for (int i = b0; i < b1; ++i) rb += (double) out[(size_t) i] * out[(size_t) i];
            std::cout << "          step=" << step << " za=" << za << " zb=" << zb
                      << " rmsA=" << std::sqrt (ra / std::max (1, a1 - a0))
                      << " rmsB=" << std::sqrt (rb / std::max (1, b1 - b0)) << "\n";
            return std::pair<int, int> { za, zb };
        };

        const auto plain = run (false);
        const auto stepped = run (true);
        const double ratioPlain = (double) plain.second / std::max (1, plain.first);
        const double ratioStep = (double) stepped.second / std::max (1, stepped.first);
        std::cout << "        step LFO pitch ratio: plain=" << ratioPlain
                  << " step=" << ratioStep << "\n";
        check (std::abs (ratioPlain - 1.0) < 0.1, "plain LFO keeps the pitch stable", (float) ratioPlain);
        check (ratioStep > 1.15 && ratioStep < 1.55, "step LFO transposes in steps", (float) ratioStep);
    }

    // Karplus-Strong plucked string: audible, finite, and naturally decaying.
    {
        auto vs = makeSpec();
        vs.osc1.type = OscType::String;
        vs.osc1.level = 0.8f;
        vs.osc1.warp = 0.0f;
        vs.osc2.type = OscType::Off;
        vs.osc2.level = 0.0f;
        vs.sub.level = 0.0f;
        vs.noise.level = 0.0f;
        vs.filterA.type = FilterType::Off;
        vs.filterB.type = FilterType::Off;
        vs.filterBActive = false;
        vs.ampA.sustain = 1.0f;
        vs.stringDamping = 0.55f;
        vs.stringFeedback = 0.997f;

        MasterSpec ms;
        ms.gain = 0.5f;
        ms.reverb.mix = 0.0f; ms.delay.mix = 0.0f; ms.chorus.mix = 0.0f;
        ms.phaser.mix = 0.0f; ms.sat.mix = 0.0f; ms.comp.mix = 0.0f;
        ms.eq.enabled = false; ms.width.enabled = false;

        SynthEngine e;
        e.prepare (48000.0, 480);
        e.setMasterSpec (ms);
        juce::AudioBuffer<float> buffer (2, 480);
        bool finite = true;
        double early = 0.0, late = 0.0;
        int earlyN = 0, lateN = 0;
        for (int b = 0; b < 250; ++b)
        {
            buffer.clear();
            if (b == 0) e.noteOn (vs, juce::String ("string-test"), 1);
            e.render (buffer);
            const double t = (double) (b * 480) / 48000.0;
            const auto* d = buffer.getReadPointer (0);
            for (int i = 0; i < 480; ++i)
            {
                const float x = d[i];
                if (! std::isfinite (x)) finite = false;
                const double tt = t + (double) i / 48000.0;
                if (tt > 0.1 && tt < 0.35) { early += (double) x * x; ++earlyN; }
                if (tt > 1.2 && tt < 1.6) { late += (double) x * x; ++lateN; }
            }
        }
        const double rmsEarly = std::sqrt (early / std::max (1, earlyN));
        const double rmsLate = std::sqrt (late / std::max (1, lateN));
        std::cout << "        string model: rmsEarly=" << rmsEarly
                  << " rmsLate=" << rmsLate << "\n";
        check (finite, "string model stays finite", (float) rmsEarly);
        check (rmsEarly > 0.01, "string model is audible", (float) rmsEarly);
        check (rmsLate < rmsEarly * 0.8, "string model decays naturally", (float) (rmsLate / rmsEarly));
    }

    // Compressor / limiter gain computer: the soft-knee must be continuous and
    // must never boost. A sign error here made the gain jump several dB at the
    // knee boundary, which clicked on every level crossing (heard as reverb
    // crackle, worse with high reverb mix / saturation).
    {
        SimpleCompressor c;
        c.prepare (48000.0, 0.003f, 0.25f);
        c.thresholdDb = -8.0f;
        c.ratio = 12.0f;
        c.kneeDb = 6.0f;
        float maxGain = 1.0f;
        float maxJump = 0.0f;
        float prevGain = 0.0f;
        bool finite = true;
        for (int i = 0; i <= 40000; ++i)
        {
            const float x = 1.0e-4f + (float) i * 2.0e-4f;
            const float g = c.gainFor (x);
            if (! std::isfinite (g)) finite = false;
            maxGain = std::max (maxGain, g);
            if (i > 0) maxJump = std::max (maxJump, std::abs (g - prevGain));
            prevGain = g;
        }
        check (finite, "compressor gain stays finite", maxGain);
        check (maxGain <= 1.0001f, "compressor never boosts", maxGain);
        check (maxJump < 0.01f, "compressor knee is continuous", maxJump);
    }

    // High reverb mix: the reverb must not introduce hard sample jumps. The
    // convolver is clean; this guards against the FX chain (limiter included)
    // turning the wet signal into clicks again.
    {
        auto spec = makeSpec();
        spec.osc1.type = OscType::Sine;
        spec.osc1.level = 0.8f;
        spec.midi = 60;
        auto perf = makePerf (false, false);
        perf.breeder.spec = std::make_shared<const VoiceSpec> (spec);

        MasterSpec ms;
        ms.gain = 0.78f;
        ms.chorus.mix = 0.0f; ms.phaser.mix = 0.0f;
        ms.delay.mix = 0.0f; ms.sat.mix = 0.0f; ms.comp.mix = 0.0f;
        ms.eq.enabled = false; ms.width.enabled = false;
        ms.reverb.size = 3.9f;
        ms.reverb.type = 0;
        ms.reverb.mix = 0.9f;

        SynthEngine e;
        e.prepare (48000.0, 480);
        e.setMasterSpec (ms);
        std::cout << "        reverb latency samples=" << e.getLatencySamples() << "\n";
        juce::AudioBuffer<float> buffer (2, 480);
        const auto benchStart = juce::Time::getMillisecondCounterHiRes();
        float maxDelta = 0.0f, prev = 0.0f;
        bool finite = true;
        for (int b = 0; b < 300; ++b)
        {
            buffer.clear();
            juce::MidiBuffer m;
            if (b == 0) m.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 0);
            e.handleHostMidi (m, perf, 480);
            e.render (buffer);
            for (int i = 0; i < 480; ++i)
            {
                const float x = buffer.getReadPointer (0)[i];
                if (! std::isfinite (x)) finite = false;
                if (b > 2) maxDelta = std::max (maxDelta, std::abs (x - prev));
                prev = x;
            }
        }
        const auto benchMs = juce::Time::getMillisecondCounterHiRes() - benchStart;
        std::cout << "        reverb render 3.0s audio in " << benchMs << " ms ("
                  << (benchMs / 3000.0 * 100.0) << "% of realtime)\n";
        check (finite, "high reverb mix stays finite", maxDelta);
        check (maxDelta < 0.06f, "high reverb mix has no hard clicks", maxDelta);
    }

    // Comb filter with no assigned source + rapid retriggers: the unassigned
    // comb must be bypassed and the output must stay finite/non-silent.
    {
        auto runComb = [&] (int sourceMask, bool rapid)
        {
            auto spec = makeSpec();
            spec.osc1.type = OscType::Sine;
            spec.osc1.level = 0.8f;
            spec.filterA.type = FilterType::CombPlus;
            spec.filterA.srcMask = sourceMask;
            spec.filterA.cutoff = 120.0f;
            spec.filterA.res = 14.0f;
            spec.filterB.type = FilterType::Off;
            spec.filterBActive = false;
            auto perf = makePerf (false, false);
            perf.breeder.spec = std::make_shared<const VoiceSpec> (spec);

            MasterSpec ms;
            ms.gain = 0.78f;
            ms.chorus.mix = 0.0f; ms.phaser.mix = 0.0f;
            ms.delay.mix = 0.0f; ms.reverb.mix = 0.0f;
            ms.sat.mix = 0.0f; ms.comp.mix = 0.0f;
            ms.eq.enabled = false; ms.width.enabled = false;

            SynthEngine e;
            e.prepare (48000.0, 512);
            e.setMasterSpec (ms);
            juce::AudioBuffer<float> buffer (2, 512);
            double energy = 0.0;
            bool finite = true;
            for (int b = 0; b < 200; ++b)
            {
                juce::MidiBuffer m;
                if (rapid)
                {
                    if ((b & 1) == 0) m.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 0);
                    else              m.addEvent (juce::MidiMessage::noteOff (1, 60), 0);
                }
                else if (b == 0)
                {
                    m.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 0);
                }
                e.handleHostMidi (m, perf, 512);
                e.render (buffer);
                for (int ch = 0; ch < 2; ++ch)
                    for (int i = 0; i < 512; ++i)
                    {
                        const float x = buffer.getReadPointer (ch)[i];
                        if (! std::isfinite (x)) finite = false;
                        energy += (double) x * x;
                    }
            }
            return std::pair<bool, double> { finite, std::sqrt (energy) };
        };

        const auto unassigned = runComb (0, false);
        const auto unassignedRapid = runComb (0, true);
        const auto assignedRapid = runComb (7, true);
        check (unassigned.first, "unassigned comb stays finite", unassigned.second);
        check (unassigned.second > 0.01, "unassigned comb still passes the dry signal", unassigned.second);
        check (unassignedRapid.first, "rapid retriggers on unassigned comb stay finite", unassignedRapid.second);
        check (unassignedRapid.second > 0.01, "rapid unassigned comb is still audible", unassignedRapid.second);
        check (assignedRapid.first, "rapid retriggers on assigned comb stay finite", assignedRapid.second);
    }

    {
        // 16 slots : un slot au-delà de l'ancienne limite (index 9) doit être
        // pris en compte par le moteur (liste compacte reconstruite au note-on).
        auto run = [&] (float amount)
        {
            VoiceSpec vs = makeSpec();
            vs.osc1.type = OscType::Sine;
            vs.osc1.level = 0.8f;
            vs.ampA.sustain = 1.0f;
            vs.ampB.sustain = 1.0f;
            vs.filterA.type = FilterType::Off;
            vs.filterB.type = FilterType::Off;
            vs.filterBActive = false;
            if (std::abs (amount) > 1.0e-6f)
                vs.modSlots[9] = ModSlotSpec { SrcEnvA, DstAmpLevel, amount };

            auto perf = makePerf (false, false);
            perf.breeder.spec = std::make_shared<const VoiceSpec> (vs);
            juce::MidiBuffer midi;
            midi.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 0);
            int voices = 0;
            const double rms = renderSeconds (engine, 0.35, &midi, perf, voices);
            engine.handleHostMidi (juce::MidiBuffer(), perf, 512);
            engine.panic();
            engine.reset();
            engine.prepare (48000.0, 512);
            return rms;
        };
        const double normal = run (0.0f);
        const double killed = run (-1.0f);
        check (normal > 0.01, "slot 10 baseline is audible", normal);
        check (killed < normal * 0.4, "modulation beyond 6 slots is applied", killed);
    }

    {
        // Offset de modulation : la fenêtre se décale en unités de montant.
        auto run = [&] (float offset)
        {
            VoiceSpec vs = makeSpec();
            vs.osc1.type = OscType::Sine;
            vs.osc1.level = 0.8f;
            vs.ampA.sustain = 1.0f;
            vs.ampB.sustain = 1.0f;
            vs.filterA.type = FilterType::Off;
            vs.filterB.type = FilterType::Off;
            vs.filterBActive = false;
            vs.modSlots[0] = ModSlotSpec { SrcEnvA, DstAmpLevel, -0.4f, offset };

            auto perf = makePerf (false, false);
            perf.breeder.spec = std::make_shared<const VoiceSpec> (vs);
            juce::MidiBuffer midi;
            midi.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 0);
            int voices = 0;
            const double rms = renderSeconds (engine, 0.35, &midi, perf, voices);
            engine.handleHostMidi (juce::MidiBuffer(), perf, 512);
            engine.panic();
            engine.reset();
            engine.prepare (48000.0, 512);
            return rms;
        };
        const double bipolar = run (0.0f);
        const double shifted = run (1.0f);
        check (bipolar > 0.01, "mod offset baseline is audible", bipolar);
        check (shifted < bipolar * 0.6, "mod offset shifts the modulation window", shifted);
    }

    {
        // Legato : en MONO + RETRIG=LEGATO, une note jouée pendant une autre
        // ne doit pas relancer l'enveloppe (pas de nouvelle attaque).
        auto run = [&] (bool always)
        {
            VoiceSpec vs = makeSpec();
            vs.osc1.type = OscType::Sine;
            vs.osc1.level = 0.8f;
            vs.osc2.type = OscType::Off;
            vs.osc2.level = 0.0f;
            vs.sub.level = 0.0f;
            vs.noise.level = 0.0f;
            vs.filterA.type = FilterType::Off;
            vs.filterB.type = FilterType::Off;
            vs.filterBActive = false;
            vs.ampA.attack = 0.01f;
            vs.ampA.decay = 0.5f;
            vs.ampA.sustain = 0.1f;
            vs.ampA.release = 0.2f;
            const float atk = vs.ampA.attack / (vs.ampA.attack + vs.ampA.decay);
            for (int i = 0; i < kEnvSamples; ++i)
            {
                const float t = (float) i / (float) (kEnvSamples - 1);
                const float v = t <= atk
                    ? (atk > 1.0e-5f ? t / atk : 1.0f)
                    : 1.0f + (vs.ampA.sustain - 1.0f) * curveTransform (CurveExp,
                            (t - atk) / std::max (1.0e-5f, 1.0f - atk));
                vs.ampA.hold[(size_t) i] = clampf (v, 0.0f, 1.0f);
            }
            vs.ampB = vs.ampA;

            auto perf = makePerf (false, false);
            perf.voiceMode = 1;
            perf.retriggerAlways = always;
            perf.breeder.spec = std::make_shared<const VoiceSpec> (vs);

            SynthEngine e;
            e.prepare (48000.0, 512);
            juce::AudioBuffer<float> buffer (2, 512);

            juce::MidiBuffer first;
            first.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 0);
            e.handleHostMidi (first, perf, 512);
            buffer.clear();
            e.render (buffer);

            for (int b = 0; b < 40; ++b)
            {
                buffer.clear();
                juce::MidiBuffer empty;
                e.handleHostMidi (empty, perf, 512);
                e.render (buffer);
            }

            juce::MidiBuffer second;
            second.addEvent (juce::MidiMessage::noteOn (1, 64, (juce::uint8) 100), 0);
            e.handleHostMidi (second, perf, 512);
            double energy = 0.0;
            int count = 0;
            for (int b = 0; b < 16; ++b)
            {
                buffer.clear();
                juce::MidiBuffer empty;
                e.handleHostMidi (empty, perf, 512);
                e.render (buffer);
                for (int i = 0; i < 512; ++i)
                {
                    energy += (double) buffer.getSample (0, i) * buffer.getSample (0, i);
                    ++count;
                }
            }
            e.panic();
            e.reset();
            e.prepare (48000.0, 512);
            return std::sqrt (energy / std::max (1, count));
        };
        const double retrig = run (true);
        const double legato = run (false);
        check (retrig > 0.01, "MONO retrigger mode is audible", retrig);
        check (legato > 0.005, "MONO legato mode is audible", legato);
        check (legato < retrig * 0.6, "LEGATO ONLY does not retrigger envelopes", legato);
    }

    {
        // KIT : l'arpégiateur doit suivre la touche jouée, pas la note assignée
        // au slot (playMidi). On joue C4 sur un slot dont playMidi = C3.
        VoiceSpec vs = makeSpec();
        vs.osc1.type = OscType::Sine;
        vs.osc1.level = 0.8f;
        vs.osc2.type = OscType::Off;
        vs.osc2.level = 0.0f;
        vs.sub.level = 0.0f;
        vs.noise.level = 0.0f;
        vs.filterA.type = FilterType::Off;
        vs.filterB.type = FilterType::Off;
        vs.filterBActive = false;
        vs.ampA.sustain = 0.9f;
        vs.ampB.sustain = 0.9f;

        auto perf = makePerf (false, false);
        perf.mode = 2; // KIT
        perf.vault[0].spec = std::make_shared<const VoiceSpec> (vs);
        perf.vault[0].valid = true;
        perf.vault[0].playMidi = 48;
        perf.vault[0].perf.arpEnabled = true;
        perf.vault[0].perf.arpRateSec = 0.4f;
        perf.vault[0].perf.arpPattern = "up";
        perf.vault[0].perf.arpOctaves = 1;

        SynthEngine e;
        e.prepare (48000.0, 512);
        juce::AudioBuffer<float> buffer (2, 512);
        juce::MidiBuffer first;
        first.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 0);
        e.handleHostMidi (first, perf, 512);
        std::vector<float> out;
        for (int b = 0; b < 40; ++b)
        {
            buffer.clear();
            juce::MidiBuffer empty;
            e.handleHostMidi (empty, perf, 512);
            e.render (buffer);
            for (int i = 0; i < 512; ++i) out.push_back (buffer.getSample (0, i));
        }
        const int a = (int) (0.10 * 48000.0);
        const int b2 = (int) (0.30 * 48000.0);
        int z = 0;
        for (int i = a + 1; i < b2; ++i)
            if (out[(size_t) (i - 1)] <= 0.0f && out[(size_t) i] > 0.0f) ++z;
        const double hz = z / 0.2;
        check (hz > 200.0 && hz < 330.0, "KIT arpeggiator follows the played key", hz);
        e.panic();
        e.reset();
        e.prepare (48000.0, 512);
    }

    {
        // Diagnostic : bruit seul (shaker), puis avec les filtres d'une hi-hat.
        auto runNoise = [&] (bool filters)
        {
            VoiceSpec vs = makeSpec();
            vs.osc1.type = OscType::Off;
            vs.osc1.level = 0.0f;
            vs.osc2.type = OscType::Off;
            vs.osc2.level = 0.0f;
            vs.sub.level = 0.0f;
            vs.noise.type = NoiseType::White;
            vs.noise.level = 0.95f;
            vs.noise.decay = 0.07f;
            vs.noise.freq = 6500.0f;
            vs.ampA.attack = 0.002f;
            vs.ampA.decay = 0.06f;
            vs.ampA.sustain = 0.0f;
            vs.ampA.release = 0.04f;
            const float atk = vs.ampA.attack / (vs.ampA.attack + vs.ampA.decay);
            for (int i = 0; i < kEnvSamples; ++i)
            {
                const float t = (float) i / (float) (kEnvSamples - 1);
                const float v = t <= atk
                    ? (atk > 1.0e-5f ? t / atk : 1.0f)
                    : 1.0f + (vs.ampA.sustain - 1.0f) * curveTransform (CurveExp,
                            (t - atk) / std::max (1.0e-5f, 1.0f - atk));
                vs.ampA.hold[(size_t) i] = clampf (v, 0.0f, 1.0f);
            }
            vs.ampB = vs.ampA;
            vs.midi = 60;
            if (filters)
            {
                vs.filterA.type = FilterType::Highpass;
                vs.filterA.cutoff = 9000.0f;
                vs.filterA.res = 0.7f;
                vs.filterA.srcMask = 8;
                vs.filterB.type = FilterType::Bandpass;
                vs.filterB.cutoff = 11000.0f;
                vs.filterB.res = 0.8f;
                vs.filterBActive = true;
                vs.filterSerial = true;
            }
            else
            {
                vs.filterA.type = FilterType::Off;
                vs.filterB.type = FilterType::Off;
                vs.filterBActive = false;
            }

            SynthEngine e;
            e.prepare (48000.0, 512);
            juce::AudioBuffer<float> buf (2, 512);
            e.noteOn (vs, juce::String ("noise-diag"), 1);
            double energy = 0.0;
            int count = 0;
            float peak = 0.0f;
            double early = 0.0;
            int earlyCount = 0;
            for (int b = 0; b < 20; ++b)
            {
                buf.clear();
                e.render (buf);
                for (int i = 0; i < 512; ++i)
                {
                    const float x = buf.getSample (0, i);
                    energy += (double) x * x;
                    peak = std::max (peak, std::abs (x));
                    if (b < 6) { early += (double) x * x; ++earlyCount; }
                    ++count;
                }
            }
            std::cout << "          peak=" << peak << " earlyRms=" << std::sqrt (early / std::max (1, earlyCount))
                      << " rms=" << std::sqrt (energy / std::max (1, count)) << "\n";
            return std::sqrt (energy / std::max (1, count));
        };
        const double noiseDry = runNoise (false);
        const double noiseHat = runNoise (true);
        std::cout << "          noise dry=" << noiseDry << " hat filters=" << noiseHat << "\n";
        check (noiseDry > 0.01, "noise-only patch is audible", noiseDry);

        // N.LVL modulation : ENV3 doit doser le bruit dans le domaine du
        // niveau (0..1), sans partir en saturation avec le boost des percussions.
        {
            auto renderNoiseLevel = [&] (bool modulated)
            {
                VoiceSpec vs = makeSpec();
                vs.osc1.type = OscType::Off; vs.osc1.level = 0.0f;
                vs.osc2.type = OscType::Off; vs.osc2.level = 0.0f;
                vs.sub.level = 0.0f;
                vs.noise.type = NoiseType::White;
                vs.noise.level = 0.20f;
                vs.noise.decay = 0.0f;
                vs.noise.freq = 6000.0f;
                vs.ampA.attack = 0.002f;
                vs.ampA.decay = 0.05f;
                vs.ampA.sustain = 1.0f;
                vs.ampA.release = 0.1f;
                vs.ampA.holdDuration = 0.3f;
                for (int i = 0; i < kEnvSamples; ++i)
                    vs.ampA.hold[(size_t) i] = 1.0f;
                vs.ampB = vs.ampA;
                vs.filterA.type = FilterType::Off;
                vs.filterB.type = FilterType::Off;
                vs.filterBActive = false;
                vs.env3.useShape = true;
                vs.env3.holdDuration = 0.3f;
                for (int i = 0; i < kEnvSamples; ++i)
                    vs.env3.hold[(size_t) i] = (float) i / (float) (kEnvSamples - 1);
                if (modulated)
                    vs.modSlots[0] = ModSlotSpec { SrcEnv3, DstNoiseLevel, 0.8f, 0.0f };

                SynthEngine e;
                e.prepare (48000.0, 512);
                juce::AudioBuffer<float> buf (2, 512);
                e.noteOn (vs, juce::String ("noise-mod"), 1);
                double energy = 0.0;
                int count = 0;
                for (int b = 0; b < 20; ++b)
                {
                    buf.clear();
                    e.render (buf);
                    for (int i = 0; i < 512; ++i)
                    {
                        const float x = buf.getSample (0, i);
                        energy += (double) x * x;
                        ++count;
                    }
                }
                return std::sqrt (energy / std::max (1, count));
            };
            const double baseLevel = renderNoiseLevel (false);
            const double modulated = renderNoiseLevel (true);
            std::cout << "          noise N.LVL base=" << baseLevel << " env3=" << modulated << "\n";
            check (modulated > baseLevel * 1.4 + 0.002,
                   "ENV3 can raise the noise level", modulated);
        }

        // La télémétrie doit transporter de vrais échantillons de bruit pour
        // l'affichage de la courbe NOISE.
        {
            VoiceSpec vs = makeSpec();
            vs.osc1.type = OscType::Off; vs.osc1.level = 0;
            vs.osc2.type = OscType::Off; vs.osc2.level = 0; vs.sub.level = 0;
            vs.noise.type = NoiseType::White;
            vs.noise.level = 0.9f; vs.noise.decay = 0.0f; vs.noise.freq = 5000.0f;
            vs.filterA.type = FilterType::Off; vs.filterB.type = FilterType::Off;
            vs.filterBActive = false;
            SynthEngine e;
            e.prepare (48000.0, 512);
            juce::AudioBuffer<float> buf (2, 512);
            e.noteOn (vs, juce::String ("noise-telemetry"), 1);
            buf.clear();
            e.render (buf);
            const auto snap = e.getSnapshot();
            float noisePeak = 0.0f;
            int noiseCount = 0;
            if (snap.voiceCount > 0)
            {
                noiseCount = snap.voices[0].noiseCount;
                for (int i = 0; i < noiseCount; ++i)
                    noisePeak = std::max (noisePeak, std::abs (snap.voices[0].noise[(size_t) i]));
            }
            std::cout << "          noise telemetry count=" << noiseCount
                      << " peak=" << noisePeak << "\n";
            check (noiseCount > 8 && noisePeak > 0.001f,
                   "noise telemetry streams samples", noisePeak);
        }

        // Cas exact d'une HIHAT générée : filtre A comb+ (masque OSC), bruit
        // non routé (dry), filtre B bandpass en série.
        {
            VoiceSpec vs = makeSpec();
            vs.osc1.type = OscType::Off; vs.osc1.level = 0;
            vs.osc2.type = OscType::Off; vs.osc2.level = 0; vs.sub.level = 0;
            vs.noise.type = NoiseType::White;
            vs.noise.level = 0.95f; vs.noise.decay = 0.05f; vs.noise.freq = 9000.0f;
            vs.ampA.attack = 0.002f; vs.ampA.decay = 0.06f;
            vs.ampA.sustain = 0.0f; vs.ampA.release = 0.04f;
            const float atk = vs.ampA.attack / (vs.ampA.attack + vs.ampA.decay);
            for (int i = 0; i < kEnvSamples; ++i)
            {
                const float t = (float) i / (float) (kEnvSamples - 1);
                const float v = t <= atk
                    ? (atk > 1.0e-5f ? t / atk : 1.0f)
                    : 1.0f + (vs.ampA.sustain - 1.0f) * curveTransform (CurveExp,
                            (t - atk) / std::max (1.0e-5f, 1.0f - atk));
                vs.ampA.hold[(size_t) i] = clampf (v, 0.0f, 1.0f);
            }
            vs.ampB = vs.ampA;
            vs.filterA.type = FilterType::CombPlus;
            vs.filterA.cutoff = 8565.0f; vs.filterA.res = 0.6f; vs.filterA.srcMask = 7;
            vs.filterB.type = FilterType::Bandpass;
            vs.filterB.cutoff = 11155.0f; vs.filterB.res = 0.7f; vs.filterB.srcMask = 0;
            vs.filterBActive = true; vs.filterSerial = true;
            vs.midi = 60;
            SynthEngine e; e.prepare (48000.0, 512);
            juce::AudioBuffer<float> buf (2, 512);
            e.noteOn (vs, juce::String ("hat-spec"), 1);
            double energy = 0.0; int count = 0; float peak = 0.0f;
            for (int b = 0; b < 20; ++b)
            {
                buf.clear(); e.render (buf);
                for (int i = 0; i < 512; ++i)
                {
                    const float x = buf.getSample (0, i);
                    energy += (double) x * x; peak = std::max (peak, std::abs (x)); ++count;
                }
            }
            const double rms = std::sqrt (energy / std::max (1, count));
            std::cout << "          hat generated spec peak=" << peak << " rms=" << rms << "\n";
            check (peak > 0.03, "generated HIHAT spec is audible", peak);
        }
    }

    std::cout << '\n' << (failures == 0 ? "ENGINE HOST MIDI TEST PASSED" : "ENGINE HOST MIDI TEST FAILED")
              << " (" << failures << " failure(s))\n";
    return failures == 0 ? 0 : 1;
}
