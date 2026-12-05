// VMagic All Body Stream Deck plugin.
//
// What it does
//   Seven keys (declared in manifest.json) that switch VMagic All Body between Full body and Seated,
//   start or stop Seated mode's hand tracking, and calibrate. The keys also show the app's current
//   state, so a glance at the Stream Deck tells you which mode is on.
//
// How it is wired
//   The plugin is a bridge between two local WebSocket connections:
//
//     Stream Deck software  <--(1)-->  this plugin  <--(2)-->  VMagic All Body
//
//   (1) To the Stream Deck software, on the port it passes to connectElgatoStreamDeckSocket() when it
//       loads plugin.html (Stream Deck SDK version 2, "CodePath" in manifest.json). Stream Deck sends
//       key events (willAppear, willDisappear, keyUp); the plugin answers with setState, showAlert and
//       showOk.
//   (2) To the app's control channel on ws://127.0.0.1:39590 (native/src/app/RemoteControl.h). The
//       plugin sends JSON commands; the app replies with its state when the plugin connects and again
//       every time the state changes, however it changed (a key, the app's own buttons, Ctrl+B, Ctrl+H).
//
// Design choices
//   - The app is the single source of truth. A key never changes its own image when pressed: it sends
//     a command and waits for the app's state message, so keys can't drift out of sync with the app,
//     and several Stream Decks (or other tools) stay consistent.
//   - The app may start after Stream Deck, close, or restart (a language change restarts it). The
//     plugin retries the connection every 2 s for as long as Stream Deck runs, so no manual reconnect
//     is ever needed.
//   - While the app is closed, every key shows its "off" image and a press shows Stream Deck's alert
//     triangle, so a press is never silently lost.
//
// Key states (the "States" array of each action in manifest.json; "DisableAutomaticStates" stops
// Stream Deck from flipping them on its own):
//   0 = off / not active, 1 = lit (teal) / active. For the toggles, 0 and 1 show the two modes.
//
// Tests: native/tests/check_streamdeck_plugin.mjs runs this file in Node against a fake Stream Deck
// and the real app. No build step: Stream Deck loads this file as it is.

/* global WebSocket */
(function () {
    'use strict';

    const APP_URL = 'ws://127.0.0.1:39590'; // RemoteControl::kDefaultPort; localhost only
    const RECONNECT_MS = 2000; // how often to look for the app while it is not running
    const PREFIX = 'com.vmagicallbody.control.'; // action UUID prefix in manifest.json

    let streamDeck = null; // socket to the Stream Deck software
    let app = null; // socket to VMagic All Body (null while closed or still connecting)
    let appState = null; // last state message the app sent (null while the app is not running)

    // Every key currently on a Stream Deck page, by its context (a unique id Stream Deck gives each
    // placed key), mapped to the action name without the prefix ('stand', 'sit', 'calibrate'...).
    // The same action can be placed on several keys, and keys come and go as pages and profiles change.
    const keys = new Map();

    // Which image (state index) a key shows for the app's state. `s` is the app's last state message,
    // or null while the app is not running, which shows every key as off.
    function stateFor(action, s) {
        if (!s) return 0;
        switch (action) {
        case 'stand': return s.bodyMode === 'fullBody' ? 1 : 0; // lit while Full body is on
        case 'sit': return s.bodyMode === 'seated' ? 1 : 0; // lit while Seated is on
        case 'handson': return s.handTracking ? 1 : 0; // lit while hands are tracked
        case 'handsoff': return s.handTracking ? 0 : 1; // lit while hand tracking is stopped
        case 'bodytoggle': return s.bodyMode === 'seated' ? 1 : 0; // 0 shows "stand", 1 shows "sit"
        case 'handstoggle': return s.handTracking ? 0 : 1; // 0 shows "hands on", 1 shows "hands off"
        default: return 0;
        }
    }

    // The command each key sends to the app (the protocol is in native/src/app/RemoteControl.h).
    // The toggles send "toggle" rather than a value worked out here, so the app decides from its own
    // current state, even if this plugin's copy of the state is a moment old.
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

    // Sends a message to the Stream Deck software, if it is connected (readyState 1 = OPEN).
    function toStreamDeck(message) {
        if (streamDeck && streamDeck.readyState === 1) streamDeck.send(JSON.stringify(message));
    }

    // Sets one key's image from the app's state.
    function showState(context, action) {
        if (action === 'calibrate') return; // single-state key: it has nothing to show
        toStreamDeck({ event: 'setState', context, payload: { state: stateFor(action, appState) } });
    }

    // Refreshes every visible key, after the app's state changed or the app came or went.
    function showAll() {
        for (const [context, action] of keys) showState(context, action);
    }

    // Connects to the app's control channel and keeps reconnecting while the app is not running.
    function connectApp() {
        let socket;
        try {
            socket = new WebSocket(APP_URL);
        } catch (e) {
            setTimeout(connectApp, RECONNECT_MS);
            return;
        }
        // Commands go out only once the socket is open; until then `app` stays null and presses alert.
        socket.onopen = () => { app = socket; };
        socket.onmessage = (e) => {
            let message;
            try { message = JSON.parse(e.data); } catch (err) { return; }
            // The app sends its state on connect and on every change. Error replies
            // ({"event": "error"}) can't happen for the commands this plugin sends, so they are ignored.
            if (message.event === 'state') {
                appState = message;
                showAll();
            }
        };
        socket.onclose = () => {
            // The app closed (or was never running): show every key as off, then look for it again.
            if (app === socket) app = null;
            appState = null;
            showAll();
            setTimeout(connectApp, RECONNECT_MS);
        };
        socket.onerror = () => { /* onclose follows and reconnects */ };
    }

    // A key was released: send its command, or alert if the app can't be reached.
    // keyUp rather than keyDown, like Stream Deck's own actions, so a press acts when the key is let go.
    function onKeyUp(context, action) {
        const command = commandFor(action);
        if (!command || !app || app.readyState !== 1) {
            toStreamDeck({ event: 'showAlert', context }); // the warning triangle
            return;
        }
        app.send(JSON.stringify(command));
        // Calibrate has no state to show, so the key confirms with Stream Deck's tick instead.
        if (action === 'calibrate') toStreamDeck({ event: 'showOk', context });
        // Other keys change when the app reports its new state.
    }

    // Entry point. The Stream Deck software calls this global function when it loads plugin.html,
    // with the port of its WebSocket, this plugin instance's id, and the name of the event that
    // registers the plugin. (The remaining arguments, the app and device info, aren't needed.)
    function connectElgatoStreamDeckSocket(port, pluginUUID, registerEvent) {
        streamDeck = new WebSocket('ws://127.0.0.1:' + port);
        streamDeck.onopen = () => toStreamDeck({ event: registerEvent, uuid: pluginUUID });
        streamDeck.onmessage = (e) => {
            let message;
            try { message = JSON.parse(e.data); } catch (err) { return; }
            const { event, context } = message;
            // Only this plugin's actions: 'com.vmagicallbody.control.sit' -> 'sit'.
            const action = typeof message.action === 'string' && message.action.startsWith(PREFIX)
                ? message.action.slice(PREFIX.length) : null;
            if (event === 'willAppear' && action) {
                // A key came into view (Stream Deck started, page or profile switched, key added):
                // remember it and show the current state straight away.
                keys.set(context, action);
                showState(context, action);
            } else if (event === 'willDisappear') {
                // The key left the screen; Stream Deck no longer accepts updates for it.
                keys.delete(context);
            } else if (event === 'keyUp' && action) {
                onKeyUp(context, action);
            }
        };
        connectApp();
    }

    // Stream Deck looks the entry point up by name on the page's global object.
    globalThis.connectElgatoStreamDeckSocket = connectElgatoStreamDeckSocket;
}());
