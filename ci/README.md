# CI/CD build and packaging notes

`.github/workflows/ci.yml` builds MEDM in an EPICS extensions layout:

```
extensions/
  configure/          # from epics-extensions/extensions
  src/medm/           # this repository (Makefile + medm/ sources)
base-7.0.11/          # EPICS base + pvxs module
```

`ci/build-epics-base.sh` follows the EPICS base build recipe (base R7.0.11,
pvxs 1.5.4, bundled libevent, `COMMANDLINE_LIBRARY=EPICS`,
`LINKER_USE_RPATH=NO`). The built libevent is installed under
`base-7.0.11/bundle/usr/<arch>/{lib,bin}`.

## Platform outputs

- **macOS arm64** — `medm.app`, zipped as `medm-macos-arm64.zip`.
  Uses the native GStreamer framework's GTK4 (installed from the official
  universal runtime + devel `.pkg` downloads; pinned to 1.28.9). Bundles all
  non-system dylibs (including EPICS CA/pvxs/libevent and GTK/GLib), rewrites
  install names/rpaths, thins universal dylibs to arm64 where possible, and
  ad-hoc signs the bundle. `Contents/MacOS/medm` is a launcher that sets
  resource paths and execs `medm-bin`.
- **Linux x86_64** — `medm-linux-x86_64.AppImage`.
  Built inside an AlmaLinux 9 container so the executable and bundled
  libraries link against glibc 2.34, matching RHEL 9 (building directly on
  Ubuntu 22.04/24.04 links against a newer glibc and fails to start on
  RHEL 9). AlmaLinux 9 ships GTK 4.12.3, which satisfies the GTK 4.10+
  requirement for `GtkFileDialog`. Bundled with `linuxdeploy` +
  `linuxdeploy-plugin-gtk` in GTK4 mode. The plugin copies GLib schemas,
  typelibs, GTK4 modules and gdk-pixbuf loaders; the packaging script
  additionally copies Adwaita/hicolor icon themes and `fonts.alias`. AppRun
  sets `GSK_RENDERER=cairo` and the GTK plugin sets `GDK_BACKEND=x11` (use
  XWayland on Wayland desktops). AppImage needs FUSE2 on the host unless run
  with `--appimage-extract-and-run`. After downloading a release asset, run
  `chmod +x medm-linux-x86_64.AppImage` once.
- **Windows x64** — `medm-windows-x64.zip`.
  Built natively with MSYS2 UCRT64 (`EPICS_HOST_ARCH=windows-x64-mingw`), using
  UCRT64 GTK4 (currently 4.24). All non-system DLLs, gdk-pixbuf loaders (copied
  flat next to `medm.exe` with a basename-only `loaders.cache`), GLib schemas,
  icon themes, fontconfig data, and font aliases are bundled. Run `medm.cmd`
  (not `medm.exe` directly) so the bundled runtime environment is set. UCRT is
  available on Windows 10/11 (and Server 2016+); older pre-UCRT Windows is not
  targeted.

## Caveats handled by the build

- EPICS base + pvxs builds are cached per OS/architecture, keyed by the hash
  of `ci/build-epics-base.sh`. Update the script to invalidate the cache.
- On Darwin, EPICS' `CONFIG_SITE.darwinCommon.darwinCommon` resets
  `COMMANDLINE_LIBRARY` to `READLINE` after `configure/CONFIG_SITE.local`;
  the script writes the site override in that file too, preventing a
  Homebrew/MacPorts readline dependency in the portable binary.
- pvxs' bundled libevent Makefile selects the MinGW Makefiles CMake
  generator on `win%` hosts. That generator expects a native Windows shell;
  in MSYS2 UCRT64 the script switches it to the MSYS Makefiles generator.
- The pvxs module's automatic `-L/opt/local/lib` libevent injection is
  suppressed in `medm/Makefile`, preventing `-lgtk-4` from resolving to an
  unrelated MacPorts GTK.
- Linux AppImage targets glibc 2.34+ (RHEL 9, Debian 12, Ubuntu 22.04 and
  newer). The workflow verifies every ELF in the AppDir against a glibc
  2.34 symbol ceiling. RHEL 8 / Ubuntu 20.04 (glibc 2.28/2.31) are not
  supported by this build; they would need a separate older runtime or
  Flatpak.
- AlmaLinux 9's gdk-pixbuf loader query tool is named
  `gdk-pixbuf-query-loaders-64`; `linuxdeploy-plugin-gtk` finds it through
  its `-64` suffix fallback.
- Windows code restores the original `convertDirDelimiterToWIN32()` helper,
  uses MinGW-compatible Makefile flags, portable GLib timers (`g_get_real_time`),
  `g_rename()` for backup files, and avoids the legacy Motif/X11 Win32 header
  path. `medm.rc` resolves the icon relative to the architecture build dir.
- The bundled macOS app is ad-hoc signed, not Developer ID signed/notarized;
  Gatekeeper confirmation may be required.
- Linux and Windows packaging scripts are exercised by the GitHub Actions
  jobs; the macOS bundle/package path was validated locally on arm64.

## Release artifacts

Pushing a tag matching `v*` runs all three jobs and publishes their artifacts
to a GitHub Release via `softprops/action-gh-release`:

- `medm-macos-arm64.zip` (contains `medm.app`)
- `medm-linux-x86_64.AppImage`
- `medm-windows-x64.zip` (contains `medm-windows-x64/medm.cmd`)
