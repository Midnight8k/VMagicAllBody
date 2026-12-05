// VMagic All Body Stream Deck plugin.
//
// Two WebSocket connections:
// - to the Stream Deck software (port and registration given to connectElgatoStreamDeckSocket);
// - to VMagic All Body's local control channel on ws://127.0.0.1:39590 (src/app/RemoteControl.h), which
//   takes commands and reports the app's state. It reconnects every 2 s while the app is closed.
// Keys show the app's state: Stand / Sit / Start / Stop light up (state 1) when that mode is active, and
// the toggles show the current mode. Pressing a key while the app is not running shows an alert.

/* global WebSocket */
(function () {
    'use strict';

    const APP_URL = 'ws://127.0.0.1:39590';
    const RECONNECT_MS = 2000;
    const PREFIX = 'com.vmagicallbody.control.';

    let streamDeck = null; // socket to the Stream Deck software
    let app = null; // socket to VMagic All Body (null while closed)
    let appState = null; // last state the app reported
    const keys = new Map(); // context -> action name (without the prefix)

    // What each key shows for a given app state (null: app not running).
    function stateFor(action, s) {
        if (!s) return 0;
        switch (action) {
        case 'stand': return s.bodyMode === 'fullBody' ? 1 : 0;
        case 'sit': return s.bodyMode === 'seated' ? 1 : 0;
        case 'handson': return s.handTracking ? 1 : 0;
        case 'handsoff': return s.handTracking ? 0 : 1;
        case 'bodytoggle': return s.bodyMode === 'seated' ? 1 : 0;
        case 'handstoggle': return s.handTracking ? 0 : 1;
        default: return 0;
        }
    }

    // The command each key sends to the app.
    function commandFor(action) {
        switch (action) {
        case 'stand': return { command: 'setBodyMode', value: 'fullBody' };
        case 'sit': return { command: 'setBodyMode', value: 'seated' };
        case 'handson': return { command: 'setHandTracking', value: true };
        case 'handsoff': return { command: 'setHandTracking', value: false };
        case 'bodytoggle': return { command: 'setBodyMode', value: 'toggle' };
        case 'handstoggle': return { command: 'setHandTracking', value: 'toggle' };
        case 'calibrate': return { command: 'calibrate' };
        default: return null;
        }
    }

    function toStreamDeck(message) {
        if (streamDeck && streamDeck.readyState === 1) streamDeck.send(JSON.stringify(message));
    }

    function showState(context, action) {
        if (action === 'calibrate') return; // single-state key
        toStreamDeck({ event: 'setState', context, payload: { state: stateFor(action, appState) } });
    }

    function showAll() {
        for (const [context, action] of keys) showState(context, action);
    }

    function connectApp() {
        let socket;
        try {
            socket = new WebSocket(APP_URL);
        } catch (e) {
            setTimeout(connectApp, RECONNECT_MS);
            return;
        }
        socket.onopen = () => { app = socket; };
        socket.onmessage = (e) => {
            let message;
            try { message = JSON.parse(e.data); } catch (err) { return; }
            if (message.event === 'state') {
                appState = message;
                showAll();
            }
        };
        socket.onclose = () => {
            if (app === socket) app = null;
            appState = null;
            showAll();
            setTimeout(connectApp, RECONNECT_MS);
        };
        socket.onerror = () => { /* onclose follows and reconnects */ };
    }

    function onKeyUp(context, action) {
        const command = commandFor(action);
        if (!command || !app || app.readyState !== 1) {
            toStreamDeck({ event: 'showAlert', context });
            return;
        }
        app.send(JSON.stringify(command));
        if (action === 'calibrate') toStreamDeck({ event: 'showOk', context });
        // Other keys change when the app reports its new state.
    }

    // Called by the Stream Deck software when it loads the plugin.
    function connectElgatoStreamDeckSocket(port, pluginUUID, registerEvent) {
        streamDeck = new WebSocket('ws://127.0.0.1:' + port);
        streamDeck.onopen = () => toStreamDeck({ event: registerEvent, uuid: pluginUUID });
        streamDeck.onmessage = (e) => {
            let message;
            try { message = JSON.parse(e.data); } catch (err) { return; }
            const { event, context } = message;
            const action = typeof message.action === 'string' && message.action.startsWith(PREFIX)
                ? message.action.slice(PREFIX.length) : null;
            if (event === 'willAppear' && action) {
                keys.set(context, action);
                showState(context, action);
            } else if (event === 'willDisappear') {
                keys.delete(context);
            } else if (event === 'keyUp' && action) {
                onKeyUp(context, action);
            }
        };
        connectApp();
    }

    globalThis.connectElgatoStreamDeckSocket = connectElgatoStreamDeckSocket;
}());
