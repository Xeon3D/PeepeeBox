#!/bin/bash
# PeepeeBox for iOS: build everything on a Mac with Xcode.
#
#   bash ios/scripts/build.sh            libraries, emulator, Xcode project
#   bash ios/scripts/build.sh clean      the same, from scratch
#
# Everything goes under ios/build/. The whole output is also written to
# ios/build/build.log. At the end it opens the Xcode project: pick your team
# under Signing & Capabilities, choose your iPhone or iPad, and press Run.
set -uo pipefail
HERE=$(cd "$(dirname "$0")/.." && pwd)   # ios/
ROOT=$(cd "$HERE/.." && pwd)             # the repository
B=$HERE/build
[ "${1:-}" = clean ] && rm -rf "$B"
mkdir -p "$B"
exec > >(tee "$B/build.log") 2>&1
echo "== PeepeeBox for iOS, $(date)"
fail() { echo; echo "BUILD FAILED: $*"; echo "(log: $B/build.log)"; exit 1; }

# ---- tools ---------------------------------------------------------------------
for p in /opt/homebrew/bin /usr/local/bin; do [ -d "$p" ] && PATH="$p:$PATH"; done
xcrun --sdk iphoneos --show-sdk-path > /dev/null 2>&1 || fail "Xcode's iOS SDK was not found. Open Xcode once, install the iOS component, then run: sudo xcode-select -s /Applications/Xcode.app"
missing=""
for t in cmake ninja pkg-config; do command -v $t > /dev/null || missing="$missing $t"; done
if [ -n "$missing" ]; then
    command -v brew > /dev/null || fail "Homebrew is needed to install:$missing. Install it from https://brew.sh (one command), then run this script again."
    echo "== installing$missing with Homebrew"
    brew install ${missing/pkg-config/pkgconf} || fail "brew install$missing"
fi
SDK=$(xcrun --sdk iphoneos --show-sdk-path)
echo "SDK: $SDK"; xcodebuild -version | tr '\n' ' '; echo; cmake --version | head -1
MIN=15.0
IOSFLAGS=(-DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_SYSROOT=iphoneos -DCMAKE_OSX_ARCHITECTURES=arm64
          -DCMAKE_OSX_DEPLOYMENT_TARGET=$MIN -DCMAKE_BUILD_TYPE=Release)

# ---- libraries: zstd, libpng, FreeType, libsndfile, OpenAL Soft (static) ----------
P=$B/deps; SRC=$B/deps-src; mkdir -p "$P" "$SRC"
deps=(
  "zstd|https://github.com/facebook/zstd/releases/download/v1.5.7/zstd-1.5.7.tar.gz|build/cmake|-DZSTD_BUILD_PROGRAMS=OFF -DZSTD_BUILD_SHARED=OFF -DZSTD_BUILD_TESTS=OFF"
  "libpng|https://download.sourceforge.net/libpng/libpng-1.6.50.tar.gz|.|-DPNG_SHARED=OFF -DPNG_TESTS=OFF -DPNG_TOOLS=OFF -DPNG_FRAMEWORK=OFF -DPNG_ARM_NEON=off"
  "freetype|https://download.savannah.gnu.org/releases/freetype/freetype-2.14.1.tar.gz|.|-DFT_DISABLE_HARFBUZZ=ON -DFT_DISABLE_BZIP2=ON -DFT_DISABLE_BROTLI=ON -DFT_DISABLE_PNG=ON -DFT_REQUIRE_ZLIB=ON"
  "libsndfile|https://github.com/libsndfile/libsndfile/releases/download/1.2.2/libsndfile-1.2.2.tar.xz|.|-DBUILD_PROGRAMS=OFF -DBUILD_EXAMPLES=OFF -DBUILD_TESTING=OFF -DENABLE_EXTERNAL_LIBS=OFF -DENABLE_MPEG=OFF -DENABLE_CPACK=OFF -DCMAKE_POLICY_VERSION_MINIMUM=3.5"
  "openal-soft|https://github.com/kcat/openal-soft/archive/refs/tags/1.24.3.tar.gz|.|-DLIBTYPE=STATIC -DALSOFT_UTILS=OFF -DALSOFT_EXAMPLES=OFF -DALSOFT_TESTS=OFF -DALSOFT_BACKEND_COREAUDIO=ON -DALSOFT_REQUIRE_COREAUDIO=ON -DALSOFT_OSX_FRAMEWORK=OFF"
)
for d in "${deps[@]}"; do
    IFS='|' read -r name url sub args <<< "$d"
    [ -f "$P/.done-$name" ] && continue
    echo "== library: $name"
    tarball="$SRC/$(basename "$url")"
    [ -f "$tarball" ] || curl -fL --retry 3 -o "$tarball" "$url" || fail "download of $name"
    rm -rf "$SRC/$name" && mkdir "$SRC/$name"
    tar -xf "$tarball" -C "$SRC/$name" --strip-components=1 || fail "unpacking $name"
    # shellcheck disable=SC2086
    cmake -S "$SRC/$name/$sub" -B "$SRC/$name/build" -G Ninja "${IOSFLAGS[@]}" \
        -DCMAKE_INSTALL_PREFIX="$P" -DCMAKE_PREFIX_PATH="$P" -DCMAKE_FIND_ROOT_PATH="$P" \
        -DCMAKE_MACOSX_BUNDLE=OFF -DBUILD_SHARED_LIBS=OFF -DCMAKE_POSITION_INDEPENDENT_CODE=ON \
        $args > "$SRC/$name.configure.log" 2>&1 || { tail -40 "$SRC/$name.configure.log"; fail "configuring $name"; }
    cmake --build "$SRC/$name/build" > "$SRC/$name.build.log" 2>&1 || { grep -m20 -B2 -A6 -i "error" "$SRC/$name.build.log"; fail "building $name"; }
    cmake --install "$SRC/$name/build" > /dev/null || fail "installing $name"
    touch "$P/.done-$name"
done
ls "$P/lib"

# ---- the emulator: libPeepeeBox.dylib -------------------------------------------
PC=$B/pkgconfig; mkdir -p "$PC"
printf 'Name: zlib\nDescription: zlib (iOS SDK)\nVersion: 1.3\nLibs: -lz\nCflags:\n' > "$PC/zlib.pc"
export PKG_CONFIG_LIBDIR=$P/lib/pkgconfig:$PC PKG_CONFIG_PATH=
DEPS_INC="-isystem $P/include -isystem $P/include/freetype2"
C=$B/core
echo "== emulator: configure"
cmake -S "$ROOT" -B "$C" -G Ninja "${IOSFLAGS[@]}" \
    -DCMAKE_FIND_ROOT_PATH="$P" -DCMAKE_PREFIX_PATH="$P" \
    -DCMAKE_C_FLAGS="$DEPS_INC" -DCMAKE_CXX_FLAGS="$DEPS_INC" \
    -DQT=OFF -DSTATIC_BUILD=OFF -DDYNAREC=OFF -DOPENAL=ON \
    -DOPENAL_LIBRARY="$P/lib/libopenal.a" -DOPENAL_INCLUDE_DIR="$P/include/AL" \
    -DPEEPEEBOX_RELEASE="1.16-ios" > "$B/core.configure.log" 2>&1 || { tail -60 "$B/core.configure.log"; fail "configuring the emulator"; }
echo "== emulator: build (several minutes the first time)"
cmake --build "$C" --target 86Box -- -k 0 > "$B/core.build.log" 2>&1
rc=$?
grep -c "^\[" "$B/core.build.log" | sed 's/^/steps run: /'
if [ $rc != 0 ]; then
    grep -n -A12 "error:\|FAILED:\|Undefined symbols\|ld: " "$B/core.build.log" | cut -c1-400 | head -150
    fail "building the emulator"
fi
DY=$(find "$C/src" -maxdepth 1 -name 'libPeepeeBox*.dylib' | head -1)
[ -n "$DY" ] || fail "no libPeepeeBox.dylib was produced"
mkdir -p "$B/lib" && cp "$DY" "$B/lib/libPeepeeBox.dylib"
install_name_tool -id @rpath/libPeepeeBox.dylib "$B/lib/libPeepeeBox.dylib"
otool -L "$B/lib/libPeepeeBox.dylib" | head -12; lipo -info "$B/lib/libPeepeeBox.dylib"

# ---- the app: an Xcode project ---------------------------------------------------
ID="io.github.peepeebox.$(id -un | tr -cd 'a-zA-Z0-9' | tr 'A-Z' 'a-z')"
echo "== app: Xcode project ($ID)"
cmake -S "$HERE/app" -B "$B/app" -G Xcode -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_DEPLOYMENT_TARGET=$MIN \
    -DPPB_CORE="$B/lib" -DPPB_BUNDLE_ID="$ID" -DPPB_TEAM="$(cat "$B/team.txt" 2>/dev/null)" > "$B/app.configure.log" 2>&1 || { tail -60 "$B/app.configure.log"; fail "generating the Xcode project"; }
echo
echo "BUILD OK. Opening $B/app/PeepeeBoxApp.xcodeproj"
open "$B/app/PeepeeBoxApp.xcodeproj" || true
