#!/usr/bin/env python3
"""Fetch the pinned WebRTC and crypto sources the Live SDK builds against.

Run once inside an activated ESP-IDF 5.5 shell, before the first build:

    python tools/prepare.py

The work is done by the SDK's own tools/prepare_peer.py: it downloads libsrtp,
usrsctp and Mbed TLS, checks their SHA-256 and applies the SDK's patches. This
wrapper keeps the result in .deps/ and makes the same steps work on Windows.
"""

import os
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SDK = ROOT / "third_party/openai-live-esp32"
DEPS = ROOT / ".deps"


def main():
    if "IDF_PATH" not in os.environ:
        sys.exit("Activate ESP-IDF 5.5 first (export.sh or export.ps1).")
    if not (SDK / "tools/prepare_peer.py").is_file():
        sys.exit("Missing sources. Run: git submodule update --init")
    if not sys.flags.utf8_mode:
        # The SDK scripts read UTF-8 sources with the default encoding.
        sys.exit(subprocess.call([sys.executable, "-X", "utf8", __file__]))

    DEPS.mkdir(exist_ok=True)
    # .deps is inside this repository. Without this, `git apply` would look for
    # the patched files relative to the repository and silently skip them.
    os.environ["GIT_CEILING_DIRECTORIES"] = str(DEPS)

    sys.path.insert(0, str(SDK / "tools"))
    import prepare_mbedtls
    import prepare_peer

    # A Windows checkout may have converted the patches to CRLF.
    patches = DEPS / "patches"
    shutil.rmtree(patches, ignore_errors=True)
    patches.mkdir()
    for source in prepare_mbedtls.PATCHES.iterdir():
        (patches / source.name).write_bytes(source.read_bytes().replace(b"\r\n", b"\n"))
    prepare_mbedtls.PATCHES = patches

    link = DEPS / "mbedtls/mbedtls"
    if os.name == "nt":
        # Symbolic links need administrator rights on Windows, junctions do
        # not. A junction needs its target first, so it is made at the end.
        if link.exists():
            os.rmdir(link)
        Path.symlink_to = lambda *args, **kwargs: None

    prepare_peer.prepare(DEPS)
    if os.name == "nt":
        import _winapi

        _winapi.CreateJunction(str(DEPS / "mbedtls-source"), str(link))
    print(f"Ready: {DEPS}")


if __name__ == "__main__":
    main()
