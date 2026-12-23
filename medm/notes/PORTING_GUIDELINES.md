# MEDM Motif → GTK4 Porting Guidelines

These are the engineering guidelines followed while migrating MEDM from
Motif/X11/Xt to GTK4/Cairo/Pango. The goal is not a similar-looking
application, but a faithful port of the legacy implementation.

## 1. Treat the original Motif source as the specification

Read the legacy implementation before changing anything. Match behavior,
geometry, defaults, event order, dialog layout, validation, and edge cases 1:1
wherever possible. Do not invent behavior from memory or general UI
expectations.

## 2. Port incrementally and keep the build working

Replace one component or widget at a time. Keep the EPICS extensions build
system and Makefile structure intact while introducing GTK4/Cairo/Pango
equivalents. Remove obsolete Motif/X11 source, headers, and stubs only after
their replacements have been verified.

## 3. Preserve external contracts

Do not change:

- the ADL parser/writer and saved-file format;
- the calculation expression engine;
- macro handling and PV-name conventions;
- MEDM font aliases and font sizing rules;
- command-line options, environment variables, and defaults;
- runtime display semantics.

MEDM and its ADL format are the common denominator across EPICS display
managers, so changes that break interoperability are not acceptable.

## 4. Keep the original architecture where it is sound

Retain the display-list model (`DlElement`, `DlDisplay`, composites, limits,
monitors, controllers), element structures, dispatch tables, and lifecycle
flow. Replace the Motif/Xt rendering and widget layers underneath the existing
architecture rather than rewriting application logic without need.

## 5. Separate model and runtime from the toolkit

Keep data structures, parsing, update computation, and PV handling independent
of the UI toolkit. Newer production code uses a backend-neutral PV interface
so Channel Access and PVA/pvxs remain selectable at runtime without changing
display behavior or ADL content.

## 6. Match behavior first, then pixel-level appearance

Preserve the legacy event and state-machine behavior before tuning visuals.
Port the original drawing operations and geometry calculations directly to
Cairo/Pango: fonts, colors, line widths, alignment, clipping, grid, layering,
and sizing. Compare rendered output against original MEDM where practical.

## 7. Respect layering and edit/execute semantics

Match the original distinction between static graphics, dynamic graphics, and
widget layers. In edit mode, preserve creation/display-list order unless the
original explicitly changes it. In execute mode, follow the documented
originally-observed z-order rules in `Z_ORDER_ANALYSIS.md`. Preserve
edit/execute mode switching, palette behavior, selection rules, rubberband
hit-testing, mouse buttons, keyboard navigation, context menus, and CA context
cleanup.

## 8. Make platform and toolkit divergences explicit

Some Motif/X11 behavior cannot be reproduced exactly with GTK4 or on every
platform. Examples include Wayland window positioning, private colormaps
(`-cmap`), pointer warping for paste, and native GTK dialogs/popovers. In those
cases:

1. choose the smallest adaptation that preserves user-visible intent;
2. keep the original behavior as close as possible;
3. document the difference and its reason in the notes.

Do not silently replace behavior with a newer design.

## 9. Verify side-by-side against original MEDM

Use the same ADL files, macros, IOCs, window sizes, and inputs with legacy and
GTK4 MEDM. Check:

- visual output and geometry;
- saved ADL output and file formatting;
- runtime PV reads, writes, alarms, limits, and mode switches;
- dialog interaction, validation, and focus;
- edge cases and legacy quirks.

Reproduce legacy bugs/quirks unless fixing one is explicitly requested and
documented.

## 10. Keep improvements additive

User-requested editor improvements—command-based unlimited undo/redo, clean
state tracking, alignment guides, left-button dragging and resize handles,
position/size HUD, extra shortcuts, and pick targets—are deliberate additions.
They must remain additive and must not alter ADL output or execute-mode parity.
Do not add unrequested behavior changes under the label of porting.

## 11. Separate parity work from optional redesigns

First make the port faithful. Then, if a UX improvement is requested, implement
it in a way that can be explained as an enhancement beyond legacy MEDM rather
than silently changing parity. Record it in the TODO/parity notes.

## 12. Maintain a written parity record

Keep `TODO.md`, `PARITY_AUDIT.md`, and `Z_ORDER_ANALYSIS.md` up to date. When a
parity issue is found, record it; when fixed, record the verification and any
remaining limitations. This keeps the 100% fidelity goal auditable.

## Verification checklist

- [ ] Compared against the legacy implementation and/or original behavior.
- [ ] ADL output remains compatible and unchanged unless intended.
- [ ] Edit/execute mode semantics and CA lifecycle preserved.
- [ ] Geometry, fonts, colors, and layering checked.
- [ ] Unavoidable divergences documented.
- [ ] Parity notes/TODO updated.
