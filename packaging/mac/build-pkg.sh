#!/bin/bash
# Builds a universal (Apple Silicon + Intel) SILT and wraps it in one installer:
#   packaging/mac/build-pkg.sh [/path/to/JUCE]
# Output: dist/SILT-<version>-macOS.pkg
#
# Signing is optional. Without it the installer is unsigned and Gatekeeper will
# ask the user to right-click > Open. To sign and notarise, set:
#   SILT_APP_IDENTITY="Developer ID Application: Name (TEAMID)"
#   SILT_PKG_IDENTITY="Developer ID Installer: Name (TEAMID)"
#   SILT_NOTARY_PROFILE=<notarytool keychain profile>
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
JUCE_DIR="${1:-${JUCE_DIR:-}}"
VERSION="$(sed -n 's/^project(Silt VERSION \([0-9.]*\).*/\1/p' "$ROOT/CMakeLists.txt")"
BUILD="$ROOT/build-universal"
STAGE="$BUILD/pkg-stage"
DIST="$ROOT/dist"
ART="$BUILD/Silt_artefacts/Release"
APP_IDENTITY="${SILT_APP_IDENTITY:--}"     # "-" = ad hoc

cmake -S "$ROOT" -B "$BUILD" -DCMAKE_BUILD_TYPE=Release -DSILT_BUILD_TESTS=OFF \
      "-DCMAKE_OSX_ARCHITECTURES=arm64;x86_64" -DCMAKE_OSX_DEPLOYMENT_TARGET=12.0 \
      ${JUCE_DIR:+-DJUCE_DIR="$JUCE_DIR"}
cmake --build "$BUILD" --config Release -j "$(sysctl -n hw.ncpu)"

rm -rf "$STAGE" && mkdir -p "$STAGE/vst3/Library/Audio/Plug-Ins/VST3" \
                            "$STAGE/au/Library/Audio/Plug-Ins/Components" \
                            "$STAGE/app/Applications" "$STAGE/pkgs" "$DIST"
ditto "$ART/VST3/SILT.vst3"      "$STAGE/vst3/Library/Audio/Plug-Ins/VST3/SILT.vst3"
ditto "$ART/AU/SILT.component"   "$STAGE/au/Library/Audio/Plug-Ins/Components/SILT.component"
ditto "$ART/Standalone/SILT.app" "$STAGE/app/Applications/SILT.app"

# Sign the staged copies: the build's own signatures do not survive post-build steps.
SIGN_FLAGS=(--force --deep -s "$APP_IDENTITY")
[ "$APP_IDENTITY" != "-" ] && SIGN_FLAGS+=(--options runtime --timestamp)
for bundle in "$STAGE/vst3/Library/Audio/Plug-Ins/VST3/SILT.vst3" \
              "$STAGE/au/Library/Audio/Plug-Ins/Components/SILT.component" \
              "$STAGE/app/Applications/SILT.app"; do
    codesign "${SIGN_FLAGS[@]}" "$bundle"
    codesign --verify --deep "$bundle"
done

component() {   # name, identifier
    # BundleIsRelocatable=false: always install to the stated folder, never over a copy found elsewhere
    pkgbuild --analyze --root "$STAGE/$1" "$STAGE/$1.plist" > /dev/null
    # (pkgbuild lists no bundle for a .vst3, which is then never relocated anyway)
    /usr/libexec/PlistBuddy -c "Set :0:BundleIsRelocatable false" "$STAGE/$1.plist" 2> /dev/null || true
    pkgbuild --root "$STAGE/$1" --component-plist "$STAGE/$1.plist" --identifier "$2" \
             --version "$VERSION" --install-location / "$STAGE/pkgs/$1.pkg" > /dev/null
}
component vst3 com.classplugin.silt.vst3
component au   com.classplugin.silt.au
component app  com.classplugin.silt.app

sed "s/@VERSION@/$VERSION/g" "$ROOT/packaging/mac/distribution.xml" > "$STAGE/distribution.xml"
OUT="$DIST/SILT-$VERSION-macOS.pkg"
productbuild --distribution "$STAGE/distribution.xml" --package-path "$STAGE/pkgs" \
             --resources "$ROOT/packaging/mac/resources" \
             ${SILT_PKG_IDENTITY:+--sign "$SILT_PKG_IDENTITY"} "$OUT"

if [ -n "${SILT_NOTARY_PROFILE:-}" ] && [ -n "${SILT_PKG_IDENTITY:-}" ]; then
    xcrun notarytool submit "$OUT" --keychain-profile "$SILT_NOTARY_PROFILE" --wait
    xcrun stapler staple "$OUT"
fi

echo "Built $OUT"
lipo -archs "$ART/VST3/SILT.vst3/Contents/MacOS/SILT"
