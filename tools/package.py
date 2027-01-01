"""Make a board-only firmware zip from ESP-IDF's explicit file list, never a raw flash dump."""
from hashlib import sha256
import json
from pathlib import Path
import re
import subprocess
import sys
from zipfile import ZipFile, ZIP_DEFLATED

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build"
DIST = ROOT / "dist"
FILES = {"0x2000": "bootloader/bootloader.bin", "0x9000": "partition_table/partition-table.bin",
         "0x10000": "live_voice.bin"}

PEER = ["third_party/openai-live-esp32/packages/peer/" + name for name in (
    "NOTICE", "LICENSE.libpeer", "licenses/LICENSE.libsrtp", "licenses/LICENSE.mbedtls", "licenses/LICENSE.usrsctp")]


def package():
    args = json.loads((BUILD / "flasher_args.json").read_bytes())
    desc = json.loads((BUILD / "project_description.json").read_bytes())
    if (desc["target"], desc["project_name"], desc["project_version"], desc["min_rev"],
        desc["max_rev"]) != ("esp32p4", "live_voice", "0.1.0", "301", "399") or args["flash_files"] != FILES:
        raise ValueError("Unexpected project, revision, version or partition layout")
    files = {name: (BUILD / name).read_bytes() for name in FILES.values()}
    for name in ("live_voice.bin", "bootloader/bootloader.bin"):
        info = subprocess.check_output([sys.executable, "-m", "esptool", "--chip", "esp32p4",
                                        "image_info", "--version", "2", str(BUILD / name)], text=True)
        if "ESP32-P4" not in info or info.count("(valid)") < 2:
            raise ValueError("Image checksum or validation hash failed: " + name)
    if not files["partition_table/partition-table.bin"].startswith(b"\xaa\x50"):
        raise ValueError("No valid partition table")
    if len(files["live_voice.bin"]) > 0x800000 or len(files["bootloader/bootloader.bin"]) > 0x7000:
        raise ValueError("Image exceeds its partition")
    if re.search(rb"sk-[A-Za-z0-9_-]{20}", files["live_voice.bin"]):
        raise ValueError("The image contains something that looks like an API key")
    files["flash_args"] = (" ".join(args["write_flash_args"]) + "\n" +
                          "".join(f"{addr} {name}\n" for addr, name in FILES.items())).encode()
    files["FLASH.md"] = (ROOT / "docs/FLASH.md").read_bytes()
    for path in ("LICENSE", "NOTICE", "third_party/ESPP4-A/LICENSE", "third_party/ESPP4-A/NOTICE",
                 "third_party/openai-live-esp32/LICENSE", "third_party/openai-live-esp32/NOTICE",
                 "third_party/openai-live-esp32/THIRD_PARTY_NOTICES.md", *PEER, "main/font_cn.LICENSE.txt",
                 "managed_components/lvgl__lvgl/LICENCE.txt", "managed_components/espressif__cjson/LICENSE",
                 "managed_components/espressif__esp-sr/LICENSE", "managed_components/espressif__esp_audio_codec/LICENSE",
                 "managed_components/espressif__esp_codec_dev/LICENSE", "managed_components/espressif__esp_video/LICENSE",
                 "managed_components/espressif__esp_ipa/LICENSE",
                 "managed_components/espressif__esp_board_manager/LICENSE"):
        files["licenses/" + path] = (ROOT / path).read_bytes()
    files["SHA256SUMS"] = "".join(f"{sha256(buf).hexdigest()}  {f}\n" for f, buf in files.items()).encode()
    DIST.mkdir(exist_ok=True)
    out = DIST / "live-voice-espp4a-0.1.0.zip"
    with ZipFile(out, "w", ZIP_DEFLATED) as archive:
        for name, buf in files.items():
            archive.writestr(name, buf)
    with ZipFile(out) as archive:
        if archive.testzip() or any(archive.read(name) != buf for name, buf in files.items()):
            raise ValueError("Archive verification failed")
    digest = sha256(out.read_bytes()).hexdigest()
    out.with_suffix(".zip.sha256").write_text(f"{digest}  {out.name}\n", encoding="ascii", newline="\n")
    print(out.name, out.stat().st_size, digest)
    for addr, name in FILES.items():
        print(addr, name, len(files[name]), sha256(files[name]).hexdigest())


if __name__ == "__main__":
    package()
