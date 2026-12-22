#!/usr/bin/env bash
# Build a portable Linux x86_64 AppImage for MEDM.
set -euo pipefail

BINARY=""
OUT_DIR="dist"
while [ $# -gt 0 ]; do
    case "$1" in
        --binary) BINARY="$2"; shift 2 ;;
        --out-dir) OUT_DIR="$2"; shift 2 ;;
        *) echo "Unknown argument: $1" >&2; exit 1 ;;
    esac
done

if [ -z "$BINARY" ] || [ ! -x "$BINARY" ]; then
    echo "Usage: $0 --binary /path/to/medm [--out-dir dist]" >&2
    exit 1
fi

REPO_ROOT="$(cd "$(dirname "$0")/.." && pwd)"
LINUXDEPLOY="${LINUXDEPLOY:-$REPO_ROOT/ci/tools/linuxdeploy-x86_64.AppImage}"
if [ ! -x "$LINUXDEPLOY" ]; then
    echo "linuxdeploy not found or not executable: $LINUXDEPLOY" >&2
    exit 1
fi
TOOLS_DIR="$(cd "$(dirname "$LINUXDEPLOY")" && pwd)"
if [ ! -x "$TOOLS_DIR/linuxdeploy-plugin-gtk.sh" ]; then
    echo "linuxdeploy-plugin-gtk.sh not found in $TOOLS_DIR" >&2
    exit 1
fi

mkdir -p "$OUT_DIR"
OUT_DIR="$(cd "$OUT_DIR" && pwd)"
APPDIR="$OUT_DIR/medm.AppDir"
BUILD_DIR="$OUT_DIR/appimage-build"
rm -rf "$APPDIR" "$BUILD_DIR"
mkdir -p "$APPDIR/usr/bin" \
         "$APPDIR/usr/share/applications" \
         "$APPDIR/usr/share/icons/hicolor/256x256/apps" \
         "$APPDIR/usr/share/medm" \
         "$APPDIR/apprun-hooks" \
         "$BUILD_DIR"

cp "$BINARY" "$APPDIR/usr/bin/medm"
chmod +x "$APPDIR/usr/bin/medm"

cp "$REPO_ROOT/medm/medm.desktop" "$APPDIR/medm.desktop"
cp "$REPO_ROOT/medm/medm.desktop" "$APPDIR/usr/share/applications/medm.desktop"
if [ -f "$REPO_ROOT/packaging/linux/medm.png" ]; then
    cp "$REPO_ROOT/packaging/linux/medm.png" "$APPDIR/medm.png"
else
    rsvg-convert -w 256 -h 256 "$REPO_ROOT/medm/medm.svg" -o "$APPDIR/medm.png"
fi

cp "$REPO_ROOT/medm/fonts.alias" "$APPDIR/usr/share/medm/fonts.alias"
# The GTK plugin does not bundle icon themes; copy them when available so
# GTK dialogs/pickers have their stock icons on minimal hosts.
for icon_src in /usr/share/icons/Adwaita /usr/share/icons/hicolor; do
    if [ -d "$icon_src" ]; then
        theme_name="$(basename "$icon_src")"
        mkdir -p "$APPDIR/usr/share/icons"
        rm -rf "$APPDIR/usr/share/icons/$theme_name"
        cp -a "$icon_src" "$APPDIR/usr/share/icons/$theme_name"
        echo "Bundled icon theme $theme_name"
    fi
done
# Install the application icon after copying the stock hicolor theme, since
# the copy above replaces that theme directory.
mkdir -p "$APPDIR/usr/share/icons/hicolor/256x256/apps"
cp "$APPDIR/medm.png" "$APPDIR/usr/share/icons/hicolor/256x256/apps/medm.png"
cat > "$APPDIR/apprun-hooks/medm.sh" <<'HOOK_EOF'
if [ -z "${APPDIR:-}" ]; then
    APPDIR="$(dirname "$(realpath "$0")")"
fi
export MEDM_FONT_ALIASES="$APPDIR/usr/share/medm/fonts.alias"
# The cairo renderer avoids requiring host GL/EGL in portable AppImages.
export GSK_RENDERER=cairo
HOOK_EOF

export PATH="$TOOLS_DIR:$PATH"
export LINUXDEPLOY
export DEPLOY_GTK_VERSION=4
export APPIMAGE_EXTRACT_AND_RUN=1
if [ -n "${NO_STRIP:-}" ]; then export NO_STRIP; fi

echo "Bundling with linuxdeploy + GTK4 plugin"
(
    cd "$BUILD_DIR"
    "$LINUXDEPLOY" --appdir "$APPDIR" --plugin gtk \
        --desktop-file "$APPDIR/medm.desktop" \
        --icon-file "$APPDIR/medm.png" \
        --output appimage
)

APPIMAGE="$(find "$BUILD_DIR" -maxdepth 1 -type f -name '*.AppImage' | head -n 1)"
if [ -z "$APPIMAGE" ]; then
    echo "linuxdeploy did not produce an AppImage" >&2
    exit 1
fi
FINAL="$OUT_DIR/medm-linux-x86_64.AppImage"
mv "$APPIMAGE" "$FINAL"
chmod +x "$FINAL"
echo "Created $FINAL ($(stat -c%s "$FINAL" 2>/dev/null || stat -f%z "$FINAL") bytes)"
