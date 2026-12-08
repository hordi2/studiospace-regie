#!/usr/bin/env bash
# Builds the macOS app outside GitHub Actions (Codemagic, or a Mac by hand).
# Same steps as the macOS job of .github/workflows/build.yml, generated from it.
# Needs: Xcode, cmake, ninja, git, and Qt 6.11 (QT_ROOT_DIR). Result: dist/StudioSpace-Mac.zip
set -eo pipefail
cd "$(dirname "$0")/.."
export GITHUB_WORKSPACE="$PWD" RUNNER_OS=macOS
export OBS_VERSION="${OBS_VERSION:-33.0.1}" QT_VERSION="${QT_VERSION:-6.11.1}"
export GITHUB_SHA="${GITHUB_SHA:-$(git rev-parse HEAD)}"
: "${QT_ROOT_DIR:?set QT_ROOT_DIR to the Qt 6.11.1 macos folder}"

# ---- libobs (skipped when obs-install is already there, e.g. from the cache)
if [ ! -d obs-install/Frameworks ]; then
rm -rf obs-src
git clone --depth 1 --branch "$OBS_VERSION" --recurse-submodules --shallow-submodules \
  https://github.com/obsproject/obs-studio.git obs-src
# obs-browser uses Qt: the app uses the same Qt version as OBS' own
# dependencies (QT_VERSION above), so the plugin loads in the app.
cmake -S obs-src --preset "macos" -B obs-src/build \
  -DENABLE_FRONTEND=OFF -DENABLE_BROWSER=ON -DENABLE_SCRIPTING=OFF \
  -DENABLE_WEBSOCKET=OFF -DENABLE_VLC=OFF -DENABLE_AJA=OFF \
  -DCMAKE_COMPILE_WARNING_AS_ERROR=OFF
cmake --build obs-src/build --config RelWithDebInfo --parallel
# Web page sources (obs-browser): its helper programs are only built
# with the OBS app, so build them by name.
if [ "$RUNNER_OS" = "macOS" ]; then
  cmake --build obs-src/build --config RelWithDebInfo --parallel \
    --target browser-helper browser-helper_gpu browser-helper_plugin browser-helper_renderer || echo "helpers: build failed"
else
  cmake --build obs-src/build --config RelWithDebInfo --parallel --target obs-browser-helper || echo "helper: build failed"
fi
# "Development" = headers, import libraries and the CMake package of libobs.
cmake --install obs-src/build --config RelWithDebInfo --component Development --prefix "$GITHUB_WORKSPACE/obs-install" 2>&1 | tail -20
cmake --install obs-src/build --config RelWithDebInfo --prefix "$GITHUB_WORKSPACE/obs-install" 2>&1 | tail -20
# libobs' CMake package needs obs-deps (SIMDe, FFmpeg...) next to it.
mkdir -p obs-install/deps obs-install/runtime
for d in obs-src/.deps/obs-deps-*; do
  case "$d" in *qt*) ;; *) cp -R "$d" obs-install/deps/ ;; esac
done
# Runtime files for the downloadable app: plugins, graphics modules, data.
if [ -d obs-src/build/rundir/RelWithDebInfo ]; then
  cp -R obs-src/build/rundir/RelWithDebInfo/. obs-install/runtime/
fi
find obs-src/build -path '*RelWithDebInfo/*.plugin' -maxdepth 5 -prune -exec cp -R {} obs-install/runtime/ \; 2>/dev/null || true
find obs-src/build -name 'libobs-*.dylib' -path '*RelWithDebInfo*' -exec cp {} obs-install/runtime/ \; 2>/dev/null || true
find obs-src/build -name '*obs-frontend-api*.dylib' -path '*RelWithDebInfo*' -exec cp {} obs-install/runtime/ \; 2>/dev/null || true
# Chromium Embedded Framework + helpers, kept next to libobs in the cache.
mkdir -p obs-install/cef
CEFDIR=$(find obs-src/.deps -maxdepth 1 -type d -name 'cef_binary*' | head -1)
echo "CEF: $CEFDIR"
if [ "$RUNNER_OS" = "macOS" ]; then
  FWK=$(find "$CEFDIR" -type d -name 'Chromium Embedded Framework.framework' | grep -i release | head -1)
  [ -n "$FWK" ] && cp -R "$FWK" obs-install/cef/
  find obs-src/build -type d -name 'OBS Helper*.app' -path '*RelWithDebInfo*' -prune -exec cp -R {} obs-install/cef/ \; 2>/dev/null || true
else
  cp "$CEFDIR"/Release/*.dll "$CEFDIR"/Release/*.bin obs-install/cef/ 2>/dev/null || true
  cp -R "$CEFDIR"/Resources/. obs-install/cef/ 2>/dev/null || true
  find obs-src/build -name 'obs-browser-page.exe' -path '*RelWithDebInfo*' -exec cp {} obs-install/cef/ \; 2>/dev/null || true
  find obs-src/build -name 'obs-browser.dll' -path '*RelWithDebInfo*' -exec cp {} obs-install/cef/ \; 2>/dev/null || true
  find obs-src/build -name 'obs-frontend-api.dll' -path '*RelWithDebInfo*' -exec cp {} obs-install/cef/ \; 2>/dev/null || true
fi
echo "---- cef"; ls -la obs-install/cef
echo "---- deps"; ls obs-install/deps
echo "---- runtime"; find obs-install/runtime -maxdepth 2 | head -60
fi

# ---- Build StudioSpace
EXTRA=()
# macOS: libobs ships as a framework, its CMake package sits inside it.
FW="$GITHUB_WORKSPACE/obs-install/Frameworks/libobs.framework/Resources/cmake"
[ -d "$FW" ] && EXTRA+=("-Dlibobs_DIR=$FW")
PREFIX="$GITHUB_WORKSPACE/obs-install;$QT_ROOT_DIR"
for d in "$GITHUB_WORKSPACE"/obs-install/deps/*; do PREFIX="$PREFIX;$d"; done
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release "${EXTRA[@]}" \
  -DSTUDIOSPACE_BUILD="${GITHUB_SHA::7}" -DCMAKE_PREFIX_PATH="$PREFIX"
cmake --build build --config Release --parallel

# ---- Package (macOS)
set -x
APP="$PWD/build/StudioSpace.app"
C="$APP/Contents"
mkdir -p "$C/Frameworks" "$C/PlugIns"
echo "---- libobs.framework resources"; ls obs-install/Frameworks/libobs.framework/Resources | head -30
cp -R obs-install/Frameworks/libobs.framework "$C/Frameworks/"
cp -P obs-install/runtime/*.dylib "$C/Frameworks/" || true
cp -P obs-install/lib/*.dylib "$C/Frameworks/" 2>/dev/null || true
for d in obs-install/deps/*/lib; do cp -P "$d"/*.dylib "$C/Frameworks/" 2>/dev/null || true; done
for p in obs-install/runtime/*.plugin; do
  case "$(basename "$p")" in
    frontend-tools.plugin|decklink-output-ui.plugin|decklink-captions.plugin|mac-virtualcam.plugin|obs-mac-virtualcam.plugin|mac-syphon.plugin) ;;
    *) cp -R "$p" "$C/PlugIns/" ;;
  esac
done
# Web page sources: CEF next to the libraries, helpers renamed after our app
# (CEF looks for "<app name> Helper (...).app" in Contents/Frameworks).
if [ -d "obs-install/cef/Chromium Embedded Framework.framework" ]; then
  cp -R "obs-install/cef/Chromium Embedded Framework.framework" "$C/Frameworks/"
  for h in obs-install/cef/OBS\ Helper*.app; do
    [ -d "$h" ] || continue
    old=$(basename "$h" .app); new="StudioSpace${old#OBS}"
    cp -R "$h" "$C/Frameworks/$new.app"
    mv "$C/Frameworks/$new.app/Contents/MacOS/$old" "$C/Frameworks/$new.app/Contents/MacOS/$new"
    plutil -replace CFBundleExecutable -string "$new" "$C/Frameworks/$new.app/Contents/Info.plist"
    plutil -replace CFBundleName -string "$new" "$C/Frameworks/$new.app/Contents/Info.plist" || true
    plutil -replace CFBundleDisplayName -string "$new" "$C/Frameworks/$new.app/Contents/Info.plist" || true
  done
  ls "$C/Frameworks" | grep -i -E 'helper|chromium' || true
else
  echo "::warning::CEF absent: web page sources unavailable on Mac"
fi
MUX=$(find obs-install -name obs-ffmpeg-mux -type f | head -1)
echo "obs-ffmpeg-mux: $MUX"
[ -n "$MUX" ] && cp "$MUX" "$C/MacOS/"
"$QT_ROOT_DIR/bin/macdeployqt" "$APP" -verbose=1
# Everything finds its libraries in Contents/Frameworks.
install_name_tool -add_rpath @executable_path/../Frameworks "$C/MacOS/StudioSpace" 2>/dev/null || true
for b in "$C"/PlugIns/*.plugin/Contents/MacOS/* "$C"/Frameworks/*.dylib "$C/MacOS/obs-ffmpeg-mux"; do
  [ -f "$b" ] && [ ! -L "$b" ] && install_name_tool -add_rpath @executable_path/../Frameworks "$b" 2>/dev/null || true
done
echo "---- what the main binary needs"; otool -L "$C/MacOS/StudioSpace"
echo "---- obs-ffmpeg plugin needs"; otool -L "$C/PlugIns/obs-ffmpeg.plugin/Contents/MacOS/obs-ffmpeg" || true
otool -l "$C/PlugIns/obs-ffmpeg.plugin/Contents/MacOS/obs-ffmpeg" | grep -A2 LC_RPATH || true
codesign --force --deep --sign - "$APP"
mkdir -p dist
ditto -c -k --keepParent "$APP" dist/StudioSpace-Mac.zip
ls -la dist
