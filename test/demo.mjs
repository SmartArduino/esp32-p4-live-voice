// Tries the setup page without a board: serves web/ on localhost and puts the
// simulated board of test/device.c behind navigator.bluetooth.
//   node test/demo.mjs <command that starts the board> [arguments]
// Add ?auto to confirm the code on the "board" after two seconds.
import { spawn } from 'node:child_process';
import { readFile } from 'node:fs/promises';
import { createServer } from 'node:http';
import { extname } from 'node:path';

const [command, ...args] = process.argv.slice(2);
const port = Number(process.env.PORT || 8123);
const web = new URL('../web/', import.meta.url);
const types = { '.html': 'text/html', '.js': 'text/javascript', '.css': 'text/css', '.svg': 'image/svg+xml' };

let board = null, listener = null, queue = [];

function emit(event) {
  if (listener) listener.write(`data: ${JSON.stringify(event)}\n\n`);
  else queue.push(event);
}

function put(kind, body = Buffer.alloc(0)) {
  board?.stdin.write(Buffer.concat([Buffer.from([kind.charCodeAt(0), body.length & 255, body.length >> 8]), body]));
}

function start() {
  board?.kill();
  queue = [];
  let rest = Buffer.alloc(0);
  board = spawn(command, args, { stdio: ['pipe', 'pipe', 'inherit'] });
  board.stdout.on('data', (data) => {
    rest = Buffer.concat([rest, data]);
    while (rest.length >= 3 && rest.length >= 3 + rest.readUInt16LE(1)) {
      const length = rest.readUInt16LE(1), body = rest.subarray(3, 3 + length);
      const kind = String.fromCharCode(rest[0]);
      if (kind === 'S') console.log('board saved', body.toString().replace(/"key":"[^"]*"/, '"key":"(hidden)"'));
      emit({ kind, body: body.toString('base64') });
      rest = rest.subarray(3 + length);
    }
  });
  put('M', Buffer.from([244, 0]));
}

// Runs in the page before app.js.
function fake() {
  const frames = new EventTarget(), device = new EventTarget();
  const wire = (path, body) => fetch(path, { method: 'POST', body });
  const decode = (text) => Uint8Array.from(atob(text), (c) => c.charCodeAt(0));
  let events;
  const disconnect = () => {
    if (!device.gatt.connected) return;
    device.gatt.connected = false;
    events.close();
    device.dispatchEvent(new Event('gattserverdisconnected'));
  };
  const rx = { writeValueWithResponse: async (frame) => { await wire('/fake/frame', frame); } };
  const tx = {
    addEventListener: (name, run) => frames.addEventListener(name, (e) => run({ target: { value: e.detail } })),
    startNotifications: async () => {},
  };
  Object.assign(device, { name: 'P4-Live-DEMO', gatt: { connected: false, disconnect } });
  device.gatt.connect = async () => {
    await wire('/fake/start');
    device.gatt.connected = true;
    events = new EventSource('/fake/events');
    events.onmessage = ({ data }) => {
      const { kind, body } = JSON.parse(data), bytes = decode(body);
      if (kind === 'F') frames.dispatchEvent(new CustomEvent('characteristicvaluechanged', { detail: new DataView(bytes.buffer) }));
      if (kind === 'C') {
        window.boardCode = new DataView(bytes.buffer).getUint32(0, true);
        if (location.search === '?auto') setTimeout(() => wire('/fake/accept'), 2000);
      }
      if (kind === 'R') setTimeout(disconnect, 400);
      if (kind === 'E') disconnect();
    };
    return { getPrimaryService: async () => ({ getCharacteristic: async (id) => (id.startsWith('7b1f0002') ? rx : tx) }) };
  };
  window.boardAccept = () => wire('/fake/accept');
  window.boardVanish = disconnect;
  Object.defineProperty(navigator, 'bluetooth', { configurable: true, value: { requestDevice: async () => device } });
}

createServer(async (request, response) => {
  const path = new URL(request.url, 'http://localhost').pathname;
  if (path === '/fake/events') {
    response.writeHead(200, { 'Content-Type': 'text/event-stream', 'Cache-Control': 'no-store' });
    listener = response;
    for (const event of queue.splice(0)) emit(event);
    return;
  }
  if (path.startsWith('/fake/')) {
    const chunks = [];
    for await (const chunk of request) chunks.push(chunk);
    if (path === '/fake/start') {
      listener = null;
      start();
    } else if (path === '/fake/frame') put('F', Buffer.concat(chunks));
    else if (path === '/fake/accept') put('Y');
    response.end();
    return;
  }
  try {
    const name = path === '/' ? 'index.html' : path.slice(1);
    if (!/^[a-z]+\.[a-z]+$/.test(name)) throw new Error('no such file');
    let body = await readFile(new URL(name, web));
    if (name === 'index.html') {
      // The stand-in has to reach this server, which the real page may not.
      body = body.toString().replaceAll("connect-src 'none'", "connect-src 'self'")
        .replace("script-src 'self'", "script-src 'self' 'unsafe-inline'")
        .replace('<link rel="icon"', `<script>(${fake})()</script>\n<link rel="icon"`);
    }
    response.writeHead(200, { 'Content-Type': `${types[extname(name)]}; charset=utf-8`, 'Cache-Control': 'no-store' });
    response.end(body);
  } catch {
    response.writeHead(404).end('not found');
  }
}).listen(port, '127.0.0.1', () => console.log(`http://localhost:${port}/`));
