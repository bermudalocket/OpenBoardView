#!/bin/sh

TPUT_B="$(tput bold 2>/dev/null)"
TPUT_0="$(tput sgr0 2>/dev/null)"

color() {
  color="$1"
  text="$2"
  printf '%s\n' "$TPUT_B$(tput setaf "$color" 2>/dev/null)${text}$TPUT_0"
}

helpMsg() {
  cat << EOH
Usage: $(color 4 "$0") [--$(color 5 recompile)] [--$(color 1 debug)] [--no-fast] — Build $PROJECT
          --$(color 5 recompile)   — Delete the selected build directory before compiling $PROJECT again
          --$(color 1 debug)       — Make a $(color 1 debug) build
          --no-fast     — Use Unix Makefiles in release_build or debug_build

Native Linux builds use Ninja, ccache, and mold in build-fast or build-fast-debug
when all three tools are available.
All extra parameters are passed to cmake.
Environment variables:
          CROSS         — Set to "mingw64" to cross-compile for Windows
EOH
}

PROJECT="$(color 3 OpenBoardView)"
if [ -z "$THREADS" ]; then
    THREADS="$(getconf _NPROCESSORS_ONLN 2>/dev/null || getconf NPROCESSORS_ONLN 2>/dev/null || echo 1)"
fi
STRCOMPILE="$(color 2 Compiling)"
RECOMPILE=false
DEBUG=false
ALLOW_FAST=true
COMPILEDIR="release_build"
GENERATOR="Unix Makefiles"
BUILD_TOOLS="$GENERATOR"
export DESTDIR="$(cd "$(dirname "$0")" && pwd)"
BUILDTYPE="$(color 6 release)"

# Rotate CMake arguments to the end of the list with their quoting intact.
for arg in "$@"; do
  shift
  case $arg in
    --help)
      helpMsg
      exit
    ;;
    --debug)
      DEBUG=true
      COMPILEDIR="debug_build"
      BUILDTYPE="$(color 1 debug)"
      set -- "$@" -DCMAKE_BUILD_TYPE=DEBUG
    ;;
    --no-fast)
      ALLOW_FAST=false
    ;;
    --recompile)
      STRCOMPILE="$(color 5 Recompiling)"
      RECOMPILE=true
    ;;
    *) # pass other arguments to CMAKE
      set -- "$@" "$arg"
  esac
done

set -- -DCMAKE_INSTALL_PREFIX= "$@"

if [ "$CROSS" = "mingw64" ]; then
  set -- "$@" -DCMAKE_TOOLCHAIN_FILE=../Toolchain-mingw64.cmake
fi

OS="$(uname -s)"
if [ "$ALLOW_FAST" = true ] && [ "$OS" = Linux ] && [ -z "$CROSS" ] &&
    command -v ninja >/dev/null 2>&1 && CCACHE="$(command -v ccache)" &&
    command -v mold >/dev/null 2>&1; then
  GENERATOR="Ninja"
  BUILD_TOOLS="Ninja, ccache, and mold"
  COMPILEDIR="build-fast"
  if [ "$DEBUG" = true ]; then
    COMPILEDIR="build-fast-debug"
  fi
  set -- "-DCMAKE_C_COMPILER_LAUNCHER=$CCACHE" "-DCMAKE_CXX_COMPILER_LAUNCHER=$CCACHE" -DOBV_USE_MOLD=ON "$@"
fi

if ! [ "$THREADS" -ge 1 ] 2>/dev/null; then
  color 1 "Unable to detect number of threads, using 1 thread."
  THREADS=1
fi
if [ "$RECOMPILE" = true ]; then
  rm -rf "$COMPILEDIR" || exit 1
fi
mkdir -p "$COMPILEDIR" || exit 1
cd "$COMPILEDIR" || exit 1
STRTHREADS="threads"
if [ "$THREADS" -eq 1 ]; then
  STRTHREADS="thread"
fi

if [ "$(uname -m)" = "arm64" ]; then
  set -- "$@" "-DCMAKE_OSX_ARCHITECTURES=arm64;x86_64"
fi

# Build and install into the checkout.
echo "$STRCOMPILE $PROJECT in $COMPILEDIR with $(color 4 "$THREADS") $STRTHREADS ($BUILDTYPE build using $BUILD_TOOLS)"
echo "Extra flags passed to CMake: $*"
if ! cmake -G "$GENERATOR" "$@" ..; then
  color 1 "CMAKE CONFIGURE FAILED"
  exit 1
fi

INSTALL_TARGET="install/strip"
if grep -qi '^CMAKE_BUILD_TYPE:[^=]*=debug$' CMakeCache.txt; then
  INSTALL_TARGET="install"
fi
# Different build directories can produce executables with matching timestamps.
if ! CMAKE_INSTALL_ALWAYS=1 cmake --build . --target "$INSTALL_TARGET" -- "-j$THREADS"; then
  color 1 "CMAKE BUILD FAILED ($INSTALL_TARGET)"
  exit 1
fi

case "$OS" in
  *Darwin*)
    # Generate DMG
    if [ ! -z "$SIGNER" ]; then
      codesign --deep --force --verbose --sign "$SIGNER" ../openboardview.app
      codesign --deep --force --verbose --sign "$SIGNER" "$DESTDIR/$COMPILEDIR/src/openboardview/openboardview.app"
    fi
    if ! cmake --build . --target package; then
      color 1 "CMAKE PACKAGE FAILED"
      exit 1
    fi
    ;;
  *)
    # Give right execution permissions to executables
    if [ -f "$DESTDIR/bin/openboardview" ]; then
      chmod +x "$DESTDIR/bin/openboardview" || exit 1
    fi
    ;;
esac

exit 0
