/* ============================================================================
   MITOSIS // pont natif
   ----------------------------------------------------------------------------
   Ce fichier est chargé avant l'application. Dans un VST, JUCE injecte
   window.__JUCE__.backend : on s'en sert pour envoyer des messages au moteur
   C++ et pour recevoir ses événements (télémétrie, MIDI, état). Ouvert dans un
   navigateur, ce pont reste inactif et le prototype continue d'utiliser le Web
   Audio.
   ============================================================================ */
(function () {
    const N = {};
    const listeners = new Map();
    const start = (typeof performance !== 'undefined' && performance.now)
        ? performance.now() : Date.now();

    N.available = !!(window.__JUCE__ && window.__JUCE__.backend);
    N.clock = {
        get currentTime() { return ((typeof performance !== 'undefined' && performance.now)
            ? performance.now() : Date.now()) / 1000; },
        get sampleRate() { return 48000; },
        state: 'running',
        resume() {}
    };

    N.send = function (op, payload) {
        if (!N.available) return;
        const message = Object.assign({ op: op }, payload || {});
        try {
            window.__JUCE__.backend.emitEvent('mitosis', message);
        } catch (err) {
            console.warn('[Mitosis] bridge send failed', err);
        }
    };

    N.on = function (type, fn) {
        if (!listeners.has(type)) listeners.set(type, []);
        listeners.get(type).push(fn);
    };

    N.emit = function (type, payload) {
        const list = listeners.get(type);
        if (!list) return;
        list.forEach(fn => {
            try { fn(payload); } catch (err) { console.error('[Mitosis] bridge handler', err); }
        });
    };

    N.receive = function (payload) {
        let data = payload;
        if (typeof data === 'string') {
            try { data = JSON.parse(data); } catch (err) { return; }
        }
        if (!data || !data.type) return;
        N.emit(data.type, data);
    };

    window.__mitosisReceive = N.receive;
    window.MitosisNative = N;

    if (N.available) {
        // Ask the backend for a first telemetry frame as soon as the page is
        // interactive. The adapter sends the real "uiReady" once the app has
        // finished its own initialisation.
        setTimeout(() => N.send('hello', { origin: 'bridge' }), 0);
    }
})();
