中文 | [English](README_EN.md)

# ESP32-P4 Live Voice

**在 5 寸屏的 ESP32-P4 开发板上，和 OpenAI 的语音模型实时对话。** 说话可以随时打断它，开着摄像头可以问它“这是什么”。Wi-Fi 和 API Key 不用写进代码，打开一个网页，用蓝牙配好。

<p align="center"><img src="docs/talking.png" width="210" alt="通话画面：音量圆环、通话时间和双方字幕"> <img src="docs/camera.png" width="210" alt="开着摄像头的通话画面"> <img src="docs/setup.png" width="210" alt="板子上的蓝牙配置画面，带二维码和设备名"> <img src="docs/compare.png" width="210" alt="板子上核对六位数字的画面"></p>
<p align="center"><sub>界面程序在电脑上的渲染结果，对话是演示内容，不是真机照片。</sub></p>

基于 [openai/openai-live-esp32](https://github.com/openai/openai-live-esp32)（OpenAI 发布的实验性 SDK）移植到 [ESPP4-A 开发板](https://github.com/SmartArduino/ESPP4-A)。**非 OpenAI 官方项目。**

> **状态：** ESP-IDF v5.5.3 下编译通过。设置、加密通道、网页和界面都有电脑上的自动测试，配置网页已经在浏览器里和运行同一份 C 代码的模拟开发板走通全流程。**还没有在开发板上运行过，也没有用真实的 API Key 通过话：喇叭、麦克风、回声消除、摄像头、真实的蓝牙连接都没有实机验证。** 请当作测试固件，问题请提 [issue](../../issues)。

**开发板资料站：** [网页烧录这个固件（测试版）](https://p4a.doit.am/flash/?app=live) · [项目介绍](https://p4a.doit.am/apps/live/) · [接线和上手教程](https://p4a.doit.am/docs/)

## 用网页蓝牙配置

<p align="center"><img src="docs/web.png" width="760" alt="配置网页的三个画面：核对数字、填写 Wi-Fi 和 API Key、配置成功"></p>

1. 开发板第一次开机会自动进入“蓝牙配置”画面，以后点屏幕右上角的齿轮。
2. 打开 **<https://dohome.doit.am/p4live/>**（也可以扫屏幕上的二维码），点“连接设备”，选择屏幕上显示的名字 `P4-Live-XXXX`。
3. 核对网页和屏幕上的六位数字，一样就两边都点“一样”。
4. 选 Wi-Fi，填密码和 API Key，点“保存并测试”。开发板会当场连网并检查 Key，告诉你是密码错了、Key 无效，还是这个网络到不了 OpenAI。
5. 点“重启开发板”，屏幕显示“准备好了”后点“开始”说话。

| 浏览器 | 能不能用 |
| --- | --- |
| 电脑上的 Chrome、Edge | 可以（电脑要有蓝牙） |
| 安卓手机上的 Chrome、Edge | 可以 |
| iPhone、iPad 的 Safari，Firefox | 不可以，浏览器没有网页蓝牙功能 |

**Key 是怎么传的：** 网页和开发板用 ECDH 协商密钥，六位数字用来确认中间没有别人，之后的内容用 AES-256-GCM 加密，从浏览器经蓝牙直接到开发板，不经过服务器。网页没有统计脚本，它的安全策略让浏览器拦下一切上传请求。每个字节的格式见 [docs/PROTOCOL.md](docs/PROTOCOL.md)。网页就是 [`web/`](web) 里的几个静态文件，可以放到自己的 HTTPS 服务器上，再改 `main/ui.c` 里的地址。

## 使用前要知道的

- **Key 存在开发板的闪存里，没有加密。** 拿到板子的人有办法读出来。请在 OpenAI 后台新建一个项目，给它单独的 Key 和预算上限；板子转手前在配置页点“清除板子上的全部配置”。OpenAI 建议把 Key 放在服务器上，这个项目的做法适合自己用，不适合直接拿去量产。
- **网络要能访问 api.openai.com。** OpenAI 没有开放服务的地区用不了，中国大陆不在[支持列表](https://developers.openai.com/api/docs/supported-countries)里。
- **通话按分钟收费。** 2027 年 1 月查到的 `gpt-live-1.2` 价格是语音约 0.05 美元/分钟，共享画面时约 0.07 美元/分钟，待机约 0.02 美元/分钟，联网搜索和后台模型另算，以[官网](https://developers.openai.com/api/docs/pricing)为准。没有设置开场白时，安静 30 秒自动转入待机；三分钟没人说话自动挂断。
- 声音由 AI 生成。通话的声音和画面会发送给 OpenAI 处理。

## 功能

| 功能 | 做法 |
| --- | --- |
| **实时对话，可以打断** | WebRTC + Opus，24 kHz。板上用 ESP-SR 做回声消除，喇叭在响也能听见你说话 |
| **给它看东西** | 400 万像素摄像头，硬件 H.264 编码，每秒一张，屏幕上有预览，可随时关 |
| **双方字幕** | 中文和英文都能显示，5 寸触摸屏 |
| **用说话控制设备** | 说“声音小一点”会真的调音量。[`main/tools.c`](main/tools.c) 是最短的示例，照着加自己的功能 |
| **联网搜索** | 问天气、新闻时交给后台模型查，可在配置页关闭 |
| **网页上能改的** | 声音、人设、开场白、模型、音量、屏幕语言（中文 / 英文）、摄像头方向 |
| **2.4 GHz 和 5 GHz Wi-Fi** | ESPP4-A 模组自带双频 Wi-Fi 6 和低功耗蓝牙 |

## 硬件

- **ESPP4-A 开发板**（ESP32-P4 DevKit v1.1）和配套 5 寸 MIPI-DSI 触摸屏
- 一只小喇叭，接在板上的喇叭接口；麦克风在板上
- 摄像头（可选，GC4023）
- USB-C 线

购买：[淘宝](https://item.taobao.com/item.htm?id=1095988190697)（国内）· [Doiting store](https://www.doiting.com/product/esp32-p4-development-board-with-espp4-a-module-dual-core-risc-v-dual-band-wi-fi-6-bluetooth-5-4-mipi/)（海外）。

## 安装

**直接烧录：** 从 [Releases](../../releases) 下载固件包，按 [烧录说明](docs/FLASH.md) 操作。固件里没有任何 Key。

**自己编译：** 需要 ESP-IDF v5.5（这里用 v5.5.3）。在 ESP-IDF 的终端里：

```sh
git clone --recursive https://github.com/SmartArduino/esp32-p4-live-voice
cd esp32-p4-live-voice
python tools/prepare.py
idf.py build
idf.py -p /dev/ttyUSB0 flash monitor
```

`prepare.py` 只需运行一次，它按 SDK 锁定的版本下载 libsrtp、usrsctp 和 Mbed TLS，核对 SHA-256 后打补丁，Windows 也能用。

ESP32-P4 v3.x 芯片烧录需要 esptool 4.12.0 或更高版本（`pip install -U esptool`）。烧录会覆盖板上原有固件，要保留的话先按烧录说明备份。

## 加一个自己的语音功能

在 [`main/tools.c`](main/tools.c) 的 `TOOLS_JSON` 里描述一个函数，在 `tools_execute()` 里实现它，模型听到相应的要求就会调用：

```c
if (!strcmp(name, "set_volume")) err = set_volume(json, result, capacity);
if (!strcmp(name, "set_light")) err = set_light(json, result, capacity);   // 你加的
```

函数在后台任务里运行，把结果写成一小段 JSON，模型会用它来回答。

## 代码结构

| 位置 | 内容 |
| --- | --- |
| `main/link.c`、`web/link.js` | 加密通道的两端，互相测试 |
| `main/ble.c`、`main/setup.c` | 蓝牙服务和配置命令 |
| `main/audio.c` | 麦克风、喇叭、回声消除 |
| `main/camera.c` | 取图、缩放旋转、H.264 编码 |
| `main/ui.c` | 界面（LVGL） |
| `main/main.c` | 通话流程，调用 SDK 的 `live_esp32_*` |
| `web/` | 配置网页，没有依赖，不用构建 |
| `third_party/` | OpenAI SDK 和板级文件（子模块，未修改） |

## 测试

```sh
bash test/run.sh all      # Linux 或 WSL，先完成一次编译
```

包括设置和命令的单元测试（AddressSanitizer）、网页加密代码和板上 C 代码的互通测试（含中间人、篡改、重放），以及界面渲染和模拟点击。

没有开发板也可以试配置网页：

```sh
bash test/run.sh device                               # 编译模拟开发板，输出它的路径
node test/demo.mjs /tmp/live-voice-1000/device        # 打开 http://localhost:8123/?auto
```

## 已知限制

- 一次开机只能使用一套配置，改完要重启。
- 摄像头每秒一张，适合看东西，不适合看动作。
- 配置页的测试只检查 Key 和模型是否可用，看不出账户余额够不够。
- SDK 处于实验阶段，接口可能变化。本仓库锁定在 `451481a`。

## 相关项目

- [ESPP4-A](https://github.com/SmartArduino/ESPP4-A)：开发板资料、驱动和示例
- [PXA](https://github.com/SmartArduino/pxa-workspace)：给 ESP32 设备用的应用系统，[pxa.doit.am](https://pxa.doit.am)
- [xiaozhi-esp32-p4-a](https://github.com/SmartArduino/xiaozhi-esp32-p4-a)：小智 AI 语音助手，国内网络可以直接用
- [esp32-p4-music-player](https://github.com/SmartArduino/esp32-p4-music-player)：触摸屏音乐终端
- [esp32-p4-mijia-panel](https://github.com/SmartArduino/esp32-p4-mijia-panel)：米家中控屏
- [esp32-p4-home-hub](https://github.com/SmartArduino/esp32-p4-home-hub)：精简版智能家居网关
- [esp32-p4-ha-panel](https://github.com/SmartArduino/esp32-p4-ha-panel)：Home Assistant 面板，带摄像头推流
- [esp32-p4-airscope](https://github.com/SmartArduino/esp32-p4-airscope)：双频 Wi-Fi 分析仪和 BLE 扫描
- [esp32-p4-cast](https://github.com/SmartArduino/esp32-p4-cast)：无线投屏接收器，支持安卓手机镜像、浏览器共享电脑屏幕、照片，以及隔空播放和 DLNA 音乐（已编译通过，还没有上板测试）
- [esp32-p4-matter-panel](https://github.com/SmartArduino/esp32-p4-matter-panel)：Matter 中控屏，用板上的摄像头扫码添加设备，在局域网内控制灯、窗帘、空调、门锁和传感器（已编译通过，还没有上板测试）
- [tessera-deck](https://github.com/SmartArduino/tessera-deck/tree/espp4-a)：电脑的触摸快捷键面板，用 USB 连接（移植自 MIT 开源项目，已编译通过，还没有上板测试）
- [awesome-esp32-p4](https://github.com/SmartArduino/awesome-esp32-p4)：ESP32-P4 项目列表

## 许可

本项目以 Apache-2.0 许可发布，第三方内容见 [NOTICE](NOTICE)。OpenAI 是 OpenAI 公司的商标，本项目与 OpenAI 没有关联，也没有得到它的认可。
