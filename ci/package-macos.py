#!/usr/bin/env python3
"""Build a self-contained medm.app bundle for macOS arm64.

Collects all non-system dylibs recursively, copies them to Contents/Frameworks,
rewrites install names/rpaths to @rpath, ad-hoc signs the result and creates
a zip archive suitable for GitHub Releases.
"""
from __future__ import annotations

import argparse
import os
import plistlib
import shutil
import subprocess
import sys
from pathlib import Path


def run(cmd, *, check=True, capture=True):
    try:
        return subprocess.run(
            cmd,
            check=check,
            text=True,
            stdout=subprocess.PIPE if capture else None,
            stderr=subprocess.PIPE if capture else None,
        )
    except subprocess.CalledProcessError as exc:
        if exc.stderr:
            sys.stderr.write(exc.stderr)
        raise


def otool_deps(path: Path) -> list[str]:
    out = run(["otool", "-L", str(path)]).stdout
    deps: list[str] = []
    for line in out.splitlines()[1:]:
        line = line.strip()
        if not line or line.endswith(":"):
            continue
        if " (compatibility version" not in line:
            continue
        dep = line.split(" (", 1)[0]
        if dep not in deps:
            deps.append(dep)
    return deps


def otool_rpaths(path: Path) -> list[str]:
    try:
        out = run(["otool", "-l", str(path)]).stdout
    except subprocess.CalledProcessError:
        return []
    rpaths: list[str] = []
    lines = out.splitlines()
    i = 0
    while i < len(lines):
        if lines[i].strip().startswith("cmd LC_RPATH"):
            j = i + 1
            while j < len(lines) and not lines[j].strip().startswith("path "):
                j += 1
            if j < len(lines):
                rp = lines[j].strip().split(" ", 1)[1].split(" (offset", 1)[0]
                if rp not in rpaths:
                    rpaths.append(rp)
            i = j
        i += 1
    return rpaths


def is_system_dep(dep: str) -> bool:
    return (
        dep.startswith("/usr/lib/")
        or dep.startswith("/System/Library/")
        or dep.startswith("/System/iOSSupport/")
        or dep.startswith("/Library/Apple/")
    )


def dep_dest_name(dep: str) -> str:
    if dep.startswith("@rpath/"):
        return os.path.basename(dep[len("@rpath/"):])
    return os.path.basename(dep)


def lipo_archs(path: Path) -> list[str]:
    try:
        out = run(["lipo", "-archs", str(path)]).stdout.strip()
        return out.split() if out else []
    except subprocess.CalledProcessError:
        return []


def copy_dylib(src: Path, dst: Path) -> None:
    archs = lipo_archs(src)
    if len(archs) > 1 and "arm64" in archs:
        run(["lipo", "-thin", "arm64", "-output", str(dst), str(src)])
        os.chmod(dst, 0o755)
    else:
        shutil.copy2(src, dst, follow_symlinks=True)
        os.chmod(dst, 0o755)


def expand_rpath(rp: str, parent_src: Path) -> str | None:
    if rp.startswith("@loader_path"):
        tail = rp[len("@loader_path"):].lstrip("/")
        return str((parent_src.parent / tail).resolve())
    if rp.startswith("@executable_path"):
        return None
    if rp.startswith("@rpath"):
        return None
    return rp


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--binary", required=True, help="built medm executable")
    ap.add_argument("--out-dir", default="dist", help="artifact output directory")
    ap.add_argument("--gstreamer-prefix",
                    default="/Library/Frameworks/GStreamer.framework/Versions/1.0")
    ap.add_argument("--search-dir", action="append", default=[],
                    help="extra directory used to resolve @rpath dependencies")
    ap.add_argument("--version", default="3.1.22")
    args = ap.parse_args()

    repo = Path(__file__).resolve().parent.parent
    binary = Path(args.binary).resolve()
    out_dir = Path(args.out_dir)
    if not out_dir.is_absolute():
        out_dir = (Path.cwd() / out_dir).resolve()
    out_dir.mkdir(parents=True, exist_ok=True)

    app = out_dir / "medm.app"
    if app.exists():
        shutil.rmtree(app)
    contents = app / "Contents"
    macos_dir = contents / "MacOS"
    frameworks = contents / "Frameworks"
    resources = contents / "Resources"
    for d in (macos_dir, frameworks, resources):
        d.mkdir(parents=True, exist_ok=True)

    gst = Path(args.gstreamer_prefix)
    gst_lib = gst / "lib"
    search_dirs: list[str] = list(args.search_dir)
    for candidate in (str(gst_lib),):
        if candidate not in search_dirs:
            search_dirs.append(candidate)

    exe_dst = macos_dir / "medm-bin"
    shutil.copy2(binary, exe_dst)
    os.chmod(exe_dst, 0o755)

    # Collect the transitive dylib closure from the original executable.
    # Each destination dylib is flat in Contents/Frameworks under the name
    # expected by its @rpath dependency string.
    copied: dict[str, Path] = {}          # dest filename -> original source
    edges: dict[Path, list[tuple[str, str]]] = {}  # source -> [(dep, destname)]
    queue: list[Path] = [binary]
    processed: set[Path] = set()

    while queue:
        src = queue.pop(0)
        if src in processed:
            continue
        processed.add(src)
        src_dir = str(src.parent)
        if src_dir not in search_dirs:
            search_dirs.append(src_dir)
        for rp in otool_rpaths(src):
            expanded = expand_rpath(rp, src)
            if expanded and expanded not in search_dirs:
                search_dirs.append(expanded)

        edge_list: list[tuple[str, str]] = []
        for dep in otool_deps(src):
            if is_system_dep(dep):
                continue
            if dep.startswith("@rpath/"):
                name = dep[len("@rpath/"):]
                candidates = [Path(d) / name for d in search_dirs]
            elif dep.startswith("@loader_path/"):
                candidates = [src.parent / dep[len("@loader_path/"):].lstrip("/")]
            elif dep.startswith("@executable_path/"):
                candidates = [binary.parent / dep[len("@executable_path/"):].lstrip("/")]
            else:
                candidates = [Path(dep)]
            resolved = next((p.resolve() for p in candidates if p.exists()), None)
            if resolved is None:
                raise RuntimeError(f"Unable to resolve dependency {dep!r} of {src}")
            dest_name = dep_dest_name(dep)
            if dest_name in copied:
                if copied[dest_name] != resolved:
                    raise RuntimeError(
                        f"Collision for Frameworks/{dest_name}: "
                        f"{copied[dest_name]} vs {resolved}"
                    )
            else:
                copied[dest_name] = resolved
                copy_dylib(resolved, frameworks / dest_name)
                queue.append(resolved)
            edge_list.append((dep, dest_name))
        edges[src] = edge_list

    # Rewrite the main executable's dependencies and remove build-host rpaths.
    for old_dep, dest_name in edges.get(binary, []):
        new_dep = f"@rpath/{dest_name}"
        if old_dep != new_dep:
            run(["install_name_tool", "-change", old_dep, new_dep, str(exe_dst)])
    for rp in otool_rpaths(exe_dst):
        if rp != "@executable_path/../Frameworks":
            run(["install_name_tool", "-delete_rpath", rp, str(exe_dst)])
    if "@executable_path/../Frameworks" not in otool_rpaths(exe_dst):
        run(["install_name_tool", "-add_rpath",
             "@executable_path/../Frameworks", str(exe_dst)])

    # Rewrite each bundled dylib.
    for dest_name, src in copied.items():
        dst = frameworks / dest_name
        for old_dep, dep_dest in edges.get(src, []):
            new_dep = f"@rpath/{dep_dest}"
            if old_dep != new_dep:
                run(["install_name_tool", "-change", old_dep, new_dep, str(dst)])
        run(["install_name_tool", "-id", f"@rpath/{dest_name}", str(dst)])
        for rp in otool_rpaths(dst):
            if rp != "@loader_path":
                run(["install_name_tool", "-delete_rpath", rp, str(dst)])
        if "@loader_path" not in otool_rpaths(dst):
            run(["install_name_tool", "-add_rpath", "@loader_path", str(dst)])

    # Verify no build-host absolute dependencies remain.
    for path in [exe_dst] + [frameworks / n for n in copied]:
        for dep in otool_deps(path):
            if is_system_dep(dep) or dep.startswith("@rpath/") or dep.startswith("@loader_path/"):
                continue
            raise RuntimeError(f"Unbundled dependency in {path}: {dep}")

    # Resources.
    icon = repo / "packaging" / "macos" / "medm.icns"
    if icon.exists():
        shutil.copy2(icon, resources / "medm.icns")
    font_aliases = repo / "medm" / "fonts.alias"
    if font_aliases.exists():
        shutil.copy2(font_aliases, resources / "fonts.alias")
    license_file = repo / "LICENSE"
    if license_file.exists():
        shutil.copy2(license_file, resources / "LICENSE")

    # GTK/GLib runtime data from the GStreamer framework.
    gst_share = gst / "share"
    if (gst_share / "glib-2.0" / "schemas").is_dir():
        shutil.copytree(gst_share / "glib-2.0" / "schemas",
                        resources / "share" / "glib-2.0" / "schemas",
                        dirs_exist_ok=True)
    for icon_name in ("Adwaita", "hicolor"):
        src_icons = gst_share / "icons" / icon_name
        if src_icons.is_dir():
            shutil.copytree(src_icons,
                            resources / "share" / "icons" / icon_name,
                            dirs_exist_ok=True)
    gst_fonts = gst / "etc" / "fonts"
    if gst_fonts.is_dir():
        shutil.copytree(gst_fonts, resources / "etc" / "fonts",
                        dirs_exist_ok=True)

    launcher = macos_dir / "medm"
    launcher.write_text(
        "#!/bin/sh\n"
        "HERE=\"$(cd \"$(dirname \"$0\")\" && pwd)\"\n"
        "RES=\"$(cd \"$HERE/../Resources\" && pwd)\"\n"
        "export MEDM_FONT_ALIASES=\"$RES/fonts.alias\"\n"
        "export GSETTINGS_SCHEMA_DIR=\"$RES/share/glib-2.0/schemas\"\n"
        "export GTK_DATA_PREFIX=\"$RES\"\n"
        "export XDG_DATA_DIRS=\"$RES/share:/usr/local/share:/usr/share\"\n"
        "if [ -f \"$RES/etc/fonts/fonts.conf\" ]; then\n"
        "    export FONTCONFIG_FILE=\"$RES/etc/fonts/fonts.conf\"\n"
        "fi\n"
        "exec \"$HERE/medm-bin\" \"$@\"\n"
    )
    os.chmod(launcher, 0o755)

    plist = {
        "CFBundleDevelopmentRegion": "en",
        "CFBundleDisplayName": "MEDM",
        "CFBundleExecutable": "medm",
        "CFBundleIconFile": "medm.icns",
        "CFBundleIdentifier": "org.epics.medm",
        "CFBundleInfoDictionaryVersion": "6.0",
        "CFBundleName": "MEDM",
        "CFBundlePackageType": "APPL",
        "CFBundleShortVersionString": args.version,
        "CFBundleVersion": args.version,
        "LSMinimumSystemVersion": "14.0",
        "NSHighResolutionCapable": True,
        "NSPrincipalClass": "NSApplication",
    }
    with open(contents / "Info.plist", "wb") as fp:
        plistlib.dump(plist, fp)

    # Ad-hoc sign nested code and the bundle (required on arm64).
    for dest_name in copied:
        run(["codesign", "--force", "--sign", "-", str(frameworks / dest_name)])
    run(["codesign", "--force", "--sign", "-", str(exe_dst)])
    run(["codesign", "--force", "--deep", "--sign", "-", str(app)])

    zip_path = out_dir / "medm-macos-arm64.zip"
    if zip_path.exists():
        zip_path.unlink()
    run(["ditto", "-c", "-k", "--keepParent", str(app), str(zip_path)])
    print(f"Created {zip_path} ({zip_path.stat().st_size} bytes)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
