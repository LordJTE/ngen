#!/usr/bin/env bash
# Makes everything that people download, in dist/: the desktop app, the Godot demo with its addon, the Unreal
# plugin and the web page. The parts for Linux are built in an old Ubuntu, so that they run on most systems.
# Needs podman (or docker), MinGW, Python, and EMSDK for the web page (without it, ngen.html stays as it is).
set -euo pipefail
cd "$(dirname "$0")"
jobs="$(nproc)"
box="$(command -v podman || command -v docker)"
common="-DCMAKE_BUILD_TYPE=Release -DNGEN_BUILD_GODOT=ON"
mkdir -p build/release-cache

linux() {
	"$box" build -q -t ngen-linux -f cmake/linux.Dockerfile cmake >/dev/null
	"$box" run --rm --security-opt label=disable -v "$PWD:/ngen" -w /ngen ngen-linux bash -c \
		"cmake -B build/release-linux $common -DGODOTCPP_USE_HOT_RELOAD=OFF >/dev/null && cmake --build build/release-linux -j$((jobs / 2)) --target ngen_core ngen_cli ngen_studio ngen_godot"
}
windows() {
	cmake -B build/release-windows $common -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-w64-x86_64.cmake >/dev/null
	cmake --build build/release-windows -j$((jobs / 2)) --target ngen_core ngen_cli ngen_studio ngen_godot
}
linux >build/release-cache/linux.log 2>&1 & first=$!
windows >build/release-cache/windows.log 2>&1 & second=$!
wait $first || { tail -20 build/release-cache/linux.log; exit 1; }
wait $second || { tail -20 build/release-cache/windows.log; exit 1; }
if [ -n "${EMSDK:-}" ]; then ./build_web.sh >build/release-cache/web.log 2>&1; fi

L=build/release-linux W=build/release-windows
work=build/dist
rm -rf "$work" && mkdir -p "$work" dist

# Desktop
mkdir -p "$work/windows/Ngen" "$work/linux/Ngen"
x86_64-w64-mingw32-strip -o "$work/windows/Ngen/Ngen Studio.exe" $W/ngen_studio.exe
strip -o "$work/linux/Ngen/ngen_studio" $L/ngen_studio
# What others made and is in these files, with their licenses.
notices() {
	for one in "$@"; do
		printf '\n\n======== %s ========\n\n' "${one%%:*}"
		cat "${one#*:}"
	done
}
D=$W/_deps
json="JSON for Modern C++:$D/nlohmann_json-src/LICENSE.MIT"
recordings="The recordings of the third sound:CREDITS.md"
notices "$json" "$recordings" "SDL:$D/sdl2-src/LICENSE.txt" "Dear ImGui:$D/imgui-src/LICENSE.txt" "ImPlot:$D/implot-src/LICENSE" \
	"miniaudio:$D/miniaudio-src/LICENSE" "Saira Condensed:src/studio/fonts/OFL.txt" >"$work/desktop.txt"
notices "$json" "$recordings" "godot-cpp:$D/godot_cpp-src/LICENSE.md" >"$work/godot.txt"
notices "$json" "$recordings" >"$work/core.txt"
for system in windows linux; do cat LICENSE "$work/desktop.txt" >"$work/$system/Ngen/LICENSE.txt"; done

build/release-linux/ngen_cli --list >/dev/null 2>&1 && cli=build/release-linux/ngen_cli || cli=build/linux-release/ngen_cli

# Godot
bin=examples/godot/addons/ngen/bin
mkdir -p $bin
strip -o $bin/ngen_godot.so $L/ngen_godot.so
x86_64-w64-mingw32-strip -o $bin/ngen_godot.dll $W/ngen_godot.dll
mkdir -p "$work/godot"
cp -r examples/godot "$work/godot/Ngen-Godot"
rm -rf "$work/godot/Ngen-Godot/.godot"
# What the other cars in the demo sound like from far away.
for name in dodge_charger_440 mini_cooper_s mazda_rx7_fc porsche_944; do $cli --preset "$name" --sound real --loops "$work/godot/Ngen-Godot/demo/loops/$name" 2>/dev/null; done
cat LICENSE "$work/godot.txt" >"$work/godot/Ngen-Godot/addons/ngen/LICENSE.txt"
# Only the addon, the way that Godot's own Import wants it.
mkdir -p "$work/addon/addons"
cp -r "$work/godot/Ngen-Godot/addons/ngen" "$work/addon/addons/"

# Unreal
mkdir -p "$work/unreal"
x86_64-w64-mingw32-strip -o "$work/ngen_core.dll" $W/ngen_core.dll
strip -o "$work/libngen_core.so" $L/libngen_core.so
NGEN_LIBRARIES="$work" NGEN_OUT="$work/unreal/Ngen" examples/unreal/pack.sh >/dev/null
cat LICENSE "$work/core.txt" >"$work/unreal/Ngen/ThirdParty/ngen/LICENSE"

pack() { rm -f "dist/$2" && (cd "$work/$1" && python3 -m zipfile -c "$OLDPWD/dist/$2" *); }
pack windows Ngen-Windows.zip
pack godot Ngen-Godot.zip
pack addon Ngen-Godot-Addon.zip
pack unreal Ngen-Unreal.zip
tar -C "$work/linux" -czf dist/Ngen-Linux.tar.gz Ngen
for name in $($cli --list | awk '{print $1}'); do $cli --preset "$name" --sound real --loops "$work/loops/Ngen-Loops/$name" 2>/dev/null; done
cp LICENSE "$work/loops/Ngen-Loops/LICENSE.txt"
cat >"$work/loops/Ngen-Loops/README.txt" <<'TEXT'
The sound of every engine at fixed revs, on and off the gas. The number in the name is the revs. Each file repeats
without a seam: switch looping on where your engine doesn't see that by itself, as in Unreal.

Play the two files around the revs of the car, each with the pitch at  rpm / rpm of the file,  and fade from one to
the other. Fade between on and off with the gas. In Godot the node NgenLoops of the addon does all of this,
and in Unreal the component Ngen Loops of the plugin.
TEXT
pack loops Ngen-Loops.zip
rm -f dist/ngen.html
cp ngen.html dist/Ngen-Phone.html
ls -lh dist
