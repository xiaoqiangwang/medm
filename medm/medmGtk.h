/*************************************************************************\
* Copyright (c) 2002 The University of Chicago, as Operator of Argonne
* National Laboratory.
* Copyright (c) 2002 The Regents of the University of California, as
* Operator of Los Alamos National Laboratory.
* This file is distributed subject to a Software License Agreement found
* in the file LICENSE that is included with this distribution.
\*************************************************************************/
/*
 * GTK4/Cairo runtime and source-compatibility layer for MEDM.
 *
 * The original MEDM UI is built on Motif/Xt/Xlib.  This header replaces the
 * toolkit parts with GTK4 and Cairo while keeping the legacy MEDM type names
 * (Widget, Pixel, Boolean, ...) so that the ADL model and parser code can be
 * reused with minimal changes.
 */

#ifndef __MEDMGTK_H__
#define __MEDMGTK_H__

#include <stdint.h>
#include <stddef.h>
#include <stdarg.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

#include <gtk/gtk.h>
#include <cairo.h>
#include <pango/pangocairo.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ------------------------------------------------------------------ */
/* Legacy basic types                                                 */
/* ------------------------------------------------------------------ */
typedef gboolean Boolean;
#ifndef True
#  define True 1
#endif
#ifndef False
#  define False 0
#endif

typedef int          Position;
typedef unsigned int Dimension;
typedef guint32      Pixel;       /* 0x00RRGGBB */
typedef char        *String;
typedef unsigned int Cardinal;
typedef int          Bool;
typedef void        *XtPointer;
typedef guint        XtIntervalId;
typedef guint        XtWorkProcId;
typedef guint        XtInputId;
typedef gpointer     XtAppContext;
typedef gpointer     WidgetClass;
typedef GtkWidget   *Widget;
typedef Widget      *WidgetList;
typedef unsigned long Atom;
typedef unsigned long Window;
typedef unsigned long Drawable;
typedef unsigned long Pixmap;
typedef unsigned long Colormap;
typedef unsigned long Cursor;
typedef unsigned long Font;
typedef unsigned long XID;
typedef void         *GC;
typedef void         *Region;

typedef union v_t {
    long lval;
    float fval;
} XcVType;

typedef struct { short x, y; } XPoint;
typedef struct {
    short x, y;
    unsigned short width, height;
} XRectangle;

/* Legacy X/Motif ids only needed by prototypes of not-yet-ported code */
typedef struct _MedmDummyDisplay Display;
typedef struct _MedmDummyVisual  Visual;
typedef struct _MedmDummyXImage {
    int width, height;
    int xoffset;
    int format;
    char *data;
    int byte_order;
    int bitmap_unit;
    int bitmap_bit_order;
    int bitmap_pad;
    int depth;
    int bytes_per_line;
    int bits_per_pixel;
    unsigned long red_mask, green_mask, blue_mask;
    void *obdata;
} XImage;
typedef struct _MedmDummyXEvent  XEvent;
typedef struct _MedmDummyXErrorEvent XErrorEvent;
typedef struct _MedmDummyXWindowAttributes XWindowAttributes;
typedef struct _MedmDummyXGCValues XGCValues;
typedef struct _MedmDummyXButtonEvent XButtonEvent;
typedef struct _MedmDummyXKeyEvent XKeyEvent;
typedef struct { unsigned short red, green, blue; unsigned long pixel; } XColor;

typedef char *XmString;
typedef char **XmStringTable;
typedef int   XmButtonType;
typedef gpointer XmFontList;
typedef struct { int reason; } XmPushButtonCallbackStruct;
typedef struct { int reason; } XmToggleButtonCallbackStruct;
typedef void (*XtCallbackProc)(Widget, XtPointer, XtPointer);
typedef void (*XtActionProc)(void);
typedef gpointer XtErrorHandler;
typedef struct { char *name; XtActionProc proc; } XtActionsRec;
typedef gpointer XtTranslations;

/* ------------------------------------------------------------------ */
/* Font representation (replaces XFontStruct)                         */
/* ------------------------------------------------------------------ */
typedef struct _MedmFont {
    PangoFontDescription *desc;
    int ascent;      /* pixels */
    int descent;     /* pixels */
    int pixelSize;   /* em size in pixels */
    int charWidth;   /* width of 'M' in pixels */
    Boolean mono;    /* fixed-width X core font */
    struct { int width; } max_bounds;
    int fid;         /* unused, kept for legacy code */
} MedmFont;
typedef MedmFont XFontStruct;

/* ------------------------------------------------------------------ */
/* Colors and drawing helpers                                         */
/* ------------------------------------------------------------------ */
#define MEDM_RGB(r,g,b) \
    ((Pixel)((((Pixel)(r) & 0xff) << 16) | (((Pixel)(g) & 0xff) << 8) | ((Pixel)(b) & 0xff)))

Pixel medmRgbPixel(int r, int g, int b);
void  medmSetSourcePixel(cairo_t *cr, Pixel pixel);
void  medmSetSourceAlarm(cairo_t *cr, int severity);

/* Fonts */
int  medmInitFonts(void);
void medmGtkSetDisplayFont(const char *displayFont);
void medmGtkSetCursor(GtkWidget *widget, const char *name);
int  medmFontAscent(int fontIndex);
int  medmFontDescent(int fontIndex);
int  medmFontHeight(int fontIndex);
int  medmTextWidth(int fontIndex, const char *text);
int  medmFontTextWidth(MedmFont *font, const char *text);
int  medmBestFont(int h, int w, const char *text,
                  int *usedH, int *usedW, Boolean textWidthFlag);
void medmDrawText(cairo_t *cr, int fontIndex, double x, double yBaseline,
                  const char *text, Pixel color);
void medmDrawTextClipped(cairo_t *cr, int fontIndex, double x, double yBaseline,
                         const char *text, Pixel color,
                         double clipX, double clipY, double clipW, double clipH);

/* GTK compatibility helpers */
void medmCssProviderLoadFromString(GtkCssProvider *provider, const char *css);
GdkTexture *medmTextureNewForPixbuf(GdkPixbuf *pixbuf);

/* ------------------------------------------------------------------ */
/* Display/window/redraw support                                      */
/* ------------------------------------------------------------------ */
struct _DisplayInfo;
struct _DlElement;
void medmRequestRedraw(struct _DisplayInfo *displayInfo);
void medmRequestRedrawWidget(GtkWidget *widget);
void medmAppQuit(void);
gboolean medmAppIsRunning(void);

/* GLib source helpers replacing XtAppAddTimeOut / XtRemoveTimeOut */
guint medmAddTimeout(guint intervalMs, GSourceFunc func, gpointer data);
void  medmRemoveSource(guint sourceId);

/* Message/log helpers (implemented in medmGtk.c) */
void medmGtkLog(int priority, const char *prefix, const char *format, va_list ap);

/* Colormap helpers used by the Cairo renderer */
void medmSetSourceDisplayColor(cairo_t *cr, struct _DisplayInfo *di, int index);

/* Shared MEDM color palette popover (65 colors, same layout/CSS as the
 * Resource Palette foreground/background selector). */
typedef void (*MedmColorSelectedFunc)(int colorIndex, void *userData);
GtkWidget *medmGtkCreateColorPalettePopover(struct _DisplayInfo *di,
                                            MedmColorSelectedFunc cb,
                                            void *userData);

/* Shared widget drawing helpers */
Pixel medmBlendPixel(Pixel a, Pixel b, double t);
void  medmMotifShades(Pixel face, Pixel *shade1, Pixel *shade2);
Pixel medmMotifSelect(Pixel face);
void  medmDrawBevel(cairo_t *cr, double x, double y, double w, double h,
                    Boolean raised, Pixel face);
void  medmDrawBoxText(cairo_t *cr, double x, double y, double w, double h,
                      const char *text, int fontIdx, Pixel fg,
                      Boolean centered);

/* Application lifecycle (called from medm.c main) */
void medmGtkSetApplicationMode(Boolean unique, Boolean replace,
                               Boolean executeMode);
void medmGtkInit(int argc, char **argv);
void medmGtkRun(void);
void medmGtkQuit(void);
Boolean medmSendRemoteRequests(GApplication *app);
void medmOpenRemoteDisplay(const char *path, const char *macroString,
                           const char *geometry);

/* Display windows (implemented in medmGtk.c) */
Widget medmGtkCreateDisplayWindow(struct _DisplayInfo *di, const char *title,
                                  int width, int height);
/* Render display content (background, grid in edit mode, elements) to cr. */
void   medmGtkDrawDisplayContent(struct _DisplayInfo *di, cairo_t *cr);
void   medmGtkPresentWindow(struct _DisplayInfo *di);
int    medmGtkRepositionWindow(struct _DisplayInfo *di);
Boolean medmGtkGetWindowPosition(struct _DisplayInfo *di, int *x, int *y);
Boolean medmGtkSyncDisplayPosition(struct _DisplayInfo *di);
unsigned long medmGtkGetWindowXid(struct _DisplayInfo *di);
void   medmGtkDestroyDisplayWindow(struct _DisplayInfo *di);
GtkWidget *medmGtkGetDisplayOverlay(struct _DisplayInfo *di);
void   medmGtkSetWindowSize(struct _DisplayInfo *di, int width, int height);
void   medmGtkCreateCanvas(struct _DisplayInfo *di, int width, int height);
void   medmGtkDestroyCanvas(struct _DisplayInfo *di);
void   medmGtkDestroyCanvasWidget(struct _DisplayInfo *di, GtkWidget *area);
void   medmGtkCloseDisplayWindow(struct _DisplayInfo *di);
void   medmGtkSetTraversalMode(int mode);
void   medmGtkRegisterTransientPopover(GtkWidget *popover);
void   medmShowValuatorKeyboardDialog(struct _DisplayInfo *di,
                                      struct _DlElement *el);
Boolean medmValuatorKeyPress(struct _DisplayInfo *di,
                             struct _DlElement *el,
                             guint keyval, GdkModifierType modifiers);
void   medmShowGridSpacing(void);
void   medmOpenDisplayPath(const char *path, const char *macroString,
                           const char *geometry);
void   medmPaletteHideWindow(void);
void   medmResourcePaletteHideWindow(void);

/* Main window (implemented in medmMainWindowGtk.c) */
Widget medmMainWindowCreateGtk(void);
void   medmMainWindowPresent(void);
void   medmMainWindowSyncMode(void);

/* Implemented in medm.c, called once when the GTK main loop starts */
void medmStartup(void);

/* Controller interaction callbacks (implemented in medmControllersGtk.c) */
Boolean medmControllerCanInteract(struct _DlElement *el);
Boolean medmControllerCanWrite(struct _DlElement *el);
Boolean medmWheelSwitchCanInteract(struct _DlElement *el);
Boolean medmWheelSwitchCanWrite(struct _DlElement *el);
void medmControllerButtonPress(struct _DisplayInfo *di, struct _DlElement *el,
                              double x, double y, int button,
                              GdkModifierType state);
void medmControllerMotion(struct _DisplayInfo *di, struct _DlElement *el,
                          double x, double y, GdkModifierType state);
void medmControllerButtonRelease(struct _DisplayInfo *di, struct _DlElement *el,
                                 double x, double y, int button,
                                 GdkModifierType state);
void medmTextEntryGetText(struct _DlElement *el, char *buf, int size);
void medmTextEntryCommit(struct _DlElement *el, const char *text);
Boolean medmCompositeIsVisible(struct _DisplayInfo *di,
                               struct _DlElement *el);
int     medmCompositeRenderState(struct _DisplayInfo *di,
                                 struct _DlElement *el);
void medmWheelSwitchButtonPress(struct _DisplayInfo *di,
                                struct _DlElement *el, double x, double y);
void medmWheelSwitchMotion(struct _DisplayInfo *di,
                           struct _DlElement *el, double x, double y);
void medmWheelSwitchButtonRelease(struct _DisplayInfo *di,
                                   struct _DlElement *el);
Boolean medmWheelSwitchKeyPress(struct _DisplayInfo *di,
                                struct _DlElement *el, guint keyval);
void medmWheelSwitchSetFocus(struct _DisplayInfo *di,
                             struct _DlElement *el, Boolean focused);

/* Related display / shell command helpers (implemented in medm.c) */
void medmOpenRelatedDisplay(struct _DisplayInfo *parent,
                            const char *name, const char *args,
                            const char *geometry, Boolean replace);

/* Edit-mode canvas interaction (implemented in medmEditGtk.c) */
typedef enum {
    MEDM_EDIT_NONE = 0,
    MEDM_EDIT_RUBBERBAND,
    MEDM_EDIT_MOVE,
    MEDM_EDIT_RESIZE,
    MEDM_EDIT_CREATE,
    MEDM_EDIT_CREATE_POLY,
    MEDM_EDIT_CREATE_TEXT,
    MEDM_EDIT_PASTE,
    MEDM_EDIT_VERTEX
} MedmEditAction;

typedef struct _MedmEditState {
    MedmEditAction action;
    double pressX, pressY;
    double curX, curY;
    struct _DlElement *target;
    struct _DlElement *moveCandidate; /* left-drag candidate in RUBBERBAND */
    GPtrArray *selection;
    int resizeFlags;
    double origX, origY, origW, origH;
    double groupMinX, groupMinY, groupMaxX, groupMaxY;
    double appliedDX, appliedDY;
    GdkModifierType pressMods;
    Boolean resizeGroup;
    Boolean undoCaptured;
    const char *cursorName;
    int createType;
    XPoint *draftPoints;
    int draftCount;
    int draftCapacity;
    Boolean draftSimpleLine;
    Boolean draftPolygon;
    char textCreateBuf[512];
    void *resizeGeom;
    void *kbdResizeGeom;
    int kbdResizeDX;
    int kbdResizeDY;
    void *kbdUndoCommand;
    /* Display-window resize baseline: scaling is always computed from the
       geometry captured at the start of the resize sequence, avoiding
       cumulative per-event rounding drift. */
    void *displayResizeBase;
    int displayResizeBaseW;
    int displayResizeBaseH;
    int displayResizeLastW;
    int displayResizeLastH;
    void *displayResizeCmd;
    /* Drag-to-position paste state (MEDM_EDIT_PASTE) */
    int pasteX, pasteY;       /* pointer position (canvas coords) */
    int pasteDX, pasteDY;     /* clipboard bounding-box center */
    int pasteX0, pasteY0, pasteX1, pasteY1; /* clipboard bounds */
    /* Polyline/Polygon vertex drag state (MEDM_EDIT_VERTEX) */
    int vertexIndex;
    int vertexPairIndex;
    XPoint vertexOrigPoint;
    XPoint vertexOrigPair;
    XPoint vertexPrevOrig;
} MedmEditState;

void medmEditStateInit(MedmEditState *es);
void medmEditStateFree(MedmEditState *es);
void medmEditButtonPress(struct _DisplayInfo *di, MedmEditState *es,
                         double x, double y, int button, int clickCount,
                         GdkModifierType mods, int canvasW, int canvasH);
void medmEditButtonMotion(struct _DisplayInfo *di, MedmEditState *es,
                          double x, double y, GdkModifierType mods,
                          int canvasW, int canvasH);
void medmEditButtonRelease(struct _DisplayInfo *di, MedmEditState *es,
                           double x, double y, int button,
                           GdkModifierType mods, int canvasW, int canvasH);
void medmEditDrawOverlay(struct _DisplayInfo *di, MedmEditState *es,
                         cairo_t *cr);
Boolean medmEditKeyPress(struct _DisplayInfo *di, MedmEditState *es,
                         guint keyval, GdkModifierType mods);
void medmEditUpdateCursor(struct _DisplayInfo *di, MedmEditState *es,
                          GtkWidget *widget, double x, double y);
void medmEditCancelAction(struct _DisplayInfo *di, MedmEditState *es);
void medmEditClearSelection(struct _DisplayInfo *di, MedmEditState *es);
void medmEditSelectAll(struct _DisplayInfo *di, MedmEditState *es);
void medmEditUndo(struct _DisplayInfo *di, MedmEditState *es);
void medmEditRedo(struct _DisplayInfo *di, MedmEditState *es);
void medmEditCut(struct _DisplayInfo *di, MedmEditState *es);
void medmEditCopy(struct _DisplayInfo *di, MedmEditState *es);
void medmEditPaste(struct _DisplayInfo *di, MedmEditState *es);
void medmEditRaise(struct _DisplayInfo *di, MedmEditState *es);
void medmEditLower(struct _DisplayInfo *di, MedmEditState *es);
void medmEditSaveAs(struct _DisplayInfo *di);
void medmEditAlign(struct _DisplayInfo *di, MedmEditState *es,
                   int alignment);
void medmEditAlignToGrid(struct _DisplayInfo *di, MedmEditState *es,
                         Boolean edges);
void medmEditSpace(struct _DisplayInfo *di, MedmEditState *es, int plane);
void medmEditSpace2D(struct _DisplayInfo *di, MedmEditState *es);
void medmEditFindOutliers(struct _DisplayInfo *di, MedmEditState *es);
void medmEditSummary(struct _DisplayInfo *di);
void medmEditSelectDisplay(struct _DisplayInfo *di, MedmEditState *es);
void medmEditCenter(struct _DisplayInfo *di, MedmEditState *es, int mode);
void medmEditOrient(struct _DisplayInfo *di, MedmEditState *es, int type);
void medmEditEqualSize(struct _DisplayInfo *di, MedmEditState *es);
void medmEditSizeText(struct _DisplayInfo *di, MedmEditState *es);
void medmEditGroup(struct _DisplayInfo *di, MedmEditState *es);
void medmEditUngroup(struct _DisplayInfo *di, MedmEditState *es);
Boolean medmCompositeReloadFile(struct _DisplayInfo *di,
                                struct _DlElement *el);
MedmEditState *medmGtkGetEditState(struct _DisplayInfo *di);
void medmEditDiscardKeyboardResize(MedmEditState *es);
void *medmEditBeginDisplayResize(struct _DisplayInfo *di,
                                 int oldW, int oldH);
void medmEditScaleDisplayResize(struct _DisplayInfo *di,
                                int newW, int newH);
void medmEditCommitDisplayResize(struct _DisplayInfo *di, void *token,
                                 int oldW, int oldH, int newW, int newH);
void *medmDisplayResizeCapture(struct _DisplayInfo *di);
Boolean medmDisplayResizeBaseValid(struct _DisplayInfo *di, void *base);
void medmDisplayResizeApplyScale(struct _DisplayInfo *di, void *base,
                                 int baseW, int baseH,
                                 int newW, int newH);
void medmDisplayResizeFree(void *base);
void medmDisplayResizeInvalidate(struct _DisplayInfo *di);
Boolean medmEditStartVertexDrag(struct _DlElement *el, int pointIndex,
                                int x0, int y0);
void medmEditResetKeyboardResize(struct _DisplayInfo *di);
struct _DlElement *medmGtkGetSelectedElement(struct _DisplayInfo *di);
struct _DlElement *medmGtkGetSelectionElement(struct _DisplayInfo *di,
                                              guint index);
int medmGtkGetSelectionCount(struct _DisplayInfo *di);
typedef void (*MedmPvPickCallback)(struct _DisplayInfo *di,
                                   struct _DlElement *el,
                                   const char *pvNames, void *user);
void medmGtkStartPvPick(struct _DisplayInfo *di, MedmPvPickCallback cb,
                        void *user);
Boolean medmGtkStartPvPickEx(struct _DisplayInfo *di, MedmPvPickCallback cb,
                             void *user);

/* Object palette and mode switching (medmPaletteGtk.c / medmGtk.c) */
void medmGtkSetEditMode(int elementType, Boolean selectMode);
void medmPaletteCreateWindow(void);
void medmPaletteSync(void);
void medmResourcePaletteCreateWindow(void);
void medmResourcePaletteStartPoll(void);
void medmResourcePaletteRefresh(void);
void medmShowRelatedDisplayDataDialog(struct _DisplayInfo *di,
                                      struct _DlElement *el);
void medmShowShellCommandDataDialog(struct _DisplayInfo *di,
                                    struct _DlElement *el);
void medmShowMessageDialog(struct _DisplayInfo *di, const char *title,
                           const char *text);
int  medmGtkQuestionDialog(struct _DisplayInfo *di, const char *message,
                           const char *okBtn, const char *cancelBtn,
                           const char *helpBtn);
void medmOpenHelpBookmark(const char *bookmark);
void medmPvInfoHideWindow(void);
Widget medmGtkCreateUtilityWindow(const char *title);
void   medmGtkRaiseWindow(GtkWidget *win);

/* Message and statistics windows (implemented in medmMessageGtk.c /
 * medmStatusGtk.c) */
void medmMessageLogAppend(const char *text);
void medmMessageLogClear(void);
void medmShowMessageWindow(Boolean raise);
void medmShowStatisticsWindow(void);

/* Hidden button markers (medmHiddenMarkersGtk.c) */
void medmHiddenMarkersDraw(struct _DisplayInfo *di, cairo_t *cr);
void medmHiddenMarkersCleanup(struct _DisplayInfo *di);

/* Printing / export (implemented in medmPrintGtk.c) */
Boolean medmPrintDisplay(struct _DisplayInfo *di);
Boolean medmExportDisplay(struct _DisplayInfo *di, const char *filename);
void    medmExportDisplayPngDialog(struct _DisplayInfo *di);

#ifdef __cplusplus
}
#endif

/* Utility */
static inline int medmRound(double x)
{
    return (int)(x >= 0.0 ? x + 0.5 : x - 0.5);
}

#endif /* __MEDMGTK_H__ */
