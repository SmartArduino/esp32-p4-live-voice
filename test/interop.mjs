// Runs the web page's channel (web/link.js) against the board's (main/link.c,
// main/setup.c) in the simulated board of test/device.c.
//   node test/interop.mjs <command that starts the board> [arguments]
import assert from 'node:assert/strict';
import { spawn } from 'node:child_process';
import { Link, formatCode } from '../web/link.js';

const [command, ...args] = process.argv.slice(2);
const KEY = 'sk-proj-good-0123456789abcdefWXYZ';
let passed = 0;

class Board {
  constructor() {
    this.process = spawn(command, args, { stdio: ['pipe', 'pipe', 'inherit'] });
    this.buffer = Buffer.alloc(0);
    this.saved = [];
    this.refused = this.restarts = 0;
    this.frames = [];
    this.code = null;
    this.onFrame = (f) => this.link?.receive(f);
    this.process.stdout.on('data', (d) => this.parse(d));
    this.exited = new Promise((resolve) => this.process.on('exit', resolve));
  }

  parse(data) {
    this.buffer = Buffer.concat([this.buffer, data]);
    while (this.buffer.length >= 3) {
      const kind = String.fromCharCode(this.buffer[0]), length = this.buffer.readUInt16LE(1);
      if (this.buffer.length < 3 + length) return;
      const body = this.buffer.subarray(3, 3 + length);
      this.buffer = this.buffer.subarray(3 + length);
      if (kind === 'F') {
        this.frames.push(new Uint8Array(body));
        this.onFrame(new Uint8Array(body));
      } else if (kind === 'C') this.code = body.readUInt32LE(0);
      else if (kind === 'E') this.refused++;
      else if (kind === 'S') this.saved.push(JSON.parse(body.toString()));
      else if (kind === 'R') this.restarts++;
    }
  }

  put(kind, body = new Uint8Array()) {
    const head = Buffer.from([kind.charCodeAt(0), body.length & 255, body.length >> 8]);
    return new Promise((resolve) => this.process.stdin.write(Buffer.concat([head, body]), resolve));
  }

  mtu(size) {
    return this.put('M', Uint8Array.of(size & 255, size >> 8));
  }

  async close() {
    this.process.stdin.end();
    assert.equal(await this.exited, 0, 'the board crashed');
  }
}

async function until(what, condition) {
  for (let i = 0; i < 500; i++) {
    if (condition()) return;
    await new Promise((resolve) => setTimeout(resolve, 10));
  }
  throw new Error(`timed out: ${what}`);
}

function page(board, tap = (f) => f) {
  const p = { messages: [], code: null, error: null, longest: 0 };
  p.link = new Link({
    write: async (frame) => {
      p.longest = Math.max(p.longest, frame.length);
      const changed = tap(frame);
      if (changed) await board.put('F', changed);
    },
    code: (c) => { p.code = c; },
    message: (text) => p.messages.push(JSON.parse(text)),
    broken: (e) => { p.error = e; },
  });
  board.link = p.link;
  let id = 1;
  p.ask = async (cmd, extra = {}) => {
    const mine = id++;
    await p.link.send(JSON.stringify({ id: mine, cmd, ...extra }));
    await until(cmd, () => p.messages.some((m) => m.id === mine));
    return p.messages.find((m) => m.id === mine);
  };
  return p;
}

async function pair(board, p) {
  await p.link.start();
  await until('codes', () => p.code !== null && board.code !== null);
  assert.equal(p.code, board.code);
  assert.match(formatCode(p.code), /^\d{3} \d{3}$/);
}

async function test(name, run) {
  const board = new Board();
  try {
    await run(board);
    await board.close();
  } catch (error) {
    board.process.kill();
    throw new Error(`${name}: ${error.message}`, { cause: error });
  }
  passed++;
  console.log(`ok  ${name}`);
}

for (const mtu of [20, 100, 244, 509]) {
  await test(`complete setup, ${mtu}-byte packets`, async (board) => {
    await board.mtu(mtu);
    const p = page(board);
    await pair(board, p);
    p.link.confirm();
    await board.put('Y');
    await until('ready', () => p.messages.some((m) => m.event === 'ready'));

    const first = await p.ask('read');
    assert.equal(first.config.has_key, false);
    assert.equal(first.config.model, 'gpt-live-1.2');
    const { networks } = await p.ask('scan');
    assert.deepEqual(networks.map((n) => n.ssid), ['HomeNet-5G', '客厅 2.4G', 'Cafe "Guest"']);

    const prompt = '你是一个耐心的老师。\n'.repeat(60);       // long enough for many packets
    const config = { ssid: 'HomeNet-5G', password: 'pass"word\\', key: KEY, prompt, greeting: '你好！', volume: 35, camera: true };
    const answer = await p.ask('save', { config });
    assert.equal(answer.ok, true);
    assert.equal(answer.config.key_hint, 'WXYZ');
    assert.equal(answer.config.prompt, prompt);
    for (const [name, value] of Object.entries(config)) assert.equal(board.saved[0][name], value, name);
    assert.equal((await p.ask('test')).result, 'ok');

    const bad = await p.ask('save', { config: { volume: 900 } });
    assert.equal(bad.ok, false);
    assert.equal(bad.error, 'volume');
    assert.equal(board.saved.length, 1);

    // Nothing the board ever sends back contains a secret.
    assert.ok(!JSON.stringify(p.messages).includes(KEY) && !JSON.stringify(p.messages).includes('pass\\"word'));
    await p.ask('restart');
    await until('restart', () => board.restarts === 1);
    assert.equal(p.error, null);
    assert.equal(board.refused, 0);
    assert.ok(p.longest <= mtu, `packet of ${p.longest}`);
    if (mtu >= 100) assert.ok(p.longest >= 100);
  });
}

await test('owner confirms on the board before the page', async (board) => {
  await board.mtu(244);
  const p = page(board);
  await pair(board, p);
  await board.put('Y');
  await new Promise((resolve) => setTimeout(resolve, 100));
  assert.equal(p.messages.length, 0);             // nothing is believed yet
  await assert.rejects(p.link.send('{}'));
  await p.link.confirm();
  assert.deepEqual(p.messages, [{ event: 'ready' }]);
  assert.equal((await p.ask('read')).ok, true);
});

await test('board ignores commands before the owner confirms', async (board) => {
  const p = page(board);
  await pair(board, p);
  p.link.confirm();
  await p.link.send(JSON.stringify({ id: 1, cmd: 'save', config: { volume: 1 } }));
  await until('refusal', () => board.refused > 0);
  await board.put('Y');                           // too late, the channel is broken
  await new Promise((resolve) => setTimeout(resolve, 100));
  assert.equal(board.saved.length, 0);
  assert.equal(p.messages.length, 0);
});

await test('a middleman gets different codes on the two screens', async (board) => {
  // The attacker answers the page itself and talks to the board itself.
  const second = new Board();
  const victim = page(second), attacker = page(board);
  await attacker.link.start();
  await victim.link.start();
  await until('codes', () => victim.code !== null && board.code !== null);
  assert.notEqual(victim.code, board.code);
  await second.close();
});

await test('a board that changes its nonce afterwards is caught', async (board) => {
  await board.mtu(244);
  const p = page(board);
  let count = 0;
  board.onFrame = (frame) => {
    if (++count === 2) frame[5] ^= 1;             // the reveal
    p.link.receive(frame);
  };
  await p.link.start();
  await until('error', () => p.error);
  assert.equal(p.code, null);
  assert.match(p.error.message, /changed its mind/);
});

await test('changed, repeated and reordered packets break the channel', async (board) => {
  for (const attack of ['bit', 'repeat', 'drop', 'counter']) {
    await board.put('X');
    await board.mtu(244);
    board.code = null;
    board.refused = 0;
    let armed = false, last = null;
    const p = page(board, (frame) => {
      if (!armed) return frame;
      armed = false;
      if (attack === 'bit') frame[frame.length - 20] ^= 1;
      if (attack === 'counter') frame[5] ^= 1;
      if (attack === 'repeat') last = frame.slice();
      return attack === 'drop' ? null : frame;
    });
    await pair(board, p);
    p.link.confirm();
    await board.put('Y');
    await p.ask('read');
    armed = true;
    const volume = { config: { volume: 5 } };
    const saves = board.saved.length;
    await p.link.send(JSON.stringify({ id: 90, cmd: 'save', ...volume }));
    if (attack === 'repeat') {
      await until('save', () => board.saved.length === saves + 1);
      last[0] = (last[0] & 0xc0) | ((last[0] + 1) & 0x3f);     // even with the right packet number
      await board.put('F', last);
    }
    if (attack === 'drop') await p.link.send(JSON.stringify({ id: 91, cmd: 'save', ...volume }));
    await until(attack, () => board.refused > 0);
    assert.equal(board.saved.length, saves + (attack === 'repeat' ? 1 : 0), attack);
  }
});

await test('malformed handshakes are refused', async (board) => {
  const hello = (body) => Uint8Array.from([0xc0, ...body]);
  const point = new Uint8Array(65).fill(7);
  point[0] = 4;                                    // not on the curve
  const cases = [
    [], [0x80], [0xc0], [0x40, 1], [0xc1, 1, 1, ...point], hello([1, 2, ...point]), hello([1, 1, ...point]),
    hello([1, 1, ...point.slice(0, 64)]), hello([1, 1, ...new Uint8Array(65)]), hello([3, ...new Uint8Array(16)]),
    hello([0x10, 0, 0, 0, 0, ...new Uint8Array(20)]), hello([0x10]), hello([9]),
  ];
  for (const bytes of cases) {
    await board.put('X');
    const before = board.refused;
    await board.mtu(509);
    await board.put('F', Uint8Array.from(bytes));
    if (bytes.length === 1 && bytes[0] === 0x80) continue;     // an unfinished message is fine
    await until(`refusal of ${bytes.length} bytes`, () => board.refused > before);
  }
  // A message that never ends stops at the limit.
  await board.put('X');
  const before = board.refused;
  for (let i = 0; i < 20; i++) await board.put('F', Uint8Array.from([(i ? 0 : 0x80) | i, ...new Uint8Array(499)]));
  await until('limit', () => board.refused > before);
  // And the board is still usable for an honest page.
  await board.put('X');
  await board.mtu(244);
  board.code = null;
  await pair(board, page(board));
});

console.log(`interop: ${passed} scenarios passed`);
