// Checks the app's Stream Deck control channel (RemoteControl) against a running VMagicAllBody.
// Usage (from native/, with the app running):  node tests/check_remote_control.mjs [port]
// Needs Node.js 22 or newer (built-in WebSocket). Leaves the app's body mode and hand tracking as it
// found them.
const port = Number(process.argv[2] ?? 39590);
const url = `ws://127.0.0.1:${port}`;
let failures = 0;
const check = (name, ok, detail) => {
    console.log(`${ok ? 'PASS' : 'FAIL'}  ${name}${detail ? `  (${detail})` : ''}`);
    if (!ok) failures++;
};

function open(options) {
    return new Promise((resolve, reject) => {
        const ws = new WebSocket(url, options);
        const queue = [];
        const waiters = [];
        ws.onmessage = (e) => {
            const m = JSON.parse(e.data);
            const w = waiters.shift();
            if (w) w(m); else queue.push(m);
        };
        ws.next = (ms = 2000) => new Promise((res, rej) => {
            if (queue.length) return res(queue.shift());
            const t = setTimeout(() => rej(new Error('timeout')), ms);
            waiters.push((m) => { clearTimeout(t); res(m); });
        });
        ws.send2 = (o) => ws.send(JSON.stringify(o));
        ws.onopen = () => resolve(ws);
        ws.onerror = () => reject(new Error('connection refused'));
    });
}

const ws = await open();
const initial = await ws.next();
check('connect: state arrives', initial.event === 'state' && initial.app === 'VMagicAllBody' && initial.protocol === 1,
      JSON.stringify(initial));

ws.send2({ command: 'setBodyMode', value: initial.bodyMode === 'seated' ? 'fullBody' : 'seated' });
let s = await ws.next();
const other = initial.bodyMode === 'seated' ? 'fullBody' : 'seated';
check('setBodyMode switches the mode', s.bodyMode === other, `${initial.bodyMode} -> ${s.bodyMode}`);
ws.send2({ command: 'setBodyMode', value: 'toggle' });
s = await ws.next();
check('setBodyMode toggle switches back', s.bodyMode === initial.bodyMode, s.bodyMode);

ws.send2({ command: 'setHandTracking', value: !initial.handTracking });
s = await ws.next();
check('setHandTracking sets it', s.handTracking === !initial.handTracking, `${initial.handTracking} -> ${s.handTracking}`);
ws.send2({ command: 'setHandTracking', value: 'toggle' });
s = await ws.next();
check('setHandTracking toggle switches back', s.handTracking === initial.handTracking, String(s.handTracking));

// A second client sees changes made by the first.
const ws2 = await open();
await ws2.next();
ws.send2({ command: 'setBodyMode', value: other });
await ws.next();
s = await ws2.next();
check('other clients are told about changes', s.bodyMode === other, s.bodyMode);
ws.send2({ command: 'setBodyMode', value: initial.bodyMode });
await ws.next();
await ws2.next();
ws2.close();

ws.send2({ command: 'getState' });
s = await ws.next();
check('getState answers with the state', s.event === 'state' && s.bodyMode === initial.bodyMode, s.bodyMode);
ws.send2({ command: 'nonsense' });
s = await ws.next();
check('unknown commands get an error', s.event === 'error', s.message);
ws.send2({ command: 'setBodyMode', value: 'upside-down' });
s = await ws.next();
check('bad values get an error', s.event === 'error', s.message);
ws.send2({ command: 'calibrate' });
let calibrateReply = null;
try { calibrateReply = await ws.next(500); } catch { /* no reply expected */ }
check('calibrate is accepted', calibrateReply === null || calibrateReply.event !== 'error', JSON.stringify(calibrateReply));
ws.close();

// Web pages may not drive the app: a connection with a website's Origin is refused.
let webRefused = false;
try {
    const evil = await open({ headers: { Origin: 'https://example.com' } });
    try { await evil.next(1000); } catch { webRefused = true; }
    evil.close();
} catch { webRefused = true; }
check('connections from websites are refused', webRefused);
let localAllowed = false;
try {
    const local = await open({ headers: { Origin: 'file://' } });
    localAllowed = (await local.next()).event === 'state';
    local.close();
} catch { /* refused */ }
check('connections from local pages are accepted', localAllowed);

console.log(failures ? `${failures} FAILED` : 'all passed');
process.exit(failures ? 1 : 0);
