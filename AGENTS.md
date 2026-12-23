# Agent Guidelines for MEDM (GTK4 Port)

This repository contains the EPICS MEDM migration from Motif/X11/Xt to
GTK4/Cairo/Pango. The legacy Motif implementation is the specification.

Detailed rationale and examples are in
[`medm/notes/PORTING_GUIDELINES.md`](medm/notes/PORTING_GUIDELINES.md).

## Non-negotiable porting rules

- **Original source is the specification.** Read the legacy MEDM implementation
  first and match behavior, geometry, defaults, event order, dialog layout, and
  edge cases 1:1 wherever possible. Do not reimplement from assumptions.
- **Port incrementally.** Replace one component or widget at a time with
  GTK4/Cairo/Pango equivalents, keep the EPICS extension build working, and
  remove obsolete Motif/X11 code only after the replacement is verified.
- **Preserve external contracts.** Do not change the ADL parser/writer format,
  calculation engine, macro handling, font aliases, PV naming, command-line
  options, environment variables, or saved-file compatibility. MEDM and ADL
  remain the common denominator for other EPICS display managers.
- **Keep the sound original architecture.** Retain the display-list model,
  element structures, dispatch tables, and lifecycle flow; replace the
  Motif/Xt rendering and widget layers underneath them.
- **Match behavior, geometry, and layering.** Port original drawing primitives
  and geometry calculations faithfully, including fonts, colors, line widths,
  clipping, grid, z-order, hidden elements, and edit/execute mode differences.
- **Preserve interaction semantics.** Match original mouse/keyboard behavior,
  selection/rubberband rules, context-menu contents and ordering, mode-switch
  cleanup, CA lifecycle, and unsaved/save prompts.
- **Document unavoidable divergences.** For GTK or platform limitations
  (Wayland window positioning, private colormaps, pointer warping, native
  dialogs/popovers), make the smallest adaptation, stay as close to original
  behavior as possible, and record the reason in the notes.
- **Verify against original MEDM.** Compare old and new behavior with the same
  ADL files, macros, IOCs, and sizes: pixels/screenshots, saved ADL output,
  runtime PV behavior, and edge cases. Reproduce legacy quirks unless a fix is
  explicitly intended and documented.
- **Keep the PV layer backend-neutral.** Preserve CA semantics while supporting
  PVA/pvxs through the shared PV interface; both backends remain linked and
  runtime-selectable without changing display behavior or ADL content.
- **Keep enhancements additive.** Editor UX improvements such as command-based
  undo/redo, alignment guides, resize handles, HUD feedback, and extra
  shortcuts must not change ADL output or execute-mode parity.
- **Maintain the parity record.** Update `medm/notes/TODO.md`,
  `medm/notes/PARITY_AUDIT.md`, and `medm/notes/Z_ORDER_ANALYSIS.md` when
  behavior, remaining gaps, or intentional differences change.

## Working notes

- Do not commit unrelated generated files, local workspace junk, or build
  products.
- When a parity issue is found, reproduce it against the original
  implementation before changing code, then add/record verification.
