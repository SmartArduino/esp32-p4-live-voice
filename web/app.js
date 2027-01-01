// The setup page: finds the board, walks through pairing, shows the form.
import { Link, formatCode } from './link.js';
import { texts } from './texts.js';

const SERVICE = '7b1f0001-5c2a-4d0e-9a61-9d3c4f2e8a10';
const RX = '7b1f0002-5c2a-4d0e-9a61-9d3c4f2e8a10';     // page → board
const TX = '7b1f0003-5c2a-4d0e-9a61-9d3c4f2e8a10';     // board → page
const VOICES = ['marin', 'cedar', 'alloy', 'ash', 'ballad', 'coral', 'echo', 'sage', 'shimmer', 'verse',
  'willow', 'stone', 'gleam', 'halo', 'vesper', 'pearl', 'quartz', 'ripple', 'meridian', 'tempo', 'bailin', 'tanyang'];
const MAX_BYTES = { ssid: 32, password: 64, key: 250, model: 63, backend: 63, voice: 63, prompt: 2000, greeting: 200 };

const $ = (id) => document.getElementById(id);
const bytes = (text) => new TextEncoder().encode(text).length;
let language = (navigator.language || 'zh').toLowerCase().startsWith('zh') ? 'zh' : 'en';
const t = (name) => texts[language][name] ?? texts.zh[name] ?? name;

let board = null;       // { device, link, pending, next }
let stored = null;      // what the board told us about its settings
let dynamic = () => {}; // rewrites texts that are not plain data-t ones

// ---- Views

function view(name, refresh = () => {}) {
  for (const section of document.querySelectorAll('main > section')) section.hidden = section.id !== `view-${name}`;
  dynamic = refresh;
  refresh();
  window.scrollTo(0, 0);
}

const wait = (name) => view('wait', () => { $('wait-text').textContent = t(name); });

function translate() {
  document.documentElement.lang = language === 'zh' ? 'zh-CN' : 'en';
  document.title = t('pageTitle');
  for (const e of document.querySelectorAll('[data-t]')) e.textContent = t(e.dataset.t);
  $('language').textContent = language === 'zh' ? 'English' : '中文';
  support();
  dynamic();
}

function support() {
  const bluetooth = 'bluetooth' in navigator && window.isSecureContext;
  $('connect').disabled = !bluetooth;
  $('unsupported').hidden = bluetooth;
  const phone = /iPhone|iPad|iPod/.test(navigator.userAgent) ||
    (/Mac/.test(navigator.userAgent) && navigator.maxTouchPoints > 1);
  $('unsupported-text').textContent = t(phone ? 'unsupportedApple' : 'unsupportedOther');
}

// ---- Connection

async function connect() {
  let device;
  try {
    device = await navigator.bluetooth.requestDevice({ filters: [{ services: [SERVICE] }] });
  } catch (error) {
    // Closing the chooser is not an error.
    if (error.name !== 'NotFoundError') end('failTitle', 'failBluetooth');
    return;
  }
  const session = { device, pending: new Map(), next: 1, trusted: false, over: false };
  board = session;
  wait('waitConnect');
  device.addEventListener('gattserverdisconnected', () => lost(session));
  try {
    const server = await device.gatt.connect();
    const service = await server.getPrimaryService(SERVICE);
    const rx = await service.getCharacteristic(RX);
    const tx = await service.getCharacteristic(TX);
    session.link = new Link({
      write: (frame) => rx.writeValueWithResponse(frame),
      code: (code) => compare(session, code),
      message: (text) => receive(session, JSON.parse(text)),
      broken: () => finish(session, 'failTitle', 'failChannel'),
    });
    tx.addEventListener('characteristicvaluechanged', ({ target: { value } }) =>
      session.link.receive(new Uint8Array(value.buffer, value.byteOffset, value.byteLength)));
    await tx.startNotifications();
    await session.link.start();
  } catch {
    finish(session, 'failTitle', 'failConnect');
  }
}

function compare(session, code) {
  if (session !== board) return;
  $('code').textContent = formatCode(code);
  view('code');
}

async function receive(session, message) {
  if (session !== board) return;
  if (message.event === 'ready') {
    session.trusted = true;
    wait('waitRead');
    try {
      const answer = await request('read');
      fill(answer.config);
      view('form');
      if (!stored.ssid) scan();
    } catch {
      finish(session, 'failTitle', 'failChannel');
    }
    return;
  }
  const waiting = session.pending.get(message.id);
  if (!waiting) return;
  session.pending.delete(message.id);
  waiting.resolve(message);
}

function request(cmd, extra = {}) {
  const session = board;
  return new Promise((resolve, reject) => {
    if (!session || session.over) {
      reject(new Error('not connected'));
      return;
    }
    const id = session.next++;
    session.pending.set(id, { resolve, reject });
    session.link.send(JSON.stringify({ id, cmd, ...extra })).catch((error) => {
      session.pending.delete(id);
      reject(error);
    });
  });
}

// Ends the session once, whatever noticed it first.
function finish(session, title, text) {
  if (session.over) return;
  session.over = true;
  for (const { reject } of session.pending.values()) reject(new Error('connection ended'));
  session.pending.clear();
  if (session.device.gatt.connected) session.device.gatt.disconnect();
  if (session === board) end(title, text);
}

function lost(session) {
  if (session.restarting) finish(session, 'doneTitle', 'doneText');
  else finish(session, 'lostTitle', session.trusted ? 'lostText' : 'lostEarly');
}

function end(title, text) {
  board = null;
  $('key').value = $('password').value = '';
  view('end', () => {
    $('end-title').textContent = t(title);
    $('end-text').textContent = t(text);
  });
}

// ---- Form

function fill(config) {
  stored = config;
  for (const name of ['ssid', 'model', 'backend', 'voice', 'prompt', 'greeting', 'lang']) $(name).value = config[name];
  for (const name of ['search', 'camera', 'echo']) $(name).checked = config[name];
  $('rotate').value = String(config.rotate);
  $('volume').value = config.volume;
  $('volume-value').textContent = `${config.volume}%`;
  $('password').value = $('key').value = '';
  $('open').checked = Boolean(config.ssid) && !config.has_password;
  $('device-name').textContent = board.device.name || 'P4-Live';
  hints();
  openChanged();
  dynamic = hints;
}

function hints() {
  if (!stored) return;
  const sameNetwork = stored.has_password && $('ssid').value === stored.ssid;
  $('password').placeholder = sameNetwork ? t('unchanged') : '';
  $('key').placeholder = stored.has_key ? `${t('unchanged')} (…${stored.key_hint})` : 'sk-…';
  $('prompt').placeholder = t('promptPlaceholder');
  $('greeting').placeholder = t('greetingPlaceholder');
}

function openChanged() {
  $('password').disabled = $('open').checked;
  if ($('open').checked) $('password').value = '';
}

// Only what the owner changed or must be sent, or the field that is wrong.
function collect() {
  const config = {};
  for (const name of ['ssid', 'model', 'backend', 'voice', 'prompt', 'greeting', 'lang']) config[name] = $(name).value;
  for (const name of ['model', 'backend', 'voice']) config[name] = config[name].trim();
  for (const name of ['search', 'camera', 'echo']) config[name] = $(name).checked;
  config.rotate = Number($('rotate').value);
  config.volume = Number($('volume').value);

  if (!config.ssid) return { bad: 'ssid' };
  const password = $('password').value;
  if ($('open').checked) config.password = '';
  else if (password) config.password = password;
  else if (!stored.has_password || config.ssid !== stored.ssid) return { bad: 'password' };
  if (config.password && (config.password.length < 8 || (config.password.length === 64 && !/^[0-9a-f]+$/i.test(config.password))))
    return { bad: 'password' };

  const key = $('key').value.trim();
  if (key) config.key = key;
  else if (!stored.has_key) return { bad: 'key' };
  if (key && !/^[\x21-\x7e]{20,}$/.test(key)) return { bad: 'key' };
  for (const name of ['model', 'backend', 'voice']) if (!/^[\x21-\x7e]+$/.test(config[name])) return { bad: name };
  for (const [name, most] of Object.entries(MAX_BYTES)) if (bytes(config[name] ?? '') > most) return { bad: name };
  return { config };
}

function complain(field) {
  const error = $('form-error');
  error.hidden = !field;
  if (!field) return;
  error.textContent = t(`bad_${field}`);
  const input = $(field);
  if (!input) return;
  input.closest('details')?.setAttribute('open', '');
  input.focus();
}

async function save(event) {
  event.preventDefault();
  const { bad, config } = collect();
  complain(bad);
  if (bad) return;
  const session = board;
  wait('waitSave');
  try {
    const answer = await request('save', { config });
    fill(answer.config);
    if (!answer.ok) {
      view('form', hints);
      complain(answer.error);
      return;
    }
    wait('waitTest');
    result((await request('test')).result);
  } catch {
    finish(session, 'lostTitle', 'lostText');
  }
}

function result(code) {
  const good = code === 'ok';
  const known = `result_${code}` in texts.zh ? `result_${code}` : 'result_other';
  view('result', () => {
    $('result-title').textContent = t(good ? 'resultGood' : code === 'scope' ? 'resultMaybe' : 'resultBad');
    $('result-text').textContent = t(known).replace('{code}', code);
    hints();
  });
}

async function scan() {
  const button = $('scan'), list = $('network-list');
  button.disabled = true;
  list.hidden = false;
  list.textContent = t('scanning');
  try {
    const { networks } = await request('scan');
    list.textContent = networks.length ? '' : t('scanNone');
    $('networks').replaceChildren();
    for (const { ssid, rssi, secure } of networks) {
      const row = document.createElement('button'), name = document.createElement('span'), signal = document.createElement('span');
      row.type = 'button';
      name.className = 'name';
      name.textContent = ssid;
      signal.className = 'signal';
      signal.textContent = `${secure ? '' : `${t('openShort')} · `}${rssi} dBm`;
      row.append(name, signal);
      row.addEventListener('click', () => {
        $('ssid').value = ssid;
        $('open').checked = !secure;
        openChanged();
        hints();
        list.hidden = true;
        (secure ? $('password') : $('key')).focus();
      });
      list.append(row);
      const option = document.createElement('option');
      option.value = ssid;
      $('networks').append(option);
    }
  } catch {
    list.textContent = t('scanNone');
  }
  button.disabled = false;
}

async function erase() {
  if (!confirm(t('eraseAsk'))) return;
  const session = board;
  try {
    const answer = await request('erase');
    fill(answer.config);
    complain(answer.ok ? '' : 'storage');
    if (answer.ok) alert(t('erased'));
  } catch {
    finish(session, 'lostTitle', 'lostText');
  }
}

async function restart() {
  const session = board;
  session.restarting = true;
  wait('waitRestart');
  try {
    await request('restart');
  } catch { /* the board may be gone before the answer is */ }
  setTimeout(() => finish(session, 'doneTitle', 'doneText'), 1500);
}

// ---- Wiring

for (const name of VOICES) {
  const option = document.createElement('option');
  option.value = name;
  $('voices').append(option);
}
$('language').addEventListener('click', () => {
  language = language === 'zh' ? 'en' : 'zh';
  translate();
});
$('connect').addEventListener('click', connect);
$('again').addEventListener('click', () => view('start'));
$('code-yes').addEventListener('click', () => {
  if (!board) return;
  wait('waitBoard');
  board.link.confirm();
});
$('code-no').addEventListener('click', () => board && finish(board, 'mismatchTitle', 'mismatchText'));
$('scan').addEventListener('click', scan);
$('form').addEventListener('submit', save);
$('back').addEventListener('click', () => view('form', hints));
$('restart').addEventListener('click', restart);
$('erase').addEventListener('click', erase);
$('ssid').addEventListener('input', hints);
$('open').addEventListener('change', openChanged);
$('volume').addEventListener('input', () => { $('volume-value').textContent = `${$('volume').value}%`; });
for (const button of document.querySelectorAll('.reveal')) {
  button.addEventListener('click', () => {
    const input = $(button.dataset.for), hidden = input.type === 'password';
    input.type = hidden ? 'text' : 'password';
    button.dataset.t = hidden ? 'hide' : 'show';
    button.textContent = t(button.dataset.t);
  });
}
translate();
