#!/usr/bin/env bash
# Package MEDM as a portable Windows x64 zip (run inside MSYS2 UCRT64).
set -euo pipefail

BINARY=""
OUT_DIR="dist"
SEARCH_DIRS=()
while [ $# -gt 0 ]; do
    case "$1" in
        --binary) BINARY="$2"; shift 2 ;;
        --out-dir) OUT_DIR="$2"; shift 2 ;;
        --search-dir) SEARCH_DIRS+=("$2"); shift 2 ;;
        *) echo "Unknown argument: $1" >&2; exit 1 ;;
    esac
done

if [ -z "$BINARY" ] || [ ! -f "$BINARY" ]; then
    echo "Usage: $0 --binary /path/to/medm.exe [--out-dir dist] [--search-dir DIR]..." >&2
    exit 1
fi
BINARY="$(cd "$(dirname "$BINARY")" && pwd)/$(basename "$BINARY")"

REPO_ROOT="$(cd "$(dirname "$0")/.." && pwd)"
MINGW_PREFIX="${MINGW_PREFIX:-$(cd "$(dirname "$(command -v gcc)")/.." && pwd)}"
MINGW_PREFIX="$(cygpath -u "$MINGW_PREFIX" 2>/dev/null || printf '%s' "$MINGW_PREFIX")"
mkdir -p "$OUT_DIR"
OUT_DIR="$(cd "$OUT_DIR" && pwd)"
PKG="$OUT_DIR/medm-windows-x64"
rm -rf "$PKG"
mkdir -p "$PKG/share/glib-2.0" \
         "$PKG/share/medm" \
         "$PKG/share/fonts" \
         "$PKG/lib/gdk-pixbuf-2.0/2.10.0" \
         "$PKG/etc/fonts" \
         "$PKG/var/cache/fontconfig"

cp "$BINARY" "$PKG/medm.exe"

# Make sure ldd can resolve EPICS/base and GTK DLLs while packaging.  The
# EPICS libraries live in base/bin, while the bundled libevent DLLs installed
# by pvxs live in base/bundle/usr/<arch>/bin; the caller passes both via
# --search-dir.
EXTRA_PATH=()
for d in "${SEARCH_DIRS[@]+"${SEARCH_DIRS[@]}"}"; do
    d="$(cygpath -u "$d" 2>/dev/null || printf '%s' "$d")"
    if [ -d "$d" ]; then
        d="$(cd "$d" && pwd)"
    fi
    EXTRA_PATH+=("$d")
done
PATH_ITEMS=("$(dirname "$BINARY")" "${EXTRA_PATH[@]+"${EXTRA_PATH[@]}"}" "$MINGW_PREFIX/bin")
PATH_JOINED="$(IFS=:; printf '%s' "${PATH_ITEMS[*]}")"
export PATH="$PATH_JOINED:$PATH"

declare -A SEEN=()
declare -a QUEUE=()

add_dll() {
    local src="$1"
    local base lower
    src="$(cygpath -u "$src" 2>/dev/null || printf '%s' "$src")"
    [ -f "$src" ] || return 0
    base="$(basename "$src")"
    lower="$(printf '%s' "$src" | tr '[:upper:]' '[:lower:]')"
    case "$lower" in
        /c/windows/*|/windows/*|/c/winsxs/*|*/windows/system32/*|*/windows/syswow64/*)
            return 0 ;;
    esac
    lower="$(printf '%s' "$base" | tr '[:upper:]' '[:lower:]')"
    if [ -n "${SEEN[$lower]:-}" ]; then
        return 0
    fi
    SEEN["$lower"]=1
    if [ ! -e "$PKG/$base" ]; then
        cp -L "$src" "$PKG/$base"
    fi
    QUEUE+=("$src")
}

copy_ldd_deps() {
    local file="$1"
    local line p
    while IFS= read -r line; do
        case "$line" in
            *"=> not found"*)
                echo "ERROR: unresolved dependency while packaging $file: $line" >&2
                exit 1
                ;;
            *"=>"*)
                p="$(printf '%s\n' "$line" | sed -n 's/.*=> \(.*\) (0x[0-9a-fA-F]*).*/\1/p')"
                ;;
            *)
                p="$(printf '%s\n' "$line" | sed -n 's/^[[:space:]]*\(.*\.dll\) (0x[0-9a-fA-F]*).*/\1/p')"
                ;;
        esac
        if [ -n "$p" ] && [ "$p" != "not found" ]; then
            add_dll "$p"
        fi
    done < <(ldd "$file" 2>&1)
}

add_dll "$BINARY"

# Locate and copy gdk-pixbuf loaders. They are placed next to medm.exe and
# referenced by basename in loaders.cache so Windows' DLL search finds them.
LOADERS_DIR="$(pkg-config --variable=gdk_pixbuf_moduledir gdk-pixbuf-2.0 2>/dev/null || true)"
if [ -z "${LOADERS_DIR:-}" ]; then
    LOADERS_DIR="$(find "$MINGW_PREFIX/lib/gdk-pixbuf-2.0" -maxdepth 2 -type d -name loaders 2>/dev/null | head -n 1)"
fi
LOADERS_DIR="$(cygpath -u "$LOADERS_DIR" 2>/dev/null || printf '%s' "$LOADERS_DIR")"
CACHE_FILE="$PKG/lib/gdk-pixbuf-2.0/2.10.0/loaders.cache"
if [ -n "${LOADERS_DIR:-}" ] && [ -d "$LOADERS_DIR" ]; then
    for loader in "$LOADERS_DIR"/*.dll; do
        [ -f "$loader" ] || continue
        add_dll "$loader"
    done
    QUERY=""
    for q in "$MINGW_PREFIX/bin/gdk-pixbuf-query-loaders.exe" \
             "$MINGW_PREFIX/bin/gdk-pixbuf-query-loaders"; do
        if [ -x "$q" ]; then QUERY="$q"; break; fi
    done
    if [ -n "$QUERY" ]; then
        if ! (cd "$LOADERS_DIR" && "$QUERY" *.dll) > "$CACHE_FILE"; then
            echo "ERROR: gdk-pixbuf-query-loaders failed in $LOADERS_DIR" >&2
            exit 1
        fi
        sed -E -i 's#"[^"]*[\\/]([^"\\/]+\.dll)"#"\1"#g' "$CACHE_FILE"
        if [ ! -s "$CACHE_FILE" ]; then
            echo "ERROR: gdk-pixbuf loaders cache is empty" >&2
            exit 1
        fi
    elif [ -f "$LOADERS_DIR/loaders.cache" ]; then
        sed -E 's#"[^"]*[\\/]([^"\\/]+\.dll)"#"\1"#g' \
            "$LOADERS_DIR/loaders.cache" > "$CACHE_FILE"
    else
        echo "ERROR: no gdk-pixbuf loaders cache source found" >&2
        exit 1
    fi
else
    echo "ERROR: gdk-pixbuf loaders directory not found" >&2
    exit 1
fi

while [ ${#QUEUE[@]} -gt 0 ]; do
    f="${QUEUE[0]}"
    QUEUE=("${QUEUE[@]:1}")
    copy_ldd_deps "$f"
done

# GLib helper processes used by GIO/GAppInfo launches (Help, etc.).
for helper in gspawn-win64-helper.exe gspawn-win64-helper-console.exe; do
    if [ -f "$MINGW_PREFIX/bin/$helper" ]; then
        cp -L "$MINGW_PREFIX/bin/$helper" "$PKG/$helper"
    fi
done

# GTK/GLib runtime data.
if [ -d "$MINGW_PREFIX/share/glib-2.0/schemas" ]; then
    cp -a "$MINGW_PREFIX/share/glib-2.0/schemas" "$PKG/share/glib-2.0/"
    if [ -x "$MINGW_PREFIX/bin/glib-compile-schemas.exe" ]; then
        "$MINGW_PREFIX/bin/glib-compile-schemas.exe" \
            "$PKG/share/glib-2.0/schemas"
    elif [ -x "$MINGW_PREFIX/bin/glib-compile-schemas" ]; then
        "$MINGW_PREFIX/bin/glib-compile-schemas" \
            "$PKG/share/glib-2.0/schemas"
    fi
fi
for theme in Adwaita hicolor; do
    if [ -d "$MINGW_PREFIX/share/icons/$theme" ]; then
        mkdir -p "$PKG/share/icons"
        cp -a "$MINGW_PREFIX/share/icons/$theme" "$PKG/share/icons/"
    fi
done

# Fontconfig: make a relocatable config that finds Windows system fonts and
# any fonts placed beside the application; avoid MSYS2 absolute prefixes.
if [ -d "$MINGW_PREFIX/etc/fonts/conf.d" ]; then
    cp -a "$MINGW_PREFIX/etc/fonts/conf.d" "$PKG/etc/fonts/"
fi
cat > "$PKG/etc/fonts/fonts.conf" <<'FONTS_EOF'
<?xml version="1.0"?>
<!DOCTYPE fontconfig SYSTEM "urn:fontconfig:fonts.dtd">
<fontconfig>
  <dir>C:/Windows/Fonts</dir>
  <dir>~/.fonts</dir>
  <dir prefix="relative">../../share/fonts</dir>
  <include ignore_missing="yes">conf.d</include>
  <cachedir prefix="relative">../../var/cache/fontconfig</cachedir>
  <cachedir>~/.fontconfig</cachedir>
</fontconfig>
FONTS_EOF

cp "$REPO_ROOT/medm/fonts.alias" "$PKG/share/medm/fonts.alias"
cp "$REPO_ROOT/medm/medm.ico" "$PKG/medm.ico"
cp "$REPO_ROOT/LICENSE" "$PKG/LICENSE.txt"

cat > "$PKG/medm.cmd" <<'CMD_EOF'
@echo off
setlocal
set "APP_DIR=%~dp0"
set "APP_DIR=%APP_DIR:~0,-1%"
set "PATH=%APP_DIR%;%PATH%"
set "GSETTINGS_SCHEMA_DIR=%APP_DIR%\share\glib-2.0\schemas"
set "GDK_PIXBUF_MODULE_FILE=%APP_DIR%\lib\gdk-pixbuf-2.0\2.10.0\loaders.cache"
set "GTK_DATA_PREFIX=%APP_DIR%"
set "XDG_DATA_DIRS=%APP_DIR%\share"
set "MEDM_FONT_ALIASES=%APP_DIR%\share\medm\fonts.alias"
if exist "%APP_DIR%\etc\fonts\fonts.conf" set "FONTCONFIG_FILE=%APP_DIR%\etc\fonts\fonts.conf"
if exist "%APP_DIR%\var\cache\fontconfig" set "XDG_CACHE_HOME=%APP_DIR%\var\cache"
set "GSK_RENDERER=cairo"
"%APP_DIR%\medm.exe" %*
set "RC=%ERRORLEVEL%"
endlocal & exit /b %RC%
CMD_EOF

cat > "$PKG/README.txt" <<'README_EOF'
MEDM for Windows x64
====================

Run medm.cmd to start MEDM.  The batch file sets up the bundled GTK4/GLib
runtime paths and then launches medm.exe.  Arguments are passed through:

    medm.cmd -pvBackend pva -x display.adl
    medm.cmd -pvBackend ca  -x display.adl

The default backend is Channel Access; use -pvBackend pva for PV Access (pvxs).
Both CA and PVA/pvxs support are built into this executable.

Requires Windows 10 or later (UCRT runtime).
README_EOF

mkdir -p "$OUT_DIR"
ZIP="$OUT_DIR/medm-windows-x64.zip"
rm -f "$ZIP"
(
    cd "$OUT_DIR"
    zip -r -9 "$ZIP" "$(basename "$PKG")" >/dev/null
)
echo "Created $ZIP ($(stat -c%s "$ZIP" 2>/dev/null || stat -f%z "$ZIP") bytes)"
