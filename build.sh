#!/usr/bin/env bash
set -euo pipefail

jobs="$(nproc)"
cmake --preset linux-release
cmake --build --preset linux-release -j"$jobs"

cmake --preset windows-release
cmake --build --preset windows-release -j"$jobs"

ls -lh build/linux-release/ngen_* build/linux-release/libngen_core.* build/windows-release/ngen_*.exe build/windows-release/*.dll
