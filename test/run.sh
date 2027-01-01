#!/bin/bash
# Host tests. Needs GCC, CMake, Ninja, libpng-dev, Python 3 and Node 20, and
# the sources tools/prepare.py and a first build have fetched.
#   test/run.sh core      settings, setup commands, resampler
#   test/run.sh device    builds the simulated board and prints its path
#   test/run.sh interop   the web page's encryption against the board's
#   test/run.sh screens   renders the UI and taps through it
set -euo pipefail
cd "$(dirname "$0")/.."
cache="${TMPDIR:-/tmp}/live-voice-$(id -u)"
mkdir -p "$cache"
json=
for dir in "${CJSON_DIR:-}" "${IDF_PATH:-/nowhere}/components/json/cJSON" /mnt/c/Espressif/v5.5.3/esp-idf/components/json/cJSON; do
    if [[ -f $dir/cJSON.c ]]; then json=$dir; break; fi
done
[[ $json ]] || { echo "Set CJSON_DIR to the directory with cJSON.c" >&2; exit 2; }
cjson=$json/cJSON.c
flags=(-std=c11 -D_GNU_SOURCE -Wall -Wextra -Werror -g -O1 -fsanitize=address,undefined -fno-sanitize-recover=all
       -Imain -isystem "$json" -isystem .deps/mbedtls-source/include)

crypto() {
    [[ -f $cache/crypto/library/libmbedcrypto.a ]] && return
    cp -R .deps/mbedtls-source "$cache/mbedtls"
    cmake -S "$cache/mbedtls" -B "$cache/crypto" -G Ninja -DENABLE_PROGRAMS=OFF -DENABLE_TESTING=OFF \
        -DMBEDTLS_FATAL_WARNINGS=OFF > "$cache/crypto.log"
    cmake --build "$cache/crypto" --target mbedcrypto >> "$cache/crypto.log"
}

device() {
    crypto
    gcc "${flags[@]}" test/device.c main/{link,setup,config}.c "$cjson" "$cache/crypto/library/libmbedcrypto.a" -lm \
        -o "$cache/device"
}

core() {
    gcc "${flags[@]}" test/test_core.c main/{config,setup,resample}.c "$cjson" -lm -o "$cache/core"
    "$cache/core"
}

case ${1:-all} in
core) core ;;
device) device; echo "$cache/device" ;;
interop) device; node test/interop.mjs "$cache/device" ;;
screens) bash test/preview.sh ;;
all) core; device; node test/interop.mjs "$cache/device"; bash test/preview.sh ;;
*) echo "unknown test: $1" >&2; exit 2 ;;
esac
