/* ============================================================================
   MITOSIS // adaptateur natif
   ----------------------------------------------------------------------------
   Chargé après l'application. Il remplace uniquement la couche audio (et la
   télémétrie visuelle) par des appels au moteur C++. Toute la logique de
   génétique, d'édition, de vault, d'arpège et de rendu reste dans index.html.
   ============================================================================ */
(function () {
    function addBuildBadge(text, native) {
        try {
            const el = document.createElement('div');
            el.id = 'mitosis-build-badge';
            el.textContent = text;
            el.style.cssText = 'position:fixed;right:6px;bottom:4px;z-index:2147483647;'
                + 'font:10px/1.2 monospace;letter-spacing:.06em;padding:2px 6px;border-radius:3px;'
                + 'pointer-events:none;color:' + (native ? '#7CFFB2' : '#FF6B6B')
                + ';background:rgba(0,0,0,.55);';
            (document.body || document.documentElement).appendChild(el);
        } catch (err) {}
    }
    const N = window.MitosisNative;
    const S = window.__mitosisScope;
    if (!N || !N.available || !S) {
        console.log('[MITOSIS] Web Audio mode (bridge unavailable)');
        addBuildBadge('WEB AUDIO', false);
        return;
    }
    addBuildBadge('CPU --', true);
    console.log('[MITOSIS] native bridge OK');
    setInterval(function () {
        const el = document.getElementById('mitosis-build-badge');
        if (!el) return;
        const p = window.__mitosisPerf;
        let text = 'CPU --';
        if (p && Number.isFinite(p.load)) {
            text = 'CPU ' + Math.round(p.load * 100) + '%';
            if (p.xruns > 0) text += ' · XRUN ' + p.xruns;
        }
        const v = Number(telemetry.voicesActive) || 0;
        if (v > 0) text += ' · V' + v;
        el.textContent = text;
    }, 400);

    const now = () => N.clock.currentTime;
    const MAX_POLY = S.maxPolyVoices || 16;
    const MAX_REL = S.maxReleaseVoices || 8;
    let voiceSeq = 0;
    let lastVoiceMasterKey = '';
    const voicePatchIds = new WeakMap();
    let voicePatchIdSeq = 0;

    function voicePatchKey (g) {
        if (!g) return '';
        let id = voicePatchIds.get(g);
        if (!id) {
            id = ++voicePatchIdSeq;
            voicePatchIds.set(g, id);
        }
        return String(id);
    }
    let telemetry = { scope: [], voices: [], lfo1: 0, lfo2: 0, lfo1Phase: 0, lfo2Phase: 0, rand1: [], rand2: [] };
    let lastTelemetryPeak = 0;
    let loaded = false;
    let pendingState = null;
    let stateTimer = null;
    let applyingState = false;

    const fxProxy = {
        modLfoRand: { __randValues: [] },
        modLfo2Rand: { __randValues: [] },
        modLfo: { __visualPhase: 0, __visualPhaseTime: now(), __baseRate: 1.5 },
        modLfo2: { __visualPhase: 0, __visualPhaseTime: now(), __baseRate: 0.5 }
    };

    S.setFxNodes(fxProxy);
    S.setMasterGainNode(null);

    function markDirty() {
        if (!loaded || applyingState || stateTimer) return;
        stateTimer = setTimeout(() => {
            stateTimer = null;
            sendStateNow();
        }, 600);
    }

    function sendStateNow() {
        if (!loaded) return;
        try {
            N.send('state', { json: S.exportState() });
        } catch (err) { console.warn('[MITOSIS] state export failed', err); }
    }

    let patchTemplateTimer = null;
    let lastPatchTemplateSignature = '';

    function sendTemplate (genome = null) {
        const g = genome || S.population[S.activeEditorIndex];
        if (!g) return;
        try {
            const spec = S.buildVoiceSpec(g, 60, 1, now(), 'template');
            if (spec) {
                N.send('patchTemplate', spec);
                lastPatchTemplateSignature = JSON.stringify(spec);
            }
            window.updateMasterFxParams(g, true);
            lastActivePatchKey = activePatchKey();
            sendPerformance();
        } catch (err) { console.warn('[MITOSIS] template failed', err); }
    }

    function schedulePatchTemplate (g) {
        if (!g) return;
        try {
            const spec = S.buildVoiceSpec(g, 60, 1, now(), 'template');
            if (!spec) return;
            const signature = JSON.stringify(spec);
            if (signature === lastPatchTemplateSignature) return;
            lastPatchTemplateSignature = signature;
            if (patchTemplateTimer) clearTimeout(patchTemplateTimer);
            patchTemplateTimer = setTimeout(function () {
                patchTemplateTimer = null;
                try { N.send('patchTemplate', spec); } catch (err) {}
            }, 120);
        } catch (err) {}
    }

    // ---------------------------------------------------------------------
    // Native host MIDI performance state
    // ---------------------------------------------------------------------
    let perfTimer = null;

    function makePerfPatch (genome, playMidi, perf) {
        if (!genome) return null;
        const spec = S.buildVoiceSpec(genome, 60, 1, now(), 'perf');
        if (!spec) return null;
        spec.midi = 60;
        spec.velocity = 1;
        spec.delaySec = 0;
        spec.autoReleaseSec = -1;
        spec.key = 'perf';
        return { spec, playMidi: Number.isFinite(playMidi) ? playMidi : 48, perf: perf || S.breederPerf };
    }

    // The patch currently open in the Synth Engine (grid or vault edit). This
    // must not depend on the playback mode: in INSTRUMENT mode the vault patch
    // is the playback target, but the editor still edits the grid patch.
    function editedPatchGenome () {
        if (S.vaultEditSlot !== null && S.vaultEntries[S.vaultEditSlot]) {
            return S.vaultEntries[S.vaultEditSlot].genome;
        }
        return S.population[S.activeEditorIndex] || null;
    }

    function activePatchGenome () {
        if (S.vaultEditSlot !== null && S.vaultEntries[S.vaultEditSlot]) {
            return S.vaultEntries[S.vaultEditSlot].genome;
        }
        if (S.vaultPlayMode === 'instrument' && Number.isInteger(S.vaultSelectedSlot)
            && S.vaultEntries[S.vaultSelectedSlot]) {
            return S.vaultEntries[S.vaultSelectedSlot].genome;
        }
        return S.population[S.activeEditorIndex] || S.population[-1] || null;
    }

    let lastActivePatchKey = '';
    let hostSyncTimer = null;
    let hostFadeOut = false;

    function activePatchKey () {
        const g = activePatchGenome();
        const slot = (S.vaultPlayMode === 'instrument' && Number.isInteger(S.vaultSelectedSlot))
            ? S.vaultSelectedSlot : S.activeEditorIndex;
        return (g ? (g.name || '') : '') + '|' + slot + '|' + S.vaultPlayMode
            + '|' + (S.vaultEditSlot === null ? -1 : S.vaultEditSlot);
    }

    // Un changement de patch peut recharger l'impulsion de reverb ou changer
    // un FX : on baisse le master pendant ~8 ms, on applique, puis on remonte.
    // Cela masque le clic même si une queue de reverb est encore audible.
    function cancelFadedHostSync () {
        if (hostSyncTimer) {
            clearTimeout(hostSyncTimer);
            hostSyncTimer = null;
        }
        if (hostFadeOut) {
            N.send('masterFade', { target: 1, seconds: 0.006 });
            hostFadeOut = false;
        }
    }

    function scheduleFadedHostSync (genome = null) {
        if (hostSyncTimer) return;
        hostFadeOut = true;
        N.send('masterFade', { target: 0, seconds: 0.008 });
        hostSyncTimer = setTimeout(() => {
            hostSyncTimer = null;
            try {
                lastActivePatchKey = activePatchKey();
                const g = genome || activePatchGenome();
                if (g) window.updateMasterFxParams(g, true);
                sendPerformance();
            } finally {
                N.send('masterFade', { target: 1, seconds: 0.012 });
                hostFadeOut = false;
            }
        }, 14);
    }

    function syncActivePatchToHost (force = false, genome = null) {
        if (!loaded) return;
        const key = activePatchKey();
        if (!force && key === lastActivePatchKey) return;
        if (!force) {
            const audioActive = S.activeVoices.size > 0 || S.releasingVoices.size > 0
                             || lastTelemetryPeak > .0015;
            if (audioActive) {
                scheduleFadedHostSync(genome);
                return;
            }
            // Silence : application immédiate, aucun fondu nécessaire.
        }
        cancelFadedHostSync();
        lastActivePatchKey = key;
        const g = genome || activePatchGenome();
        if (g) window.updateMasterFxParams(g, true);
        sendPerformance();
    }

    function buildPerformanceState () {
        let breederGenome = S.population[S.activeEditorIndex];
        if (!breederGenome && S.activeEditorIndex < 0) {
            if (S.vaultEditSlot !== null && S.vaultEntries[S.vaultEditSlot]) {
                breederGenome = S.vaultEntries[S.vaultEditSlot].genome;
            }
            if (!breederGenome) breederGenome = S.population[-1];
        }
        const vault = [];
        for (let i = 0; i < 12; i++) {
            const entry = S.vaultEntries[i];
            vault.push(entry ? makePerfPatch(entry.genome, entry.playMidi, entry.perf) : null);
        }
        return {
            mode: S.vaultPlayMode,
            activeSlot: Number.isInteger(S.vaultSelectedSlot) ? S.vaultSelectedSlot : -1,
            activePatchId: activePatchGenome()?.name || '',
            breeder: makePerfPatch(breederGenome, 60, S.breederPerf),
            vault,
            chordEnabled: !!S.chordEnabled,
            chordType: S.chordType,
            voiceMode: S.voiceMode,
            voiceRetrigger: S.voiceRetrigger,
            tempo: S.tempoBpm,
            baseMidi: S.currentBaseMidi,
            pitchBendRange: S.pitchBendRange,
            pitchBendCurve: S.pitchBendCurve,
            arpSequences: (S.arpSequences || []).map(seq => ({
                id: seq.id, name: seq.name, stepCount: seq.stepCount, notes: seq.notes
            }))
        };
    }

    function sendPerformance () {
        if (!loaded) return;
        if (perfTimer) { clearTimeout(perfTimer); perfTimer = null; }
        try {
            N.send('performance', { state: buildPerformanceState() });
        } catch (err) {
            console.warn('[MITOSIS] performance state failed', err);
        }
    }

    function markPerformanceDirty (delay = 250) {
        if (!loaded) return;
        if (perfTimer) clearTimeout(perfTimer);
        perfTimer = setTimeout(() => {
            perfTimer = null;
            sendPerformance();
        }, delay);
    }

    // ---------------------------------------------------------------------
    // Audio clock / decoding (sample cloning)
    // ---------------------------------------------------------------------
    const audioClock = N.clock;
    let decodeSeq = 0;
    const decodeRequests = new Map();

    function FakeBuffer (channels, length, sampleRate) {
        this.numberOfChannels = channels;
        this.length = length;
        this.sampleRate = sampleRate;
        this.duration = length / sampleRate;
        this._data = [];
        for (let c = 0; c < channels; c++) this._data.push(new Float32Array(length));
    }
    FakeBuffer.prototype.getChannelData = function (channel) {
        return this._data[channel | 0] || this._data[0];
    };

    function bytesToBase64 (bytes) {
        let binary = '';
        const chunk = 0x8000;
        for (let i = 0; i < bytes.length; i += chunk) {
            binary += String.fromCharCode.apply(null, bytes.subarray(i, i + chunk));
        }
        return btoa(binary);
    }

    audioClock.createBuffer = function (channels, length, sampleRate) {
        return new FakeBuffer(channels, length, sampleRate);
    };
    audioClock.createBufferSource = function () {
        return {
            buffer: null,
            connect() {}, disconnect() {}, start() {}, stop() {}
        };
    };
    audioClock.createGain = function () {
        return { gain: { value: 1 }, connect() {}, disconnect() {} };
    };
    audioClock.decodeAudioData = function (arrayBuffer) {
        return new Promise((resolve, reject) => {
            const id = ++decodeSeq;
            const bytes = new Uint8Array(arrayBuffer);
            const timer = setTimeout(() => {
                if (decodeRequests.delete(id)) reject(new Error('Decoding timed out'));
            }, 20000);
            decodeRequests.set(id, { resolve, reject, timer });
            try {
                N.send('decodeAudio', { requestId: id, data: bytesToBase64(bytes) });
            } catch (err) {
                clearTimeout(timer);
                decodeRequests.delete(id);
                reject(err);
            }
        });
    };

    N.on('decodedAudio', (msg) => {
        const req = decodeRequests.get(msg.requestId);
        if (!req) return;
        decodeRequests.delete(msg.requestId);
        clearTimeout(req.timer);
        try {
            const binary = atob(msg.data || '');
            const bytes = new Uint8Array(binary.length);
            for (let i = 0; i < binary.length; i++) bytes[i] = binary.charCodeAt(i);
            const raw = new Int16Array(bytes.buffer);
            const pcm = new Float32Array(raw.length);
            for (let i = 0; i < raw.length; i++) pcm[i] = raw[i] / 32768;
            const buffer = new FakeBuffer(1, pcm.length, msg.sampleRate || 44100);
            buffer._data[0] = pcm;
            req.resolve(buffer);
        } catch (err) { req.reject(err); }
    });

    N.on('decodedAudioError', (msg) => {
        const req = decodeRequests.get(msg.requestId);
        if (!req) return;
        decodeRequests.delete(msg.requestId);
        clearTimeout(req.timer);
        req.reject(new Error(msg.message || 'Decode failed'));
    });

    // ---------------------------------------------------------------------
    // Master FX
    // ---------------------------------------------------------------------
    window.ensureAudio = function () {
        S.setAudioCtx(audioClock);
        S.setFxNodes(fxProxy);
        S.setMasterGainNode(null);
        return audioClock;
    };

    let lastMasterSignature = '';
    let lastHostMasterSignature = '';

    window.updateMasterFxParams = function (g, updateHostParams = true) {
        if (!g) return;
        try { S.refreshFxBypassVisual(g); } catch (err) {}
        const spec = S.buildMasterSpec(g);
        if (spec) {
            // Compare the actual values, not the updateHostParams flag: note
            // starts used to resend the same master spec, which could reload
            // the reverb impulse or change FX in the middle of a note.
            const signature = JSON.stringify(spec);
            const changed = signature !== lastMasterSignature;
            const hostChanged = updateHostParams && signature !== lastHostMasterSignature;
            if (changed || hostChanged) {
                spec.updateHostParams = !!updateHostParams;
                N.send('master', spec);
                lastMasterSignature = signature;
                if (updateHostParams) lastHostMasterSignature = signature;
            }
        }
        if (updateHostParams) {
            schedulePatchTemplate(g);
            markPerformanceDirty();
        }
        markDirty();
    };

    window.applyFxOrder = function () {};
    window.refreshGlobalModulation = function () {};
    window.applyAllLfoSettings = function () {};
    window.triggerGlobalModEnvelopes = function () {};
    window.releaseGlobalModEnvelopes = function () {};

    // ---------------------------------------------------------------------
    // Voices
    // ---------------------------------------------------------------------
    window.startPolyVoice = function (midi, g, autoReleaseSec = null, velocity = 1, startAt = null, voiceKey = null) {
        if (!g) return null;
        const key = voiceKey !== null ? voiceKey : midi;
        ensureAudio();
        // If this note uses the active patch, make sure the host patch
        // parameters are the current patch's ones before the voice starts.
        // Otherwise applyPatchAutomation would briefly use stale values.
        const active = editedPatchGenome();
        const isActivePatch = !!(g && active
            && (g === active || (g.name || '') === (active.name || '')));
        // Ne resynchronise l'état complet (performance + master + paramètres
        // hôte) que lorsque le patch actif change. Avant, `force = true`
        // reconstruisait et renvoyait les 13 specs de performance à chaque
        // note : sur un glissando, cela faisait grimper le CPU du processus.
        if (isActivePatch && activePatchKey() !== lastActivePatchKey)
            syncActivePatchToHost(true, g);

        // Le master FX ne dépend que du patch joué : on ne le renvoie pas à
        // chaque note du même patch.
        const patchKey = voicePatchKey(g);
        if (patchKey !== lastVoiceMasterKey) {
            updateMasterFxParams(g, false);
            lastVoiceMasterKey = patchKey;
        }

        if (S.activeVoices.has(key)) window.stopPolyVoice(key, true);
        while (S.activeVoices.size >= MAX_POLY) {
            const oldest = S.activeVoices.keys().next().value;
            if (oldest === undefined) break;
            window.stopPolyVoice(oldest, true);
        }
        while (S.releasingVoices.size >= MAX_REL) {
            const oldest = S.releasingVoices.values().next().value;
            if (!oldest) break;
            window.forceStopReleasingVoice(oldest);
        }
        while (S.activeVoices.size + S.releasingVoices.size >= MAX_POLY + MAX_REL) {
            const oldest = S.releasingVoices.values().next().value;
            if (!oldest) break;
            window.forceStopReleasingVoice(oldest);
        }

        const spec = S.buildVoiceSpec(g, midi, velocity, startAt, key);
        if (!spec) return null;
        // Toujours synchroniser les paramètres hôte avec le patch réellement
        // joué : en KIT/INSTRUMENT (ou pour un patch de grille non édité),
        // applyPatchAutomation réappliquait les anciennes valeurs et pouvait
        // couper le bruit (NOISE LEVEL resté à 0).
        spec.updateHostPatch = true;
        spec.uiOwned = true;
        const id = ++voiceSeq;
        spec.id = id;
        spec.autoReleaseSec = (autoReleaseSec === null || autoReleaseSec === undefined) ? -1 : autoReleaseSec;
        N.send('noteOn', spec);

        const t = now();
        const start = Number.isFinite(startAt) ? startAt : t;
        const v = {
            __nativeId: id,
            voiceKey: key,
            midi,
            voiceMidi: midi,
            scheduledStart: start,
            startedAt: start,
            releasedAt: 0,
            timings: { ampA: spec.ampA, ampB: spec.ampB, mod: spec.modEnv, env3: spec.env3 },
            relA: spec.ampA.release,
            relB: spec.ampB.release,
            rel: Math.max(spec.ampA.release, spec.ampB.release),
            env3Rel: spec.env3.release,
            relCurveA: spec.ampA.relCurve,
            relCurveB: spec.ampB.relCurve,
            env3RelCurve: spec.env3.relCurve,
            tunables: [],
            filterTune: [],
            oscs: [],
            genome: g
        };
        S.activeVoices.set(key, v);
        S.setLastVisualVoice(v);

        if (autoReleaseSec !== null && autoReleaseSec !== undefined) {
            const delay = Math.max(0, (start - t + autoReleaseSec) * 1000);
            setTimeout(() => {
                if (S.activeVoices.get(key) === v) window.stopPolyVoice(key);
            }, delay);
        }
        return v;
    };

    window.stopPolyVoice = function (midi, immediate = false) {
        const v = S.activeVoices.get(midi);
        if (!v) return;
        const t = now();
        v.releasedAt = t;
        S.setLastVisualVoice(v);
        S.activeVoices.delete(midi);
        N.send('noteOff', { id: v.__nativeId, immediate: !!immediate });
        if (!immediate) {
            S.releasingVoices.add(v);
            const rel = Math.max(v.rel || 0, v.env3Rel || 0) + 0.1;
            setTimeout(() => { S.releasingVoices.delete(v); }, rel * 1000);
        }
    };

    window.forceStopReleasingVoice = function (v) {
        if (!v) return;
        S.releasingVoices.delete(v);
        N.send('noteOff', { id: v.__nativeId, immediate: true });
    };

    window.disposeVoice = function (v) {
        if (!v) return;
        S.releasingVoices.delete(v);
        S.arpScheduledVoices.delete(v);
    };

    window.retuneVoiceTo = function (v, newMidi, when, glideSec = 0) {
        if (!v) return;
        v.midi = newMidi;
        v.voiceMidi = newMidi;
        N.send('retune', { id: v.__nativeId, midi: newMidi, glide: glideSec });
    };

    window.glideVoiceFrom = function (v, fromMidi, when, glideSec = 0) {
        if (!v) return;
        const delay = Math.max(0, ((v.scheduledStart || now()) - now()) * 1000);
        setTimeout(() => {
            N.send('glide', { id: v.__nativeId, fromMidi, glide: glideSec });
        }, delay);
    };

    // ---------------------------------------------------------------------
    // Pitch bend / MIDI
    // ---------------------------------------------------------------------
    window.setPitchBendNorm = function (value) {
        N.send('pitchBend', {
            norm: Math.max(-1, Math.min(1, value)),
            range: S.pitchBendRange,
            curve: S.pitchBendCurve
        });
    };

    window.midiEnable = function () { N.send('midiEnable', {}); };
    window.midiDisable = function () { N.send('midiDisable', {}); };

    // ---------------------------------------------------------------------
    // Wavetables
    // ---------------------------------------------------------------------
    const factoryNames = new Set((window.WAVETABLE_PACK || []).map(e => e.name));
    factoryNames.add('INIT SINE/SAW/SQR');

    function encodeWavetable(wt) {
        const total = wt.frames.length * wt.frameSize;
        const raw = new Int16Array(total);
        for (let f = 0; f < wt.frames.length; f++) {
            const frame = wt.frames[f];
            const offset = f * wt.frameSize;
            for (let i = 0; i < wt.frameSize; i++) {
                const v = Math.max(-1, Math.min(1, frame[i] || 0));
                raw[offset + i] = Math.round(v * 32767);
            }
        }
        const bytes = new Uint8Array(raw.buffer);
        let bin = '';
        const chunk = 0x8000;
        for (let i = 0; i < bytes.length; i += chunk) {
            bin += String.fromCharCode.apply(null, bytes.subarray(i, i + chunk));
        }
        return btoa(bin);
    }

    window.sendWavetableToWorklet = function (wt) {
        if (!wt || !wt.frames || !wt.frames.length || factoryNames.has(wt.name)) return;
        try {
            N.send('wavetable', {
                name: wt.name,
                frameSize: wt.frameSize,
                frameCount: wt.frames.length,
                data: encodeWavetable(wt)
            });
        } catch (err) { console.warn('[MITOSIS] wavetable upload failed', err); }
    };

    window.updateWavetablePosition = function (key, value) {
        N.send('wtPos', { role: key === 'osc1WtPos' ? 0 : 1, value });
    };

    // ---------------------------------------------------------------------
    // Telemetry / visuals
    // ---------------------------------------------------------------------
    N.on('telemetry', (t) => {
        telemetry = t || telemetry;
        lastTelemetryPeak = Math.max(Number(telemetry.peakL) || 0, Number(telemetry.peakR) || 0);
        if (Array.isArray(telemetry.rand1)) fxProxy.modLfoRand.__randValues = telemetry.rand1;
        if (Array.isArray(telemetry.rand2)) fxProxy.modLfo2Rand.__randValues = telemetry.rand2;
        fxProxy.modLfo.__visualPhase = telemetry.lfo1Phase || 0;
        fxProxy.modLfo2.__visualPhase = telemetry.lfo2Phase || 0;
    });

    window.liveModSourceValues = function (g, v) {
        const t = telemetry;
        let nv = null;
        if (v && t.voices) nv = t.voices.find(x => x.id === v.__nativeId) || null;
        if (!nv && t.voices && t.voices.length) nv = t.voices[t.voices.length - 1];
        return {
            ENVA: nv ? nv.envA : 0,
            ENVB: nv ? nv.envB : 0,
            ENV2: nv ? nv.env2 : 0,
            ENV3: nv ? nv.env3 : 0,
            LFO1: t.lfo1 || 0,
            LFO2: t.lfo2 || 0
        };
    };

    // Échantillons réels du bruit de la voix (télémétrie du moteur natif).
    window.__mitosisNoiseSamples = function (v) {
        const t = telemetry;
        let nv = null;
        if (v && t.voices) nv = t.voices.find(x => x.id === v.__nativeId) || null;
        if (!nv && t.voices && t.voices.length) nv = t.voices[t.voices.length - 1];
        return (nv && Array.isArray(nv.noise) && nv.noise.length > 1) ? nv.noise : null;
    };

    window.updateLfoPlayhead = function (g, v, sources, dt) {
        const svg = document.getElementById('env-scope-lfo');
        const line = S.ensureEnvPlayhead(svg, 'lfo');
        const idx = S.activeLfoIndex;
        const wave = S.lfoField(g, idx, 'Wave') || 'sine';
        if (wave === 'random') {
            S.setPlayhead(line, 0, false);
            return;
        }
        const phase = idx === 2 ? (telemetry.lfo2Phase || 0) : (telemetry.lfo1Phase || 0);
        S.setPlayhead(line, phase, S.modEnvView === 'lfo');
    };

    function biquadMagnitude(type, frequency, q, gainDb, f, sr) {
        const w0 = 2 * Math.PI * frequency / sr;
        const cw = Math.cos(w0), sw = Math.sin(w0);
        let b0 = 1, b1 = 0, b2 = 0, a0 = 1, a1 = 0, a2 = 0;
        if (type === 'lowpass' || type === 'highpass') {
            const ql = Math.max(1, Math.pow(10, q / 20));
            const inner = Math.sqrt(Math.max(0, 16 - 16 / (ql * ql)));
            const alpha = sw * 0.5 * Math.sqrt(Math.max(0, (4 - inner) * 0.5));
            if (type === 'lowpass') { b0 = (1 - cw) / 2; b1 = 1 - cw; b2 = b0; }
            else { b0 = (1 + cw) / 2; b1 = -(1 + cw); b2 = b0; }
            a0 = 1 + alpha; a1 = -2 * cw; a2 = 1 - alpha;
        } else {
            const qq = Math.max(0.0001, Math.min(1000, q));
            const alpha = sw / (2 * qq);
            if (type === 'bandpass') { b0 = alpha; b1 = 0; b2 = -alpha; a0 = 1 + alpha; a1 = -2 * cw; a2 = 1 - alpha; }
            else if (type === 'notch') { b0 = 1; b1 = -2 * cw; b2 = 1; a0 = 1 + alpha; a1 = -2 * cw; a2 = 1 - alpha; }
            else if (type === 'allpass') { b0 = 1 - alpha; b1 = -2 * cw; b2 = 1 + alpha; a0 = 1 + alpha; a1 = -2 * cw; a2 = 1 - alpha; }
            else if (type === 'peaking') {
                const A = Math.pow(10, gainDb / 40);
                b0 = 1 + alpha * A; b1 = -2 * cw; b2 = 1 - alpha * A;
                a0 = 1 + alpha / A; a1 = -2 * cw; a2 = 1 - alpha / A;
            }
        }
        b0 /= a0; b1 /= a0; b2 /= a0; a1 /= a0; a2 /= a0;
        const w = 2 * Math.PI * f / sr;
        const c1 = Math.cos(w), s1 = Math.sin(w), c2 = Math.cos(2 * w), s2 = Math.sin(2 * w);
        const nr = b0 + b1 * c1 + b2 * c2;
        const ni = -(b1 * s1 + b2 * s2);
        const dr = 1 + a1 * c1 + a2 * c2;
        const di = -(a1 * s1 + a2 * s2);
        return Math.hypot(nr, ni) / Math.max(1e-12, Math.hypot(dr, di));
    }

    let filterCurveFreqs = null;

    window.drawFilterCurve = function (live = null) {
        const g = S.population[S.activeEditorIndex];
        const path = document.querySelector('#scope-filter .filter-wave');
        if (!g || !path) return;

        if (!filterCurveFreqs) {
            const count = 140;
            filterCurveFreqs = new Float32Array(count);
            for (let i = 0; i < count; i++) filterCurveFreqs[i] = 10 * Math.pow(2000, i / (count - 1));
        }

        const isB = S.filterTarget === 'b';
        const rawType = isB ? (g.filter2Type || 'off') : (g.filterType || 'lowpass');
        const filterSvg = document.getElementById('scope-filter');
        if (filterSvg) filterSvg.style.opacity = rawType === 'off' ? '0.35' : '';
        if (rawType === 'off') {
            const y = 4 + (37 - 4) * (18 / (18 + 48));
            const d = `M2 ${y.toFixed(2)}L98 ${y.toFixed(2)}`;
            path.setAttribute('d', d);
            const area = document.querySelector('#scope-filter .filter-area');
            if (area) area.setAttribute('d', `${d}L98 37L2 37Z`);
            return;
        }

        const cutoff = Math.max(20, Math.min(20000,
            live && Number.isFinite(live.cutoff) ? live.cutoff
                : (isB ? (g.filter2Cutoff ?? 2400) : (g.filterCutoff ?? 2400))));
        const res = Math.max(0.4, Math.min(24,
            live && Number.isFinite(live.res) ? live.res
                : (isB ? (g.filter2Res ?? 1) : (g.filterRes ?? 1))));
        const left = 2, right = 98, top = 4, bottom = 37;
        const dbMin = -48, dbMax = 18;
        const n = filterCurveFreqs.length;
        let d = '';

        if (rawType === 'comb+' || rawType === 'comb-') {
            const delaySec = Math.max(0.00005, Math.min(0.05, 1 / cutoff));
            const fb = Math.max(0, Math.min(0.94, res / 15)) * (rawType === 'comb-' ? -1 : 1);
            const sr = 44100;
            for (let i = 0; i < n; i++) {
                const f = filterCurveFreqs[i];
                const phase = 2 * Math.PI * f * delaySec;
                const c = Math.cos(phase), s = Math.sin(phase);
                const denR = 1 - fb * c;
                const denI = fb * s;
                const den2 = Math.max(1e-8, denR * denR + denI * denI);
                const re = (c * denR + s * denI) / den2;
                const im = (-s * denR + c * denI) / den2;
                const mag = Math.hypot(0.72 + 0.72 * re, 0.72 * im);
                const db = 20 * Math.log10(Math.max(1e-4, mag));
                const norm = Math.max(0, Math.min(1, (db - dbMin) / (dbMax - dbMin)));
                const x = left + (right - left) * (i / (n - 1));
                const y = bottom - (bottom - top) * norm;
                d += `${i ? 'L' : 'M'}${x.toFixed(2)} ${y.toFixed(2)}`;
            }
        } else {
            const stages = rawType.endsWith('24') ? 2 : 1;
            const type = rawType.replace('24', '');
            const q = Math.max(0.0001, Math.min(30, stages > 1 ? res * 0.7 : res));
            const gainDb = type === 'peaking' ? Math.max(6, Math.min(24, res * 3)) : 0;
            for (let i = 0; i < n; i++) {
                const mag = biquadMagnitude(type, cutoff, q, gainDb, filterCurveFreqs[i], 44100);
                const db = 20 * Math.log10(Math.max(1e-4, mag)) * stages;
                const norm = Math.max(0, Math.min(1, (db - dbMin) / (dbMax - dbMin)));
                const x = left + (right - left) * (i / (n - 1));
                const y = bottom - (bottom - top) * norm;
                d += `${i ? 'L' : 'M'}${x.toFixed(2)} ${y.toFixed(2)}`;
            }
        }

        path.setAttribute('d', d);
        const area = document.querySelector('#scope-filter .filter-area');
        if (area) area.setAttribute('d', `${d}L${right} ${bottom}L${left} ${bottom}Z`);
    };

    window.startOscilloscope = function () {
        const canvas = document.getElementById('scope-canvas');
        if (!canvas) return;
        const ctx = canvas.getContext('2d');
        const draw = () => {
            requestAnimationFrame(draw);
            ctx.fillStyle = '#090b0f';
            ctx.fillRect(0, 0, canvas.width, canvas.height);
            ctx.strokeStyle = '#00e5ff';
            ctx.lineWidth = 1.6;
            ctx.beginPath();
            const scope = telemetry.scope || [];
            if (scope.length > 1) {
                for (let i = 0; i < scope.length; i++) {
                    const x = (i / (scope.length - 1)) * canvas.width;
                    const y = (0.5 - scope[i] * 0.45) * canvas.height;
                    if (i === 0) ctx.moveTo(x, y);
                    else ctx.lineTo(x, y);
                }
            } else {
                ctx.moveTo(0, canvas.height / 2);
                ctx.lineTo(canvas.width, canvas.height / 2);
            }
            ctx.stroke();
        };
        draw();
    };

    // ---------------------------------------------------------------------
    // MIDI + state from the backend
    // ---------------------------------------------------------------------
    // The engine already plays host MIDI. This handler only creates the
    // visual voices (animations, keyboard highlight); it must never send a
    // native noteOn, otherwise the note would be triggered twice.
    function hostMidiGenome (midi) {
        if (S.vaultPlayMode === 'instrument' && Number.isInteger(S.vaultSelectedSlot)) {
            const entry = S.vaultEntries[S.vaultSelectedSlot];
            if (entry) return entry.genome;
        }
        if (S.vaultPlayMode === 'kit') {
            const entry = S.vaultEntries[((midi % 12) + 12) % 12];
            if (entry) return entry.genome;
        }
        return S.population[S.activeEditorIndex] || S.population[-1] || null;
    }

    function hostVisualNoteOn (midi, velocity) {
        if (!loaded) return;
        const g = hostMidiGenome(midi);
        if (!g) return;
        const key = 'host:' + midi;
        if (S.activeVoices.has(key)) hostVisualNoteOff(midi);
        const t = now();
        const spec = S.buildVoiceSpec(g, midi, velocity, t, key);
        if (!spec) return;
        const v = {
            __nativeId: ++voiceSeq,
            __visualOnly: true,
            voiceKey: key,
            midi,
            voiceMidi: midi,
            scheduledStart: t,
            startedAt: t,
            releasedAt: 0,
            timings: { ampA: spec.ampA, ampB: spec.ampB, mod: spec.modEnv, env3: spec.env3 },
            relA: spec.ampA.release,
            relB: spec.ampB.release,
            rel: Math.max(spec.ampA.release, spec.ampB.release),
            env3Rel: spec.env3.release,
            relCurveA: spec.ampA.relCurve,
            relCurveB: spec.ampB.relCurve,
            env3RelCurve: spec.env3.relCurve,
            tunables: [],
            filterTune: [],
            oscs: [],
            genome: g
        };
        S.activeVoices.set(key, v);
        S.setLastVisualVoice(v);
    }

    function hostVisualNoteOff (midi) {
        const key = 'host:' + midi;
        const v = S.activeVoices.get(key);
        if (!v) return;
        const t = now();
        v.releasedAt = t;
        S.setLastVisualVoice(v);
        S.activeVoices.delete(key);
        S.releasingVoices.add(v);
        const rel = Math.max(v.rel || 0, v.env3Rel || 0) + 0.1;
        setTimeout(() => { S.releasingVoices.delete(v); }, rel * 1000);
    }

    N.on('midiBatch', (msg) => {
        const events = msg.events || [];
        for (const data of events) {
            if (!data || data.length < 2) continue;
            const status = data[0] & 0xF0;
            const note = data[1];
            const value = data.length > 2 ? data[2] : 0;
            if (status === 0x90 && value > 0) hostVisualNoteOn(note, value / 127);
            else if (status === 0x80 || (status === 0x90 && value === 0)) hostVisualNoteOff(note);
        }
    });

    const HOST_PARAM_FIELDS = {
        chorusMix: 'chorusMix',
        phaserMix: 'phaserMix',
        delayMix: 'delayMix',
        reverbMix: 'reverbMix',
        satDrive: 'satDrive',
        satMix: 'satMix',
        eqLow: 'eqLowGain',
        eqMid: 'eqMidGain',
        eqHigh: 'eqHighGain',
        compThreshold: 'compThreshold',
        compRatio: 'compRatio',
        compMakeup: 'compMakeup',
        widthAmount: 'widthAmount',
        patchCutoff: 'filterCutoff',
        patchRes: 'filterRes',
        patchDrive: 'filterDrive',
        patchOsc1Level: 'osc1Level',
        patchOsc2Level: 'osc2Level',
        patchSubLevel: 'subLevel',
        patchNoiseLevel: 'noiseLevel',
        patchWtPos: 'osc1WtPos',
        patchAttack: 'ampAttack',
        patchDecay: 'ampDecay',
        patchSustain: 'ampSustain',
        patchRelease: 'ampRelease',
        patchFilter2Cutoff: 'filter2Cutoff',
        patchFilter2Res: 'filter2Res',
        patchFilter2Drive: 'filter2Drive',
        patchFilter2Keytrack: 'filter2Keytrack'
    };

    function updateKnobVisual (key, value) {
        const wrap = document.querySelector('.fx-param[data-knob-key="' + key + '"]');
        if (!wrap || !wrap.__knobMeta) return;
        const meta = wrap.__knobMeta;
        const norm = meta.normOf(value);
        const arc = wrap.querySelector('.knob-arc');
        if (arc) arc.style.strokeDashoffset = String(meta.circumference * 0.75 * (1 - norm));
        const label = wrap.querySelector('.knob-val');
        if (label) label.textContent = meta.fmt ? meta.fmt(value) : String(value);
    }

    function updateGainVisual (value) {
        const wrap = document.querySelector('#gain-knob .flex');
        if (!wrap || !wrap.__miniKnobMeta) return;
        const meta = wrap.__miniKnobMeta;
        const norm = meta.normOf(value);
        const arc = wrap.querySelector('.knob-arc');
        if (arc) arc.style.strokeDashoffset = String(meta.circumference * 0.75 * (1 - norm));
        const label = wrap.querySelector('.knob-val');
        if (label) label.textContent = Number(value).toFixed(2);
    }

    N.on('params', (msg) => {
        const values = msg.values || {};
        const g = activePatchGenome();
        let slotChanged = false;
        for (const [id, value] of Object.entries(values)) {
            if (id === 'masterGain') {
                S.setMasterGainValue(value);
                updateGainVisual(value);
                continue;
            }
            if (id === 'instrumentSlot') {
                const slot = Number(value);
                if (Number.isInteger(slot) && slot !== S.vaultSelectedSlot
                    && S.vaultEntries[slot]) {
                    try { S.setVaultCurrentInstrument(slot); } catch (err) {}
                    slotChanged = true;
                }
                continue;
            }
            // Ne JAMAIS écrire les paramètres du patch depuis l'automation de
            // l'hôte : ces messages peuvent arriver après un changement de
            // patch et écrasaient son attaque/cutoff avec les valeurs du patch
            // précédent. Le moteur applique l'automation lui-même ; l'UI garde
            // la main sur le patch affiché et joué.
            const key = HOST_PARAM_FIELDS[id];
            if (!key || !g) continue;
        }
        if (g) {
            try { S.refreshFxBypassVisual(g); } catch (err) {}
        }
        if (slotChanged) {
            syncActivePatchToHost(true);
        } else {
            markPerformanceDirty();
        }
        markDirty();
    });

    // Selecting an instrument in the vault UI must update the DAW parameter.
    const originalSetVaultCurrentInstrument = window.setVaultCurrentInstrument;
    if (typeof originalSetVaultCurrentInstrument === 'function') {
        window.setVaultCurrentInstrument = function (slot) {
            const result = originalSetVaultCurrentInstrument.apply(this, arguments);
            if (loaded && Number.isInteger(slot)) {
                N.send('instrumentSlot', { slot });
                syncActivePatchToHost(false);
            }
            return result;
        };
    }

    N.on('midiStatus', (msg) => {
        const status = document.getElementById('midi-status');
        const button = document.getElementById('btn-midi');
        if (status) status.textContent = msg.text || (msg.enabled ? 'HOST' : 'OFF');
        if (button) button.classList.toggle('active', !!msg.enabled);
    });

    N.on('state', (msg) => {
        if (!msg || !msg.json) return;
        if (!loaded) { pendingState = msg.json; return; }
        applyingState = true;
        try { S.importState(msg.json); } catch (err) { console.warn('[MITOSIS] state import', err); }
        setTimeout(() => {
            applyingState = false;
            sendTemplate();
            const g = S.population[S.activeEditorIndex];
            if (g) window.updateMasterFxParams(g);
            sendPerformance();
        }, 200);
    });

    // Global user preferences (theme, UI scale, DC blocker) come from the
    // processor, not from the DAW project state.
    N.on('settings', (msg) => {
        if (!msg || !msg.json) return;
        try { S.applySettings(msg.json); } catch (err) { console.warn('[MITOSIS] settings import', err); }
    });

    window.__mitosisSendSettings = function (json) {
        try { N.send('settings', { json }); } catch (err) {}
    };

    // ---------------------------------------------------------------------
    // Startup / state persistence
    // ---------------------------------------------------------------------
    function onLoaded() {
        if (loaded) return;
        loaded = true;
        if (pendingState) {
            applyingState = true;
            try { S.importState(pendingState); } catch (err) {}
            pendingState = null;
            setTimeout(() => { applyingState = false; }, 250);
        }
        const g = S.population[S.activeEditorIndex];
        if (g) window.updateMasterFxParams(g);
        sendTemplate();
        sendPerformance();
        N.send('uiReady', {});



        setTimeout(sendStateNow, 600);
    }

    window.addEventListener('load', onLoaded);
    if (document.readyState === 'complete') onLoaded();

    window.addEventListener('pagehide', sendStateNow);
    window.addEventListener('beforeunload', sendStateNow);

    // Any interaction may change a value that is not routed through
    // updateMasterFxParams (voice mode, vault selection, arp sequence, ...).
    document.addEventListener('pointerup', markDirty, true);
    document.addEventListener('change', markDirty, true);
    document.addEventListener('keyup', markDirty, true);

    // Wrap a few high-level UI entry points so edits are persisted in the host
    // without serialising the whole UI on every mouse move.
    const originalOpenSynthEditor = window.openSynthEditor;
    if (typeof originalOpenSynthEditor === 'function') {
        window.openSynthEditor = function () {
            const result = originalOpenSynthEditor.apply(this, arguments);
            if (loaded) { sendTemplate(); syncActivePatchToHost(false); markDirty(); }
            return result;
        };
    }

    const originalRenderVault = window.renderVault;
    if (typeof originalRenderVault === 'function') {
        window.renderVault = function () {
            const result = originalRenderVault.apply(this, arguments);
            if (loaded && !applyingState) {
                syncActivePatchToHost();
                sendPerformance();
            }
            return result;
        };
    }

    const originalSetVaultPlayMode = window.setVaultPlayMode;
    if (typeof originalSetVaultPlayMode === 'function') {
        window.setVaultPlayMode = function () {
            const result = originalSetVaultPlayMode.apply(this, arguments);
            if (loaded && !applyingState) syncActivePatchToHost(false);
            return result;
        };
    }

    // Selecting a pad or opening the editor changes the active breeder patch.
    // Host MIDI uses the performance state, so resync it immediately.
    const originalPlayPad = window.playPad;
    if (typeof originalPlayPad === 'function') {
        window.playPad = function () {
            const result = originalPlayPad.apply(this, arguments);
            if (loaded && !applyingState) syncActivePatchToHost(false);
            return result;
        };
    }

    const originalSaveArpSequences = window.saveArpSequences;
    if (typeof originalSaveArpSequences === 'function') {
        window.saveArpSequences = function () {
            const result = originalSaveArpSequences.apply(this, arguments);
            if (loaded && !applyingState) markPerformanceDirty(120);
            return result;
        };
    }

    // Pad clicks and vault navigation change the active patch without going
    // through the wrappers above (the UI calls its own local functions), so
    // watch the active-patch key and resync the host performance state.
    setInterval(() => {
        if (loaded && !applyingState) syncActivePatchToHost();
    }, 200);

    document.addEventListener('click', (event) => {
        if (!loaded) return;
        const target = event.target;
        if (target && target.closest && target.closest('#piano-keyboard, #scope-canvas')) return;
        markPerformanceDirty(180);
    }, true);
    document.addEventListener('change', () => {
        if (loaded) markPerformanceDirty(120);
    }, true);

    const originalRenderGrid = window.renderGrid;
    if (typeof originalRenderGrid === 'function') {
        window.renderGrid = function () {
            const result = originalRenderGrid.apply(this, arguments);
            if (loaded) { sendTemplate(); markDirty(); }
            return result;
        };
    }

    console.log('[MITOSIS] native engine attached');
})();
