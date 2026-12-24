#!/usr/bin/env bash
# Puts the plugin together with the libraries that build.sh made, in build/unreal/Ngen.
set -euo pipefail
cd "$(dirname "$0")/../.."
out=build/unreal/Ngen
mkdir -p "$out/ThirdParty/ngen/include/ngen"
cp -r examples/unreal/Ngen/. "$out/"
cp examples/unreal/README.md "$out/"
cp LICENSE include/ngen/engine_sim.h "$out/ThirdParty/ngen/"
mv "$out/ThirdParty/ngen/engine_sim.h" "$out/ThirdParty/ngen/include/ngen/"
cp build/windows-release/ngen_core.dll build/linux-release/libngen_core.so "$out/ThirdParty/ngen/"
echo "$out"
