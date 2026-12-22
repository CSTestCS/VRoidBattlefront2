#!/bin/bash
# Assembles the release zip from build/ (called by build.sh).
set -e; cd "$(dirname "$0")"; P=build/pkg; [ -d "$P" ] && find "$P" -mindepth 1 -delete; mkdir -p "$P/GameData/VRoid"
G="$P/GameData"; V="$G/VRoid"; cp build/dinput8.dll "$G/"; cp "build/VRoid Converter.exe" "$V/"
crlf() { sed 's/$/\r/' "$1" > "$2"; }; crlf package/README.txt "$V/README.txt"; crlf package/README.txt "$P/README - how to install.txt"; crlf package/Settings.ini "$V/Settings.ini"
for l in third_party/cgltf/LICENSE third_party/stb/LICENSE third_party/ufbx/LICENSE third_party/meshoptimizer/LICENSE.md; do printf '==== %s ====\n\n' "$(basename "$(dirname "$l")")"; cat "$l"; printf '\n\n'; done > build/licenses.txt; printf "==== BF2GameExt (engine patch points) ====\n\nMIT License\nCopyright (c) 2024-2026 PrismaticFlower\nCopyright (c) 2025-2026 S1thK3nny and BF2GameExt contributors\n\nThe permission and warranty text is the same as in the MIT licences above.\n" >> build/licenses.txt; crlf build/licenses.txt "$V/Licenses.txt"
# Unit folders come from the converter's own table, so the two cannot disagree.
sed -n '/^const UnitFolder kUnits/,/^};/p' src/converter/builder.cpp | grep -oE '\{"[^"]+", "[^"]+"' | sed -E 's/\{"([^"]+)", "([^"]+)"/\1\/\2/' | while IFS= read -r d; do mkdir -p "$V/Units/$d"; done
mkdir -p "$V/Units/Custom" "$V/Animations"
mkdir -p dist; (cd "$P" && zip -q -X -r -FS ../../dist/VRoidBattlefront2.zip .); echo "dist/VRoidBattlefront2.zip"
