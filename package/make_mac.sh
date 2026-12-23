#!/bin/bash
# Builds AlienCovers for Macs with an Apple chip and packs it as AlienCovers-Mac-v<version>.zip.
#   bash package/make_mac.sh [output folder] [build folder]
# Needs CMake and Apple's command line tools (xcode-select --install).
# The result is only signed for this kind of Mac ("ad hoc"), not with an Apple developer account, so people
# have to allow it once in System Settings > Privacy & Security.
set -euo pipefail
src="$(cd "$(dirname "$0")/.." && pwd)"
mkdir -p "${1:-$src/build-mac/out}"; out="$(cd "${1:-$src/build-mac/out}" && pwd)"
build="${2:-$src/build-mac}"
version="$(sed -nE 's/^project\(AlienCovers VERSION ([0-9.]+)\).*/\1/p' "$src/CMakeLists.txt")"

cmake -S "$src" -B "$build" -DCMAKE_BUILD_TYPE=Release -DALIENCOVERS_DEV_ENGINE=OFF \
      -DALIENCOVERS_REPO_URL=https://github.com/alienupp/aliencovers -DALIENCOVERS_DONATE_URL=https://ko-fi.com/alienupp
cmake --build "$build" --config Release --parallel "$(sysctl -n hw.ncpu)" --target AlienCovers_Standalone AlienCovers_VST3 AlienCovers_AU

work="$(mktemp -d)"; trap 'rm -rf "$work"' EXIT
stage="$work/AlienCovers"; mkdir -p "$stage"
art="$build/AlienCovers_artefacts/Release"
ditto "$art/Standalone/AlienCovers.app" "$stage/AlienCovers.app"
ditto "$art/VST3/AlienCovers.vst3" "$stage/AlienCovers.vst3"
ditto "$art/AU/AlienCovers.component" "$stage/AlienCovers.component"
for bundle in "$stage"/AlienCovers.{app,vst3,component}; do
    res="$bundle/Contents/Resources"; mkdir -p "$res/Engine"
    cp "$src"/engine/{aliencovers_engine.py,aliencovers_voice.py,requirements.txt,constraints.txt,setup_engine.sh} "$res/Engine/"
    cp "$src/package/Install AI Engine.command" "$res/"
    chmod +x "$res/Install AI Engine.command" "$res/Engine/setup_engine.sh"
    codesign --force --deep --sign - "$bundle"
    codesign --verify --deep --strict "$bundle"
done
cp "$src/LICENSE" "$stage/LICENSE.txt"
cp "$src/THIRD-PARTY-NOTICES.txt" "$stage/"
sed "s/@VERSION@/$version/" "$src/package/READ ME FIRST (Mac).txt" > "$stage/READ ME FIRST.txt"

# The AGPL asks for the source code to come with the program.
mkdir "$work/source"
rsync -a --exclude .git --exclude 'build*' --exclude '*.zip' --exclude __pycache__ --exclude .DS_Store --exclude docs/demo.mp4 "$src/" "$work/source/AlienCovers/"
(cd "$work/source" && zip -qr "$stage/Source code.zip" AlienCovers)

rm -f "$out/AlienCovers-Mac-v$version.zip"
ditto -c -k --keepParent "$stage" "$out/AlienCovers-Mac-v$version.zip"
echo "Wrote $out/AlienCovers-Mac-v$version.zip ($(du -h "$out/AlienCovers-Mac-v$version.zip" | cut -f 1 | tr -d ' '))"