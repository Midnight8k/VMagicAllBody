// Checks the app's extension channel (ExtensionServer) from outside, as an extension's program would use it.
// Usage (from native/):
//   1. In the app: settings > Extensions > Developer tools > Load folder..., choose tests/data/extension-check,
//      Allow, then Copy connection details.
//   2. Paste into PowerShell, then run:  node tests/check_extensions.mjs
// Needs Node.js 22 or newer (built-in WebSocket). Leaves the app's body mode as it found it.
const url = process.env.VMAB_EXTENSION_URL;
const token = process.env.VMAB_EXTENSION_TOKEN;
if (!url || !token) {
    console.error('VMAB_EXTENSION_URL and VMAB_EXTENSION_TOKEN are not set: paste the connection details first.');
    process.exit(2);
}
let failures = 0;
const check = (name, ok, detail) => {
    console.log(`${ok ? 'PASS' : 'FAIL'}  ${name}${detail ? `  (${detail})` : ''}`);
    if (!ok) failures++;
};
const sleep = (ms) => new Promise((done) => setTimeout(done, ms));

function open(options) {
    return new Promise((resolve, reject) => {
        const ws = new WebSocket(url, options);
        const messages = [];
        const waiters = [];
        let lastId = 0;
        ws.onmessage = (e) => {
            const m = JSON.parse(e.data);
            messages.push(m);
            for (const w of [...waiters]) if (w.match(m)) { waiters.splice(waiters.indexOf(w), 1); w.done(m); }
        };
        ws.messages = messages;
        ws.waitFor = (match, ms = 2000) => new Promise((done, fail) => {
            const timer = setTimeout(() => fail(new Error('timeout')), ms);
            waiters.push({ match, done: (m) => { clearTimeout(timer); done(m); } });
        });
        ws.tell = (o) => ws.send(JSON.stringify(o));
        ws.ask = (o) => { const id = ++lastId; const answer = ws.waitFor((m) => m.id === id); ws.tell({ ...o, id }); return answer; };
        ws.closed = new Promise((done) => { ws.onclose = () => done(true); });
        ws.onopen = () => resolve(ws);
        ws.onerror = () => reject(new Error('connection refused'));
    });
}
const isRefused = async (options) => { try { (await open(options)).close(); return false; } catch { return true; } };

for (const origin of ['https://example.com', 'null', 'http://localhost'])
    check(`a web page (${origin}) is refused`, await isRefused({ headers: { Origin: origin } }));

const stranger = await open();
stranger.tell({ type: 'hello', api: 1, token: 'wrong' });
await Promise.race([stranger.closed, sleep(2000)]);
check('a wrong token is refused', stranger.messages[0]?.code === 'bad_token' && stranger.readyState === WebSocket.CLOSED);

const ws = await open();
const greeting = ws.waitFor((m) => m.type === 'welcome' || m.type === 'error');
ws.tell({ type: 'hello', api: 1, token });
const welcome = await greeting;
check('hello is welcomed', welcome.type === 'welcome' && welcome.bones?.length === 52, welcome.message ?? `app ${welcome.app}`);
if (welcome.type !== 'welcome') process.exit(1);
check('only the approved permissions are given', JSON.stringify(welcome.permissions) === '["pose.read","app.control"]',
      welcome.permissions.join(', '));

const denied = await ws.ask({ type: 'setPose', bones: {} });
check('moving the avatar is refused without permission', denied.code === 'permission_denied', denied.message);
const tooFast = await ws.ask({ type: 'subscribe', rate: 1000 });
check('a wrong rate is refused', tooFast.code === 'bad_value', tooFast.message);

for (const rate of [60, 10]) {
    check(`subscribe at ${rate}`, (await ws.ask({ type: 'subscribe', stage: 'tracked', rate })).type === 'ok');
    await ws.waitFor((m) => m.type === 'pose');
    const from = ws.messages.length;
    const start = performance.now();
    await sleep(5000);
    const seconds = (performance.now() - start) / 1000;
    const poses = ws.messages.slice(from).filter((m) => m.type === 'pose');
    const times = poses.map((p) => p.time);
    const gaps = times.slice(1).map((t, i) => (t - times[i]) * 1000);
    const perSecond = poses.length / seconds;
    check(`${rate} poses a second arrive`, Math.abs(perSecond - rate) <= rate * 0.05,
          `${perSecond.toFixed(1)} a second, longest gap ${Math.max(...gaps).toFixed(0)} ms`);
    const valid = poses.every((p) => Object.keys(p.bones).length === 52
        && Object.values(p.bones).every((q) => q.length === 4 && Math.abs(Math.hypot(...q) - 1) < 1e-3));
    check('every pose is complete', poses.length > 0 && valid);
}
check('poses stop', (await ws.ask({ type: 'subscribe', rate: 0 })).type === 'ok');

const mode = welcome.state.bodyMode;
const other = mode === 'seated' ? 'fullBody' : 'seated';
for (const value of [other, mode]) {
    const changed = ws.waitFor((m) => m.type === 'state');
    ws.tell({ type: 'command', name: 'setBodyMode', value });
    const state = (await changed).state;
    check(`setBodyMode ${value}`, state.bodyMode === value, JSON.stringify(state));
}
check('a status is accepted', (await ws.ask({ type: 'status', level: 'ok', text: 'All checks done' })).type === 'ok');
ws.close();
await ws.closed;

console.log(failures ? `${failures} FAILED` : 'all passed');
process.exit(failures ? 1 : 0);
