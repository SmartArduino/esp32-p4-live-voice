// The page's end of the encrypted channel, the counterpart of main/link.c.
// docs/PROTOCOL.md describes every byte. Runs in browsers and in Node (tests).

const VERSION = 1;
const HELLO = 0x01, KEY = 0x02, NONCE = 0x03, REVEAL = 0x04, SEALED = 0x10;
const FIRST = 0x80, LAST = 0x40, SEQUENCE = 0x3f;
const POINT = 65, HASH = 32, NONCE_SIZE = 16, HEAD = 5, TAG = 16;
export const MESSAGE_MAX = 6 * 1024;
const SMALLEST_FRAME = 20;

const utf8 = new TextEncoder();
const curve = { name: 'ECDH', namedCurve: 'P-256' };

function join(...parts) {
  const out = new Uint8Array(parts.reduce((n, p) => n + p.length, 0));
  let at = 0;
  for (const p of parts) {
    out.set(p, at);
    at += p.length;
  }
  return out;
}

const sha256 = async (...parts) => new Uint8Array(await crypto.subtle.digest('SHA-256', join(...parts)));

function same(a, b) {
  let difference = a.length ^ b.length;
  for (let i = 0; i < a.length && i < b.length; i++) difference |= a[i] ^ b[i];
  return difference === 0;
}

export class Link {
  // write(frame) sends one BLE packet and resolves when the board has it.
  // code(number) shows the six digits. message(text) gets decrypted text.
  // broken(error) is called once when the channel cannot go on.
  constructor({ write, code, message, broken }) {
    Object.assign(this, { write, code, message, broken });
    this.state = 'new';
    this.frame = SMALLEST_FRAME;
    this.sequenceIn = this.sequenceOut = 0;
    this.received = this.sent = 0;
    this.parts = null;
    this.size = 0;
    this.incoming = Promise.resolve();
    this.outgoing = Promise.resolve();
    this.confirmed = false;
    this.early = [];
  }

  async start() {
    this.pair = await crypto.subtle.generateKey(curve, false, ['deriveBits']);
    this.pageKey = new Uint8Array(await crypto.subtle.exportKey('raw', this.pair.publicKey));
    this.pageNonce = crypto.getRandomValues(new Uint8Array(NONCE_SIZE));
    this.state = 'key';
    await this.transmit(join([HELLO, VERSION], this.pageKey));
  }

  // The owner says the numbers match. Nothing is sent or read before this.
  confirm() {
    if (this.state !== 'owner') throw new Error('not waiting for the owner');
    this.state = 'ready';
    this.incoming = this.incoming.then(async () => {
      const early = this.early;
      this.early = [];
      for (const m of early) await this.open(m);
    }).catch((e) => this.fail(e));
    return this.incoming;
  }

  send(text) {
    if (this.state !== 'ready') return Promise.reject(new Error('channel is not ready'));
    const plain = utf8.encode(text);
    if (plain.length > MESSAGE_MAX - HEAD - TAG) return Promise.reject(new Error('message is too long'));
    const head = new Uint8Array(HEAD);
    head[0] = SEALED;
    new DataView(head.buffer).setUint32(1, this.sent++);
    return this.queue(async () => {
      const sealed = await crypto.subtle.encrypt(
        { name: 'AES-GCM', iv: iv(head), additionalData: head }, this.sendKey, plain);
      plain.fill(0);
      await this.transmitNow(join(head, new Uint8Array(sealed)));
    });
  }

  // One packet from the board.
  receive(frame) {
    const copy = new Uint8Array(frame);
    this.incoming = this.incoming.then(() => this.take(copy)).catch((e) => this.fail(e));
    return this.incoming;
  }

  fail(error) {
    if (this.state === 'broken') return;
    this.state = 'broken';
    this.broken(error);
  }

  queue(job) {
    const result = this.outgoing.then(job);
    this.outgoing = result.catch(() => {});
    return result;
  }

  transmit(message) {
    return this.queue(() => this.transmitNow(message));
  }

  async transmitNow(message) {
    const room = this.frame - 1;
    let at = 0;
    do {
      const part = message.subarray(at, at + room);
      const head = (at === 0 ? FIRST : 0) | (at + part.length === message.length ? LAST : 0) |
        (this.sequenceOut++ & SEQUENCE);
      await this.write(join([head], part));
      at += part.length;
    } while (at < message.length);
  }

  async take(frame) {
    if (this.state === 'broken') return;
    if (frame.length < 1) throw new Error('empty packet');
    const first = Boolean(frame[0] & FIRST);
    if (first !== (this.parts === null) || (frame[0] & SEQUENCE) !== this.sequenceIn) throw new Error('lost packet');
    this.sequenceIn = (this.sequenceIn + 1) & SEQUENCE;
    if (first) {
      this.parts = [];
      this.size = 0;
    }
    this.parts.push(frame.subarray(1));
    this.size += frame.length - 1;
    if (this.size > MESSAGE_MAX) throw new Error('message is too long');
    // A packet this long got through, so the connection carries as much back.
    if (frame.length > this.frame) this.frame = frame.length;
    if (!(frame[0] & LAST)) return;
    const message = join(...this.parts);
    this.parts = null;
    await this.dispatch(message);
  }

  async dispatch(m) {
    if (m[0] === KEY && this.state === 'key' && m.length === 2 + POINT + HASH) {
      if (m[1] !== VERSION) throw new Error('unknown version');
      this.boardKey = m.slice(2, 2 + POINT);
      this.commitment = m.slice(2 + POINT);
      this.state = 'reveal';
      await this.transmit(join([NONCE], this.pageNonce));
    } else if (m[0] === REVEAL && this.state === 'reveal' && m.length === 1 + NONCE_SIZE) {
      await this.agree(m.slice(1));
    } else if (m[0] === SEALED && this.state === 'owner') {
      // The owner was quicker on the board than on the page.
      if (this.early.length >= 4) throw new Error('unexpected message');
      this.early.push(m);
    } else if (m[0] === SEALED && this.state === 'ready') {
      await this.open(m);
    } else {
      throw new Error('unexpected message');
    }
  }

  async agree(boardNonce) {
    const commitment = await sha256(utf8.encode('p4live/1 commit'), this.boardKey, this.pageKey, boardNonce);
    if (!same(commitment, this.commitment)) throw new Error('the board changed its mind');
    const transcript = await sha256(utf8.encode('p4live/1'), this.pageKey, this.boardKey, this.pageNonce, boardNonce);
    const digest = await sha256(utf8.encode('p4live/1 code'), transcript);

    // Rejects points that are not on the curve.
    const peer = await crypto.subtle.importKey('raw', this.boardKey, curve, false, []);
    const secret = await crypto.subtle.deriveBits({ name: 'ECDH', public: peer }, this.pair.privateKey, 256);
    const base = await crypto.subtle.importKey('raw', secret, 'HKDF', false, ['deriveBits']);
    const keys = new Uint8Array(await crypto.subtle.deriveBits(
      { name: 'HKDF', hash: 'SHA-256', salt: transcript, info: utf8.encode('p4live/1 keys') }, base, 512));
    this.sendKey = await crypto.subtle.importKey('raw', keys.subarray(0, 32), 'AES-GCM', false, ['encrypt']);
    this.receiveKey = await crypto.subtle.importKey('raw', keys.subarray(32), 'AES-GCM', false, ['decrypt']);
    keys.fill(0);
    this.pair = null;
    this.state = 'owner';
    this.code(new DataView(digest.buffer).getUint32(0) % 1000000);
  }

  async open(m) {
    if (m.length < HEAD + TAG) throw new Error('short message');
    const head = m.subarray(0, HEAD);
    if (new DataView(m.buffer, m.byteOffset).getUint32(1) !== this.received) throw new Error('lost message');
    const plain = await crypto.subtle.decrypt(
      { name: 'AES-GCM', iv: iv(head), additionalData: head }, this.receiveKey, m.subarray(HEAD));
    this.received++;
    this.message(new TextDecoder().decode(plain));
  }
}

function iv(head) {
  const out = new Uint8Array(12);
  out.set(head.subarray(1, HEAD), 8);
  return out;
}

export const formatCode = (code) => {
  const digits = String(code).padStart(6, '0');
  return `${digits.slice(0, 3)} ${digits.slice(3)}`;
};
