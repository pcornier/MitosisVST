#include "SynthEngine.h"

namespace mitosis
{

static void configureEnvState (Envelope& env, const EnvSpec& s)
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


static EnvSpec makeDefaultEnv (float attack, float decay, float sustain, float release)
{
    EnvSpec e;
    e.attack = attack;
    e.decay = decay;
    e.sustain = sustain;
    e.release = release;
    e.holdDuration = std::max (0.006f, attack + decay);
    e.releaseCurve = CurveExp;
    const float atkNorm = attack / std::max (0.0001f, attack + decay);
    for (int i = 0; i < kEnvSamples; ++i)
    {
        const float t = (float) i / (float) (kEnvSamples - 1);
        float v;
        if (t <= atkNorm)
            v = atkNorm > 0.0001f ? t / atkNorm : 1.0f;
        else
            v = 1.0f + (sustain - 1.0f) * curveTransform (CurveExp,
                    (t - atkNorm) / std::max (0.0001f, 1.0f - atkNorm));
        e.hold[(size_t) i] = clampf (v, 0.0f, 1.0f);
    }
    return e;
}

static VoiceSpec makeDefaultVoiceSpec()
{
    VoiceSpec s;
    s.osc1.type = OscType::Saw;
    s.osc1.level = 0.8f;
    s.osc1.wtPos = 0.5f;
    s.osc2.type = OscType::Off;
    s.sub.type = SubType::Sine;
    s.sub.octave = -1;
    s.noise.type = NoiseType::White;
    s.ampA = makeDefaultEnv (0.005f, 0.4f, 0.7f, 0.35f);
    s.ampB = makeDefaultEnv (0.005f, 0.4f, 0.4f, 0.3f);
    s.modEnv = makeDefaultEnv (0.01f, 0.3f, 0.0f, 0.2f);
    s.env3 = makeDefaultEnv (0.01f, 0.4f, 0.2f, 0.4f);
    s.filterA.type = FilterType::Lowpass;
    s.filterA.cutoff = 8000.0f;
    s.filterA.res = 1.0f;
    s.filterA.drive = 0.0f;
    s.filterA.srcMask = 7;
    s.filterB.type = FilterType::Off;
    s.filterBActive = false;
    s.filterSerial = true;
    s.filterMix = 0.5f;
    return s;
}

SynthEngine::SynthEngine() = default;
SynthEngine::~SynthEngine() = default;

void SynthEngine::prepare (double sampleRate, int maxBlockSize)
{
    sr = sampleRate;
    maxBlock = std::max (4096, maxBlockSize);
    for (auto& slot : slots)
    {
        if (! slot.voice)
            slot.voice = std::make_unique<Voice>();
        slot.voice->prepare (sr);
    }
    masterFx.prepare (sr, maxBlock);
    // Pre-allocate the event queue so a UI noteOn/master push never allocates
    // while holding the lock the audio thread also takes.
    pendingEvents.reserve (512);
    incomingEvents.reserve (512);
    lfo1Buf.assign ((size_t) maxBlock, 0.0f);
    lfo2Buf.assign ((size_t) maxBlock, 0.0f);
    gEnvABuf.assign ((size_t) maxBlock, 0.0f);
    gEnvBBuf.assign ((size_t) maxBlock, 0.0f);
    gEnv2Buf.assign ((size_t) maxBlock, 0.0f);
    gEnv3Buf.assign ((size_t) maxBlock, 0.0f);
    scopeRing.fill (0.0f);
    scopeWrite = 0;
    reset();
    if (! hasTemplate)
    {
        lastTemplate = makeDefaultVoiceSpec();
        hasTemplate = true;
    }
}

void SynthEngine::reset()
{
    for (auto& slot : slots)
    {
        if (slot.voice) { slot.voice->kill(); slot.voice->setVoiceId (0); }
        slot.id = 0;
        slot.startAt = 0;
        slot.releaseAt = -1;
        slot.pendingGlobal = false;
    }
    {
        const juce::SpinLock::ScopedLockType lock (eventLock);
        pendingEvents.clear();
        incomingEvents.clear();
    }
    for (auto& l : lfoRuntime)
    {
        l = {};
        l.fadeGain = 1.0f;
    }
    gEnvA.kill(); gEnvB.kill(); gEnv2.kill(); gEnv3.kill();
    samplePos = 0;
    activeVoiceCount.store (0);
    heldNotes.fill (false);
    sustainedNotes.fill (false);
    sustainDown = false;

    for (auto& r : hostRoots) { r = {}; }
    monoRoot = -1;
    monoVoiceCount = 0;
    monoSpec.reset();
    monoVoiceIds.fill (0);
    monoNotes.fill (0);
    arpRunning = false;
    arpNextSample = 0;
    arpCursor = 0;
    arpLastMidi = -1;
    arpNoteCount = 0;
    arpLastSignature.clear();
    hostOrderCounter = 0;
    hostSustain = false;
    hostSustained.fill (false);
    masterFx.reset();
    scopeRing.fill (0.0f);
    scopeWrite = 0;
}

void SynthEngine::pushEvent (Event&& e)
{
    const juce::SpinLock::ScopedLockType lock (eventLock);
    pendingEvents.push_back (std::move (e));
}

void SynthEngine::noteOn (const VoiceSpec& spec, const juce::String&, int voiceId)
{
    Event e;
    e.type = EventType::NoteOn;
    e.spec = spec;
    e.voiceId = voiceId;
    pushEvent (std::move (e));
}

void SynthEngine::noteOff (int voiceId, bool immediate)
{
    Event e;
    e.type = EventType::NoteOff;
    e.voiceId = voiceId;
    e.immediate = immediate;
    pushEvent (std::move (e));
}

void SynthEngine::retune (int voiceId, int midi, float glideSeconds)
{
    Event e;
    e.type = EventType::Retune;
    e.voiceId = voiceId;
    e.midi = midi;
    e.glide = glideSeconds;
    pushEvent (std::move (e));
}

void SynthEngine::glideFrom (int voiceId, int fromMidi, float glideSeconds)
{
    Event e;
    e.type = EventType::Glide;
    e.voiceId = voiceId;
    e.midi = fromMidi;
    e.glide = glideSeconds;
    pushEvent (std::move (e));
}

void SynthEngine::panic()
{
    Event e;
    e.type = EventType::Panic;
    pushEvent (std::move (e));
}

void SynthEngine::setMasterSpec (const MasterSpec& spec)
{
    masterFx.updateReverbImpulse (spec.reverb);
    Event e;
    e.type = EventType::Master;
    e.master = spec;
    pushEvent (std::move (e));
}

void SynthEngine::setMasterFade (float target, float seconds)
{
    masterFadeTarget.store (juce::jlimit (0.0f, 1.0f, target), std::memory_order_relaxed);
    const float t = std::max (0.001f, seconds);
    const float coeff = 1.0f - std::exp (-1.0f / (t * (float) sr));
    masterFadeCoeff.store (coeff, std::memory_order_relaxed);
}

void SynthEngine::setTemplate (const VoiceSpec& spec)
{
    Event e;
    e.type = EventType::Template;
    e.spec = spec;
    pushEvent (std::move (e));
}

void SynthEngine::setPitchBend (float norm, float rangeSemitones, bool exponential)
{
    pitchBendNorm.store (std::max (-1.0f, std::min (1.0f, norm)));
    pitchBendRange.store (rangeSemitones);
    pitchBendExp.store (exponential);
}

void SynthEngine::setLiveWtPos (int role, float value)
{
    Event e;
    e.type = EventType::LiveWtPos;
    e.wtRole = role;
    e.wtValue = value;
    pushEvent (std::move (e));
}

void SynthEngine::loadFactoryWavetables (const void* data, size_t size)
{
    bank.loadFactory (data, size);
}

void SynthEngine::addWavetable (const std::string& name, int frameSize, int frameCount,
                                const std::vector<float>& data)
{
    if (frameSize < 2 || frameCount < 1 || data.size() < (size_t) frameSize * (size_t) frameCount)
        return;
    auto wt = std::make_shared<Wavetable>();
    wt->name = name;
    wt->frameSize = frameSize;
    wt->frameCount = frameCount;
    wt->data = data;
    bank.addOrReplace (std::move (wt));
}

SynthEngine::Slot* SynthEngine::findSlotById (int id)
{
    for (auto& slot : slots)
        if (slot.id == id && slot.voice && slot.voice->isActive())
            return &slot;
    return nullptr;
}

SynthEngine::Slot* SynthEngine::findFreeSlot()
{
    for (auto& slot : slots)
        if (! slot.voice || ! slot.voice->isActive() || slot.voice->isFinished())
            return &slot;
    for (auto& slot : slots)
        if (slot.voice->isReleasing())
            return &slot;
    Slot* oldest = &slots[0];
    for (auto& slot : slots)
        if (slot.startAt < oldest->startAt)
            oldest = &slot;
    if (oldest->voice) oldest->voice->kill();
    return oldest;
}

void SynthEngine::startVoice (Event& e)
{
    Slot* slot = findFreeSlot();
    if (! slot || ! slot->voice) return;

    slot->spec = std::move (e.spec);
    slot->id = e.voiceId;
    const auto& spec = slot->spec;
    slot->startAt = samplePos + (int64_t) std::llround ((double) std::max (0.0f, spec.delaySec) * sr);
    slot->releaseAt = spec.autoReleaseSec >= 0.0f
        ? slot->startAt + (int64_t) std::llround ((double) spec.autoReleaseSec * sr)
        : -1;
    slot->pendingGlobal = true;

    const auto wtA = spec.osc1.wavetable.empty() ? bank.getDefault() : bank.get (spec.osc1.wavetable);
    const auto wtB = spec.osc2.wavetable.empty() ? wtA : bank.get (spec.osc2.wavetable);
    slot->voice->setVoiceId (e.voiceId);
    slot->voice->start (spec, spec.midi, spec.velocity, wtA, wtB, slot->startAt);

    lastTemplate = spec;
    // The template is used by host MIDI when the editor is closed: strip the
    // per-note scheduling fields (an ARP note must not make every later note
    // auto-release after its step duration).
    lastTemplate.autoReleaseSec = -1.0f;
    lastTemplate.delaySec = 0.0f;
    lastTemplate.velocity = 1.0f;
    lastTemplate.midi = 60;
    lastTemplate.key.clear();
    hasTemplate = true;
}

void SynthEngine::triggerGlobalEnvelopes (const VoiceSpec& spec)
{
    configureEnvState (gEnvA, spec.ampA);
    configureEnvState (gEnvB, spec.ampB);
    configureEnvState (gEnv2, spec.modEnv);
    configureEnvState (gEnv3, spec.env3);
    gEnvA.trigger();
    gEnvB.trigger();
    gEnv2.trigger();
    gEnv3.trigger();
}

void SynthEngine::releaseGlobalEnvelopes()
{
    auto release = [] (Envelope& env)
    {
        if (! env.active) return;
        env.releaseTime = 0.12f;
        env.releaseCurve = CurveExp;
        env.release();
    };
    release (gEnvA); release (gEnvB); release (gEnv2); release (gEnv3);
}

void SynthEngine::processEvents()
{
    {
        const juce::SpinLock::ScopedLockType lock (eventLock);
        incomingEvents.swap (pendingEvents);
    }

    for (auto& e : incomingEvents)
    {
        switch (e.type)
        {
            case EventType::NoteOn:
                startVoice (e);
                break;
            case EventType::NoteOff:
                if (auto* slot = findSlotById (e.voiceId))
                {
                    if (e.immediate) slot->voice->fastRelease();
                    else slot->voice->release();
                    slot->releaseAt = -1;
                }
                break;
            case EventType::Retune:
                if (auto* slot = findSlotById (e.voiceId))
                    slot->voice->retune (e.midi, e.glide);
                break;
            case EventType::Glide:
                if (auto* slot = findSlotById (e.voiceId))
                    slot->voice->glideFrom (e.midi, e.glide);
                break;
            case EventType::Panic:
                for (auto& slot : slots)
                    if (slot.voice) { slot.voice->kill(); slot.id = 0; slot.releaseAt = -1; }
                releaseGlobalEnvelopes();
                heldNotes.fill (false);
                sustainedNotes.fill (false);
                sustainDown = false;
                hostAllNotesOff();
                break;
            case EventType::Master:
                currentMaster = e.master;
                lfo1Spec = e.master.lfo1;
                lfo2Spec = e.master.lfo2;
                break;
            case EventType::Template:
                lastTemplate = e.spec;
                hasTemplate = true;
                break;
            case EventType::LiveWtPos:
                for (auto& slot : slots)
                    if (slot.voice && slot.voice->isActive())
                        slot.voice->setLiveWtPos (e.wtRole, e.wtValue);
                break;
        }
    }
    incomingEvents.clear();
}

void SynthEngine::applyPatchAutomation (const MasterAutomation& a)
{
    const bool all = a.patchId.empty();
    for (auto& slot : slots)
        if (slot.voice && slot.voice->isActive()
            && (all || slot.voice->getPatchId() == a.patchId))
            slot.voice->applyPatchAutomation (a);

    if (all || lastTemplate.patchId == a.patchId)
    {
        lastTemplate.filterA.cutoff = clampf (a.patchCutoff, 20.0f, 20000.0f);
        lastTemplate.filterA.res = clampf (a.patchRes, 0.4f, 24.0f);
        lastTemplate.filterA.drive = clampf (a.patchDrive, 0.0f, 0.8f);
        lastTemplate.osc1.level = clampf (a.patchOsc1Level, 0.0f, 1.0f);
        lastTemplate.osc2.level = clampf (a.patchOsc2Level, 0.0f, 1.0f);
        lastTemplate.sub.level = clampf (a.patchSubLevel, 0.0f, 1.0f);
        lastTemplate.noise.level = clampf (a.patchNoiseLevel, 0.0f, 1.0f);
        lastTemplate.osc1.wtPos = clampf (a.patchWtPos, 0.0f, 1.0f);
        lastTemplate.ampA.attack = a.patchAttack;
        lastTemplate.ampA.decay = a.patchDecay;
        lastTemplate.ampA.sustain = a.patchSustain;
        lastTemplate.ampA.release = a.patchRelease;
        lastTemplate.filterB.cutoff = clampf (a.patchFilter2Cutoff, 20.0f, 20000.0f);
        lastTemplate.filterB.res = clampf (a.patchFilter2Res, 0.4f, 24.0f);
        lastTemplate.filterB.drive = clampf (a.patchFilter2Drive, 0.0f, 0.8f);
        lastTemplate.filterB.keytrack = clampf (a.patchFilter2Keytrack, 0.0f, 1.0f);
    }
}

void SynthEngine::prepareBlockBuffers (int n)
{
    if ((int) lfo1Buf.size() < n) lfo1Buf.resize ((size_t) n);
    if ((int) lfo2Buf.size() < n) lfo2Buf.resize ((size_t) n);
    if ((int) gEnvABuf.size() < n) gEnvABuf.resize ((size_t) n);
    if ((int) gEnvBBuf.size() < n) gEnvBBuf.resize ((size_t) n);
    if ((int) gEnv2Buf.size() < n) gEnv2Buf.resize ((size_t) n);
    if ((int) gEnv3Buf.size() < n) gEnv3Buf.resize ((size_t) n);
}

float SynthEngine::lfoRateFor (int idx, const float* envA, const float* envB,
                               const float* env2, const float* env3) const
{
    const LfoSpec& spec = idx == 2 ? lfo2Spec : lfo1Spec;
    const int dst = idx == 2 ? DstLfo2Rate : DstLfoRate;
    const float base = std::max (0.01f, spec.rate);
    const float span = std::log (48.0f / 0.01f);
    const float baseNorm = std::log (base / 0.01f) / span;
    const float loNorm = std::log (0.1f / 0.01f) / span;

    float norm = baseNorm;
    for (auto& slot : currentMaster.modSlots)
    {
        if (slot.dst != dst || std::abs (slot.amount) < 0.001f) continue;
        const int src = std::max (0, std::min (5, slot.src));
        const float value = src == SrcEnvA ? envA[0] : src == SrcEnvB ? envB[0]
                          : src == SrcEnv2 ? env2[0] : src == SrcEnv3 ? env3[0]
                          : src == SrcLfo1 ? lfo1Buf[0] : lfo2Buf[0];
        const float modSpan = slot.amount >= 0.0f
            ? std::max (0.0f, 1.0f - baseNorm)
            : std::max (0.0f, baseNorm - loNorm);
        norm += slot.amount * modSpan * (slot.offset + value);
    }
    norm = clampf (norm, 0.0f, 1.0f);
    return 0.01f * std::pow (48.0f / 0.01f, norm);
}

void SynthEngine::renderLfos (int n, float* lfo1, float* lfo2)
{
    for (int idx = 0; idx < 2; ++idx)
    {
        auto& rt = lfoRuntime[(size_t) idx];
        const LfoSpec& spec = idx == 2 ? lfo2Spec : lfo1Spec;
        const float rate = lfoRateFor (idx == 0 ? 1 : 2, gEnvABuf.data(), gEnvBBuf.data(),
                                       gEnv2Buf.data(), gEnv3Buf.data());
        const float fade = std::max (0.0f, spec.fade);
        const float phaseOffset = clampf (spec.phase, 0.0f, 1.0f);
        const bool random = spec.type == LfoType::Random;

        for (int i = 0; i < n; ++i)
        {
            if (fade > 0.001f)
            {
                rt.fadePos += (float) (1.0 / sr);
                rt.fadeGain = clampf (rt.fadePos / fade, 0.0f, 1.0f);
            }
            else
            {
                rt.fadeGain = 1.0f;
            }

            if (random)
            {
                if (rt.historyCount == 0)
                {
                    rt.randomCurrent = lfoRandom.nextFloat() * 2.0f - 1.0f;
                    rt.randomNext = lfoRandom.nextFloat() * 2.0f - 1.0f;
                    rt.history[(size_t) rt.historyCount++] = rt.randomCurrent;
                }
                const float v = spec.randHold
                    ? rt.randomCurrent
                    : rt.randomCurrent + (rt.randomNext - rt.randomCurrent)
                        * (0.5f - 0.5f * std::cos ((float) kPi * (float) rt.phase));
                (idx == 0 ? lfo1 : lfo2)[i] = v * rt.fadeGain;
            }
            else if (spec.type == LfoType::Step)
            {
                const int nSteps = std::max (1, std::min (16, spec.stepCount));
                double p = rt.phase + phaseOffset;
                p -= std::floor (p);
                const int si = std::min (nSteps - 1, (int) (p * (double) nSteps));
                (idx == 0 ? lfo1 : lfo2)[i] = clampf (spec.steps[(size_t) si], -1.0f, 1.0f) * rt.fadeGain;
            }
            else
            {
                (idx == 0 ? lfo1 : lfo2)[i] = lfoShape ((int) spec.type, rt.phase + phaseOffset) * rt.fadeGain;
            }

            rt.phase += (double) rate / sr;
            if (rt.phase >= 1.0)
            {
                rt.phase -= std::floor (rt.phase);
                if (random)
                {
                    rt.randomCurrent = rt.randomNext;
                    rt.randomNext = lfoRandom.nextFloat() * 2.0f - 1.0f;
                    for (int k = 0; k < 15; ++k) rt.history[(size_t) k] = rt.history[(size_t) k + 1];
                    rt.history[15] = rt.randomCurrent;
                    rt.historyCount = std::min (16, rt.historyCount + 1);
                }
            }
        }
    }
}

void SynthEngine::renderGlobalEnvelopes (int n, float* envA, float* envB, float* env2, float* env3)
{
    const float dt = (float) (1.0 / sr);
    for (int i = 0; i < n; ++i)
    {
        envA[i] = gEnvA.advance (dt);
        envB[i] = gEnvB.advance (dt);
        env2[i] = gEnv2.advance (dt);
        env3[i] = gEnv3.advance (dt);
    }
}

void SynthEngine::updateScope (const juce::AudioBuffer<float>& buffer, int n)
{
    const auto* l = buffer.getReadPointer (0);
    const auto* r = buffer.getNumChannels() > 1 ? buffer.getReadPointer (1) : l;
    for (int i = 0; i < n; ++i)
    {
        const float m = (l[i] + r[i]) * 0.5f;
        scopeRing[(size_t) (scopeWrite & 1023)] = m;
        ++scopeWrite;
    }

    const juce::SpinLock::ScopedLockType lock (telemetryLock);
    for (int j = 0; j < 512; ++j)
    {
        const int idx = (scopeWrite - 1024 + j * 2 + 2048) & 1023;
        snapshot.scope[(size_t) j] = scopeRing[(size_t) idx];
    }
    snapshot.peakL = masterFx.getPeakL();
    snapshot.peakR = masterFx.getPeakR();
    snapshot.lfo1 = lfo1Buf.empty() ? 0.0f : lfo1Buf[(size_t) std::max (0, n - 1)];
    snapshot.lfo2 = lfo2Buf.empty() ? 0.0f : lfo2Buf[(size_t) std::max (0, n - 1)];
    snapshot.lfo1Phase = (float) lfoRuntime[0].phase;
    snapshot.lfo2Phase = (float) lfoRuntime[1].phase;

    auto copyHistory = [] (const LfoRuntime& rt, std::array<float, 16>& out)
    {
        const int count = std::max (0, std::min (16, rt.historyCount));
        for (int i = 0; i < count; ++i)
            out[(size_t) i] = rt.history[(size_t) (16 - count + i)];
    };
    copyHistory (lfoRuntime[0], snapshot.rand1);
    copyHistory (lfoRuntime[1], snapshot.rand2);
    snapshot.rand1Count = lfoRuntime[0].historyCount;
    snapshot.rand2Count = lfoRuntime[1].historyCount;

    snapshot.voiceCount = 0;
    for (auto& slot : slots)
    {
        if (! slot.voice || ! slot.voice->isActive() || snapshot.voiceCount >= 16) continue;
        auto& vi = snapshot.voices[(size_t) snapshot.voiceCount++];
        const auto t = slot.voice->getTelemetry();
        vi.id = slot.id;
        vi.midi = slot.voice->getMidi();
        vi.envA = t.envA; vi.envB = t.envB; vi.env2 = t.env2; vi.env3 = t.env3;
        vi.gain = t.gain;
        vi.noise = t.noise; vi.noiseCount = t.noiseCount;
        vi.released = slot.voice->isReleasing();
    }
}

void SynthEngine::render (juce::AudioBuffer<float>& buffer)
{
    renderInternal (buffer, nullptr);
}

void SynthEngine::render (juce::AudioBuffer<float>& buffer, const MasterAutomation& automation)
{
    renderInternal (buffer, &automation);
}

void SynthEngine::renderInternal (juce::AudioBuffer<float>& buffer, const MasterAutomation* automation)
{
    const int n = buffer.getNumSamples();
    if (n <= 0) return;
    buffer.clear();
    processEvents();

    if (automation != nullptr)
    {
        currentMaster.gain = automation->gain;
        currentMaster.chorus.mix = automation->chorusMix;
        currentMaster.phaser.mix = automation->phaserMix;
        currentMaster.delay.mix = automation->delayMix;
        currentMaster.reverb.mix = automation->reverbMix;
        currentMaster.sat.drive = automation->satDrive;
        currentMaster.sat.mix = automation->satMix;
        currentMaster.eq.low = automation->eqLow;
        currentMaster.eq.mid = automation->eqMid;
        currentMaster.eq.high = automation->eqHigh;
        currentMaster.comp.threshold = automation->compThreshold;
        currentMaster.comp.ratio = automation->compRatio;
        currentMaster.comp.makeupDb = automation->compMakeup;
        currentMaster.width.amount = automation->widthAmount;
        applyPatchAutomation (*automation);
    }

    prepareBlockBuffers (n);

    // Trigger global envelopes / LFO retriggers for notes that start in this
    // block. They start at the block boundary; the per-note sub-block offset is
    // applied when the voice itself is rendered.
    for (auto& slot : slots)
    {
        if (! slot.voice || ! slot.voice->isActive()) continue;
        if (slot.pendingGlobal && slot.startAt < samplePos + n)
        {
            slot.pendingGlobal = false;
            triggerGlobalEnvelopes (slot.spec);
            for (int idx = 0; idx < 2; ++idx)
            {
                const LfoSpec& ls = idx == 0 ? lfo1Spec : lfo2Spec;
                if (ls.retrigger)
                {
                    auto& rt = lfoRuntime[(size_t) idx];
                    rt.phase = 0.0;
                    rt.fadePos = 0.0f;
                    rt.fadeGain = ls.fade > 0.001f ? 0.0f : 1.0f;
                    rt.randomCurrent = lfoRandom.nextFloat() * 2.0f - 1.0f;
                    rt.randomNext = lfoRandom.nextFloat() * 2.0f - 1.0f;
                    rt.historyCount = 0;
                }
            }
        }
    }

    renderGlobalEnvelopes (n, gEnvABuf.data(), gEnvBBuf.data(), gEnv2Buf.data(), gEnv3Buf.data());
    renderLfos (n, lfo1Buf.data(), lfo2Buf.data());

    const float norm = pitchBendNorm.load();
    const float shaped = pitchBendExp.load()
        ? (norm < 0.0f ? -1.0f : 1.0f) * std::pow (std::abs (norm), 2.0f)
        : norm;
    const float bendCents = shaped * pitchBendRange.load() * 100.0f;

    int active = 0;
    for (auto& slot : slots)
    {
        if (! slot.voice || ! slot.voice->isActive()) continue;
        if (slot.startAt < samplePos + n)
        {
            const int offset = (int) std::max ((int64_t) 0, slot.startAt - samplePos);
            const int count = n - offset;
            if (count > 0)
                slot.voice->render (buffer, offset, count, lfo1Buf.data() + offset,
                                    lfo2Buf.data() + offset, bendCents, 0.0f);
        }
        if (slot.releaseAt >= 0 && samplePos + n >= slot.releaseAt)
        {
            slot.voice->release();
            slot.releaseAt = -1;
        }
        if (slot.voice->isActive() && ! slot.voice->isReleasing())
            ++active;
    }

    // Safety net: never let a NaN/Inf from one voice poison the master FX
    // (reverb/delay/compressor states) and mute the engine permanently.
    for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
    {
        auto* d = buffer.getWritePointer (ch);
        for (int i = 0; i < n; ++i)
            if (! std::isfinite (d[i])) d[i] = 0.0f;
    }

    masterFx.process (buffer, currentMaster, gEnvABuf.data(), gEnvBBuf.data(),
                      gEnv2Buf.data(), gEnv3Buf.data(), lfo1Buf.data(), lfo2Buf.data());

    // Fondu maître court : les changements de master FX / paramètres hôte
    // surviennent pendant que le gain est à zéro, sans clic audible.
    const float fadeTarget = masterFadeTarget.load (std::memory_order_relaxed);
    if (fadeTarget < 0.999f || masterFadeGain < 0.999f)
    {
        const float coeff = masterFadeCoeff.load (std::memory_order_relaxed);
        const int channels = std::min (2, buffer.getNumChannels());
        if (channels > 0)
        {
            auto* l = buffer.getWritePointer (0);
            auto* r = channels > 1 ? buffer.getWritePointer (1) : l;
            for (int i = 0; i < n; ++i)
            {
                masterFadeGain += (fadeTarget - masterFadeGain) * coeff;
                l[i] *= masterFadeGain;
                if (r != l) r[i] *= masterFadeGain;
            }
            if (fadeTarget > 0.999f && masterFadeGain > 0.999f)
                masterFadeGain = 1.0f;
        }
    }

    for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
    {
        auto* d = buffer.getWritePointer (ch);
        for (int i = 0; i < n; ++i)
            if (! std::isfinite (d[i])) d[i] = 0.0f;
    }

    samplePos += n;
    for (auto& slot : slots)
        if (slot.voice && slot.voice->isFinished())
        {
            slot.voice->kill();
            slot.id = 0;
            slot.releaseAt = -1;
            slot.pendingGlobal = false;
        }

    activeVoiceCount.store (active);
    if (active == 0 && (gEnvA.active || gEnvB.active || gEnv2.active || gEnv3.active))
        releaseGlobalEnvelopes();

    updateScope (buffer, n);
}

SynthEngine::Snapshot SynthEngine::getSnapshot() const
{
    const juce::SpinLock::ScopedLockType lock (telemetryLock);
    return snapshot;
}

void SynthEngine::handleMidiDirect (const juce::MidiBuffer& midi)
{
    for (const auto metadata : midi)
    {
        const auto msg = metadata.getMessage();
        if (msg.isNoteOn())
        {
            if (! hasTemplate) continue;
            const int note = msg.getNoteNumber();
            const float vel = msg.getFloatVelocity();
            heldNotes[(size_t) note] = true;
            VoiceSpec spec = lastTemplate;
            spec.midi = note;
            spec.velocity = std::max (0.05f, std::min (1.0f, vel));
            spec.delaySec = 0.0f;
            spec.autoReleaseSec = -1.0f;
            spec.key = std::to_string (note);
            noteOn (spec, juce::String (note), ++directVoiceId);
        }
        else if (msg.isNoteOff())
        {
            const int note = msg.getNoteNumber();
            heldNotes[(size_t) note] = false;
            if (sustainDown)
            {
                sustainedNotes[(size_t) note] = true;
                continue;
            }
            for (auto& slot : slots)
                if (slot.voice && slot.voice->isActive() && ! slot.voice->isReleasing()
                    && slot.voice->getMidi() == note)
                    noteOff (slot.id, false);
        }
        else if (msg.isPitchWheel())
        {
            const float norm = (float) (msg.getPitchWheelValue() - 8192) / 8192.0f;
            setPitchBend (norm, pitchBendRange.load(), pitchBendExp.load());
        }
        else if (msg.isController())
        {
            const int cc = msg.getControllerNumber();
            if (cc == 64)
            {
                const bool down = msg.getControllerValue() >= 64;
                if (sustainDown && ! down)
                {
                    sustainDown = false;
                    for (int i = 0; i < 128; ++i)
                        if (sustainedNotes[(size_t) i])
                        {
                            sustainedNotes[(size_t) i] = false;
                            for (auto& slot : slots)
                                if (slot.voice && slot.voice->isActive() && ! slot.voice->isReleasing()
                                    && slot.voice->getMidi() == i)
                                    noteOff (slot.id, false);
                        }
                }
                else
                {
                    sustainDown = down;
                }
            }
            else if (cc == 120 || cc == 123)
            {
                panic();
            }
        }
    }
}

} // namespace mitosis

namespace mitosis
{
//==============================================================================
// Native host MIDI performance engine
//==============================================================================
SynthEngine::HostRoot* SynthEngine::findHostRoot (int note)
{
    for (auto& r : hostRoots)
        if (r.active && r.root == note)
            return &r;
    return nullptr;
}

SynthEngine::HostRoot* SynthEngine::addHostRoot (int note, int baseMidi, float velocity,
                                                 std::shared_ptr<const VoiceSpec> spec,
                                                 const PerfSettings& perf)
{
    HostRoot* freeSlot = nullptr;
    for (auto& r : hostRoots)
        if (! r.active) { freeSlot = &r; break; }
    if (freeSlot == nullptr)
    {
        freeSlot = &hostRoots[0];
        stopHostRoot (*freeSlot, true);
    }
    freeSlot->active = true;
    freeSlot->arp = false;
    freeSlot->root = note;
    freeSlot->baseMidi = baseMidi;
    freeSlot->arpBaseMidi = note;
    freeSlot->order = ++hostOrderCounter;
    freeSlot->velocity = velocity;
    freeSlot->spec = std::move (spec);
    freeSlot->perf = perf;
    freeSlot->voiceCount = 0;
    freeSlot->voiceIds.fill (0);
    freeSlot->notes.fill (0);
    return freeSlot;
}

void SynthEngine::removeHostRoot (HostRoot& root)
{
    root.active = false;
    root.arp = false;
    root.spec.reset();
    root.voiceCount = 0;
}

void SynthEngine::stopHostRoot (HostRoot& root, bool immediate)
{
    for (int i = 0; i < root.voiceCount; ++i)
        if (auto* slot = findSlotById (root.voiceIds[(size_t) i]))
        {
            if (immediate) slot->voice->fastRelease();
            else slot->voice->release();
            slot->releaseAt = -1;
        }
    root.voiceCount = 0;
}

void SynthEngine::hostStopMonoGroup (bool immediate)
{
    for (int i = 0; i < monoVoiceCount; ++i)
        if (auto* slot = findSlotById (monoVoiceIds[(size_t) i]))
        {
            if (immediate) slot->voice->fastRelease();
            else slot->voice->release();
            slot->releaseAt = -1;
        }
    monoVoiceCount = 0;
    monoRoot = -1;
    monoSpec.reset();
    monoVoiceIds.fill (0);
    monoNotes.fill (0);
}

void SynthEngine::hostStartMonoGroup (int root, int baseMidi, float velocity,
                                      std::shared_ptr<const VoiceSpec> spec,
                                      const PerfSettings&,
                                      int previousRoot, int64_t offset)
{
    hostStopMonoGroup (true);
    std::array<int, 8> notes {};
    int count = 0;
    if (m_currentHostPerf != nullptr && m_currentHostPerf->mode == 2)
    {
        notes[count++] = baseMidi;
    }
    else if (m_currentHostPerf != nullptr && m_currentHostPerf->chordEnabled)
    {
        int n = 0;
        const auto intervals = chordIntervals (m_currentHostPerf->chordType, n);
        for (int i = 0; i < n; ++i)
            notes[(size_t) count++] = std::max (0, std::min (127, baseMidi + intervals[(size_t) i]));
    }
    else
    {
        notes[count++] = baseMidi;
    }

    const float delay = (float) ((double) offset / sr);
    for (int i = 0; i < count; ++i)
    {
        Event e;
        e.type = EventType::NoteOn;
        e.spec = *spec;
        e.spec.midi = notes[(size_t) i];
        e.spec.velocity = velocity;
        e.spec.delaySec = delay;
        e.spec.autoReleaseSec = -1.0f;
        e.voiceId = ++nextHostVoiceId;
        e.spec.key = std::to_string (e.voiceId);
        startVoice (e);
        monoVoiceIds[(size_t) i] = e.voiceId;
        monoNotes[(size_t) i] = notes[(size_t) i];
    }
    monoVoiceCount = count;
    monoRoot = root;
    monoSpec = std::move (spec);

    if (previousRoot >= 0 && monoSpec != nullptr && monoSpec->glide > 0.0005f)
        for (int i = 0; i < monoVoiceCount; ++i)
            if (auto* slot = findSlotById (monoVoiceIds[(size_t) i]))
                slot->voice->glideFrom (previousRoot, monoSpec->glide);
}

void SynthEngine::hostRetuneMonoGroup (int root, int baseMidi,
                                       std::shared_ptr<const VoiceSpec> spec)
{
    std::array<int, 8> notes {};
    int count = 0;
    if (m_currentHostPerf != nullptr && m_currentHostPerf->mode == 2)
    {
        notes[count++] = baseMidi;
    }
    else if (m_currentHostPerf != nullptr && m_currentHostPerf->chordEnabled)
    {
        int n = 0;
        const auto intervals = chordIntervals (m_currentHostPerf->chordType, n);
        for (int i = 0; i < n; ++i)
            notes[(size_t) count++] = std::max (0, std::min (127, baseMidi + intervals[(size_t) i]));
    }
    else
    {
        notes[count++] = baseMidi;
    }

    if (count != monoVoiceCount)
    {
        hostStartMonoGroup (root, baseMidi, 1.0f, spec, PerfSettings {}, monoRoot, 0);
        return;
    }

    for (int i = 0; i < count; ++i)
        if (auto* slot = findSlotById (monoVoiceIds[(size_t) i]))
            slot->voice->retune (notes[(size_t) i], spec != nullptr ? spec->glide : 0.0f);

    monoNotes = notes;
    monoRoot = root;
    monoSpec = std::move (spec);
}

const ArpSeq* SynthEngine::findArpSeq (const PerformanceState& perf, const std::string& id) const
{
    if (id.empty()) return nullptr;
    for (auto& seq : perf.arpSequences)
        if (seq.id == id) return &seq;
    return nullptr;
}

void SynthEngine::hostNoteOn (int note, float velocity, int64_t offset, const PerformanceState& perf)
{
    velocity = std::max (0.05f, std::min (1.0f, velocity));
    if (auto* existing = findHostRoot (note))
    {
        hostSustained[(size_t) std::max (0, std::min (127, note))] = false;
        if (existing->arp)
        {
            removeHostRoot (*existing);
        }
        else
        {
            if (perf.voiceMode != 0 && note == monoRoot) hostStopMonoGroup (true);
            stopHostRoot (*existing, true);
            removeHostRoot (*existing);
        }
    }

    std::shared_ptr<const VoiceSpec> spec;
    int baseMidi = note;
    PerfSettings ps;
    if (perf.mode == 1)
    {
        if (perf.activeSlot < 0 || perf.activeSlot >= 12) return;
        const auto& patch = perf.vault[(size_t) perf.activeSlot];
        if (! patch.valid) return;
        spec = patch.spec; baseMidi = note; ps = patch.perf;
    }
    else if (perf.mode == 2)
    {
        const int slot = ((note % 12) + 12) % 12;
        const auto& patch = perf.vault[(size_t) slot];
        if (! patch.valid) return;
        // En KIT, chaque note peut utiliser un patch différent : le spec du
        // slot fait foi, l'automation hôte (un seul patch) ne doit pas l'écraser.
        auto kitSpec = std::make_shared<VoiceSpec> (*patch.spec);
        kitSpec->uiOwned = true;
        spec = kitSpec;
        baseMidi = patch.playMidi; ps = patch.perf;
    }
    else
    {
        if (! perf.breeder.valid) return;
        spec = perf.breeder.spec; baseMidi = note; ps = perf.breeder.perf;
    }
    if (spec == nullptr) return;

    m_currentHostPerf = &perf;
    HostRoot* root = addHostRoot (note, baseMidi, velocity, spec, ps);
    if (root == nullptr) return;

    if (ps.arpEnabled)
    {
        root->arp = true;
        if (! arpRunning)
        {
            arpRunning = true;
            arpNextSample = samplePos + offset;
            arpCursor = 0;
            arpLastMidi = -1;
        }
        return;
    }

    if (perf.voiceMode == 0)
    {
        std::array<int, 8> notes {};
        int count = 0;
        if (perf.mode == 2)
        {
            notes[count++] = baseMidi;
        }
        else if (perf.chordEnabled)
        {
            int n = 0;
            const auto intervals = chordIntervals (perf.chordType, n);
            for (int i = 0; i < n; ++i)
                notes[(size_t) count++] = std::max (0, std::min (127, baseMidi + intervals[(size_t) i]));
        }
        else
        {
            notes[count++] = baseMidi;
        }

        const float delay = (float) ((double) offset / sr);
        for (int i = 0; i < count; ++i)
        {
            Event e;
            e.type = EventType::NoteOn;
            e.spec = *spec;
            e.spec.midi = notes[(size_t) i];
            e.spec.velocity = velocity;
            e.spec.delaySec = delay;
            e.spec.autoReleaseSec = -1.0f;
            e.voiceId = ++nextHostVoiceId;
            e.spec.key = std::to_string (e.voiceId);
            startVoice (e);
            root->voiceIds[(size_t) i] = e.voiceId;
            root->notes[(size_t) i] = notes[(size_t) i];
        }
        root->voiceCount = count;
    }
    else
    {
        const int previous = monoRoot;
        const bool wasHeld = previous >= 0 && monoVoiceCount > 0;
        // LEGATO ONLY (ou mode LEGATO) : une note jouée pendant une autre
        // réaccorde la voix sans relancer les enveloppes.
        const bool shouldRetrigger = perf.voiceMode == 1 && perf.retriggerAlways;
        const bool specChanged = monoSpec != spec;
        if (wasHeld && ! shouldRetrigger && ! specChanged)
            hostRetuneMonoGroup (note, baseMidi, spec);
        else
            hostStartMonoGroup (note, baseMidi, velocity, spec, ps, previous, offset);
    }
}

void SynthEngine::hostNoteOff (int note, bool immediate, const PerformanceState& perf)
{
    auto* root = findHostRoot (note);
    if (root == nullptr) return;
    if (hostSustain && ! immediate)
    {
        hostSustained[(size_t) std::max (0, std::min (127, note))] = true;
        return;
    }

    m_currentHostPerf = &perf;
    if (root->arp)
    {
        removeHostRoot (*root);
        bool any = false;
        for (auto& r : hostRoots) if (r.active && r.arp) any = true;
        if (! any) arpRunning = false;
        return;
    }

    if (perf.voiceMode == 0)
    {
        stopHostRoot (*root, immediate);
        removeHostRoot (*root);
        return;
    }

    const bool wasMonoRoot = (monoRoot == note);
    removeHostRoot (*root);

    if (wasMonoRoot)
    {
        HostRoot* fallback = nullptr;
        for (auto& r : hostRoots)
            if (r.active && ! r.arp && (fallback == nullptr || r.order > fallback->order))
                fallback = &r;

        if (fallback == nullptr)
        {
            hostStopMonoGroup (immediate);
            return;
        }

        const bool changed = fallback->spec != monoSpec;
        const bool retrigger = perf.voiceMode == 1 && perf.retriggerAlways;
        if (retrigger || changed)
            hostStartMonoGroup (fallback->root, fallback->baseMidi, fallback->velocity,
                                fallback->spec, fallback->perf, note, 0);
        else
            hostRetuneMonoGroup (fallback->root, fallback->baseMidi, fallback->spec);
    }
}

void SynthEngine::hostReleaseSustained()
{
    for (int i = 0; i < 128; ++i)
        if (hostSustained[(size_t) i])
        {
            hostSustained[(size_t) i] = false;
            hostNoteOff (i, false, *m_currentHostPerf);
        }
}

void SynthEngine::hostAllNotesOff()
{
    for (auto& r : hostRoots)
        if (r.active)
        {
            stopHostRoot (r, true);
            removeHostRoot (r);
        }
    hostStopMonoGroup (true);
    arpRunning = false;
    arpLastMidi = -1;
    arpCursor = 0;
    hostSustain = false;
    hostSustained.fill (false);
}

int64_t SynthEngine::hostArpStep (const PerformanceState& perf, int64_t offset)
{
    // Active arp performance = the last held arp root's settings.
    const HostRoot* activeRoot = nullptr;
    int arpRootCount = 0;
    for (auto& r : hostRoots)
        if (r.active && r.arp)
        {
            if (activeRoot == nullptr || r.order > activeRoot->order) activeRoot = &r;
            ++arpRootCount;
        }
    if (activeRoot == nullptr) return 0;
    const PerfSettings& ap = activeRoot->perf;
    const auto* seq = findArpSeq (perf, ap.arpSeqId);
    const double stepSec = std::max (0.02, seq != nullptr
        ? 0.25 * 60.0 / std::max (20.0, perf.tempo)
        : (double) ap.arpRateSec);

    arpNoteCount = 0;
    const bool useHeldNotes = arpRootCount >= 2;
    for (auto& r : hostRoots)
    {
        if (! r.active || ! r.arp || r.spec == nullptr) continue;
        const int octaves = std::max (1, std::min (4, r.perf.arpOctaves));
        for (int o = 0; o < octaves; ++o)
        {
            const int baseNote = r.arpBaseMidi + o * 12;
            if (useHeldNotes)
            {
                const int midi = std::max (0, std::min (127, baseNote));
                bool found = false;
                for (int i = 0; i < arpNoteCount; ++i) if (arpNotes[(size_t) i].midi == midi) found = true;
                if (! found && arpNoteCount < (int) arpNotes.size())
                    arpNotes[(size_t) arpNoteCount++] = { midi, r.spec };
            }
            else
            {
                int n = 0;
                const auto intervals = chordIntervals (perf.chordType, n);
                for (int i = 0; i < n; ++i)
                {
                    const int midi = std::max (0, std::min (127, baseNote + intervals[(size_t) i]));
                    bool found = false;
                    for (int k = 0; k < arpNoteCount; ++k) if (arpNotes[(size_t) k].midi == midi) found = true;
                    if (! found && arpNoteCount < (int) arpNotes.size())
                        arpNotes[(size_t) arpNoteCount++] = { midi, r.spec };
                }
            }
        }
    }
    if (arpNoteCount == 0) return 0;

    std::sort (arpNotes.begin(), arpNotes.begin() + arpNoteCount,
               [] (const ArpNote& a, const ArpNote& b) { return a.midi < b.midi; });

    std::string signature;
    for (int i = 0; i < arpNoteCount; ++i)
        signature += std::to_string (arpNotes[(size_t) i].midi) + ",";
    if (signature != arpLastSignature)
    {
        arpLastSignature = signature;
        arpCursor = 0;
    }

    const int count = arpNoteCount;
    const int phrasePos = seq != nullptr ? (arpCursor % std::max (1, seq->stepCount)) : arpCursor;
    int seqOffset = 0;
    if (seq != nullptr)
    {
        const int stored = seq->notes[(size_t) std::max (0, std::min (63, phrasePos))];
        seqOffset = stored - 5;
    }

    const std::string& pattern = ap.arpPattern;
    int idx = 0;
    if (pattern == "random")
        idx = arpRandom.nextInt (count);
    else if (pattern == "down")
        idx = (count - 1) - (phrasePos % count);
    else if (pattern == "updown" && count > 1)
    {
        const int cycle = 2 * count - 2;
        const int pos = phrasePos % cycle;
        idx = pos < count ? pos : cycle - pos;
    }
    else
        idx = phrasePos % count;

    arpCursor = seq != nullptr ? ((phrasePos + 1) % std::max (1, seq->stepCount)) : arpCursor + 1;

    const auto& target = arpNotes[(size_t) std::max (0, std::min (count - 1, idx))];
    if (target.spec == nullptr) return (int64_t) (stepSec * sr);
    const int targetMidi = std::max (0, std::min (127, target.midi + seqOffset));

    Event e;
    e.type = EventType::NoteOn;
    e.spec = *target.spec;
    e.spec.midi = targetMidi;
    e.spec.velocity = 1.0f;
    e.spec.delaySec = (float) ((double) offset / sr);
    e.spec.autoReleaseSec = (float) (stepSec * 0.92);
    e.voiceId = ++nextHostVoiceId;
    e.spec.key = std::to_string (e.voiceId);
    startVoice (e);

    if (perf.voiceMode != 0 && arpLastMidi >= 0 && target.spec->glide > 0.0005f)
        if (auto* slot = findSlotById (e.voiceId))
            slot->voice->glideFrom (arpLastMidi, target.spec->glide);

    arpLastMidi = targetMidi;
    return (int64_t) (stepSec * sr);
}

void SynthEngine::hostArpSchedule (const PerformanceState& perf, int blockSize)
{
    if (! arpRunning) return;
    bool any = false;
    for (auto& r : hostRoots) if (r.active && r.arp) any = true;
    if (! any) { arpRunning = false; return; }

    int guard = 0;
    while (guard++ < 64)
    {
        if (arpNextSample >= samplePos + blockSize) break;
        const int64_t offset = std::max ((int64_t) 0, arpNextSample - samplePos);
        if (offset >= blockSize) break;
        const int64_t step = hostArpStep (perf, offset);
        if (step <= 0) { arpRunning = false; break; }
        arpNextSample += step;
    }
    if (arpNextSample < samplePos) arpNextSample = samplePos;
}

void SynthEngine::handleHostMidi (const juce::MidiBuffer& midi, const PerformanceState& perf, int blockSize)
{
    m_currentHostPerf = &perf;
    for (const auto metadata : midi)
    {
        const auto msg = metadata.getMessage();
        const int64_t offset = (int64_t) metadata.samplePosition;

        if (msg.isNoteOn())
        {
            hostNoteOn (msg.getNoteNumber(), msg.getFloatVelocity(), offset, perf);
        }
        else if (msg.isNoteOff() || (msg.isNoteOn() && msg.getVelocity() == 0))
        {
            hostNoteOff (msg.getNoteNumber(), false, perf);
        }
        else if (msg.isPitchWheel())
        {
            const float norm = (float) (msg.getPitchWheelValue() - 8192) / 8192.0f;
            setPitchBend (norm, (float) perf.pitchBendRange, perf.pitchBendExp);
        }
        else if (msg.isController())
        {
            const int cc = msg.getControllerNumber();
            if (cc == 64)
            {
                const bool down = msg.getControllerValue() >= 64;
                if (hostSustain && ! down)
                {
                    hostSustain = false;
                    hostReleaseSustained();
                }
                else
                {
                    hostSustain = down;
                }
            }
            else if (cc == 120 || cc == 123)
            {
                hostAllNotesOff();
            }
        }
    }

    hostArpSchedule (perf, blockSize);
}

} // namespace mitosis
