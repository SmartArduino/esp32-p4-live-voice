[中文](README.md) | English

# ESP32-P4 Live Voice

**Talk with OpenAI's voice models on an ESP32-P4 board with a 5-inch touch screen.** Interrupt it whenever you like, or turn on the camera and ask "what is this?". Wi-Fi and the API key never go into the code: open a web page and set them up over Bluetooth.

<p align="center"><img src="docs/talking.png" width="210" alt="Call screen with level rings, call time and captions of both sides"> <img src="docs/camera.png" width="210" alt="Call screen with the camera on"> <img src="docs/setup-en.png" width="210" alt="Bluetooth setup screen on the board with QR code and device name"> <img src="docs/compare.png" width="210" alt="The board asking to compare six digits"></p>
<p align="center"><sub>Rendered on a PC by the firmware's own UI code with sample conversations, not photos of the device. The screen language can be Chinese or English.</sub></p>

A port of [openai/openai-live-esp32](https://github.com/openai/openai-live-esp32), OpenAI's experimental SDK, to the [ESPP4-A dev board](https://github.com/SmartArduino/ESPP4-A). **Not an official OpenAI project.**

> **Status:** builds with ESP-IDF v5.5.3. Settings, encrypted channel, web page and UI have automated tests on a PC, and the setup page has been run end to end in a browser against a simulated board that runs the same C code. **It has not run on a board yet, and no call has been made with a real API key: speaker, microphone, echo cancellation, camera and the real Bluetooth connection are untested on hardware.** Treat it as test firmware and please [report](../../issues) what you find.

**Board site:** [flash this firmware from the browser (beta)](https://p4a.doit.am/en/flash/?app=live) · [project page](https://p4a.doit.am/en/apps/live/) · [wiring and tutorials](https://p4a.doit.am/en/docs/)

## Setup over Web Bluetooth

<p align="center"><img src="docs/web.png" width="760" alt="Three views of the setup page: comparing digits, entering Wi-Fi and API key, success"></p>

1. On first start the board shows the Bluetooth setup screen. Later, tap the gear at the top right.
2. Open **<https://dohome.doit.am/p4live/>** (or scan the code on the screen), press Connect and pick the name shown on the screen, `P4-Live-XXXX`.
3. Compare the six digits on the page and on the screen. If they match, confirm on both.
4. Pick the Wi-Fi network, enter its password and your API key, and press Save and test. The board joins the network, checks the key on the spot and tells you whether the password is wrong, the key is refused or OpenAI cannot be reached from there.
5. Press Restart. When the screen says Ready, tap Start and talk.

| Browser | Works |
| --- | --- |
| Chrome or Edge on a computer with Bluetooth | yes |
| Chrome or Edge on Android | yes |
| Safari on iPhone and iPad, Firefox | no, they have no Web Bluetooth |

**How the key travels:** page and board agree on keys with ECDH, the six digits prove that nobody sits in between, and everything after that is encrypted with AES-256-GCM. It goes from the browser straight to the board over Bluetooth, not through a server. The page has no analytics, and its security policy makes the browser block uploads. [docs/PROTOCOL.md](docs/PROTOCOL.md) describes every byte. The page is a handful of static files in [`web/`](web). Host them on your own HTTPS server if you prefer, and change the address in `main/ui.c`.

## Before you start

- **The key is stored in the board's flash without encryption.** Somebody who has the board can read it out. Create a separate project in the OpenAI dashboard with its own key and a budget limit, and press "Erase all settings on the board" before you give the board away. OpenAI recommends keeping keys on a server. This project's way suits your own device, not a product you ship.
- **The network has to reach api.openai.com** from a [supported country](https://developers.openai.com/api/docs/supported-countries).
- **Calls are billed by the minute.** In January 2027 `gpt-live-1.2` was listed at about $0.05 per minute for voice, $0.07 while sharing video and $0.02 in standby, with web search and the backend model on top. Check the [current prices](https://developers.openai.com/api/docs/pricing). Without a greeting configured, the call goes into standby after 30 quiet seconds, and it hangs up after three minutes without speech.
- The voice is AI-generated. Sound and pictures of a call are sent to OpenAI.

## Features

| Feature | How |
| --- | --- |
| **Live conversation you can interrupt** | WebRTC and Opus at 24 kHz. ESP-SR cancels the echo on the board, so it hears you while the speaker is playing |
| **Show it things** | 4 MP camera, hardware H.264, one picture per second, preview on the screen, can be turned off at any time |
| **Captions for both sides** | Chinese and English, on a 5-inch touch screen |
| **Voice control of the device** | "A bit quieter" really turns the volume down. [`main/tools.c`](main/tools.c) is the shortest possible example to extend |
| **Web search** | Questions about weather or news go to a backend model. Can be turned off on the setup page |
| **Set on the page** | Voice, personality, greeting, models, volume, screen language, camera rotation |
| **2.4 and 5 GHz Wi-Fi** | The ESPP4-A module has dual-band Wi-Fi 6 and Bluetooth LE built in |

## Hardware

- **ESPP4-A dev board** (ESP32-P4 DevKit v1.1) with its 5-inch MIPI-DSI touch screen
- A small speaker on the speaker connector. The microphone is on the board
- Camera (optional, GC4023)
- USB-C cable

Buy: [Doiting store](https://www.doiting.com/product/esp32-p4-development-board-with-espp4-a-module-dual-core-risc-v-dual-band-wi-fi-6-bluetooth-5-4-mipi/) (international) · [Taobao](https://item.taobao.com/item.htm?id=1095988190697) (China).

## Install

**Flash a prebuilt image:** download the package from [Releases](../../releases) and follow [docs/FLASH.md](docs/FLASH.md#english). It contains no key.

**Build it yourself** with ESP-IDF v5.5 (v5.5.3 is used here), in an ESP-IDF shell:

```sh
git clone --recursive https://github.com/SmartArduino/esp32-p4-live-voice
cd esp32-p4-live-voice
python tools/prepare.py
idf.py build
idf.py -p /dev/ttyUSB0 flash monitor
```

Run `prepare.py` once. It downloads libsrtp, usrsctp and Mbed TLS in the versions pinned by the SDK, checks their SHA-256 and applies the SDK's patches. It works on Windows too.

ESP32-P4 v3.x chips need esptool 4.12.0 or newer (`pip install -U esptool`). Flashing replaces the firmware on the board. Back it up first if you want it back.

## Add your own voice command

Describe a function in `TOOLS_JSON` in [`main/tools.c`](main/tools.c) and implement it in `tools_execute()`. The model calls it when you ask for it:

```c
if (!strcmp(name, "set_volume")) err = set_volume(json, result, capacity);
if (!strcmp(name, "set_light")) err = set_light(json, result, capacity);   // yours
```

It runs on a background task and returns a short piece of JSON that the model uses for its answer.

## Where things are

| | |
| --- | --- |
| `main/link.c`, `web/link.js` | the two ends of the encrypted channel, tested against each other |
| `main/ble.c`, `main/setup.c` | Bluetooth service and setup commands |
| `main/audio.c` | microphone, speaker, echo cancellation |
| `main/camera.c` | capture, scaling and rotation, H.264 |
| `main/ui.c` | screens (LVGL) |
| `main/main.c` | the call itself, using the SDK's `live_esp32_*` |
| `web/` | the setup page: no dependencies, no build step |
| `third_party/` | OpenAI's SDK and the board files (submodules, unmodified) |

## Tests

```sh
bash test/run.sh all      # Linux or WSL, after a first build
```

Unit tests for settings and commands with AddressSanitizer, the page's encryption against the board's C code (including a man in the middle, tampering and replay), and the UI rendered and tapped through.

You can try the setup page without a board:

```sh
bash test/run.sh device                               # builds the simulated board and prints its path
node test/demo.mjs /tmp/live-voice-1000/device        # then open http://localhost:8123/?auto
```

## Known limits

- Settings are read once per start, so changes need a restart.
- One picture per second is fine for looking at things, not for following motion.
- The test on the setup page checks key and model. It cannot see whether the account has credit left.
- The SDK is experimental and may change. This repository pins `451481a`.

## Related projects

- [ESPP4-A](https://github.com/SmartArduino/ESPP4-A/blob/main/README_EN.md): board files, drivers and examples
- [PXA](https://github.com/SmartArduino/pxa-workspace/blob/master/README.en.md): an app system for ESP32 devices, [pxa.doit.am](https://pxa.doit.am)
- [xiaozhi-esp32-p4-a](https://github.com/SmartArduino/xiaozhi-esp32-p4-a): XiaoZhi AI voice assistant for the same board
- [esp32-p4-music-player](https://github.com/SmartArduino/esp32-p4-music-player): touch-screen music terminal
- [esp32-p4-mijia-panel](https://github.com/SmartArduino/esp32-p4-mijia-panel): Mi Home touch panel
- [esp32-p4-home-hub](https://github.com/SmartArduino/esp32-p4-home-hub): small smart-home hub
- [esp32-p4-ha-panel](https://github.com/SmartArduino/esp32-p4-ha-panel): Home Assistant panel with camera streaming
- [esp32-p4-airscope](https://github.com/SmartArduino/esp32-p4-airscope): dual-band Wi-Fi analyzer and BLE scanner
- [esp32-p4-cast](https://github.com/SmartArduino/esp32-p4-cast): a wireless display for Android phone mirroring, a PC screen shared from the browser, photos, and AirPlay and DLNA music (it builds, not run on the board yet)
- [esp32-p4-matter-panel](https://github.com/SmartArduino/esp32-p4-matter-panel): a Matter controller with a touch screen: scan a device's QR code with the camera, then control lights, blinds, climate, locks and sensors over the local network (it builds, not run on the board yet)
- [tessera-deck](https://github.com/SmartArduino/tessera-deck/tree/espp4-a): a touch macro panel for your PC on the same board, connected over USB (port of an MIT project; it builds, not run on the board yet)
- [awesome-esp32-p4](https://github.com/SmartArduino/awesome-esp32-p4): list of ESP32-P4 projects

## License

Apache-2.0, see [NOTICE](NOTICE) for third-party parts. OpenAI is a trademark of OpenAI. This project is not affiliated with or endorsed by OpenAI.
