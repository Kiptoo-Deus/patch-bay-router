#!/bin/zsh
# After new renders in blender/_src (make_ui_assets.py): cut them into resource/ and source/layout.h, build the VST3
# and the AU, check the window with ui_capture, install both into ~/Library/Audio/Plug-Ins and validate them.
#   tools/update_ui.sh [path to the renders' folder, default blender/_src]
set -euo pipefail
cd "$(dirname "$0")/.."
REPO=$PWD
CMAKE=${CMAKE:-/opt/homebrew/bin/cmake}
VST3SDK=${VST3SDK:-$HOME/Documents/GitHub/vst3sdk}
SRC=${1:-blender/_src}

PBR_SRC="$SRC" python3 blender/slice_ui_assets.py "$REPO"
[[ -d build ]] || $CMAKE -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DFETCHCONTENT_SOURCE_DIR_VST3SDK="$VST3SDK" >/dev/null
$CMAKE --build build
build/bin/Release/validator build/VST3/Release/PatchBayRouter.vst3 | grep -E "Result"
mkdir -p test_out
build/bin/ui_capture build/VST3/Release/PatchBayRouter.vst3 test_out

[[ -d build-xcode ]] || $CMAKE -S . -B build-xcode -G Xcode -DFETCHCONTENT_SOURCE_DIR_VST3SDK="$VST3SDK" >/dev/null
$CMAKE --build build-xcode --config Release --target PatchBayRouter_AU -- -quiet
R=build-xcode/VST3/Release
C="$HOME/Library/Audio/Plug-Ins/Components/PatchBayRouter.component"
rm -rf "$C"
ditto "$R/PatchBayRouter.component" "$C"
rm -rf "$C/Contents/Resources/plugin.vst3"
ditto "$R/PatchBayRouter.vst3" "$C/Contents/Resources/plugin.vst3"
codesign --force --deep --sign - "$C/Contents/Resources/plugin.vst3" 2>/dev/null
codesign --force --sign - "$C" 2>/dev/null
ditto build/VST3/Release/PatchBayRouter.vst3 "$HOME/Library/Audio/Plug-Ins/VST3/PatchBayRouter.vst3"
killall -9 AudioComponentRegistrar 2>/dev/null || true
auval -v aufx PBRt SvDP 2>&1 | grep -E "AU VALIDATION" | tail -1
