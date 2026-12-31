# MEDM GTK4 Behavioral Parity Audit

Read-only comparison of the GTK4 port against original Motif MEDM at git `HEAD`
(plus original Xc widget sources for Meter/Bar/Indicator/Value/etc.).
Layering fixes already completed (TextUpdate/exec z-order, invisible Related
Display static layer, PV Limits sensitivity/precision) are excluded.

Result: roughly **60 distinct confirmed behavioral mismatches** across
controllers, monitors/graphics, and app/edit/dialogs (some audit items overlap).
Intentional/documented deviations (GTK print dialog, GApplication
`-attach`/`-cleanup`, X11-only `-dg`, native GTK popovers, plots not ported) are
listed separately at the end. No code was changed for this audit.

## 1. Controllers and execute interaction

1. **Valuator mouse/keyboard semantics differ**
   - Original: `medmValuator.c` `valuatorValueChanged` maps drag absolute; a
     trough click or key press changes by one `dPrecision` step
     (Ctrl = 10x); `enableUpdates=False` during drag; arrow keys supported.
   - GTK: `valuatorSetFromMouse` maps every press/motion to absolute click
     value; press writes immediately; drag ignores grab offset; modifiers
     ignored; no arrow-key handling (`medmCanvasKeyPressed` only WheelSwitch).
   - Effect: clicking near thumb jumps to absolute value instead of one-step
     increment; Ctrl-click/keyboard do nothing; thumb recenters under cursor.

2. **Valuator Btn3 keyboard-entry/precision dialog missing**
   - Original: `eventHandlers.c` Btn3 on Valuator calls
     `popupValuatorKeyboardEntry` (`medmValuator.c` 1093-1290) with value field
     and `10^N` precision radio buttons; OK sends typed value.
   - GTK: right-click always opens generic canvas menu (`medmGtk.c`
     `medmCanvasRightClick`); no Valuator special case.

3. **Valuator local display/update blocking during drag missing**
   - Original: sends then `valuatorSetValue(value, True)` for immediate local
     display; drag sets `enableUpdates=False` so CA monitor updates don't
     overwrite the forced value until release.
   - GTK: only `medmSendDouble` + redraw; draw uses `record->value`; no
     `enableUpdates` equivalent. Thumb lags/clamps/rolls back mid-drag.

4. **Valuator direction/limit labels wrong**
   - Original: `handleValuatorExpose` swaps endpoint labels for LEFT/DOWN and
     draws endpoint bounds for OUTLINE, LIMITS, and CHANNEL.
   - GTK: draws limits only for LIMITS and always low at left/bottom, high at
     right/top; OUTLINE/CHANNEL lack endpoint bounds.

5. **Algebraic format/display precision for Valuator differs**
   - Original display/min/max use `limits.prec`; `dPrecision` only controls
     interaction increment. GTK `valuatorFormatValue` derives display decimals
     from `dPrecision` (`-log10`).

6. **Valuator alarm color applied too broadly**
   - Original alarm color applies only to current value; min/max labels stay
     `control.clr`. GTK `controllerStateCheck` changes scale/labels/trough too.

7. **Shell Command `&P/&A/&T/&X/?` expansion and prompt dialog missing**
   - Original: `dmExecuteShellCommand` detects `?` and opens a prompt dialog;
     `parseAndExecCommand` expands `&P` (PV names), `&A` (ADL filename),
     `&T` (short title), `&X` (window id), `&?`; args are not macro-substituted.
   - GTK: `shellCommandRunIndex` macro-substitutes args and calls `system()`
     directly; no `&` codes/prompt dialog. Commands execute differently or
     fail with literal `&` shell syntax.

8. **Shell Command icon/label rendering differs**
   - Original: empty label => shell icon only; label starting `-` => text only
     without `-`; otherwise icon + label.
   - GTK: draws only text; no shell icon; does not strip leading `-`; falls
     back to command text when label empty.

9. **Shell Command single-button activation drag-out behavior**
   - Original: Motif pushbutton `XmNactivateCallback` fires only if release is
     inside button; drag-off cancels. GTK `shellCommandRelease` has no bounds
     check and executes regardless of release location.

10. **Shell Command label/command counting mismatch**
    - Original counts/selects entries by non-empty `label`; GTK counts/selects
      by non-empty `command`; entries with command but no label differ.

11. **Text Entry click-away commits instead of discard**
    - Original: first edit disables updates and on focus loss restores display
      from record; only Enter/activate writes.
    - GTK: any canvas press while entry overlay is open calls
      `medmEntryActivateCb` and commits; focus loss on GtkEntry is not wired to
      discard; clicking another MEDM window leaves overlay open.

12. **Text Entry parsing/write types differ**
    - Missing SEXAGESIMAL/HMS/DMS parsing and unit scaling.
    - DBF_ENUM: no OCTAL/HEX numeric fallback, no `0..hopr` bounds check,
      writes via `medmSendDouble` and not state-name/string path.
    - DBF_INT/LONG: GTK sends DBR_DOUBLE via `strtod` and accepts decimals/hex
      where original rejects trailing chars and sends `medmSendLong`.
    - DBF_CHAR STRING: GTK does not force final byte to NUL as original.
    - Invalid values: original pops warning dialog; GTK only logs message.

13. **Related Display menu Ctrl-click Replace lost**
    - Original menu pushbuttons use same callback checking Ctrl mask/Replace;
      GTK `relatedMenuActionActivated` passes `replace=False` always (only
      `policy="replace display"` can replace).

14. **Related Display single-button drag-out still opens**
    - Original Motif pushbutton cancels if release outside; GTK release ignores
      coordinates for single-button branch.

15. **Related Display menu label/filtering differences**
    - Original creates menu items only when `strlen(name) > 1` and uses label
      verbatim; GTK includes any non-empty name and falls back to name when
      label empty. File-open failure: original warning dialog + display-list
      refresh; GTK logs only.

16. **Menu/Choice Button non-ENUM channels accept interaction**
    - Original refuses non-ENUM (and Choice `hopr <= 0`), logs error and leaves
      blank. GTK draws active buttons/menu for any type and writes 0/1 to
      numeric channels. Menu draw also indexes `stateStrings[(int)value]`
      before bounds check (possible OOB) and doesn't cap at 16 like press.

17. **Choice Button ROW_COLUMN geometry/order/write timing**
    - Original `sqrtEntries = max(2, ceil(sqrt(n)))`, cell width/height divided
      by `sqrtEntries`; toggles write on value-changed (release) and change
      pressed visual immediately.
    - GTK uses rows = ceil(n/cols), row-based heights and row-major order; for
      n=2/6 geometry/order differ; writes immediately on press; selected visual
      waits for CA monitor.

18. **Wheel Switch Enter value not clamped in original**
    - Original `xc/WheelSwitch.c` kbd Return sends raw `atof(kbd_value)` without
      min/max clamp. GTK clamps to format min/max before send.

19. **Wheel Switch edit-mode arrow visibility wrong**
    - Original edit path uses value 0.5 with `-DBL_MAX..DBL_MAX` so all digit
      arrows show. GTK builds min/max from default limits 0..1, hiding arrows
      for higher digits in editor.

20. **Wheel Switch CA updates/blink/key-repeat differences**
    - Original blocks incoming currentValue updates during held input and blinks
      typed input (500/200ms), with its own key repeat timer.
    - GTK always updates from record, static input display, relies on OS key
      repeat.

21. **Message Button minor differences**
    - State-name search capped at 16 in GTK vs `hopr+1` in original; invalid
      press/release strings warn in original; disarm/release timing on drag-out
      differs as with other Motif pushbuttons.

22. **Execute context menu differs**
    - Missing original "Main" (raise main window), "Retry Connections" (exists
      in medmCA but unused), and optional `MEDM_EXEC_LIST` Execute submenu.
    - PV Info/PV Limits shown conditionally based on click target vs original
      always present then crosshair pick.
    - Execute-mode press doesn't update `currentDisplayInfo` like original.

## 2. Monitors, graphics, display

23. **Meter min/max labels use uninitialized `lo`/`hi` (UB)**
    - `medmMonitorsGtk.c` `meterDrawElement`: `hi`/`lo` formatted before being
      assigned later for needle. Original Xc Meter draws actual bounds.

24. **Embedded/external colormap overwritten by default**
    - `medmDisplay.c` has `else { displayInfo->dlColormap = createDlColormap(); }`
      when colormap already exists; parsed ADL colormap ignored from first
      render, external cmap lost on refresh/mode switch/property edit; leaks
      old colormap; saving writes default colormap back.

25. **Monitor scale/label/limit/value colors and readout background differ**
    - Original Xc defaults: labels/scale/value text black, value box white;
      only bar/needle/diamond uses `clr`/alarm color. GTK paints scale, limits,
      labels, value text with `clr`/alarm and readout box with `bclr`.

26. **Dynamic composite disconnected/readAccess white/black overlay dead**
    - GTK `compositeDrawElement` has code but canvas layer routines special-case
      composites and recurse only; overlay never drawn.

27. **Bar/Indicator scale + limit label placement/direction**
    - Original places vertical scale/limits left of bar and horizontal scale
      above; GTK places right/below. Original swaps upper/lower strings for
      DOWN/LEFT without mirroring ticks; GTK flips ticks and doesn't swap labels.

28. **Indicator DOWN/LEFT behavior overridden in original**
    - Original maps DOWN->up, LEFT->right and prints "not supported"; GTK honors
      reversed directions. Original segment threshold uses width for vertical
      and height for horizontal (GTK uses opposite); Bar threshold tests full
      object size vs GTK 6px-inset size.

29. **Monitor precision/float conversion differs**
    - Original casts to float, uses `cvtFloatToString`, and Xc Value resets
      decimals outside 0..8 to 2. GTK clamps 0..17 and uses double
      `cvtDoubleToString`.

30. **Bar NO_DECORATIONS still inset/beveled**
    - GTK always insets bar 6px and draws bevel; original decorations=FALSE uses
      full widget, no outer bevel/labels/scale/border.

31. **Monitor text/label/value box geometry differs**
    - Meter bounds labels original sit below arc (max rightmost, min leftmost);
      GTK inside arc with swapped sides. Channel label original centered; GTK
      left aligned. Value box original sized to bounds content and centered;
      GTK full inner width. Font selection uses full object height in original
      vs inset height in GTK.

32. **Monitor edit/static preview value should be clamp(0), not lopr**
    - Original Xc Value defaults 0 clamped into [lopr,hopr]; GTK sets preview
      value to lopr.

33. **Monitor disconnected/readAccess fallback rectangles layer**
    - Original black/white rectangles drawn on updateTask pixmap below all
      widget windows; GTK draws inside widget layer, covering earlier widgets.

34. **Byte direction override is visual-only in GTK**
    - Original mutates UP->DOWN, LEFT->RIGHT and logs warnings; GTK only renders
      equivalently and suppresses warnings; save output differs if saved after
      execute.

35. **Image file lookup rejects relative subdirectory paths**
    - GTK returns failure for any name containing `/` after direct open fails;
      original `isPath` only checks leading `/`, so `subdir/pic.gif` beside ADL
      resolves via ADL dir/EPICS_DISPLAY_PATH.

36. **Image loader accepts non-GIF and truncates duplicate frames**
    - Original rejects files not GIF87a/GIF89a and loads all GIF frames; GTK
      `gdk_pixbuf_animation_new_from_file` accepts any image and stops frame
      collection on first frame identical to frame 0. Also supports `-` stdin
      in original, not GTK.

37. **refreshDisplay re-executes display tree**
    - Original execute refresh unmaps/maps widgets + repaints; edit refresh
      recreates widgets/nonwidgets without re-executing display. GTK calls
      `dmTraverseDisplayList` each time, restarting animations/timers, re-running
      composite/image/calc execution and triggering colormap overwrite.

38. **Dynamic composite static children wrong execute layer**
    - Original dynamic composite draws all children into updatePixmap dynamic
      layer at composite task position; GTK flattens static children into
      static layer below all dynamic graphics.

39. **Composite-file parse corrupts parent version number**
    - `compositeFileParseGtk` saves parent version into `savedVersionNumber`,
      overwrites it with child file version, then restores overwritten value
      into parent. Parent version becomes child version.

40. **Display x/y edits don't move the GTK window**
    - Original Resource Palette display x/y updates shell position; GTK updates
      stored coordinates only (size updates handled, position not).

41. **Composite palette geometry condition diverges from original**
    - Original uses `if(!xOffset || !yOffset)` (simultaneous width+height or
      x+y not applied); GTK uses `if(xOffset || yOffset)` (divergence, likely
      intentional bug fix; decide).

42. **Legacy `"falling line"`/`"rising line"` parser entries missing**
    - Original maps both to `parsePolyline`; GTK parse table omits them, so old
      ADLs lose those objects on parse/save. Strip chart/cartesian plot blocks
      are also silently dropped (plots known unimplemented, but data loss).

43. **Minor shape/text fidelity**
    - Polyline/polygon scale zero guards differ; centered text integer vs
      floating division; TextUpdate dynamic font recomputed every draw vs
      cached (resizing execute changes font in GTK only); TextUpdate DBF_CHAR
      termination fix; GIF animation frame advance on CA updates differs;
      image missing-file still allocates task/overlay in GTK.

## 3. App, editing, Resource Palette, dialogs

44. **Save/Save As loses suffix, backup, overwrite prompt, permissions, format**
    - Original appends `.adl` (except `.template`), backs up existing to
      `<base>_BAK.adl`, preserves mode, prompts overwrite for Save As, offers
      Default/2.1.x format. GTK bare `fopen("w")`, writes exact name, silently
      overwrites, no BK/format/overwrite logic.

45. **New objects no longer inherit last selected/edited attributes**
    - Original selection/property edits populate `globalResourceBundle`
      (geometry, colors, style, channels, formats, limits, rdData/cmdData);
      new elements inherit it. GTK resource palette edits target selected
      element directly; bundle remains stale startup defaults.

46. **Display windows non-resizable; resize scaling missing**
    - Original shell resizable; resizing selected elements in Edit or all
      elements in Execute (Shift aspect). GTK sets `resizable(FALSE)` and has no
      resize handler.

47. **Escape during middle-button move commits instead of cancels**
    - GTK applies move live and saves undo on first step; Escape restores only
      resize/vertex drags, not MEDM_EDIT_MOVE. Original Escape cancels before
      applying move/undo.

48. **Unsaved-edit prompt missing for Display List Close / Related replace**
    - Original `closeDisplay` always prompts Yes/No/Cancel. GTK `closeDisplay`
      has no prompt (only GTK window close flow); Display List close and
      Related Display replace can discard edits silently.

49. **Edit selection behavior differs**
    - Original blank Btn1 click selects DL_Display; empty rubberband keeps
      previous selection; selected Display gets highlight border.
    - GTK excludes Display from hit test, clears selection on miss, clears on
      empty rubberband, and overlay skips Display highlight.

50. **Ctrl-Btn1 overlapping-selection cycling missing**
    - Original Ctrl-Btn1 cycles through stacked objects; GTK ignores Ctrl on
      primary press/release.

51. **Ctrl-Btn1 display/multi-selection behavior also tied to resource palette**
    - Selection-based resource palette update/clear paths differ as above.

52. **Resource Palette commit/validation differs**
    - Original commits text on Enter only; focus loss reverts uncommitted text;
      numeric verifiers enforce ranges (SBIT/EBIT 0-31, grid spacing >=2).
    - GTK commits every keystroke (`propEntryChanged`), focus leave only commits
      Composite File, no revert/validation; invalid/incomplete text stays;
      SBIT/EBIT 0-31 not enforced; grid spacing min 1 vs 2.

53. **Resource Palette property coverage incomplete**
    - Display missing X, Y, cmap, Grid On, Grid Snap; Image missing Image Calc;
      Composite missing Foreground/Background; irrelevant Style/Fill/Width on
      Text and Fill on Polyline exposed.
    - Grid dialogs clamps 1 vs 2 and does not refresh resource palette/global
      bundle; Grid On/Snap toggles likewise skip bundle/palette update.

54. **Related Display Data / Shell Command Data Apply semantics/lifecycle**
    - Original singleton dialogs, Apply updates global bundle and all selected
      matching elements, then pops down. GTK binds one element pointer, mutates
      selected only, creates new modal window per click, leaves Apply open, and
      does not update bundle for inheritance.

55. **PV Info dialog incomplete**
    - Original async `.DESC`, RTYP, FIRST VALUE for arrays, STATES count/state
      lines, STAMP, Help; hides on Edit mode. GTK cached sync data, hard-coded
      DESC unavailable, no RTYP/states/array/Help, extra CONNECTED line; never
      hidden on mode switch; target selection changed from crosshair pick to
      right-clicked element.

56. **PV Limits dialog commit/Help/singleton/multi-selection**
    - Original value fields commit only on Enter; focus loss resets; singleton
      dialog; Help button; Edit mode edits global bundle and applies selected
      elements. GTK focus leave commits; new dialog each open; Close only;
      only bound element updated.

57. **Statistics Window metrics/edit-mode behavior differ**
    - Original fields: Time Interval, CA Channels/Connected/Events, MEDM Objects
      Updating (taskCount), Objects Updated, Update Requests, Discarded, Queued;
      averages accordingly; updates only in Execute, Reset uses
      `updateTaskStatusGetInfo`. GTK reports Displays, Dynamic Objects, Update
      Requests, Screen Draws, Elapsed; omits discarded/queued/updating vs
      updated; timer updates in Edit too.

58. **Message Window controls/print/mail differ**
    - Original has Close, Clear, Main Window, Print, Mail, Help; print selection
      or full log with timestamp header; Mail dialog. GTK only Close/Clear/Print
      + raise checkbox; prints whole buffer, no selection/timestamp header,
      no Main/Mail/Help.

59. **Execute-mode Btn2 drag/drop and PV clipboard export missing**
    - Original StartDrag exposes PV names to CLIPBOARD/PRIMARY and X drag/drop.
      GTK middle button ignored outside Edit; no clipboard/DND export.

60. **Edit align/center/orient bounds exclude Display; Raise/Lower/Group order**
    - Original includes selected Display in min/max bounds (then does not move
      it); GTK excludes Display from bounds/count. Raise/Lower/Group traverse
      display list order in GTK vs selection-list order in original.

61. **Find Outliers missing "List Them" action/message output**
    - Original warning dialog offers OK/List Them, logs outliers and display
      dimensions. GTK simple info dialog only.

62. **Main window accelerators/canvas save shortcut differ**
    - Original Help->Overview Ctrl+H accelerator and menu mnemonics are not
      bound in GTK. File New/Save/Save All/Save As and Edit/Palettes
      sensitivity now match original (File actions are mode-gated even with no
      display open; Edit/Palettes also require a display), but canvas Ctrl+S
      saves the active display directly instead of using the multi-display
      cursor pick used by the File->Save menu action.

63. **Startup options ineffective**
    - `-displayFont` ignored (`medmInit` unreferenced), `-bigMousePointer` and
      `-cmap` parsed but unused.

64. **Resource Palette multi-selection / Color Palette replacement**
    - Original normal Resource Palette also clears for multi-selection, but
      Color Palette applies colors to all selected elements; GTK shows count
      only and Color Palette window is replaced by swatch popover.

## Suspected / lower-confidence / intentional divergences

- Undo model: original single snapshot swap (Undo repeated behaves like redo);
  GTK multi-level undo + redo (likely intentional per TODO/request).
- Edit Btn1 resize handles and live drag/resize/guides/HUD: intentional GTK
  editor enhancements; intercepts edge clicks differently from original.
- Extra shortcuts (Delete/Backspace, Ctrl+Z/Y/C/X/V/A/S) and extra context menu
  actions vs original.
- Object Palette Strip Chart/Cartesian Plot disabled; Color Palette menu shows
  placeholder dialog; separate Color Palette file/close behavior absent.
- Grid-snap creation minimum: original rounds up to grid spacing; GTK clamps
  after snap without grid rounding.
- Polyline/Polygon creation termination uses GTK clickCount timeout vs original
  pointer-grabbing peek loop; Return/Escape/Backspace exit controls added.
- PV Info/PV Limits target pick changed from original crosshair pick to
  right-click target; PV Info availability conditional.
- Intentional/documented deviations excluded from count: GtkPrintOperation
  print dialog/removed lpr workflow, GApplication -attach/-cleanup behavior,
  X11-only -dg positioning, native GTK popovers instead of Motif menus, plots
  not yet ported.
- Potential dynamic composite task ordering, GIF frame advance on CA updates,
  image missing-file overlay tasks need runtime validation.

## Suggested fix priority

1. Crash/UB and data corruption: Meter uninitialized bounds, Menu stateStrings
   OOB, colormap overwrite, composite version bug, Save/Save As backup/overwrite,
   parser loss of falling/rising lines and plots.
2. Core controller semantics: Valuator drag/step/Btn3/keyboard/update blocking,
   Text Entry commit/validation/types, Shell Command substitutions/prompt,
   Menu/Choice non-ENUM handling, Related Display Ctrl-replace/drag cancel.
3. Reference behavior/geometry: monitor Xc layout/colors/precision, image
   path/loader, dynamic composite layers/render guard, display resize/position.
4. App/edit/dialog completeness: resource palette inheritance/commit/coverage,
   selection semantics, execute menu missing actions, PV Info/Limits/Details,
   statistics/message windows, accelerators.

## Status update 2026-12-16

First fix batch implemented; see `notes/TODO.md` "Parity audit fixes batch"
for completed items. Remaining notable mismatches: Display window
resizable/scaling behavior; complete Xc monitor layout geometry (meter bounds
placement below arc, value-box content sizing/centering, label centering);
dynamic composite task ordering/edge cases; Image non-GIF rejection, duplicate
frame truncation, `-` stdin; execute Btn2 drag/drop + PV clipboard; &P
interactive crosshair pick; Resource Palette remaining coverage (composite
colors, multi-selection/Color Palette); PV Info async DESC/RTYP/array STATES
and target pick; PV Limits edit global-bundle multi-selection; Statistics and
Message Window differences; Find Outliers List Them; Raise/Lower/Group
selection-order; Save As format UI; MEDM_EXEC_LIST submenu; startup
-displayFont/-bigMousePointer/-cmap; various minor items above.

Second fix batch (2026-12-16): display-window resize scaling (Edit selected /
Execute all, Shift aspect ratio), non-GIF image rejection, execute Btn2
clipboard PV export, Raise/Lower/Group selection order, Find Outliers List
Them, Message Window Main/Help/selection-print/timestamp header, Statistics
freeze in Edit mode. Remaining notable: exact Xc monitor geometry, image
duplicate-frame/stdin/XDND+PRIMARY, Resource Palette composite colors/multi-
selection, PV Info async DESC/RTYP/array/target pick, PV Limits edit
multi-selection, Statistics metric set, Message Mail, Save As format UI,
MEDM_EXEC_LIST, startup options, minor items.
