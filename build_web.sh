#!/usr/bin/env bash
# Builds build/web/ngen.html: one page for phones and other browsers. Needs the Emscripten SDK, with
# EMSDK set to its folder (https://emscripten.org/docs/getting_started/downloads.html).
set -euo pipefail

: "${EMSDK:?Set EMSDK to the folder of the Emscripten SDK}"
export EM_CONFIG="${EM_CONFIG:-$EMSDK/.emscripten}"
jobs="$(nproc)"
cmake --preset linux-release
cmake --build --preset linux-release -j"$jobs" --target ngen_cli
cmake --preset web-release
cmake --build --preset web-release -j"$jobs"

mkdir -p build/web
./build/linux-release/ngen_cli --export-curves build/web/curves.json
python3 src/web/pack.py build/web-release/ngen_web.js build/web/curves.json build/web/ngen.html
# The copy in the repository, for trying it without building anything.
cp build/web/ngen.html ngen.html
