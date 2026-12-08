#!/bin/zsh
# Builds the release installer: universal (Apple silicon + Intel) VST3 and Audio Unit for macOS 11+, in
#   release/<Name>-<version>-macOS.pkg (each plug-in selectable).
# Needs Xcode, CMake 3.25+, the VST3 SDK at ~/Documents/GitHub/vst3sdk (or VST3SDK=...)
# Signing: set DEVELOPER_ID ("Developer ID Application: <you> (TEAMID)") and INSTALLER_ID ("Developer ID Installer:
# ..."), then notarize the pkg. Without them everything is ad-hoc signed, and macOS asks users to allow the
# installer in System Settings > Privacy & Security.
set -euo pipefail
cd "$(dirname "$0")/.."
NAME=PatchBayRouter
ID=patchbayrouter
CMAKE=${CMAKE:-/opt/homebrew/bin/cmake}
VST3SDK=${VST3SDK:-$HOME/Documents/GitHub/vst3sdk}
BUILD=build-release
OUT=release
STAGE=$BUILD/pkg

$CMAKE -S . -B $BUILD -G Xcode -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64" -DCMAKE_OSX_DEPLOYMENT_TARGET=11.0 \
  ${DEVELOPER_ID:+-DSMTG_CODE_SIGN_IDENTITY_MAC="$DEVELOPER_ID"} >/dev/null
# The VST3 (and the Steinberg validator), then the AU that wraps it.
$CMAKE --build $BUILD --config Release --target ${NAME}_AU -- -quiet

P=$BUILD/VST3/Release
VERSION=$(/usr/libexec/PlistBuddy -c "Print CFBundleShortVersionString" resource/Info.plist)
rm -rf "${STAGE:?}"
mkdir -p "$OUT" "$STAGE/vst3" "$STAGE/au" "$STAGE/resources"
ditto "$P/$NAME.vst3" "$STAGE/vst3/$NAME.vst3"
# The AU loads the VST3 from Contents/Resources/plugin.vst3, which the build links to the build folder; ship a copy.
ditto "$P/$NAME.component" "$STAGE/au/$NAME.component"
rm -rf "${STAGE:?}/au/$NAME.component/Contents/Resources/plugin.vst3"
ditto "$P/$NAME.vst3" "$STAGE/au/$NAME.component/Contents/Resources/plugin.vst3"

SIGN=${DEVELOPER_ID:--}
for b in "$STAGE/vst3/$NAME.vst3" "$STAGE/au/$NAME.component/Contents/Resources/plugin.vst3" "$STAGE/au/$NAME.component"; do
  codesign --force --options runtime ${DEVELOPER_ID:+--timestamp} --sign "$SIGN" "$b"
done
BIN="$STAGE/vst3/$NAME.vst3/Contents/MacOS/$NAME"
echo "$NAME: $(lipo -archs "$BIN"), minimum macOS $(vtool -show-build "$BIN" | awk '/minos/{print $2; exit}')"

component_pkg() { # <root> <identifier> <install location> <output>
  pkgbuild --analyze --root "$1" "$STAGE/component.plist" >/dev/null
  # Install into the plug-in folder even if the user has a copy elsewhere.
  /usr/libexec/PlistBuddy -c "Set :0:BundleIsRelocatable false" "$STAGE/component.plist" 2>/dev/null ||
    /usr/libexec/PlistBuddy -c "Add :0:BundleIsRelocatable bool false" "$STAGE/component.plist"
  pkgbuild --root "$1" --component-plist "$STAGE/component.plist" --identifier "$2" --version "$VERSION" \
    --install-location "$3" "$4" >/dev/null
}
component_pkg "$STAGE/vst3" com.savannahdsp.$ID.vst3 /Library/Audio/Plug-Ins/VST3 "$STAGE/$NAME-vst3.pkg"
component_pkg "$STAGE/au" com.savannahdsp.$ID.au /Library/Audio/Plug-Ins/Components "$STAGE/$NAME-au.pkg"

cp installer/welcome.html "$STAGE/resources/"
sed "s/VERSION/$VERSION/" installer/distribution.xml > "$STAGE/distribution.xml"
productbuild --distribution "$STAGE/distribution.xml" --resources "$STAGE/resources" --package-path "$STAGE" \
  ${INSTALLER_ID:+--sign "$INSTALLER_ID"} "$OUT/$NAME-$VERSION-macOS.pkg"
(cd "$OUT" && shasum -a 256 "$NAME-$VERSION-macOS.pkg" > "$NAME-$VERSION-macOS.pkg.sha256")
ls -lh "$OUT"
