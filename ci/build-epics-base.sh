#!/usr/bin/env bash
# Build EPICS base + pvxs (with bundled libevent) following compile-base.md.
# Used by the macOS, Linux, and Windows (MSYS2 MinGW) GitHub Actions jobs.
set -euo pipefail

BASE_TAG="${EPICS_BASE_TAG:-R7.0.11}"
PVXS_TAG="${PVXS_TAG:-1.5.4}"
BASE_DIR="${BASE_DIR:-$PWD/base-7.0.11}"

# LINKER_USE_RPATH=NO is required for a relocatable build, so Linux host
# tools executed during the base build need LD_LIBRARY_PATH to locate the
# just-built shared libraries.
if [ "$(uname -s)" = "Linux" ]; then
    _base_arch="${EPICS_HOST_ARCH:-linux-x86_64}"
    export LD_LIBRARY_PATH="$BASE_DIR/lib/$_base_arch:$BASE_DIR/bin/$_base_arch:$BASE_DIR/bundle/usr/$_base_arch/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
fi

# MSYS2 cannot auto-detect the EPICS MinGW host architecture name.
case "$(uname -s)" in
    MINGW*|MSYS*|CYGWIN*)
        if [ -z "${EPICS_HOST_ARCH:-}" ]; then
            export EPICS_HOST_ARCH=windows-x64-mingw
        fi
        ;;
esac

if [ -f "$BASE_DIR/.ci-base-built" ]; then
    echo "EPICS base already built in $BASE_DIR"
    exit 0
fi

JOBS="${JOBS:-}"
if [ -z "$JOBS" ]; then
    if command -v nproc >/dev/null 2>&1; then
        JOBS="$(nproc)"
    elif command -v sysctl >/dev/null 2>&1; then
        JOBS="$(sysctl -n hw.ncpu 2>/dev/null || echo 4)"
    else
        JOBS=4
    fi
fi

mkdir -p "$(dirname "$BASE_DIR")"
if [ ! -d "$BASE_DIR/.git" ]; then
    git clone --depth 1 --branch "$BASE_TAG" \
        https://github.com/epics-base/epics-base.git "$BASE_DIR"
fi

mkdir -p "$BASE_DIR/modules"
if [ ! -d "$BASE_DIR/modules/pvxs/.git" ]; then
    rm -rf "$BASE_DIR/modules/pvxs"
    git clone --depth 1 --branch "$PVXS_TAG" \
        --recurse-submodules --shallow-submodules \
        https://github.com/epics-base/pvxs.git "$BASE_DIR/modules/pvxs"
fi

# pvxs' bundled libevent Makefile selects the "MinGW Makefiles" generator
# for win% host arches.  That generator expects a native Windows command
# shell/mingw32-make, while our Windows CI builds inside the MSYS2 UCRT64
# environment with MSYS make.  The "MSYS Makefiles" generator is the
# matching choice there (and is what libevent's own MSYS2 CI uses).  Apply
# this only inside the CI base checkout.
case "$(uname -s)" in
    MINGW*|MSYS*|CYGWIN*)
        if [ -f "$BASE_DIR/modules/pvxs/bundle/Makefile" ]; then
            sed -i 's/-G "MinGW Makefiles"/-G "MSYS Makefiles"/g' \
                "$BASE_DIR/modules/pvxs/bundle/Makefile"
        fi
        ;;
esac

cat > "$BASE_DIR/modules/Makefile.local" <<'MAKEFILE_EOF'
DIRS += pvxs
# pvxs' ioc/qsrv/test/example compile against base database headers.  Listing
# database here avoids a parallel-make race where pvxs starts before the
# database module has installed its headers.
pvxs_DEPEND_DIRS = libcom ca database
MAKEFILE_EOF

cat > "$BASE_DIR/configure/CONFIG_SITE.local" <<'CONFIG_EOF'
COMMANDLINE_LIBRARY=EPICS
LINKER_USE_RPATH = NO
CONFIG_EOF

# MSYS2 UCRT64 currently ships GCC 16, whose libstdc++ headers no longer
# pull in <cstdint> transitively; pvxs 1.5.4's headers use uint8_t without
# including it.  Inject the standard header for all C++ targets on Windows.
case "$(uname -s)" in
    MINGW*|MSYS*|CYGWIN*)
        printf 'USR_CXXFLAGS += -include cstdint\n' >> \
            "$BASE_DIR/configure/CONFIG_SITE.local"
        ;;
esac

# EPICS' Darwin OS config (CONFIG_SITE.darwinCommon.darwinCommon) is read
# after configure/CONFIG_SITE.local and unconditionally defaults
# COMMANDLINE_LIBRARY to READLINE.  Put the override in the Darwin site file
# as well so macOS builds do not acquire a Homebrew/MacPorts readline
# dependency.  The extension build reads this same base configure tree.
if [ "$(uname -s)" = "Darwin" ]; then
    mkdir -p "$BASE_DIR/configure/os"
    DARWIN_SITE="$BASE_DIR/configure/os/CONFIG_SITE.darwinCommon.darwinCommon"
    touch "$DARWIN_SITE"
    if ! grep -q '^COMMANDLINE_LIBRARY=EPICS' "$DARWIN_SITE"; then
        cat >> "$DARWIN_SITE" <<'CONFIG_EOF'

# CI override (placed after CONFIG.darwinCommon.darwinCommon's default)
COMMANDLINE_LIBRARY=EPICS
CONFIG_EOF
    fi
fi

case "$(uname -s)" in
    MINGW*|MSYS*|CYGWIN*)
        BASE_ABS="$(cd "$BASE_DIR" && pwd -W)"
        ;;
    *)
        BASE_ABS="$(cd "$BASE_DIR" && pwd)"
        ;;
esac

mkdir -p "$BASE_DIR/modules/pvxs/configure"
printf 'EPICS_BASE = %s\n' "$BASE_ABS" > \
    "$BASE_DIR/modules/pvxs/configure/RELEASE.local"

CMAKE_FLAGS="-DCMAKE_INSTALL_LIBDIR=lib"
if [ "$(uname -s)" = "Darwin" ]; then
    CMAKE_FLAGS="$CMAKE_FLAGS -DCMAKE_OSX_DEPLOYMENT_TARGET=14.0"
fi

echo "Building bundled libevent in $BASE_DIR/modules/pvxs/bundle"
make -C "$BASE_DIR/modules/pvxs/bundle" \
    CMD_CMAKEFLAGS="$CMAKE_FLAGS" libevent

echo "Building EPICS base (${EPICS_HOST_ARCH:-host default})"
make -C "$BASE_DIR" -j"$JOBS"

touch "$BASE_DIR/.ci-base-built"
echo "EPICS base build complete: $BASE_DIR"
