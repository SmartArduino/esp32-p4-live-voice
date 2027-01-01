# Bluetooth setup protocol

How the setup page (`web/`) talks to the board (`main/ble.c`, `main/link.c`, `main/setup.c`). Version 1.

## Why not just Bluetooth pairing

Web Bluetooth gives a page no control over how the radio link is paired or encrypted, and no way to find out. So the page and the board agree on keys themselves, in the same way as Bluetooth's "numeric comparison": ECDH, a commitment, and six digits that the owner compares on both screens. Everything after that is encrypted and authenticated end to end, whatever the radio link does.

## GATT service

The service exists only while the setup screen is open on the board.

| | UUID | |
| --- | --- | --- |
| Service | `7b1f0001-5c2a-4d0e-9a61-9d3c4f2e8a10` | advertised, device name `P4-Live-XXXX` in the scan response |
| RX | `7b1f0002-…` | page to board, write with response |
| TX | `7b1f0003-…` | board to page, notify |

The board accepts one connection at a time. It disconnects when the digits are not confirmed within 90 seconds, after 10 minutes without a command, and on any violation of this protocol.

## Packets

A message of up to 6144 bytes is split into packets. Each packet starts with one byte:

| Bits | Meaning |
| --- | --- |
| 7 | first packet of a message |
| 6 | last packet of a message |
| 5 to 0 | packet number modulo 64, counted per direction over the whole connection |

Both sides start with packets of 20 bytes, which every connection carries. The board then uses the negotiated MTU minus 3, at most 500 bytes. The page cannot ask for the MTU, so it adopts the size of the longest packet it has received.

## Handshake

Public keys are uncompressed P-256 points (65 bytes). Nonces are 16 random bytes. `|` joins bytes, labels are ASCII without a terminator.

| | Direction | Message |
| --- | --- | --- |
| `01` HELLO | page → board | version `01`, page key |
| `02` KEY | board → page | version `01`, board key, commitment (32 bytes) |
| `03` NONCE | page → board | page nonce |
| `04` REVEAL | board → page | board nonce |

```text
commitment = SHA-256("p4live/1 commit" | board key | page key | board nonce)
transcript = SHA-256("p4live/1" | page key | board key | page nonce | board nonce)
digits     = first 4 bytes of SHA-256("p4live/1 code" | transcript), big endian, modulo 1000000
secret     = ECDH(own private key, other public key), x coordinate, 32 bytes
keys       = HKDF-SHA-256(secret, salt = transcript, info = "p4live/1 keys"), 64 bytes
             first 32: page to board, last 32: board to page
```

The page checks the commitment before it shows the digits. Both sides check that the other key is a valid point on the curve. Key pairs and nonces are new for every connection.

The commitment is what makes six digits enough. Somebody in the middle has to fix both nonces before learning the other side's, so they cannot search for values that give the same digits on both screens. Each attempt succeeds with a chance of one in a million, and a failed one shows up as different digits.

The owner confirms on both sides. An encrypted message that arrives before the owner has pressed "match" on the board ends the connection. The page holds back messages from the board until the owner has pressed "match" on the page.

## Encrypted messages

```text
10 | counter (4 bytes, big endian) | ciphertext | tag (16 bytes)
```

AES-256-GCM. The IV is 8 zero bytes and the counter. The type byte and the counter are authenticated as additional data. Counters start at 0 in each direction and must arrive without gaps, so lost, repeated and reordered messages end the connection.

## Commands

The plaintext is JSON in UTF-8. After the owner has pressed "match" the board sends `{"event":"ready"}`. Then the page sends one command at a time and waits for the answer with the same `id`.

| Request | Answer |
| --- | --- |
| `{"id":1,"cmd":"read"}` | `{"id":1,"ok":true,"config":{…}}` |
| `{"id":2,"cmd":"scan"}` | `{"id":2,"ok":true,"networks":[{"ssid":"Home","rssi":-48,"secure":true}]}` |
| `{"id":3,"cmd":"save","config":{…}}` | the stored settings, or `{"ok":false,"error":"<field>"}` with nothing changed |
| `{"id":4,"cmd":"test"}` | `{"id":4,"ok":true,"result":"ok"}` after up to a minute |
| `{"id":5,"cmd":"erase"}` | the default settings. The flash that held the settings is wiped, not just marked as deleted |
| `{"id":6,"cmd":"restart"}` | an answer, then the board restarts |

Settings take effect after a restart. `save` changes only the fields it contains.

| Field | |
| --- | --- |
| `ssid` | up to 32 bytes |
| `password` | empty for an open network, 8 to 63 characters, or 64 hexadecimal digits. Send it along with a new `ssid`, otherwise the old one stays. |
| `key` | OpenAI API key, 20 to 250 printable characters without spaces; empty removes it |
| `model`, `backend`, `voice` | names, up to 63 characters |
| `prompt`, `greeting` | up to 2000 and 200 bytes, empty for the default |
| `lang` | screen language, `zh` or `en` |
| `volume` | 0 to 100 |
| `rotate` | camera rotation, 0, 90, 180 or 270 |
| `search`, `camera`, `echo` | booleans |

The board never sends the API key or the Wi-Fi password back. `read` has `has_password`, `has_key` and `key_hint` (the last four characters) instead.

Results of `test`:

| Result | Meaning |
| --- | --- |
| `ok` | the network works, and the key may use the chosen voice model |
| `no_wifi`, `no_key` | not set yet |
| `wifi` | could not join the network |
| `network` | joined, but api.openai.com did not answer |
| `region` | OpenAI does not offer the service where this network is |
| `key` | the key was refused |
| `scope` | the key may not read this |
| `model` | the model does not exist, or this key may not use it |
| `busy`, `http_N` | a temporary problem, or another HTTP status |

The test asks `GET https://api.openai.com/v1/models/<model>`. It does not start a session and costs nothing. It cannot tell whether the account has credit left.

## What this does and does not protect

- Listening to the radio, or sitting between page and board, does not reveal the key, as long as the owner compares the digits.
- The page is trusted. Whoever can change the page you open can read what you type. Host your own copy of `web/` if that matters to you (any HTTPS server will do), or open it from `http://localhost`.
- The board stores the settings in flash **without encryption**. Somebody who has the board can read the key out. Use a separate OpenAI project with its own key and a budget limit, and erase the settings before you give the board away. For a product, turn on flash encryption and secure boot, or better, keep the key on a server.
