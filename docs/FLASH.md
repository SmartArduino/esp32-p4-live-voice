# ESP32-P4 Live Voice 0.1.0 测试固件 / test firmware

[中文](#中文) · [English](#english)

## 中文

用于 SmartArduino ESPP4-A DevKit v1.1、5 英寸 ST7102 / ST7123 兼容触控、16 MB Flash。目标 ESP32-P4 芯片版本 v3.1 至 v3.99。**未经实板验证。** 只适用于这块开发板，不要刷到别的板子上。

固件包里没有任何 API Key 或 Wi-Fi 信息，烧录后用蓝牙配置。

烧录会更换引导、分区表和应用。板上已有 PXA、小智等系统时，先备份原固件，核对模组、芯片版本和串口。以下命令使用 ESP-IDF 5.5.3 环境中的 esptool（4.12.0 或更高）。在解压目录打开终端，把 COMxx 换成 UART-DEBUG 口的实际串口。

备份原固件（16 MB，约需几分钟）：

```powershell
python -m esptool --chip esp32p4 --port COMxx --baud 460800 read_flash 0 0x1000000 backup.bin
```

烧录：

```powershell
python -m esptool --chip esp32p4 --port COMxx chip_id
python -m esptool --chip esp32p4 --port COMxx --baud 460800 write_flash "@flash_args"
```

必须保持压缩包原目录结构。参数为 DIO、80 MHz、16 MB，不需要全片擦除。

| 偏移量 | 文件 |
| --- | --- |
| 0x2000 | bootloader/bootloader.bin |
| 0x9000 | partition_table/partition-table.bin |
| 0x10000 | live_voice.bin |

恢复原固件：

```powershell
python -m esptool --chip esp32p4 --port COMxx --baud 460800 write_flash 0 backup.bin
```

首次开机会进入“蓝牙配置”画面。用电脑或安卓手机上的 Chrome / Edge 打开 <https://dohome.doit.am/p4live/>，按页面提示填写 Wi-Fi 和 API Key。

配置后再做的全片备份（read_flash）里含有你的 API Key，不要发给别人。板子转手前先在配置页点“清除板子上的全部配置”，或执行 `python -m esptool --chip esp32p4 --port COMxx erase_flash`。

遇到问题请带上串口日志到 <https://github.com/SmartArduino/esp32-p4-live-voice/issues> 反馈，日志里不会打印 API Key 和 Wi-Fi 密码。

## English

For the SmartArduino ESPP4-A DevKit v1.1 with the 5-inch ST7102 / ST7123 compatible touch screen and 16 MB flash, ESP32-P4 chip revision v3.1 to v3.99. **Not yet tested on hardware.** Do not flash it to any other board.

The package contains no API key and no Wi-Fi settings. Those are entered over Bluetooth afterwards.

Flashing replaces the bootloader, the partition table and the application. Back up what is on the board first if you want it back. The commands need esptool 4.12.0 or newer. Run them in the unpacked folder, with your port in place of COMxx.

```sh
python -m esptool --chip esp32p4 --port COMxx --baud 460800 read_flash 0 0x1000000 backup.bin
python -m esptool --chip esp32p4 --port COMxx --baud 460800 write_flash "@flash_args"
```

On first start the board shows the Bluetooth setup screen. Open <https://dohome.doit.am/p4live/> in Chrome or Edge on a computer or an Android phone and follow the page.

A full backup made after setup contains your API key, so do not share it. Before you give the board away, press "Erase all settings on the board" on the setup page, or run `python -m esptool --chip esp32p4 --port COMxx erase_flash`. Serial logs never contain the key or the Wi-Fi password.
