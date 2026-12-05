// Runs the Stream Deck plugin's code (streamdeck/.../plugin.js) in Node against a fake Stream Deck and
// the real app, and checks the keys: registration, key images following the app's state, presses
// changing the app, and alerts while the app is closed.
// Usage (from native/, Node.js 22+):
//   node tests/check_streamdeck_plugin.mjs           # with VMagicAllBody running (restores its state)
//   node tests/check_streamdeck_plugin.mjs offline   # with the app closed
import { readFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import vm from 'node:vm';

const offline = process.argv[2] === 'offline';
const pluginJs = readFileSync(fileURLToPath(new URL('../streamdeck/com.vmagicallbody.control.sdPlugin/plugin.js', import.meta.url)), 'utf8');
const manifest = JSON.parse(readFileSync(fileURLToPath(new URL('../streamdeck/com.vmagicallbody.control.sdPlugin/manifest.json', import.meta.url)), 'utf8'));
const SD_PORT = 28196;
let failures = 0;
const check = (name, ok, detail) => {
    console.log(`${ok ? 'PASS' : 'FAIL'}  ${name}${detail ? `  (${detail})` : ''}`);
    if (!ok) failures++;
};
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

// Fake Stream Deck socket: records what the plugin sends, lets the test send events.
class FakeStreamDeck {
    constructor() {
        this.readyState = 0;
        this.sent = [];
        setTimeout(() => { this.readyState = 1; this.onopen?.(); }, 10);
    }
    send(text) { this.sent.push(JSON.parse(text)); }
    emit(message) { this.onmessage?.({ data: JSON.stringify(message) }); }
    close() {}
}
let fake = null;
class PluginWebSocket {
    constructor(url) {
        if (url === `ws://127.0.0.1:${SD_PORT}`) return (fake = new FakeStreamDeck());
        return new WebSocket(url);
    }
}
const sandbox = { WebSocket: PluginWebSocket, setTimeout, clearTimeout, JSON, Map };
sandbox.globalThis = sandbox;
vm.runInNewContext(pluginJs, sandbox, { filename: 'plugin.js' });
sandbox.connectElgatoStreamDeckSocket(SD_PORT, 'PLUGIN-UUID', 'registerPlugin', '{}');
await sleep(100);
check('plugin registers with the Stream Deck', fake.sent[0]?.event === 'registerPlugin' && fake.sent[0]?.uuid === 'PLUGIN-UUID');

const actions = manifest.Actions.map((a) => a.UUID);
check('manifest actions', actions.length === 7 && actions.every((u) => u.startsWith('com.vmagicallbody.control.')), actions.join(', '));
for (const uuid of actions) fake.emit({ event: 'willAppear', action: uuid, context: `ctx-${uuid.split('.').pop()}`, payload: {} });

// The latest state the plugin gave each key.
const shown = () => {
    const s = {};
    for (const m of fake.sent) if (m.event === 'setState') s[m.context.slice(4)] = m.payload.state;
    return s;
};
const press = (name) => fake.emit({ event: 'keyUp', action: `com.vmagicallbody.control.${name}`, context: `ctx-${name}`, payload: {} });
const lastFor = (name, event) => fake.sent.filter((m) => m.context === `ctx-${name}` && m.event === event).length;

if (offline) {
    await sleep(300);
    const s = shown();
    check('app closed: every key shows "not active"', Object.values(s).length === 6 && Object.values(s).every((v) => v === 0), JSON.stringify(s));
    press('sit');
    press('calibrate');
    await sleep(50);
    check('app closed: pressing a key shows an alert', lastFor('sit', 'showAlert') === 1 && lastFor('calibrate', 'showAlert') === 1);
} else {
    // Direct connection to the app, to read its state and restore it at the end.
    const direct = new WebSocket('ws://127.0.0.1:39590');
    const states = [];
    direct.onmessage = (e) => states.push(JSON.parse(e.data));
    await sleep(500);
    const initial = states[0];
    check('app is running', initial?.event === 'state', JSON.stringify(initial));
    const expect = (st) => ({
        stand: st.bodyMode === 'fullBody' ? 1 : 0, sit: st.bodyMode === 'seated' ? 1 : 0,
        handson: st.handTracking ? 1 : 0, handsoff: st.handTracking ? 0 : 1,
        bodytoggle: st.bodyMode === 'seated' ? 1 : 0, handstoggle: st.handTracking ? 0 : 1,
    });
    const same = (a, b) => JSON.stringify(a, Object.keys(a).sort()) === JSON.stringify(b, Object.keys(b).sort());
    check('keys show the app state on connect', same(shown(), expect(initial)), JSON.stringify(shown()));

    const steps = [
        ['sit', { bodyMode: 'seated' }], ['stand', { bodyMode: 'fullBody' }], ['sit', { bodyMode: 'seated' }],
        ['handsoff', { handTracking: false }], ['handson', { handTracking: true }], ['handstoggle', { handTracking: false }],
        ['bodytoggle', { bodyMode: 'fullBody' }],
    ];
    let current = { ...initial };
    for (const [key, change] of steps) {
        press(key);
        await sleep(250);
        current = { ...current, ...change };
        const app = states[states.length - 1];
        const ok = Object.entries(change).every(([k, v]) => app[k] === v) && same(shown(), expect(current));
        check(`press "${key}": app and keys follow`, ok, `app ${app.bodyMode}/${app.handTracking ? 'hands' : 'no hands'}, keys ${JSON.stringify(shown())}`);
    }
    press('calibrate');
    await sleep(100);
    check('press "calibrate": the key confirms', lastFor('calibrate', 'showOk') === 1);
    fake.emit({ event: 'willDisappear', action: 'com.vmagicallbody.control.sit', context: 'ctx-sit', payload: {} });
    const before = fake.sent.length;
    direct.send(JSON.stringify({ command: 'setBodyMode', value: initial.bodyMode }));
    direct.send(JSON.stringify({ command: 'setHandTracking', value: initial.handTracking }));
    await sleep(300);
    check('removed keys are no longer updated', !fake.sent.slice(before).some((m) => m.context === 'ctx-sit'));
    const final = states[states.length - 1];
    check('app state restored', final.bodyMode === initial.bodyMode && final.handTracking === initial.handTracking,
          `${final.bodyMode}/${final.handTracking}`);
    direct.close();
}
console.log(failures ? `${failures} FAILED` : 'all passed');
process.exit(failures ? 1 : 0);
