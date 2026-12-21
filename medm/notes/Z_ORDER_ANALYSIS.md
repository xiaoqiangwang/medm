# MEDM Z-Order Analysis (Original Motif MEDM vs GTK4 Port)

This note documents how the original Motif MEDM actually orders elements when it
draws a display, why the initial GTK4 implementation was wrong in design mode,
and the rules the GTK4 port must follow.

## Repro case

File:

```
~/tmp/X/X04SA/App/config/medm/X_X04SA_Overview.adl
```

Region: **Mirror 2**, around `x=237..380, y=248..530`.

The green outlined boxes around the Mirror 2 tweak text entries are elements
such as:

```adl
rectangle {
    object {
        x=298
        y=284
        width=77
        height=24
    }
    "basic attribute" {
        clr=60
        width=2
    }
    "dynamic attribute" {
        vis="calc"
        calc="A=0|B=0|C=0"
        chan="X04SA-OP-MI2:TRY1.DMOV"
        chanB="X04SA-OP-MI2:TRY2.DMOV"
        chanC="X04SA-OP-MI2:TRY3.DMOV"
    }
}
```

These rectangles occur **later in the ADL** than the Mirror 2 `text entry`
elements. Consequently, a single flat "creation order" renderer draws the green
rectangle over the text-entry widget, covering it.

Original Motif MEDM shows the green rectangle **below** the text entry: the blue
text-entry box covers the interior of the green rectangle, leaving only the
green border visible around it.

## Original Motif MEDM architecture

Original MEDM does not render everything onto one flat canvas. The drawing area
is an Xt widget with:

- a background `drawingAreaPixmap` (a Pixmap owned by the drawing area), and
- real Xt child widgets stacked above the drawing area's window.

### Design / edit mode

Relevant original code:

- `dmTraverseDisplayList()` in `display.c`
- `dmTraverseNonWidgetsInDisplayList()` in `display.c`
- Element `execute` methods in `medmRectangle.c`, `medmText.c`,
  `medmTextUpdate.c`, `medmImage.c`, `medmBar.c`, etc.
- `executeDlComposite()` / `executeCompositeChildren()` in `medmComposite.c`

Rules found in the original implementation:

1. **Background pixmap layer (non-widget elements)**
   - `dmTraverseNonWidgetsInDisplayList()` fills the background, draws the grid,
     then traverses the display list and calls `execute()` only for elements
     with `pE->widget == 0`.
   - All elements drawn here are ordered in **display-list / creation order**,
     depth-first through composite children.
   - This layer contains:
     - Rectangle, Oval, Arc, Text, Polyline, Polygon, Image
     - **Text Update (`DL_TextUpdate`)**
   - All of these are drawn statically in edit mode. In particular, shapes with
     dynamic attributes only allocate `updateTask` records when
     `displayInfo->traversalMode == DL_EXECUTE`; in edit mode
     `executeDlRectangle` etc. draw the element directly into
     `drawingAreaPixmap`.
   - `executeDlTextUpdate()` in edit mode also draws directly onto the pixmap;
     the original source comments explicitly note that Text Update is
     "drawn on the pixmap, unlike widgets".

2. **Widget layer (Xt child windows)**
   - Controllers and widget-based monitors create real Xt child windows of the
     drawing area in edit mode. Because they are child X windows, they are
     always painted **above** the drawing-area pixmap regardless of where they
     occur in the display list.
   - Widget elements are:
     - Controllers: Choice Button, Menu, Message Button, Related Display,
       Shell Command, Text Entry, Valuator, Wheel Switch
     - Widget monitors: Bar, Byte, Meter, Indicator (and plots when ported)
   - Stacking among the widgets follows their creation order (depth-first
     traversal through composites).
   - Grid dots are painted into the background pixmap, so widgets cover grid
     dots too.

3. **Composites**
   - A composite has no rendering layer of its own.
   - `executeCompositeChildren()` executes the composite children at the
     composite's position in the display list.
   - Each child contributes to either the background-pixmap layer or the widget
     layer according to its own type, in depth-first creation order.

### Execute mode

Relevant original code:

- Element `execute` methods when `traversalMode == DL_EXECUTE`
- `updateTask.c`: `updateTaskRedrawPixmap()`,
  `updateTaskRepaintRegion()`, `updateTaskCompositeRedrawPixmap()`
- Widget creation in `medmBar.c`, `medmByte.c`, `medmMeter.c`,
  `medmIndicator.c`, controllers, etc.

Original execute mode has three effective layers:

1. **Static graphics layer**
   - Static shapes/text/images (no dynamic channel, or single-frame static
     image) are drawn directly into `drawingAreaPixmap` during initial execute.

2. **Dynamic graphics layer**
   - Dynamic elements use `updateTask`:
     - Shapes/text/images with a channel
     - Text Update (`DL_TextUpdate`) — always an `updateTask` in execute mode
     - Animated/dynamic images
   - `updateTask` copies `drawingAreaPixmap` into `updatePixmap`, then executes
     all overlapping update tasks in task-list creation order, then copies
     `updatePixmap` to the drawing-area window.
   - Therefore dynamic graphics are above static graphics and below widgets.

3. **Widget layer**
   - Controllers and widget-based monitors are Xt child windows and remain
     above the drawing-area window, even above dynamic graphics.

## What the GTK4 port was missing

The initial GTK4 implementation rendered every element in one Cairo pass:

```c
/* Old edit mode (wrong) */
medmCanvasDrawList(di, di->dlElementList, cr);
```

That flattened the two original physical layers into a single creation-order
list. In the Mirror 2 example, the later green rectangle was painted over the
earlier text-entry widget.

Additional problems found in the GTK4 rendering logic:

- `medmElementLayer()` classified `DL_TextUpdate` as widget layer 2 in execute
  mode. Original MEDM treats Text Update as dynamic graphics (`updateTask`),
  not an Xt widget.
- Edit mode used the same widget-layer classification for all elements,
  including Text Update, instead of separating background-drawn elements from
  widget elements.
- Grid dots were drawn in the selection overlay after all elements, so they
  could appear over elements instead of being part of the background.
- The earlier statement "design mode is plain creation order" was only true
  **within each physical layer**. It did not account for the background
  pixmap vs. Xt child-window split.

## Fix implemented in the GTK4 port

Files: `medm/medmGtk.c`, `medm/medmEditGtk.c`.

### Edit / design mode

`medmCanvasDraw()` now renders:

1. Background fill.
2. Grid dots (background pass).
3. Background elements in depth-first creation order:
   - Non-widget elements: all shapes, Text, Image, and `DL_TextUpdate`
   - Recursing through `DL_Composite` children in place
4. Widget elements in depth-first creation order:
   - All controllers and widget-based monitors
   - Recursing through `DL_Composite` children in place
5. Edit overlays (selection outline/handles, guides, HUD, rubberband, caret).

Functions:

- `medmEditElementIsWidget()` in `medmGtk.c` returns `True` only for widget
  element types (controllers + widget monitors; **not** Text Update).
- `medmCanvasDrawEditLayer(..., widgetLayer)` draws either the background
  layer or the widget layer, recursing into composites.

### Execute mode

- `medmElementLayer()` returns:
  - `0`: static graphics (shapes/text/image without dynamic channel)
  - `1`: dynamic graphics, including `DL_TextUpdate`
  - `2`: widgets (controllers and widget-based monitors)
- `medmCanvasDraw()` draws layers 0, 1, 2 in order.

### Grid

- Grid drawing moved from `medmEditDrawOverlay()` into the background pass of
  `medmCanvasDraw()` before element rendering.
- This matches original MEDM's `drawingAreaPixmap` order: background -> grid ->
  background graphics -> widgets.

## Verification

Both binaries were run under Xvfb against
`X_X04SA_Overview.adl` in design mode:

- Original `/usr/local/bin/medm`: green rectangle is under the Mirror 2 text
  entry, visible only as a border around the blue text-entry widget.
- GTK4 MEDM after the fix: identical layering; the green rectangle no longer
  covers the text-entry field.

## Rule for future object ports

When adding a new element type to the GTK4 renderer, classify it explicitly:

- **Background pixmap layer** (drawn in creation order in edit mode, static
  layer in execute mode):
  - Shapes, Text, Image
  - Text Update (`DL_TextUpdate`)
- **Widget layer** (above background in all modes, creation order among
  widgets):
  - Controllers
  - Bar, Byte, Meter, Indicator, plots and any object that creates an Xt
    widget in original MEDM
- **Dynamic execute layer**:
  - Any non-widget element that uses an original `updateTask` in execute mode
    (dynamic shapes/text/images and Text Update)
- Hidden elements are skipped in both modes.
- Composites are flattened into the relevant layer in depth-first creation
  order.

If an element's original `execute` method creates a widget in `DL_EDIT` mode,
it belongs to the widget layer in design mode. If it draws to
`drawingAreaPixmap` in `DL_EDIT` mode, it belongs to the background layer.
