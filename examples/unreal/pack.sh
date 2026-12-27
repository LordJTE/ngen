#!/usr/bin/env bash
# Puts the plugin together with the libraries that build.sh made, in build/unreal/Ngen. release.sh has its own.
set -euo pipefail
cd "$(dirname "$0")/../.."
out="${NGEN_OUT:-build/unreal/Ngen}"
mkdir -p "$out/ThirdParty/ngen/include/ngen"
cp -r examples/unreal/Ngen/. "$out/"
cp examples/unreal/README.md "$out/"
cp LICENSE "$out/ThirdParty/ngen/"
cp include/ngen/engine_sim.h include/ngen/nearby.hpp "$out/ThirdParty/ngen/include/ngen/"
if [ -n "${NGEN_LIBRARIES:-}" ]; then
	cp "$NGEN_LIBRARIES/ngen_core.dll" "$NGEN_LIBRARIES/libngen_core.so" "$out/ThirdParty/ngen/"
else
	cp build/windows-release/ngen_core.dll build/linux-release/libngen_core.so "$out/ThirdParty/ngen/"
fi
echo "$out"
