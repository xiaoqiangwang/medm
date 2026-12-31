/*************************************************************************\
* Copyright (c) 2002 The University of Chicago, as Operator of Argonne
* National Laboratory.
* Copyright (c) 2002 The Regents of the University of California, as
* Operator of Los Alamos National Laboratory.
* This file is distributed subject to a Software License Agreement found
* in the file LICENSE that is included with this distribution.
\*************************************************************************/
/*
 * GTK4/Cairo runtime support for MEDM.
 *
 * Replaces the Xt/Xm/Xlib services used by the original implementation:
 * main loop, display windows/canvases, Cairo drawing helpers, Pango fonts,
 * timers and basic popup menus.
 */

#include "medm.h"
#include "medmPlotGtk.h"
#include "icon25.xpm"
#include <time.h>
#include <ctype.h>
extern int medmUseBigCursor;
#if defined(GDK_WINDOWING_X11) && defined(MEDM_HAVE_GTK4_X11)
/* Avoid including X11/Xlib.h here: medmGtk.h provides legacy MEDM
 * compatibility typedefs for Xlib types (Display, Window, GC, XPoint,
 * ...) that intentionally conflict with the real X11 headers.  These
 * declarations provide just the GDK X11 and Xlib entry points needed for
 * top-level positioning. */
extern GType gdk_x11_display_get_type(void);
extern GType gdk_x11_surface_get_type(void);
extern gpointer gdk_x11_display_get_xdisplay(GdkDisplay *display);
extern unsigned long gdk_x11_surface_get_xid(GdkSurface *surface);
extern int XMoveWindow(gpointer display, unsigned long window,
                       int x, int y);
extern int XResizeWindow(gpointer display, unsigned long window,
                         unsigned int width, unsigned int height);
extern int XRaiseWindow(gpointer display, unsigned long window);
extern int XFlush(gpointer display);
extern unsigned long XDefaultRootWindow(gpointer display);
extern int XQueryTree(gpointer display, unsigned long window,
                      unsigned long *root_return,
                      unsigned long *parent_return,
                      unsigned long **children_return,
                      unsigned int *nchildren_return);
extern int XFree(void *data);
extern int XTranslateCoordinates(gpointer display, unsigned long src_w,
                                unsigned long dest_w, int src_x, int src_y,
                                int *dest_x, int *dest_y,
                                unsigned long *child_return);
#define MEDM_GDK_IS_X11_DISPLAY(obj) \
    G_TYPE_CHECK_INSTANCE_TYPE((obj), gdk_x11_display_get_type())
#define MEDM_GDK_IS_X11_SURFACE(obj) \
    G_TYPE_CHECK_INSTANCE_TYPE((obj), gdk_x11_surface_get_type())
#endif

/* ------------------------------------------------------------------ */
/* Application state                                                  */
/* ------------------------------------------------------------------ */
static GtkApplication *medmGtkApp = NULL;
static gboolean medmGtkStarted = FALSE;
static gboolean medmGtkRunning = FALSE;
static PangoContext *medmGtkFontContext = NULL;
static Boolean medmGtkUniqueMode = False;
static Boolean medmGtkReplaceMode = False;
static Boolean medmGtkExecuteMode = False;
static char medmGtkApplicationId[160] = "org.epics.medm";

typedef struct _MedmCanvasState {
    DisplayInfo *di;
    DlElement *captured;
    DlElement *wheelTarget;
    DlElement *valuatorTarget;
    GtkWidget *overlay;
    GtkWidget *entry;
    DlElement *entryElement;
    GtkCssProvider *entryCss;
    Boolean entryCssAdded;
    const char *executeCursorName;
    Boolean pickActive;
    MedmPvPickCallback pickCallback;
    void *pickUser;
    MedmEditState edit;
} MedmCanvasState;

static const char *medmExecuteCursorNameForElement(DlElement *el);
static void medmSetExecuteCursor(MedmCanvasState *state, GtkWidget *widget,
                                 const char *name);
static void medmFinishPvPick(MedmCanvasState *state, DisplayInfo *di,
                             DlElement *el, GtkWidget *widget);

void medmGtkSetApplicationMode(Boolean unique, Boolean replace,
                               Boolean executeMode)
{
    medmGtkUniqueMode = unique;
    medmGtkReplaceMode = replace;
    medmGtkExecuteMode = executeMode;
    if(unique) {
        char *ver = g_ascii_strdown(MEDM_VERSION_DIGITS, -1);
        snprintf(medmGtkApplicationId, sizeof(medmGtkApplicationId),
                 "org.epics.medm.%s.%s",
                 ver ? ver : "current",
                 executeMode ? "execute" : "edit");
        g_free(ver);
    } else {
        g_strlcpy(medmGtkApplicationId, "org.epics.medm",
                  sizeof(medmGtkApplicationId));
    }
}

static void medmGtkRemoteOpenAction(GSimpleAction *action,
                                    GVariant *parameter,
                                    gpointer user_data)
{
    const char *path = NULL;
    const char *macroString = NULL;
    const char *geometry = NULL;

    UNREFERENCED(action);
    UNREFERENCED(user_data);
    if(parameter && g_variant_is_of_type(parameter, G_VARIANT_TYPE("(sss)"))) {
        g_variant_get(parameter, "(&s&s&s)", &path, &macroString, &geometry);
    }
    if(path && *path) {
        medmOpenRemoteDisplay(path, macroString, geometry);
    }
}

static void medmGtkActivate(GApplication *app, gpointer user_data)
{
    UNREFERENCED(app);
    UNREFERENCED(user_data);
    if(!medmGtkStarted) {
        medmGtkStarted = TRUE;
        medmStartup();
    }
}

static void medmGtkCreateApplication(GApplicationFlags flags)
{
    GSimpleAction *openAction;

    medmGtkApp = gtk_application_new(medmGtkApplicationId, flags);
    g_signal_connect(medmGtkApp, "activate",
                     G_CALLBACK(medmGtkActivate), NULL);
    openAction = g_simple_action_new("open-display",
                                     G_VARIANT_TYPE("(sss)"));
    g_signal_connect(openAction, "activate",
                     G_CALLBACK(medmGtkRemoteOpenAction), NULL);
    g_action_map_add_action(G_ACTION_MAP(medmGtkApp), G_ACTION(openAction));
    g_object_unref(openAction);
}

void medmGtkInit(int argc, char **argv)
{
    GApplicationFlags flags;

    UNREFERENCED(argc);
    UNREFERENCED(argv);
    if(medmGtkApp) return;
    if(medmGtkUniqueMode) {
        flags = G_APPLICATION_ALLOW_REPLACEMENT;
        if(medmGtkReplaceMode) {
            /* -cleanup behavior change from original X11 MEDM:
             * original -cleanup ignored/overwrote the X root-window host
             * property and left an older MEDM process running.  Here
             * -cleanup uses G_APPLICATION_REPLACE with the host advertising
             * G_APPLICATION_ALLOW_REPLACEMENT, so the new process takes over
             * the GApplication ID and the old primary instance exits.
             * GApplication also cannot forcibly kill an unresponsive/hung
             * primary instance that never answers the takeover request. */
            flags |= G_APPLICATION_REPLACE;
        }
    } else {
        flags = G_APPLICATION_NON_UNIQUE;
    }
    medmGtkCreateApplication(flags);
}

void medmGtkRun(void)
{
    char *dummyArgv[2] = {(char *)"medm", NULL};

    if(!medmGtkApp) {
        medmGtkInit(0, NULL);
    }
    if(medmGtkUniqueMode) {
        GError *error = NULL;
        if(!g_application_register(G_APPLICATION(medmGtkApp), NULL, &error)) {
            medmPrintf(1,
                "\nmedm: Cannot register application \"%s\": %s\n"
                "  Continuing as local instance\n",
                medmGtkApplicationId,
                error ? error->message : "unknown error");
            if(error) g_error_free(error);
            g_object_unref(medmGtkApp);
            medmGtkApp = NULL;
            medmGtkUniqueMode = False;
            medmGtkCreateApplication(G_APPLICATION_NON_UNIQUE);
        } else if(g_application_get_is_remote(G_APPLICATION(medmGtkApp))) {
            GDBusConnection *conn;
            medmSendRemoteRequests(G_APPLICATION(medmGtkApp));
            conn = g_application_get_dbus_connection(G_APPLICATION(medmGtkApp));
            if(conn) {
                g_dbus_connection_flush_sync(conn, NULL, NULL);
            }
            /* Let GApplication perform normal remote-run teardown/unregister. */
            g_application_run(G_APPLICATION(medmGtkApp), 1, dummyArgv);
            g_object_unref(medmGtkApp);
            medmGtkApp = NULL;
            return;
        }
    }
    medmGtkRunning = TRUE;
    g_application_run(G_APPLICATION(medmGtkApp), 1, dummyArgv);
    medmGtkRunning = FALSE;
    g_object_unref(medmGtkApp);
    medmGtkApp = NULL;
}

void medmGtkQuit(void)
{
    if(medmGtkApp) {
        g_application_quit(G_APPLICATION(medmGtkApp));
    }
}

void medmAppQuit(void)
{
    medmGtkQuit();
}

gboolean medmAppIsRunning(void)
{
    return medmGtkRunning;
}

/* ------------------------------------------------------------------ */
/* Timers                                                             */
/* ------------------------------------------------------------------ */
guint medmAddTimeout(guint intervalMs, GSourceFunc func, gpointer data)
{
    return g_timeout_add(intervalMs, func, data);
}

void medmRemoveSource(guint sourceId)
{
    if(sourceId) {
        g_source_remove(sourceId);
    }
}

/* ------------------------------------------------------------------ */
/* Logging / legacy message helpers                                   */
/* ------------------------------------------------------------------ */
typedef struct {
    int priority;
    char *msg;
} MedmPendingLogMessage;

static GMutex medmPendingLogMutex;
static GQueue medmPendingLogQueue = G_QUEUE_INIT;
static gboolean medmPendingLogScheduled = FALSE;

static void medmLogDeliver(int priority, const char *msg)
{
    medmMessageLogAppend(msg);
    if(priority && medmRaiseMessageWindow && medmAppIsRunning()) {
        medmShowMessageWindow(True);
    }
}

static gboolean medmLogDrainIdle(gpointer data)
{
    GQueue local = G_QUEUE_INIT;
    MedmPendingLogMessage *entry;

    UNREFERENCED(data);
    g_mutex_lock(&medmPendingLogMutex);
    while(!g_queue_is_empty(&medmPendingLogQueue)) {
        g_queue_push_tail(&local, g_queue_pop_head(&medmPendingLogQueue));
    }
    medmPendingLogScheduled = FALSE;
    g_mutex_unlock(&medmPendingLogMutex);
    while((entry = (MedmPendingLogMessage *)g_queue_pop_head(&local))) {
        medmLogDeliver(entry->priority, entry->msg);
        g_free(entry->msg);
        g_free(entry);
    }
    return G_SOURCE_REMOVE;
}

void medmGtkLog(int priority, const char *prefix, const char *format, va_list ap)
{
    char *msg;

    msg = g_strdup_vprintf(format, ap);
    if(!msg) return;
    if(prefix) {
        char *full = g_strconcat(prefix, msg, NULL);
        g_free(msg);
        msg = full;
        if(!msg) return;
    }
    fputs(msg, stderr);
    fflush(stderr);
    if(g_main_context_is_owner(g_main_context_default())) {
        medmLogDeliver(priority, msg);
    } else {
        MedmPendingLogMessage *entry =
            g_new(MedmPendingLogMessage, 1);
        gboolean schedule = FALSE;
        if(entry) {
            entry->priority = priority;
            entry->msg = g_strdup(msg);
            if(entry->msg) {
                g_mutex_lock(&medmPendingLogMutex);
                g_queue_push_tail(&medmPendingLogQueue, entry);
                if(!medmPendingLogScheduled) {
                    medmPendingLogScheduled = TRUE;
                    schedule = TRUE;
                }
                g_mutex_unlock(&medmPendingLogMutex);
            } else {
                g_free(entry);
            }
        }
        if(schedule) {
            g_main_context_invoke(NULL, medmLogDrainIdle, NULL);
        }
    }
    g_free(msg);
}

void medmPostMsg(int priority, char *format, ...)
{
    va_list ap;
    char timeStampStr[128];
    time_t now = time(NULL);
    struct tm *tblock = localtime(&now);

    timeStampStr[0] = '\0';
    if(tblock) {
        strftime(timeStampStr, sizeof(timeStampStr),
                 "\n"STRFTIME_FORMAT"\n", tblock);
    }
    va_start(ap, format);
    medmGtkLog(priority, timeStampStr[0] ? timeStampStr : NULL, format, ap);
    va_end(ap);
}

void medmPrintf(int priority, char *format, ...)
{
    va_list ap;

    va_start(ap, format);
    medmGtkLog(priority, NULL, format, ap);
    va_end(ap);
}

void print(const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
}

void medmCssProviderLoadFromString(GtkCssProvider *provider, const char *css)
{
    if(!provider || !css) return;
#if GTK_CHECK_VERSION(4, 12, 0)
    gtk_css_provider_load_from_string(provider, css);
#else
    gtk_css_provider_load_from_data(provider, css, -1);
#endif
}

GdkTexture *medmTextureNewForPixbuf(GdkPixbuf *pixbuf)
{
    GdkTexture *texture;

    if(!pixbuf) return NULL;
    G_GNUC_BEGIN_IGNORE_DEPRECATIONS
    texture = gdk_texture_new_for_pixbuf(pixbuf);
    G_GNUC_END_IGNORE_DEPRECATIONS
    return texture;
}

/* ------------------------------------------------------------------ */
/* Colors                                                             */
/* ------------------------------------------------------------------ */
Pixel medmRgbPixel(int r, int g, int b)
{
    return MEDM_RGB(r, g, b);
}

void medmSetSourcePixel(cairo_t *cr, Pixel pixel)
{
    double r = ((pixel >> 16) & 0xff) / 255.0;
    double g = ((pixel >> 8) & 0xff) / 255.0;
    double b = (pixel & 0xff) / 255.0;

    cairo_set_source_rgb(cr, r, g, b);
}

void medmSetSourceAlarm(cairo_t *cr, int severity)
{
    Pixel pixel;

    if(severity < 0 || severity >= ALARM_MAX) severity = ALARM_MAX - 1;
    pixel = alarmColorPixel[severity];
    medmSetSourcePixel(cr, pixel);
}

void medmSetSourceDisplayColor(cairo_t *cr, DisplayInfo *di, int index)
{
    Pixel pixel = MEDM_RGB(192, 192, 192);

    if(di && di->colormap && index >= 0 && index < di->dlColormapSize) {
        pixel = di->colormap[index];
    }
    medmSetSourcePixel(cr, pixel);
}

Pixel medmBlendPixel(Pixel a, Pixel b, double t)
{
    int ar = (a >> 16) & 0xff, ag = (a >> 8) & 0xff, ab = a & 0xff;
    int br = (b >> 16) & 0xff, bg = (b >> 8) & 0xff, bb = b & 0xff;
    int r = ar + (int)((br - ar) * t);
    int g = ag + (int)((bg - ag) * t);
    int bl = ab + (int)((bb - ab) * t);
    return MEDM_RGB(r, g, bl);
}

/* Exact Motif XmGetColors top/bottom shadows for the 65 default MEDM
   colormap colors.  Xc widgets (BarGraph, Meter, Indicator, Value) derive
   their 3D shades with XmGetColors, not a simple blend. */
static const int medmMotifShadeTable[][9] = {
    {255,255,255, 204,204,204, 153,153,153},
    {236,236,236, 248,248,248, 137,137,137},
    {218,218,218, 240,240,240, 124,124,124},
    {200,200,200, 232,232,232, 110,110,110},
    {187,187,187, 226,226,226, 101,101,101},
    {174,174,174, 220,220,220, 92,92,92},
    {158,158,158, 213,213,213, 82,82,82},
    {145,145,145, 206,206,206, 74,74,74},
    {133,133,133, 200,200,200, 66,66,66},
    {120,120,120, 193,193,193, 59,59,59},
    {105,105,105, 186,186,186, 50,50,50},
    {90,90,90, 178,178,178, 42,42,42},
    {70,70,70, 166,166,166, 31,31,31},
    {45,45,45, 150,150,150, 108,108,108},
    {0,0,0, 127,127,127, 76,76,76},
    {0,216,0, 135,237,135, 0,99,0},
    {30,187,0, 149,223,135, 13,86,0},
    {51,153,0, 159,207,135, 23,70,0},
    {45,127,0, 154,194,133, 20,57,0},
    {33,108,0, 149,185,133, 14,47,0},
    {253,0,0, 255,135,135, 116,0,0},
    {222,19,9, 240,144,139, 102,8,4},
    {190,25,11, 224,145,138, 85,11,4},
    {160,18,7, 210,141,136, 70,7,3},
    {130,4,0, 193,130,127, 168,79,76},
    {88,147,255, 182,208,255, 45,76,133},
    {89,126,225, 181,197,242, 45,64,115},
    {75,110,199, 172,189,230, 36,54,97},
    {58,94,171, 165,181,217, 27,45,82},
    {39,84,141, 154,175,202, 18,38,65},
    {251,243,74, 254,250,177, 138,134,40},
    {249,218,60, 253,240,171, 134,118,32},
    {238,182,43, 248,223,162, 124,95,22},
    {225,144,21, 242,205,150, 112,72,10},
    {205,97,0, 232,183,138, 98,46,0},
    {255,176,255, 255,222,255, 145,100,145},
    {214,127,226, 238,200,243, 116,68,122},
    {174,78,188, 219,176,225, 87,39,94},
    {139,26,150, 201,147,206, 65,12,70},
    {97,10,117, 179,137,189, 43,4,52},
    {164,170,255, 216,219,255, 90,93,140},
    {135,147,226, 202,208,243, 70,76,117},
    {106,115,193, 188,192,227, 53,57,96},
    {77,82,164, 173,176,213, 37,39,79},
    {52,51,134, 158,157,197, 23,23,60},
    {199,187,109, 231,225,191, 105,99,57},
    {183,157,92, 223,211,182, 93,80,47},
    {164,126,60, 213,196,165, 80,61,29},
    {125,86,39, 194,176,154, 57,39,18},
    {88,52,15, 175,158,140, 38,22,6},
    {153,255,255, 212,255,255, 87,145,145},
    {115,223,255, 195,242,255, 63,123,140},
    {78,165,249, 177,216,253, 40,86,129},
    {42,99,228, 157,183,243, 20,48,112},
    {10,0,184, 137,133,221, 4,0,81},
    {235,241,181, 247,250,224, 134,137,103},
    {212,219,157, 237,240,213, 117,120,86},
    {187,193,135, 225,228,202, 99,102,71},
    {166,164,98, 215,214,185, 84,83,50},
    {139,130,57, 202,198,164, 66,62,27},
    {115,255,107, 194,255,190, 61,135,56},
    {82,218,59, 177,239,167, 41,109,29},
    {60,180,32, 163,220,150, 28,84,15},
    {40,147,21, 154,205,145, 18,67,9},
    {26,115,9, 145,188,137, 11,50,3}
};

void medmMotifShades(Pixel face, Pixel *shade1, Pixel *shade2)
{
    int r = (face >> 16) & 0xff;
    int g = (face >> 8) & 0xff;
    int b = face & 0xff;
    unsigned i;
    for(i = 0; i < sizeof(medmMotifShadeTable) /
                    sizeof(medmMotifShadeTable[0]); i++) {
        if(medmMotifShadeTable[i][0] == r &&
           medmMotifShadeTable[i][1] == g &&
           medmMotifShadeTable[i][2] == b) {
            if(shade1) *shade1 = MEDM_RGB(medmMotifShadeTable[i][3],
                medmMotifShadeTable[i][4], medmMotifShadeTable[i][5]);
            if(shade2) *shade2 = MEDM_RGB(medmMotifShadeTable[i][6],
                medmMotifShadeTable[i][7], medmMotifShadeTable[i][8]);
            return;
        }
    }
    if(shade1) *shade1 = medmBlendPixel(face, MEDM_RGB(255,255,255), 0.55);
    if(shade2) *shade2 = medmBlendPixel(face, MEDM_RGB(0,0,0), 0.45);
}

static const unsigned char medmMotifSelectTable[][3] = {
    {217,217,217}, {201,201,201}, {186,186,186}, {170,170,170}, {159,159,159}, {148,148,148}, {134,134,134}, {123,123,123},
    {113,113,113}, {102,102,102}, {89,89,89}, {76,76,76}, {59,59,59}, {76,76,76}, {38,38,38}, {0,184,0},
    {25,159,0}, {43,130,0}, {38,108,0}, {28,92,0}, {215,0,0}, {189,16,7}, {162,21,9}, {136,15,5},
    {149,41,38}, {75,125,217}, {75,107,192}, {64,93,169}, {49,80,145}, {33,71,120}, {214,207,63}, {212,186,51},
    {203,155,36}, {192,122,17}, {174,82,0}, {217,150,217}, {182,108,192}, {148,66,160}, {118,22,128}, {82,8,99},
    {139,145,217}, {115,125,192}, {90,98,164}, {65,69,139}, {44,43,114}, {169,159,93}, {156,133,78}, {139,107,51},
    {106,73,33}, {75,44,12}, {130,217,217}, {98,190,217}, {66,140,212}, {35,84,194}, {8,0,157}, {200,205,154},
    {180,186,133}, {159,164,115}, {141,139,83}, {118,110,48}, {98,217,91}, {69,186,50}, {51,153,27}, {34,125,17},
    {22,98,7}
};

Pixel medmMotifSelect(Pixel face)
{
    int r = (face >> 16) & 0xff;
    int g = (face >> 8) & 0xff;
    int b = face & 0xff;
    unsigned i;
    for(i = 0; i < sizeof(medmMotifShadeTable) /
                    sizeof(medmMotifShadeTable[0]); i++) {
        if(medmMotifShadeTable[i][0] == r &&
           medmMotifShadeTable[i][1] == g &&
           medmMotifShadeTable[i][2] == b) {
            return MEDM_RGB(medmMotifSelectTable[i][0],
                            medmMotifSelectTable[i][1],
                            medmMotifSelectTable[i][2]);
        }
    }
    return medmBlendPixel(face, MEDM_RGB(0,0,0), 0.15);
}

/* Replicates Xc Rect3d() line-by-line with shade_depth 2. */
void medmDrawBevel(cairo_t *cr, double x, double y, double w, double h,
                   Boolean raised, Pixel face)
{
    int xi = (int)floor(x), yi = (int)floor(y);
    int width, height, j;
    Pixel shade1, shade2;

    if(!cr || w <= 0.0 || h <= 0.0) return;
    width = (int)floor(w);
    height = (int)floor(h);
    medmMotifShades(face, &shade1, &shade2);

    /* Window/widget background (also fills the 1-pixel strip left by
       Rect3d's interior fill when width/height are decremented). */
    medmSetSourcePixel(cr, face);
    cairo_rectangle(cr, xi, yi, width, height);
    cairo_fill(cr);

    /* XDrawLine coordinates are inclusive; decrement as Rect3d does. */
    if(height > 0) height--;
    if(width > 0) width--;
    cairo_save(cr);
    cairo_set_antialias(cr, CAIRO_ANTIALIAS_NONE);
    for(j = 0; j < 2; j++) {
        Pixel tl = raised ? shade1 : shade2;
        Pixel br = raised ? shade2 : shade1;
        medmSetSourcePixel(cr, tl);
        cairo_rectangle(cr, xi + j, yi + j, 1, height - 2 * j + 1);
        cairo_fill(cr);
        cairo_rectangle(cr, xi + j, yi + j, width - 2 * j + 1, 1);
        cairo_fill(cr);
        medmSetSourcePixel(cr, br);
        cairo_rectangle(cr, xi + j, yi + height - j, width - 2 * j + 1, 1);
        cairo_fill(cr);
        cairo_rectangle(cr, xi + width - j, yi + j, 1,
                        height - 2 * j + 1);
        cairo_fill(cr);
    }
    cairo_restore(cr);
}

void medmDrawBoxText(cairo_t *cr, double x, double y, double w, double h,
                     const char *text, int fontIdx, Pixel fg,
                     Boolean centered)
{
    double tx, ty;

    if(!text || !*text) return;
    if(centered) {
        tx = x + (w - medmTextWidth(fontIdx, text)) / 2.0;
    } else {
        tx = x + 3;
    }
    ty = y + (h - medmFontHeight(fontIdx)) / 2.0 + medmFontAscent(fontIdx);
    if(ty < y + medmFontAscent(fontIdx)) ty = y + medmFontAscent(fontIdx);
    medmDrawTextClipped(cr, fontIdx, tx, ty, text, fg, x, y, w, h);
}

/* ------------------------------------------------------------------ */
/* Fonts (Pango)                                                      */
/* ------------------------------------------------------------------ */
/* MEDM's fonts are defined by the X font aliases in
 * /usr/share/X11/fonts/medm/fonts.alias (widgetDM_4 ... widgetDM_60).
 * The small sizes use fixed/monospace bitmap fonts, while the larger
 * sizes use Times/Helvetica (variable width).  Parse the alias file so
 * that the GTK4/Pango font table has the same family and pixel-height
 * metrics as the original X fonts. */
typedef struct {
    Boolean valid;
    char family[64];
    int pixelSize;
    int avgWidth;
    Boolean bold;
    Boolean mono;
} MedmAliasFont;

#define MEDM_FONT_ALIAS_FILE "/usr/share/X11/fonts/medm/fonts.alias"

static const char *medmDefaultFontAliases[MAX_FONTS] = {
    "-misc-fixed-medium-r-normal--8-60-100-100-c-50-iso8859-1",
    "-misc-fixed-medium-r-normal--8-60-100-100-c-50-iso8859-1",
    "-misc-fixed-medium-r-normal--9-80-100-100-c-60-iso8859-1",
    "-misc-fixed-medium-r-normal--10-100-75-75-c-60-iso8859-1",
    "-misc-fixed-medium-r-normal--13-100-100-100-c-70-iso8859-1",
    "-misc-fixed-medium-r-normal--14-110-100-100-c-70-iso8859-1",
    "-misc-fixed-medium-r-normal--15-120-100-100-c-90-iso8859-1",
    "-sony-fixed-medium-r-normal--16-120-100-100-c-80-iso8859-1",
    "-misc-fixed-medium-r-normal--20-140-100-100-c-100-iso8859-1",
    "-sony-fixed-medium-r-normal--24-170-100-100-c-120-iso8859-1",
    "-sony-fixed-medium-r-normal--24-170-100-100-c-120-iso8859-1",
    "-adobe-times-medium-r-normal--25-180-100-100-p-125-iso8859-1",
    "-adobe-helvetica-medium-r-normal--34-240-100-100-p-176-iso8859-1",
    "-adobe-helvetica-bold-r-normal--34-240-100-100-p-182-iso8859-1",
    "-adobe-helvetica-bold-r-normal--34-240-100-100-p-182-iso8859-1",
    "-adobe-helvetica-bold-r-normal--34-240-100-100-p-182-iso8859-1"
};

static void medmParseXlfdAlias(const char *xlfd, MedmAliasFont *out)
{
    char fields[16][64];
    const char *p;
    int nf = 0;

    memset(out, 0, sizeof(*out));
    if(!xlfd || !*xlfd) return;
    p = xlfd;
    if(*p == '-') p++;
    while(*p && nf < 16) {
        int n = 0;
        while(*p && *p != '-' && n < 63) fields[nf][n++] = *p++;
        fields[nf][n] = '\0';
        nf++;
        if(*p == '-') p++;
    }
    if(nf < 12) return;
    out->pixelSize = atoi(fields[6]);
    out->avgWidth = atoi(fields[11]) / 10;
    out->bold = (strstr(fields[2], "bold") != NULL) ? True : False;
    out->mono = (fields[10][0] == 'c' || fields[10][0] == 'm' ||
                 strstr(fields[1], "fixed") || strstr(fields[1], "mono") ||
                 strstr(fields[1], "courier")) ? True : False;
    if(out->mono) {
        strcpy(out->family, "Monospace");
    } else if(strstr(fields[1], "times") || strstr(fields[1], "serif")) {
        strcpy(out->family, "Times");
    } else if(strstr(fields[1], "helvetica") ||
              strstr(fields[1], "sans")) {
        strcpy(out->family, "Helvetica");
    } else {
        strcpy(out->family, "Sans");
    }
    out->valid = (out->pixelSize > 0) ? True : False;
}

static void medmLoadFontAliases(MedmAliasFont specs[MAX_FONTS])
{
    int i;
    const char *path;
    FILE *fp = NULL;
    char line[512];

    for(i = 0; i < MAX_FONTS; i++) {
        medmParseXlfdAlias(medmDefaultFontAliases[i], &specs[i]);
    }
    path = getenv("MEDM_FONT_ALIASES");
    if(!path || !*path) path = MEDM_FONT_ALIAS_FILE;
    fp = fopen(path, "r");
    if(fp) {
        while(fgets(line, sizeof(line), fp)) {
            char name[128], xlfd[512];
            int size;
            char *p = line;
            while(*p == ' ' || *p == '\t') p++;
            if(*p == '#' || *p == '\n' || *p == '\0') continue;
            if(sscanf(p, "%127s %511s", name, xlfd) != 2) continue;
            if(strncmp(name, "widgetDM_", 9) != 0) continue;
            size = atoi(name + 9);
            for(i = 0; i < MAX_FONTS; i++) {
                if(fontSizeTable[i] == size) {
                    MedmAliasFont spec;
                    medmParseXlfdAlias(xlfd, &spec);
                    if(spec.valid) specs[i] = spec;
                    break;
                }
            }
        }
        fclose(fp);
    }
}

static int medmPangoFontMetrics(MedmFont *f, int *ascent, int *descent)
{
    PangoFontMetrics *metrics;
    int a, d;

    metrics = pango_context_get_metrics(medmGtkFontContext, f->desc, NULL);
    a = PANGO_PIXELS(pango_font_metrics_get_ascent(metrics));
    d = PANGO_PIXELS(pango_font_metrics_get_descent(metrics));
    pango_font_metrics_unref(metrics);
    if(ascent) *ascent = a;
    if(descent) *descent = d;
    return a + d;
}

static void medmGetFontWidths(MedmFont *f, int *charWidth, int *maxWidth)
{
    static const char *samples[] = {"M", "W", NULL};
    int widths[2] = {0, 0};
    int i;
    PangoLayout *layout;

    layout = pango_layout_new(medmGtkFontContext);
    pango_layout_set_font_description(layout, f->desc);
    for(i = 0; samples[i]; i++) {
        int w = 0, h = 0;
        pango_layout_set_text(layout, samples[i], -1);
        pango_layout_get_pixel_size(layout, &w, &h);
        widths[i] = w;
    }
    g_object_unref(layout);
    *charWidth = widths[0] > 0 ? widths[0] : 1;
    *maxWidth = MAX(widths[0], widths[1]);
    if(*maxWidth < *charWidth) *maxWidth = *charWidth;
}

static char medmDisplayFontOverride[256] = "";

void medmGtkSetDisplayFont(const char *displayFont)
{
    if(displayFont) {
        g_strlcpy(medmDisplayFontOverride, displayFont,
                  sizeof(medmDisplayFontOverride));
    } else {
        medmDisplayFontOverride[0] = '\0';
    }
}

static Boolean medmIsScalableXlfd(const char *name)
{
    int i, field;

    if(!name || name[0] != '-') return False;
    for(i = field = 0; name[i] && field <= 14; i++) {
        if(name[i] == '-') {
            field++;
            if(field == 7 || field == 8 || field == 12) {
                if(name[i + 1] != '0' || name[i + 2] != '-') return False;
            }
        }
    }
    return field == 14;
}

static void medmSetOverrideFontSpec(MedmAliasFont *spec,
                                    const char *xlfd, int pixelSize)
{
    char fields[16][64];
    const char *p;
    int nf = 0;

    memset(spec, 0, sizeof(*spec));
    if(!xlfd || !*xlfd) return;
    p = xlfd;
    if(*p == '-') p++;
    while(*p && nf < 16) {
        int n = 0;
        while(*p && *p != '-' && n < 63) fields[nf][n++] = *p++;
        fields[nf][n] = '\0';
        nf++;
        if(*p == '-') p++;
    }
    if(nf < 12) return;
    spec->pixelSize = pixelSize;
    spec->bold = (strstr(fields[2], "bold") != NULL) ? True : False;
    spec->mono = (fields[10][0] == 'c' || fields[10][0] == 'm' ||
                  strstr(fields[1], "fixed") || strstr(fields[1], "mono") ||
                  strstr(fields[1], "courier")) ? True : False;
    if(spec->mono) {
        strcpy(spec->family, "Monospace");
    } else if(strstr(fields[1], "times") || strstr(fields[1], "serif") ||
              strstr(fields[1], "charter")) {
        strcpy(spec->family, "Serif");
    } else if(strstr(fields[1], "helvetica") ||
              strstr(fields[1], "sans")) {
        strcpy(spec->family, "Sans");
    } else {
        strcpy(spec->family, fields[1][0] ? fields[1] : "Sans");
    }
    spec->valid = (pixelSize > 0) ? True : False;
}

int medmInitFonts(void)
{
    MedmAliasFont specs[MAX_FONTS];
    int i;
    const char *aliasEnv = getenv("MEDM_FONT_ALIASES");
    Boolean hasOverride = (medmDisplayFontOverride[0] &&
        strcmp(medmDisplayFontOverride, FONT_ALIASES_STRING) != 0) ?
        True : False;
    Boolean standardAliases = (!aliasEnv || !*aliasEnv) && !hasOverride ?
        True : False;
    /* Exact X core font metrics for the standard fonts.alias entries. */
    static const int xAsc[16] = {
        7, 7, 7, 8, 11, 12, 12, 14, 16, 22, 22, 20, 28, 28, 28, 28
    };
    static const int xDesc[16] = {
        1, 1, 2, 2, 2, 2, 3, 2, 4, 2, 2, 6, 7, 7, 7, 7
    };
    static const int xWidth[16] = {
        5, 5, 6, 6, 7, 7, 9, 8, 10, 12, 12, 23, 34, 33, 33, 33
    };

    if(medmGtkFontContext) return 0;
    medmGtkFontContext =
        pango_font_map_create_context(pango_cairo_font_map_get_default());
    medmLoadFontAliases(specs);
    if(hasOverride) {
        const char *ov = medmDisplayFontOverride;
        Boolean scalable;
        if(!strcmp(ov, DEFAULT_SCALABLE_STRING)) {
            ov = DEFAULT_SCALABLE_DISPLAY_FONT;
        }
        scalable = medmIsScalableXlfd(ov);
        for(i = 0; i < MAX_FONTS; i++) {
            MedmAliasFont spec;
            if(scalable) {
                medmSetOverrideFontSpec(&spec, ov, fontSizeTable[i]);
            } else {
                medmSetOverrideFontSpec(&spec,
                    "-misc-fixed-medium-r-normal--0-0-0-0-c-0-iso8859-1",
                    fontSizeTable[i]);
            }
            if(spec.valid) specs[i] = spec;
        }
    }

    for(i = 0; i < MAX_FONTS; i++) {
        MedmFont *f = (MedmFont *)calloc(1, sizeof(MedmFont));
        MedmAliasFont *spec = &specs[i];
        double lo, hi, sizeLo, sizeHi;
        int totalLo, totalHi, total;
        int iter;

        if(!f) return -1;
        f->desc = pango_font_description_new();
        pango_font_description_set_family(f->desc,
            spec->valid ? spec->family : "Sans");
        pango_font_description_set_weight(f->desc,
            (spec->valid && spec->bold) ? PANGO_WEIGHT_BOLD : PANGO_WEIGHT_NORMAL);
        f->pixelSize = spec->valid ? spec->pixelSize : fontSizeTable[i];

        /* X fonts: fixed bitmap heights equal their XLFD pixel size;
           the scalable Times/Helvetica fonts are one pixel taller. */
        total = f->pixelSize + ((spec->valid && !spec->mono) ? 1 : 0);
        if(total < 4) total = 4;

        /* Find the Pango absolute size whose ascent+descent is closest
           to the original X font height. */
        lo = 1.0;
        hi = (double)total * 2.0;
        for(iter = 0; iter < 32; iter++) {
            double mid = (lo + hi) / 2.0;
            pango_font_description_set_absolute_size(f->desc,
                mid * PANGO_SCALE);
            if(medmPangoFontMetrics(f, NULL, NULL) < total) lo = mid;
            else hi = mid;
        }
        sizeLo = lo;
        sizeHi = hi;
        pango_font_description_set_absolute_size(f->desc,
            sizeLo * PANGO_SCALE);
        totalLo = medmPangoFontMetrics(f, NULL, NULL);
        pango_font_description_set_absolute_size(f->desc,
            sizeHi * PANGO_SCALE);
        totalHi = medmPangoFontMetrics(f, NULL, NULL);
        if(abs(totalLo - total) <= abs(totalHi - total)) {
            pango_font_description_set_absolute_size(f->desc,
                sizeLo * PANGO_SCALE);
            medmPangoFontMetrics(f, &f->ascent, &f->descent);
        } else {
            pango_font_description_set_absolute_size(f->desc,
                sizeHi * PANGO_SCALE);
            medmPangoFontMetrics(f, &f->ascent, &f->descent);
        }
        if(f->ascent + f->descent < 1) f->ascent = 1;
        medmGetFontWidths(f, &f->charWidth, &f->max_bounds.width);
        f->mono = (spec->valid && spec->mono) ? True : False;
        if(standardAliases && i < 16) {
            /* Match original X font metrics used for widget layout. */
            f->ascent = xAsc[i];
            f->descent = xDesc[i];
            f->max_bounds.width = xWidth[i];
            if(f->mono) f->charWidth = xWidth[i];
        }
        fontTable[i] = f;
    }
    return 0;
}

int medmFontAscent(int fontIndex)
{
    if(fontIndex < 0 || fontIndex >= MAX_FONTS) fontIndex = 0;
    return fontTable[fontIndex] ? fontTable[fontIndex]->ascent : 0;
}

int medmFontDescent(int fontIndex)
{
    if(fontIndex < 0 || fontIndex >= MAX_FONTS) fontIndex = 0;
    return fontTable[fontIndex] ? fontTable[fontIndex]->descent : 0;
}

int medmFontHeight(int fontIndex)
{
    return medmFontAscent(fontIndex) + medmFontDescent(fontIndex);
}

int medmFontTextWidth(MedmFont *font, const char *text)
{
    PangoLayout *layout;
    int w = 0, h = 0;

    if(!medmGtkFontContext || !font || !font->desc || !text) return 0;
    if(font->mono && font->charWidth > 0) {
        return (int)strlen(text) * font->charWidth;
    }
    layout = pango_layout_new(medmGtkFontContext);
    pango_layout_set_font_description(layout, font->desc);
    pango_layout_set_text(layout, text, -1);
    pango_layout_get_pixel_size(layout, &w, &h);
    g_object_unref(layout);
    return w;
}

int medmTextWidth(int fontIndex, const char *text)
{
    if(fontIndex < 0 || fontIndex >= MAX_FONTS) fontIndex = 0;
    return medmFontTextWidth(fontTable[fontIndex], text);
}

int medmBestFont(int h, int w, const char *text,
                 int *usedH, int *usedW, Boolean textWidthFlag)
{
    int i, temp, count, upper, lower;

    i = MAX_FONTS / 2;
    upper = MAX_FONTS - 1;
    lower = 0;
    count = 0;

    /* first select based on height of bounding box (same algorithm as
     * dmGetBestFontWithInfo in the Motif version) */
    while((i > 0) && (i < MAX_FONTS) && ((upper - lower) > 2) &&
          (count < MAX_FONTS / 2)) {
        int fh;
        count++;
        fh = medmFontHeight(i);
        if(fh > h) {
            upper = i;
            i = upper - (upper - lower) / 2;
        } else if(fh < h) {
            lower = i;
            i = lower + (upper - lower) / 2;
        } else {
            break;
        }
    }
    if(i < 0) i = 0;
    if(i >= MAX_FONTS) i = MAX_FONTS - 1;

    if(usedH) *usedH = medmFontHeight(i);
    if(usedW) *usedW = fontTable[i] ? fontTable[i]->charWidth : 0;

    if(textWidthFlag && text) {
        temp = medmFontTextWidth(fontTable[i], text);
        while((temp > w) && (i > 0)) {
            i--;
            temp = medmFontTextWidth(fontTable[i], text);
        }
        if(usedW) *usedW = temp;
    }
    return i;
}

void medmDrawText(cairo_t *cr, int fontIndex, double x, double yBaseline,
                  const char *text, Pixel color)
{
    PangoLayout *layout;
    int baseline;

    if(!cr || !text || !*text) return;
    if(fontIndex < 0 || fontIndex >= MAX_FONTS) fontIndex = 0;
    if(!fontTable[fontIndex] || !fontTable[fontIndex]->desc) return;

    medmSetSourcePixel(cr, color);
    layout = pango_cairo_create_layout(cr);
    pango_layout_set_font_description(layout, fontTable[fontIndex]->desc);
    pango_layout_set_text(layout, text, -1);
    baseline = pango_layout_get_baseline(layout) / PANGO_SCALE;
    cairo_move_to(cr, x, yBaseline - baseline);
    pango_cairo_show_layout(cr, layout);
    g_object_unref(layout);
}

void medmDrawTextClipped(cairo_t *cr, int fontIndex, double x, double yBaseline,
                         const char *text, Pixel color,
                         double clipX, double clipY, double clipW, double clipH)
{
    if(!cr) return;
    cairo_save(cr);
    cairo_rectangle(cr, clipX, clipY, clipW, clipH);
    cairo_clip(cr);
    medmDrawText(cr, fontIndex, x, yBaseline, text, color);
    cairo_restore(cr);
}

/* ------------------------------------------------------------------ */
/* Display windows and Cairo canvas                                   */
/* ------------------------------------------------------------------ */
void medmRequestRedraw(DisplayInfo *di)
{
    if(di && di->drawingArea) {
        medmUpdateRequestCount++;
        gtk_widget_queue_draw(GTK_WIDGET(di->drawingArea));
    }
}

void medmRequestRedrawWidget(GtkWidget *widget)
{
    if(widget) gtk_widget_queue_draw(widget);
}

static Boolean medmElementHasDynamicChannel(DlElement *pE)
{
    if(!pE) return False;
    switch(pE->type) {
    case DL_Arc:
        return pE->structure.arc->dynAttr.chan[0][0] != '\0';
    case DL_Oval:
        return pE->structure.oval->dynAttr.chan[0][0] != '\0';
    case DL_Rectangle:
        return pE->structure.rectangle->dynAttr.chan[0][0] != '\0';
    case DL_Text:
        return pE->structure.text->dynAttr.chan[0][0] != '\0';
    case DL_Polyline:
        return pE->structure.polyline->dynAttr.chan[0][0] != '\0';
    case DL_Polygon:
        return pE->structure.polygon->dynAttr.chan[0][0] != '\0';
    case DL_Image:
        return pE->structure.image->dynAttr.chan[0][0] != '\0';
    default:
        return False;
    }
}

/* MEDM z-order: static graphics are on the background layer, dynamic
 * graphics on the next layer, and monitors/controllers are widgets on
 * top of all graphics. */
static Boolean medmRelatedDisplayHidden(DlElement *pE)
{
    return (pE && pE->type == DL_RelatedDisplay &&
            pE->structure.relatedDisplay &&
            pE->structure.relatedDisplay->visual == RD_HIDDEN_BTN) ?
        True : False;
}

static int medmElementLayer(DlElement *pE)
{
    if(!pE) return 0;
    switch(pE->type) {
    case DL_RelatedDisplay:
        /* Original hidden Related Display has no widget and sets
           updateType = STATIC_GRAPHIC, so it is drawn with static
           graphics in creation order (covered by later objects). */
        if(medmRelatedDisplayHidden(pE)) return 0;
        return 2;
    case DL_ChoiceButton:
    case DL_Menu:
    case DL_MessageButton:
    case DL_ShellCommand:
    case DL_TextEntry:
    case DL_Valuator:
    case DL_WheelSwitch:
    case DL_Bar:
    case DL_Byte:
    case DL_CartesianPlot:
    case DL_Indicator:
    case DL_Meter:
    case DL_StripChart:
        return 2;
    case DL_TextUpdate:
        return 1;
    case DL_Arc:
    case DL_Oval:
    case DL_Rectangle:
    case DL_Text:
    case DL_Polyline:
    case DL_Polygon:
    case DL_Line:
        return medmElementHasDynamicChannel(pE) ? 1 : 0;
    case DL_Image:
        if(pE->updateType == DYNAMIC_GRAPHIC) return 1;
        return medmElementHasDynamicChannel(pE) ? 1 : 0;
    default:
        return 0;
    }
}

static Boolean medmEditElementIsWidget(DlElement *pE);

static void medmCanvasDrawLayerRec(DisplayInfo *di, DlList *list,
                                   cairo_t *cr, int layer,
                                   Boolean forceDynamic)
{
    DlElement *pE;

    if(!list) return;
    pE = list->head ? list->head->next : NULL;
    while(pE) {
        if(!pE->hidden) {
            if(pE->type == DL_Composite) {
                int state = medmCompositeRenderState(di, pE);
                if(state == 2 || state == 3) {
                    /* Original compositeDraw paints black/white fallback
                       into the dynamic update pixmap layer, hiding all
                       composite children. */
                    if(di->traversalMode == DL_EXECUTE && layer == 1) {
                        DlObject *po = &pE->structure.composite->object;
                        if(state == 2) cairo_set_source_rgb(cr, 0, 0, 0);
                        else cairo_set_source_rgb(cr, 1, 1, 1);
                        cairo_rectangle(cr, po->x, po->y,
                                        po->width, po->height);
                        cairo_fill(cr);
                    }
                } else if(state == 1) {
                    Boolean childDynamic = forceDynamic;
                    if(di->traversalMode == DL_EXECUTE &&
                       pE->structure.composite &&
                       *pE->structure.composite->dynAttr.chan[0]) {
                        childDynamic = True;
                    }
                    medmCanvasDrawLayerRec(di,
                        pE->structure.composite->dlElementList,
                        cr, layer, childDynamic);
                }
            } else if(pE->type != DL_Display &&
                      pE->run && pE->run->draw) {
                int elLayer = medmElementLayer(pE);
                if(forceDynamic && !medmEditElementIsWidget(pE)) {
                    /* Dynamic composite children are drawn in the
                       dynamic update layer, even static primitives. */
                    elLayer = 1;
                }
                if(elLayer == layer) {
                    pE->run->draw(di, pE, cr);
                }
            }
        }
        pE = pE->next;
    }
}

static void medmCanvasDrawLayer(DisplayInfo *di, DlList *list,
                                cairo_t *cr, int layer)
{
    medmCanvasDrawLayerRec(di, list, cr, layer, False);
}

/*
 * Original MEDM design mode separates physical layers:
 *   - Non-widget elements (shapes, text, images and TextUpdate) are drawn
 *     onto the drawingAreaPixmap in creation order.
 *   - Widget elements (controllers and widget-based monitors) are Xt child
 *     windows, always above the pixmap, in their creation order.
 * Composites recurse into their children and are flattened into these two
 * layers in depth-first creation order.
 */
static Boolean medmEditElementIsWidget(DlElement *pE)
{
    if(!pE) return False;
    /* Hidden Related Display is not a widget in original MEDM (no Xt
       child widget; stipple is painted into the background pixmap in
       creation order). */
    if(medmRelatedDisplayHidden(pE)) return False;
    switch(pE->type) {
    case DL_ChoiceButton:
    case DL_Menu:
    case DL_MessageButton:
    case DL_RelatedDisplay:
    case DL_ShellCommand:
    case DL_TextEntry:
    case DL_Valuator:
    case DL_WheelSwitch:
    case DL_Bar:
    case DL_Byte:
    case DL_CartesianPlot:
    case DL_Indicator:
    case DL_Meter:
    case DL_StripChart:
        return True;
    default:
        return False;
    }
}

static void medmCanvasDrawEditLayer(DisplayInfo *di, DlList *list,
                                    cairo_t *cr, Boolean widgetLayer)
{
    DlElement *pE;

    if(!list) return;
    pE = list->head ? list->head->next : NULL;
    while(pE) {
        if(!pE->hidden && pE->type != DL_Display) {
            if(pE->type == DL_Composite) {
                if(medmCompositeIsVisible(di, pE)) {
                    medmCanvasDrawEditLayer(di,
                        pE->structure.composite->dlElementList, cr,
                        widgetLayer);
                }
            } else if(medmEditElementIsWidget(pE) == widgetLayer &&
                      pE->run && pE->run->draw) {
                pE->run->draw(di, pE, cr);
            }
        }
        pE = pE->next;
    }
}

void medmGtkDrawDisplayContent(DisplayInfo *di, cairo_t *cr)
{
    int layer;

    if(!di || !cr) return;

    /* Background */
    if(di->colormap) {
        medmSetSourceDisplayColor(cr, di, di->drawingAreaBackgroundColor);
    } else {
        cairo_set_source_rgb(cr, 0.75, 0.75, 0.75);
    }
    cairo_paint(cr);

    if(di->traversalMode == DL_EDIT) {
        DlElement *pD = di->dlElementList ?
            FirstDlElement(di->dlElementList) : NULL;
        /* Grid is drawn onto the background pixmap before elements. */
        if(di->grid && di->grid->gridOn && di->grid->gridSpacing > 0 &&
           pD && pD->type == DL_Display) {
            int gs = di->grid->gridSpacing;
            int w = (int)pD->structure.display->object.width;
            int h = (int)pD->structure.display->object.height;
            int gx, gy;
            Pixel fg = di->colormap ?
                di->colormap[di->drawingAreaForegroundColor] :
                MEDM_RGB(0, 0, 0);
            cairo_save(cr);
            medmSetSourcePixel(cr, fg);
            for(gy = 0; gy <= h; gy += gs) {
                for(gx = 0; gx <= w; gx += gs) {
                    cairo_rectangle(cr, gx, gy, 1.0, 1.0);
                }
            }
            cairo_fill(cr);
            cairo_restore(cr);
        }
        /* Design mode: background graphics first, then widget windows. */
        medmCanvasDrawEditLayer(di, di->dlElementList, cr, False);
        medmCanvasDrawEditLayer(di, di->dlElementList, cr, True);
    } else {
        /* Execute mode: static graphics -> dynamic graphics -> widgets */
        for(layer = 0; layer < 3; layer++) {
            medmCanvasDrawLayer(di, di->dlElementList, cr, layer);
        }
    }
}

static void medmCanvasDraw(GtkDrawingArea *area, cairo_t *cr,
                           int width, int height, gpointer user_data)
{
    DisplayInfo *di = (DisplayInfo *)user_data;

    UNREFERENCED(width);
    UNREFERENCED(height);

    if(!di) return;
    medmScreenUpdateCount++;
    medmGtkDrawDisplayContent(di, cr);
    medmHiddenMarkersDraw(di, cr);

    if(di->traversalMode == DL_EDIT) {
        MedmCanvasState *state = (MedmCanvasState *)
            g_object_get_data(G_OBJECT(area), "medm-canvas-state");
        if(state) medmEditDrawOverlay(di, &state->edit, cr);
    }
}

/* ------------------------------------------------------------------ */
/* Native canvas context menu and dialogs                             */
/* ------------------------------------------------------------------ */
typedef enum {
    MEDM_MENU_REFRESH = 0,
    MEDM_MENU_CLOSE,
    MEDM_MENU_UNDO,
    MEDM_MENU_REDO,
    MEDM_MENU_CUT,
    MEDM_MENU_COPY,
    MEDM_MENU_PASTE,
    MEDM_MENU_RAISE,
    MEDM_MENU_LOWER,
    MEDM_MENU_UNSELECT,
    MEDM_MENU_SELECT_ALL,
    MEDM_MENU_GRID_ON,
    MEDM_MENU_GRID_SNAP,
    MEDM_MENU_GRID_SPACING,
    MEDM_MENU_SAVE,
    MEDM_MENU_SAVE_AS,
    MEDM_MENU_GROUP,
    MEDM_MENU_UNGROUP,
    MEDM_MENU_ALIGN_LEFT,
    MEDM_MENU_ALIGN_HCENTER,
    MEDM_MENU_ALIGN_RIGHT,
    MEDM_MENU_ALIGN_TOP,
    MEDM_MENU_ALIGN_VCENTER,
    MEDM_MENU_ALIGN_BOTTOM,
    MEDM_MENU_ALIGN_POS_GRID,
    MEDM_MENU_ALIGN_EDGE_GRID,
    MEDM_MENU_SPACE_H,
    MEDM_MENU_SPACE_V,
    MEDM_MENU_CENTER_H,
    MEDM_MENU_CENTER_V,
    MEDM_MENU_CENTER_BOTH,
    MEDM_MENU_ORIENT_H,
    MEDM_MENU_ORIENT_V,
    MEDM_MENU_ORIENT_CW,
    MEDM_MENU_ORIENT_CCW,
    MEDM_MENU_SIZE_SAME,
    MEDM_MENU_SIZE_TEXT,
    MEDM_MENU_SPACE_2D,
    MEDM_MENU_SELECT_DISPLAY,
    MEDM_MENU_FIND_OUTLIERS,
    MEDM_MENU_SUMMARY,
    MEDM_MENU_DISPLAY_LIST,
    MEDM_MENU_MESSAGE_WINDOW,
    MEDM_MENU_STATISTICS_WINDOW,
    MEDM_MENU_TOGGLE_HIDDEN,
    MEDM_MENU_MAIN_WINDOW,
    MEDM_MENU_RETRY_CONNECTIONS,
    MEDM_MENU_PVINFO,
    MEDM_MENU_PVLIMITS,
    MEDM_MENU_PRINT,
    MEDM_MENU_EXPORT_PNG,
    MEDM_MENU_EXEC_CMD,
    MEDM_MENU_CREATE_BASE = 1000
} MedmCanvasMenuAction;

typedef struct {
    DisplayInfo *di;
    MedmCanvasState *state;
    int action;
    DlElement *target;
    char *command;
} MedmCanvasMenuItem;

typedef struct {
    MedmCanvasMenuItem *items;
    int count;
    int capacity;
    DlElement *target;
} MedmCanvasMenuData;

static gboolean medmCanvasMenuUnparentIdle(gpointer data)
{
    GtkWidget *popover = GTK_WIDGET(data);
    if(gtk_widget_get_parent(popover)) {
        gtk_widget_unparent(popover);
    }
    return G_SOURCE_REMOVE;
}

/* Popover menus are manually parented to the drawing area.  They must be
   unparented before a canvas/window is destroyed, otherwise GTK warns that
   GtkDrawingArea still has children and later idle cleanup can touch a
   finalized parent. */
static GList *medmTransientPopovers = NULL;

static void medmTransientPopoverWeakNotify(gpointer data, GObject *where)
{
    UNREFERENCED(data);
    medmTransientPopovers = g_list_remove(medmTransientPopovers, where);
}

void medmGtkRegisterTransientPopover(GtkWidget *popover)
{
    if(!popover) return;
    if(g_object_get_data(G_OBJECT(popover), "medm-transient-popover")) return;
    g_object_set_data(G_OBJECT(popover), "medm-transient-popover",
                      GINT_TO_POINTER(1));
    g_object_weak_ref(G_OBJECT(popover), medmTransientPopoverWeakNotify,
                      NULL);
    medmTransientPopovers = g_list_prepend(medmTransientPopovers, popover);
}

static void medmCloseTransientPopoversForParent(GtkWidget *parent)
{
    GList *l;

    if(!parent) return;
    l = medmTransientPopovers;
    while(l) {
        GList *next = l->next;
        GtkWidget *popover = GTK_WIDGET(l->data);
        if(gtk_widget_get_parent(popover) == parent) {
            if(GTK_IS_POPOVER(popover) && gtk_widget_get_visible(popover)) {
                gtk_popover_popdown(GTK_POPOVER(popover));
            }
            if(gtk_widget_get_parent(popover) == parent) {
                gtk_widget_unparent(popover);
            }
        }
        l = next;
    }
}

static void medmCanvasMenuClosed(GtkWidget *popover, gpointer user_data)
{
    UNREFERENCED(user_data);
    g_idle_add_full(G_PRIORITY_DEFAULT_IDLE,
                    medmCanvasMenuUnparentIdle,
                    g_object_ref(popover), (GDestroyNotify)g_object_unref);
}

static gboolean medmCanvasDeferredClose(gpointer data)
{
    DisplayInfo *di = (DisplayInfo *)data;
    if(di) {
        if(di->shell && GTK_IS_WINDOW(di->shell)) {
            gtk_window_close(GTK_WINDOW(di->shell));
        } else if(di->drawingArea) {
            closeDisplay(di->drawingArea);
        }
    }
    return G_SOURCE_REMOVE;
}

typedef struct {
    DisplayInfo *di;
    GtkWidget *win;
    GtkWidget *spin;
} MedmGridDialogCtx;

static void medmGridDialogOk(GtkButton *button, gpointer user_data)
{
    MedmGridDialogCtx *ctx = (MedmGridDialogCtx *)user_data;
    UNREFERENCED(button);
    if(ctx && ctx->di && ctx->di->grid) {
        int val = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(ctx->spin));
        if(val < 1) val = 1;
        ctx->di->grid->gridSpacing = val;
        medmMarkDisplayBeingEdited(ctx->di);
        medmRequestRedraw(ctx->di);
    }
    if(ctx) gtk_window_destroy(GTK_WINDOW(ctx->win));
}

static void medmGridDialogCancel(GtkButton *button, gpointer user_data)
{
    MedmGridDialogCtx *ctx = (MedmGridDialogCtx *)user_data;
    UNREFERENCED(button);
    if(ctx) gtk_window_destroy(GTK_WINDOW(ctx->win));
}

static gboolean medmGridDialogClose(GtkWindow *window, gpointer user_data)
{
    UNREFERENCED(user_data);
    gtk_window_destroy(window);
    return TRUE;
}

static void medmShowGridSpacingDialog(DisplayInfo *di)
{
    MedmGridDialogCtx *ctx;
    GtkWidget *win, *box, *label, *spin, *btnBox, *cancel, *ok;
    char buf[32];

    if(!di || !di->grid) return;
    ctx = (MedmGridDialogCtx *)calloc(1, sizeof(MedmGridDialogCtx));
    if(!ctx) return;
    ctx->di = di;
    win = medmGtkCreateUtilityWindow("Grid Spacing");
    ctx->win = win;
    g_object_set_data_full(G_OBJECT(win), "medm-grid-ctx", ctx, free);
    gtk_window_set_modal(GTK_WINDOW(win), TRUE);
    if(di->shell && GTK_IS_WINDOW(di->shell)) {
        gtk_window_set_transient_for(GTK_WINDOW(win), GTK_WINDOW(di->shell));
    }
    box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_margin_start(box, 10);
    gtk_widget_set_margin_end(box, 10);
    gtk_widget_set_margin_top(box, 10);
    gtk_widget_set_margin_bottom(box, 10);
    snprintf(buf, sizeof(buf), "Grid spacing (currently %d):",
             di->grid->gridSpacing);
    label = gtk_label_new(buf);
    gtk_widget_set_halign(label, GTK_ALIGN_START);
    gtk_box_append(GTK_BOX(box), label);
    spin = gtk_spin_button_new_with_range(1, 1000, 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(spin), di->grid->gridSpacing);
    ctx->spin = spin;
    gtk_box_append(GTK_BOX(box), spin);
    btnBox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_halign(btnBox, GTK_ALIGN_END);
    cancel = gtk_button_new_with_label("Cancel");
    ok = gtk_button_new_with_label("OK");
    gtk_box_append(GTK_BOX(btnBox), cancel);
    gtk_box_append(GTK_BOX(btnBox), ok);
    gtk_box_append(GTK_BOX(box), btnBox);
    g_signal_connect(cancel, "clicked",
                     G_CALLBACK(medmGridDialogCancel), ctx);
    g_signal_connect(ok, "clicked",
                     G_CALLBACK(medmGridDialogOk), ctx);
    g_signal_connect(win, "close-request",
                     G_CALLBACK(medmGridDialogClose), NULL);
    gtk_window_set_child(GTK_WINDOW(win), box);
    gtk_window_present(GTK_WINDOW(win));
}

void medmShowGridSpacing(void)
{
    if(currentDisplayInfo) medmShowGridSpacingDialog(currentDisplayInfo);
}

static void medmPvInfoPicked(DisplayInfo *di, DlElement *el,
                             const char *pvNames, void *user)
{
    UNREFERENCED(pvNames);
    UNREFERENCED(user);
    if(di && el) medmShowPvInfoDialog(di, el);
}

static void medmPvLimitsPicked(DisplayInfo *di, DlElement *el,
                               const char *pvNames, void *user)
{
    UNREFERENCED(pvNames);
    UNREFERENCED(user);
    if(!di || !el) return;
    if(el->type == DL_StripChart) {
        /* Original popupPvLimits() opens the Strip Chart Data dialog when
           a Strip Chart is picked in execute mode. */
        executeTimeStripChartElement = el;
        popupStripChartDataDialog();
        return;
    }
    if(medmGetElementLimits(el)) {
        medmShowPvLimitsDialog(di, el);
    } else {
        medmPostMsg(1, "pvLimitsDialogCallback: Element does not have limits\n");
        medmShowMessageDialog(di, "PV Limits",
            "PV Limits: Element does not have limits");
    }
}

static void medmCanvasMenuActivate(GSimpleAction *action, GVariant *parameter,
                                   gpointer user_data)
{
    MedmCanvasMenuItem *item = (MedmCanvasMenuItem *)user_data;
    DisplayInfo *di = item ? item->di : NULL;
    MedmCanvasState *state = item ? item->state : NULL;

    UNREFERENCED(action);
    UNREFERENCED(parameter);
    if(!di) return;
    currentDisplayInfo = di;
    if(item->action >= MEDM_MENU_CREATE_BASE) {
        medmGtkSetEditMode(item->action - MEDM_MENU_CREATE_BASE, False);
        return;
    }
    switch(item->action) {
    case MEDM_MENU_REFRESH:
        medmRequestRedraw(di);
        break;
    case MEDM_MENU_CLOSE:
        g_idle_add(medmCanvasDeferredClose, di);
        break;
    case MEDM_MENU_UNDO:
        if(state) medmEditUndo(di, &state->edit);
        break;
    case MEDM_MENU_REDO:
        if(state) medmEditRedo(di, &state->edit);
        break;
    case MEDM_MENU_CUT:
        if(state) medmEditCut(di, &state->edit);
        break;
    case MEDM_MENU_COPY:
        if(state) medmEditCopy(di, &state->edit);
        break;
    case MEDM_MENU_PASTE:
        if(state) medmEditPaste(di, &state->edit);
        break;
    case MEDM_MENU_RAISE:
        if(state) medmEditRaise(di, &state->edit);
        break;
    case MEDM_MENU_LOWER:
        if(state) medmEditLower(di, &state->edit);
        break;
    case MEDM_MENU_UNSELECT:
        if(state) {
            medmEditClearSelection(di, &state->edit);
            if(di->drawingArea) {
                medmEditUpdateCursor(di, &state->edit, di->drawingArea,
                                     -10000.0, -10000.0);
            }
        }
        break;
    case MEDM_MENU_SELECT_ALL:
        if(state) medmEditSelectAll(di, &state->edit);
        break;
    case MEDM_MENU_GRID_ON:
        if(di->grid) {
            di->grid->gridOn = !di->grid->gridOn;
            medmMarkDisplayBeingEdited(di);
            medmRequestRedraw(di);
        }
        break;
    case MEDM_MENU_GRID_SNAP:
        if(di->grid) {
            di->grid->snapToGrid = !di->grid->snapToGrid;
            medmMarkDisplayBeingEdited(di);
            medmRequestRedraw(di);
        }
        break;
    case MEDM_MENU_GRID_SPACING:
        medmShowGridSpacingDialog(di);
        break;
    case MEDM_MENU_SAVE:
        if(di->dlFile) medmSaveDisplay(di, di->dlFile->name, True);
        break;
    case MEDM_MENU_SAVE_AS:
        medmEditSaveAs(di);
        break;
    case MEDM_MENU_GROUP:
        if(state) medmEditGroup(di, &state->edit);
        break;
    case MEDM_MENU_UNGROUP:
        if(state) medmEditUngroup(di, &state->edit);
        break;
    case MEDM_MENU_ALIGN_LEFT:
        if(state) medmEditAlign(di, &state->edit, ALIGN_HORIZ_LEFT);
        break;
    case MEDM_MENU_ALIGN_HCENTER:
        if(state) medmEditAlign(di, &state->edit, ALIGN_HORIZ_CENTER);
        break;
    case MEDM_MENU_ALIGN_RIGHT:
        if(state) medmEditAlign(di, &state->edit, ALIGN_HORIZ_RIGHT);
        break;
    case MEDM_MENU_ALIGN_TOP:
        if(state) medmEditAlign(di, &state->edit, ALIGN_VERT_TOP);
        break;
    case MEDM_MENU_ALIGN_VCENTER:
        if(state) medmEditAlign(di, &state->edit, ALIGN_VERT_CENTER);
        break;
    case MEDM_MENU_ALIGN_BOTTOM:
        if(state) medmEditAlign(di, &state->edit, ALIGN_VERT_BOTTOM);
        break;
    case MEDM_MENU_ALIGN_POS_GRID:
        if(state) medmEditAlignToGrid(di, &state->edit, False);
        break;
    case MEDM_MENU_ALIGN_EDGE_GRID:
        if(state) medmEditAlignToGrid(di, &state->edit, True);
        break;
    case MEDM_MENU_SPACE_H:
        if(state) medmEditSpace(di, &state->edit, SPACE_HORIZ);
        break;
    case MEDM_MENU_SPACE_V:
        if(state) medmEditSpace(di, &state->edit, SPACE_VERT);
        break;
    case MEDM_MENU_CENTER_H:
        if(state) medmEditCenter(di, &state->edit, 0);
        break;
    case MEDM_MENU_CENTER_V:
        if(state) medmEditCenter(di, &state->edit, 1);
        break;
    case MEDM_MENU_CENTER_BOTH:
        if(state) medmEditCenter(di, &state->edit, 2);
        break;
    case MEDM_MENU_ORIENT_H:
        if(state) medmEditOrient(di, &state->edit, ORIENT_HORIZ);
        break;
    case MEDM_MENU_ORIENT_V:
        if(state) medmEditOrient(di, &state->edit, ORIENT_VERT);
        break;
    case MEDM_MENU_ORIENT_CW:
        if(state) medmEditOrient(di, &state->edit, ORIENT_CW);
        break;
    case MEDM_MENU_ORIENT_CCW:
        if(state) medmEditOrient(di, &state->edit, ORIENT_CCW);
        break;
    case MEDM_MENU_SIZE_SAME:
        if(state) medmEditEqualSize(di, &state->edit);
        break;
    case MEDM_MENU_SIZE_TEXT:
        if(state) medmEditSizeText(di, &state->edit);
        break;
    case MEDM_MENU_SPACE_2D:
        if(state) medmEditSpace2D(di, &state->edit);
        break;
    case MEDM_MENU_SELECT_DISPLAY:
        if(state) medmEditSelectDisplay(di, &state->edit);
        break;
    case MEDM_MENU_FIND_OUTLIERS:
        if(state) medmEditFindOutliers(di, &state->edit);
        break;
    case MEDM_MENU_SUMMARY:
        medmEditSummary(di);
        break;
    case MEDM_MENU_DISPLAY_LIST:
        popupDisplayListDlg();
        break;
    case MEDM_MENU_MESSAGE_WINDOW:
        medmShowMessageWindow(True);
        break;
    case MEDM_MENU_STATISTICS_WINDOW:
        medmShowStatisticsWindow();
        break;
    case MEDM_MENU_TOGGLE_HIDDEN:
        markHiddenButtons(di);
        break;
    case MEDM_MENU_MAIN_WINDOW:
        medmMainWindowPresent();
        break;
    case MEDM_MENU_RETRY_CONNECTIONS:
        medmPVRetryConnections();
        medmRequestRedraw(di);
        break;
    case MEDM_MENU_PRINT:
        medmPrintDisplay(di);
        break;
    case MEDM_MENU_EXPORT_PNG:
        medmExportDisplayPngDialog(di);
        break;
    case MEDM_MENU_PVINFO:
        medmGtkStartPvPick(di, medmPvInfoPicked, NULL);
        break;
    case MEDM_MENU_PVLIMITS:
        medmGtkStartPvPick(di, medmPvLimitsPicked, NULL);
        break;
    case MEDM_MENU_EXEC_CMD:
        if(item->command) parseAndExecCommand(di, item->command);
        break;
    default:
        break;
    }
}

static Boolean medmDynamicAttributeHasPv(DlDynamicAttribute *dyn)
{
    int i;
    if(!dyn) return False;
    for(i = 0; i < MAX_CALC_RECORDS; i++) {
        if(dyn->chan[i][0] != '\0') return True;
    }
    return False;
}

static Boolean medmElementHasPv(DlElement *pE)
{
    if(!pE) return False;
    switch(pE->type) {
    case DL_Rectangle: return medmDynamicAttributeHasPv(&pE->structure.rectangle->dynAttr);
    case DL_Oval:      return medmDynamicAttributeHasPv(&pE->structure.oval->dynAttr);
    case DL_Arc:       return medmDynamicAttributeHasPv(&pE->structure.arc->dynAttr);
    case DL_Text:      return medmDynamicAttributeHasPv(&pE->structure.text->dynAttr);
    case DL_Polyline:  return medmDynamicAttributeHasPv(&pE->structure.polyline->dynAttr);
    case DL_Polygon:   return medmDynamicAttributeHasPv(&pE->structure.polygon->dynAttr);
    case DL_Image:     return medmDynamicAttributeHasPv(&pE->structure.image->dynAttr);
    case DL_Composite: return medmDynamicAttributeHasPv(&pE->structure.composite->dynAttr);
    case DL_TextUpdate:return pE->structure.textUpdate->monitor.rdbk[0] != '\0';
    case DL_Bar:       return pE->structure.bar->monitor.rdbk[0] != '\0';
    case DL_Byte:      return pE->structure.byte->monitor.rdbk[0] != '\0';
    case DL_Indicator: return pE->structure.indicator->monitor.rdbk[0] != '\0';
    case DL_Meter:     return pE->structure.meter->monitor.rdbk[0] != '\0';
    case DL_ChoiceButton: return pE->structure.choiceButton->control.ctrl[0] != '\0';
    case DL_Menu:      return pE->structure.menu->control.ctrl[0] != '\0';
    case DL_MessageButton: return pE->structure.messageButton->control.ctrl[0] != '\0';
    case DL_TextEntry: return pE->structure.textEntry->control.ctrl[0] != '\0';
    case DL_Valuator:  return pE->structure.valuator->control.ctrl[0] != '\0';
    case DL_WheelSwitch: return pE->structure.wheelSwitch->control.ctrl[0] != '\0';
    case DL_StripChart: {
        int i;
        for(i = 0; i < MAX_PENS; i++)
            if(pE->structure.stripChart->pen[i].chan[0] != '\0') return True;
        return False;
    }
    case DL_CartesianPlot: {
        DlCartesianPlot *cp = pE->structure.cartesianPlot;
        int i;
        if(cp->trigger[0] || cp->erase[0] || cp->countPvName[0]) return True;
        for(i = 0; i < MAX_TRACES; i++) {
            if(cp->trace[i].xdata[0] || cp->trace[i].ydata[0]) return True;
        }
        return False;
    }
    case DL_RelatedDisplay:
    case DL_ShellCommand:
    default:
        return False;
    }
}

static DlElement *medmFindWidgetElementInList(DisplayInfo *di, DlList *list,
                                              double x, double y)
{
    DlElement *pE;

    if(!list) return NULL;
    pE = list->tail;
    while(pE && pE != list->head) {
        if(!pE->hidden && pE->type != DL_Display) {
            if(pE->type == DL_Composite) {
                if(medmCompositeIsVisible(di, pE)) {
                    DlElement *found = medmFindWidgetElementInList(di,
                        pE->structure.composite->dlElementList, x, y);
                    if(found) return found;
                }
            } else if(ELEMENT_IS_RENDERABLE(pE->type) &&
                      medmEditElementIsWidget(pE)) {
                DlObject *obj = &(pE->structure.composite->object);
                if(x >= obj->x && x < obj->x + (double)obj->width &&
                   y >= obj->y && y < obj->y + (double)obj->height) {
                    return pE;
                }
            }
        }
        pE = pE->prev;
    }
    return NULL;
}

static void medmFindPvBackgroundInList(DisplayInfo *di, DlList *list,
                                       double x, double y,
                                       DlElement **best, long *bestArea)
{
    DlElement *pE;

    if(!list) return;
    pE = list->head ? list->head->next : NULL;
    while(pE) {
        if(!pE->hidden && pE->type != DL_Display) {
            if(pE->type == DL_Composite) {
                if(medmCompositeIsVisible(di, pE)) {
                    medmFindPvBackgroundInList(di,
                        pE->structure.composite->dlElementList,
                        x, y, best, bestArea);
                }
            } else if(ELEMENT_IS_RENDERABLE(pE->type) &&
                      !medmEditElementIsWidget(pE) &&
                      medmElementHasPv(pE)) {
                DlObject *obj = &(pE->structure.composite->object);
                if(x >= obj->x && x < obj->x + (double)obj->width &&
                   y >= obj->y && y < obj->y + (double)obj->height) {
                    long area = (long)obj->width * (long)obj->height;
                    if(!*best || area <= *bestArea) {
                        *best = pE;
                        *bestArea = area;
                    }
                }
            }
        }
        pE = pE->next;
    }
}

static DlElement *medmFindExecuteElementAt(DisplayInfo *di, double x,
                                            double y)
{
    DlElement *best = NULL;
    long bestArea = 0;

    if(!di || !di->dlElementList) return NULL;
    /* Xt widget child windows sit above the drawing-area pixmap in MEDM. */
    best = medmFindWidgetElementInList(di, di->dlElementList, x, y);
    if(best) return best;
    /* Background elements: choose smallest PV-bearing element (last on tie). */
    medmFindPvBackgroundInList(di, di->dlElementList, x, y,
                               &best, &bestArea);
    return best;
}

static void medmPvAppendName(GString *names, const char *pv)
{
    if(!names || !pv || !*pv) return;
    if(names->len > 0) g_string_append_c(names, ' ');
    g_string_append(names, pv);
}

static void medmPvCollectElement(DlElement *el, GString *names)
{
    DlDynamicAttribute *dyn = NULL;
    int i;

    if(!el) return;
    if(el->type == DL_Composite) {
        DlElement *pE;
        if(el->structure.composite && el->structure.composite->dlElementList) {
            pE = FirstDlElement(el->structure.composite->dlElementList);
            while(pE) {
                medmPvCollectElement(pE, names);
                pE = pE->next;
            }
        }
        return;
    }
    switch(el->type) {
    case DL_TextUpdate:
        medmPvAppendName(names, el->structure.textUpdate->monitor.rdbk);
        break;
    case DL_Indicator:
        medmPvAppendName(names, el->structure.indicator->monitor.rdbk);
        break;
    case DL_Meter:
        medmPvAppendName(names, el->structure.meter->monitor.rdbk);
        break;
    case DL_Bar:
        medmPvAppendName(names, el->structure.bar->monitor.rdbk);
        break;
    case DL_Byte:
        medmPvAppendName(names, el->structure.byte->monitor.rdbk);
        break;
    case DL_TextEntry:
        medmPvAppendName(names, el->structure.textEntry->control.ctrl);
        break;
    case DL_Valuator:
        medmPvAppendName(names, el->structure.valuator->control.ctrl);
        break;
    case DL_MessageButton:
        medmPvAppendName(names, el->structure.messageButton->control.ctrl);
        break;
    case DL_ChoiceButton:
        medmPvAppendName(names, el->structure.choiceButton->control.ctrl);
        break;
    case DL_Menu:
        medmPvAppendName(names, el->structure.menu->control.ctrl);
        break;
    case DL_WheelSwitch:
        medmPvAppendName(names, el->structure.wheelSwitch->control.ctrl);
        break;
    case DL_StripChart: {
        int pi;
        for(pi = 0; pi < MAX_PENS; pi++)
            medmPvAppendName(names, el->structure.stripChart->pen[pi].chan);
        break;
    }
    case DL_CartesianPlot: {
        DlCartesianPlot *cp = el->structure.cartesianPlot;
        int ti;
        for(ti = 0; ti < MAX_TRACES; ti++) {
            medmPvAppendName(names, cp->trace[ti].xdata);
            medmPvAppendName(names, cp->trace[ti].ydata);
        }
        medmPvAppendName(names, cp->erase);
        medmPvAppendName(names, cp->trigger);
        if(!isdigit((unsigned char)cp->countPvName[0]))
            medmPvAppendName(names, cp->countPvName);
        break;
    }
    case DL_Rectangle:
        dyn = &el->structure.rectangle->dynAttr; break;
    case DL_Oval:
        dyn = &el->structure.oval->dynAttr; break;
    case DL_Arc:
        dyn = &el->structure.arc->dynAttr; break;
    case DL_Text:
        dyn = &el->structure.text->dynAttr; break;
    case DL_Polyline:
        dyn = &el->structure.polyline->dynAttr; break;
    case DL_Polygon:
        dyn = &el->structure.polygon->dynAttr; break;
    case DL_Image:
        dyn = &el->structure.image->dynAttr; break;
    default:
        break;
    }
    if(dyn) {
        for(i = 0; i < MAX_CALC_RECORDS; i++) {
            medmPvAppendName(names, dyn->chan[i]);
        }
    }
}

static void medmCanvasMenuAddAction(GMenu *section,
                                    GSimpleActionGroup *group,
                                    MedmCanvasMenuData *data,
                                    DisplayInfo *di, MedmCanvasState *state,
                                    const char *label, int action)
{
    char actionName[32], detailedName[48];
    GSimpleAction *act;
    GMenuItem *item;
    int idx;

    if(data->count >= data->capacity) return;
    idx = data->count++;
    snprintf(actionName, sizeof(actionName), "item%d", idx);
    snprintf(detailedName, sizeof(detailedName), "medm.%s", actionName);
    data->items[idx].di = di;
    data->items[idx].state = state;
    data->items[idx].action = action;
    data->items[idx].target = data->target;
    act = g_simple_action_new(actionName, NULL);
    g_signal_connect(act, "activate",
                     G_CALLBACK(medmCanvasMenuActivate), &data->items[idx]);
    g_action_map_add_action(G_ACTION_MAP(group), G_ACTION(act));
    g_object_unref(act);
    item = g_menu_item_new(label, detailedName);
    g_menu_append_item(section, item);
    g_object_unref(item);
}

typedef struct {
    char *label;
    char *command;
} MedmExecListItem;

static MedmExecListItem *medmExecListItems = NULL;
static int medmExecListCount = 0;
static Boolean medmExecListLoaded = FALSE;

/* Parse MEDM_EXEC_LIST once, matching original createExecuteMenu() format:
   colon-separated items of the form "Label;Command". */
static void medmLoadExecList(void)
{
    char *execPath;
    int i, count = 1, itemIndex = 0;
    char *copy, *pitem, *pcolon, *psemi;

    if(medmExecListLoaded) return;
    medmExecListLoaded = TRUE;
    execPath = getenv("MEDM_EXEC_LIST");
    if(!execPath || !execPath[0]) return;
    copy = g_strdup(execPath);
    if(!copy) return;
    for(pcolon = copy; (pcolon = strchr(pcolon, ':')) != NULL; pcolon++) {
        count++;
    }
    medmExecListItems = (MedmExecListItem *)calloc((size_t)count,
                                                   sizeof(MedmExecListItem));
    if(!medmExecListItems) {
        g_free(copy);
        return;
    }
    pitem = copy;
    for(i = 0; i < count; i++) {
        char *next;
        pcolon = strchr(pitem, ':');
        if(pcolon) *pcolon = '\0';
        psemi = strchr(pitem, ';');
        if(!psemi) {
            medmPrintf(1, "\ncreateExecuteMenu: "
                "Missing semi-colon in MEDM_EXEC_LIST item:\n"
                "  %s\n", pitem);
            break;
        }
        *psemi = '\0';
        medmExecListItems[itemIndex].label = g_strdup(pitem);
        medmExecListItems[itemIndex].command = g_strdup(psemi + 1);
        if(medmExecListItems[itemIndex].label &&
           medmExecListItems[itemIndex].command) itemIndex++;
        next = pcolon ? pcolon + 1 : NULL;
        if(!next) break;
        pitem = next;
    }
    medmExecListCount = itemIndex;
    g_free(copy);
}

static void medmCanvasMenuAddExecAction(GMenu *section,
                                        GSimpleActionGroup *group,
                                        MedmCanvasMenuData *data,
                                        DisplayInfo *di,
                                        MedmCanvasState *state,
                                        const char *label,
                                        const char *command)
{
    char actionName[32], detailedName[48];
    GSimpleAction *act;
    GMenuItem *item;
    int idx;

    if(!label || !command || data->count >= data->capacity) return;
    idx = data->count++;
    snprintf(actionName, sizeof(actionName), "item%d", idx);
    snprintf(detailedName, sizeof(detailedName), "medm.%s", actionName);
    data->items[idx].di = di;
    data->items[idx].state = state;
    data->items[idx].action = MEDM_MENU_EXEC_CMD;
    data->items[idx].target = data->target;
    data->items[idx].command = (char *)command;
    act = g_simple_action_new(actionName, NULL);
    g_signal_connect(act, "activate",
                     G_CALLBACK(medmCanvasMenuActivate), &data->items[idx]);
    g_action_map_add_action(G_ACTION_MAP(group), G_ACTION(act));
    g_object_unref(act);
    item = g_menu_item_new(label, detailedName);
    g_menu_append_item(section, item);
    g_object_unref(item);
}

static void medmCanvasMenuAddSection(GMenu *menu, GMenu *section)
{
    g_menu_append_section(menu, NULL, G_MENU_MODEL(section));
    g_object_unref(section);
}

static void medmCanvasMenuAddSubmenu(GMenu *section, const char *label,
                                     GMenu *submenu)
{
    GMenuItem *item = g_menu_item_new_submenu(label, G_MENU_MODEL(submenu));
    g_menu_append_item(section, item);
    g_object_unref(item);
    g_object_unref(submenu);
}

static void medmCanvasRightClick(GtkGestureClick *gesture, int n_press,
                                 double x, double y, gpointer user_data)
{
    MedmCanvasState *state = (MedmCanvasState *)user_data;
    DisplayInfo *di = state ? state->di : NULL;
    GMenu *menu, *section;
    GSimpleActionGroup *group;
    MedmCanvasMenuData *data;
    GtkWidget *popover;
    GdkRectangle rect;

    UNREFERENCED(gesture);
    UNREFERENCED(n_press);
    if(!di || !di->drawingArea) return;
    if(state->pickActive) return;
    currentDisplayInfo = di;

    menu = g_menu_new();
    group = g_simple_action_group_new();
    data = (MedmCanvasMenuData *)calloc(1, sizeof(MedmCanvasMenuData));
    if(!data) {
        g_object_unref(group);
        g_object_unref(menu);
        return;
    }
    data->capacity = 80;
    data->target = medmFindExecuteElementAt(di, x, y);
    if(di->traversalMode == DL_EXECUTE && data->target &&
       data->target->type == DL_Valuator) {
        /* Original Button3 on a Valuator opens its value/precision
           keyboard-entry dialog instead of the canvas popup menu. */
        medmShowValuatorKeyboardDialog(di, data->target);
        free(data);
        g_object_unref(group);
        g_object_unref(menu);
        return;
    }
    if(di->traversalMode == DL_EXECUTE && data->target &&
       data->target->type == DL_CartesianPlot) {
        /* Original Button3 on a Cartesian Plot opens the plot axis dialog. */
        MedmCartesianPlot *pcp =
            (MedmCartesianPlot *)data->target->data;
        if(pcp && pcp->plot) {
            medmSetExecuteCartesianPlotElement(data->target);
            popupCartesianPlotAxisDialog(True);
        }
        free(data);
        g_object_unref(group);
        g_object_unref(menu);
        return;
    }
    data->items = (MedmCanvasMenuItem *)calloc((size_t)data->capacity,
                                               sizeof(MedmCanvasMenuItem));
    if(!data->items) {
        free(data);
        g_object_unref(group);
        g_object_unref(menu);
        return;
    }

    if(di->traversalMode == DL_EDIT) {
        {
            GMenu *objMenu = g_menu_new();
            GMenu *sub = g_menu_new();
            medmCanvasMenuAddAction(sub, group, data, di, state,
                "Text", MEDM_MENU_CREATE_BASE + DL_Text);
            medmCanvasMenuAddAction(sub, group, data, di, state,
                "Rectangle", MEDM_MENU_CREATE_BASE + DL_Rectangle);
            medmCanvasMenuAddAction(sub, group, data, di, state,
                "Line", MEDM_MENU_CREATE_BASE + DL_Line);
            medmCanvasMenuAddAction(sub, group, data, di, state,
                "Polygon", MEDM_MENU_CREATE_BASE + DL_Polygon);
            medmCanvasMenuAddAction(sub, group, data, di, state,
                "Polyline", MEDM_MENU_CREATE_BASE + DL_Polyline);
            medmCanvasMenuAddAction(sub, group, data, di, state,
                "Oval", MEDM_MENU_CREATE_BASE + DL_Oval);
            medmCanvasMenuAddAction(sub, group, data, di, state,
                "Arc", MEDM_MENU_CREATE_BASE + DL_Arc);
            medmCanvasMenuAddAction(sub, group, data, di, state,
                "Image", MEDM_MENU_CREATE_BASE + DL_Image);
            medmCanvasMenuAddSubmenu(objMenu, "Graphics", sub);

            sub = g_menu_new();
            medmCanvasMenuAddAction(sub, group, data, di, state,
                "Text Monitor", MEDM_MENU_CREATE_BASE + DL_TextUpdate);
            medmCanvasMenuAddAction(sub, group, data, di, state,
                "Meter", MEDM_MENU_CREATE_BASE + DL_Meter);
            medmCanvasMenuAddAction(sub, group, data, di, state,
                "Bar Monitor", MEDM_MENU_CREATE_BASE + DL_Bar);
            medmCanvasMenuAddAction(sub, group, data, di, state,
                "Byte Monitor", MEDM_MENU_CREATE_BASE + DL_Byte);
            medmCanvasMenuAddAction(sub, group, data, di, state,
                "Scale Monitor", MEDM_MENU_CREATE_BASE + DL_Indicator);
            medmCanvasMenuAddSubmenu(objMenu, "Monitors", sub);

            sub = g_menu_new();
            medmCanvasMenuAddAction(sub, group, data, di, state,
                "Text Entry", MEDM_MENU_CREATE_BASE + DL_TextEntry);
            medmCanvasMenuAddAction(sub, group, data, di, state,
                "Choice Button", MEDM_MENU_CREATE_BASE + DL_ChoiceButton);
            medmCanvasMenuAddAction(sub, group, data, di, state,
                "Menu", MEDM_MENU_CREATE_BASE + DL_Menu);
            medmCanvasMenuAddAction(sub, group, data, di, state,
                "Slider", MEDM_MENU_CREATE_BASE + DL_Valuator);
            medmCanvasMenuAddAction(sub, group, data, di, state,
                "Message Button", MEDM_MENU_CREATE_BASE + DL_MessageButton);
            medmCanvasMenuAddAction(sub, group, data, di, state,
                "Related Display", MEDM_MENU_CREATE_BASE + DL_RelatedDisplay);
            medmCanvasMenuAddAction(sub, group, data, di, state,
                "Shell Command", MEDM_MENU_CREATE_BASE + DL_ShellCommand);
            medmCanvasMenuAddAction(sub, group, data, di, state,
                "Wheel Switch", MEDM_MENU_CREATE_BASE + DL_WheelSwitch);
            medmCanvasMenuAddSubmenu(objMenu, "Controllers", sub);

            section = g_menu_new();
            medmCanvasMenuAddSubmenu(section, "Object", objMenu);
        }
        medmCanvasMenuAddAction(section, group, data, di, state,
                                "Undo", MEDM_MENU_UNDO);
        medmCanvasMenuAddAction(section, group, data, di, state,
                                "Redo", MEDM_MENU_REDO);
        medmCanvasMenuAddSection(menu, section);

        section = g_menu_new();
        medmCanvasMenuAddAction(section, group, data, di, state,
                                "Cut", MEDM_MENU_CUT);
        medmCanvasMenuAddAction(section, group, data, di, state,
                                "Copy", MEDM_MENU_COPY);
        medmCanvasMenuAddAction(section, group, data, di, state,
                                "Paste", MEDM_MENU_PASTE);
        medmCanvasMenuAddSection(menu, section);

        section = g_menu_new();
        medmCanvasMenuAddAction(section, group, data, di, state,
                                "Raise", MEDM_MENU_RAISE);
        medmCanvasMenuAddAction(section, group, data, di, state,
                                "Lower", MEDM_MENU_LOWER);
        medmCanvasMenuAddSection(menu, section);

        section = g_menu_new();
        medmCanvasMenuAddAction(section, group, data, di, state,
                                "Group", MEDM_MENU_GROUP);
        medmCanvasMenuAddAction(section, group, data, di, state,
                                "Ungroup", MEDM_MENU_UNGROUP);
        medmCanvasMenuAddSection(menu, section);

        section = g_menu_new();
        {
            GMenu *sub = g_menu_new();
            medmCanvasMenuAddAction(sub, group, data, di, state,
                                    "Left", MEDM_MENU_ALIGN_LEFT);
            medmCanvasMenuAddAction(sub, group, data, di, state,
                                    "Horizontal Center", MEDM_MENU_ALIGN_HCENTER);
            medmCanvasMenuAddAction(sub, group, data, di, state,
                                    "Right", MEDM_MENU_ALIGN_RIGHT);
            medmCanvasMenuAddAction(sub, group, data, di, state,
                                    "Top", MEDM_MENU_ALIGN_TOP);
            medmCanvasMenuAddAction(sub, group, data, di, state,
                                    "Vertical Center", MEDM_MENU_ALIGN_VCENTER);
            medmCanvasMenuAddAction(sub, group, data, di, state,
                                    "Bottom", MEDM_MENU_ALIGN_BOTTOM);
            medmCanvasMenuAddAction(sub, group, data, di, state,
                                    "Position to Grid", MEDM_MENU_ALIGN_POS_GRID);
            medmCanvasMenuAddAction(sub, group, data, di, state,
                                    "Edges to Grid", MEDM_MENU_ALIGN_EDGE_GRID);
            medmCanvasMenuAddSubmenu(section, "Align", sub);
        }
        {
            GMenu *sub = g_menu_new();
            medmCanvasMenuAddAction(sub, group, data, di, state,
                                    "Horizontal", MEDM_MENU_SPACE_H);
            medmCanvasMenuAddAction(sub, group, data, di, state,
                                    "Vertical", MEDM_MENU_SPACE_V);
            medmCanvasMenuAddAction(sub, group, data, di, state,
                                    "2-D", MEDM_MENU_SPACE_2D);
            medmCanvasMenuAddSubmenu(section, "Space Evenly", sub);
        }
        {
            GMenu *sub = g_menu_new();
            medmCanvasMenuAddAction(sub, group, data, di, state,
                                    "Horizontally in Display", MEDM_MENU_CENTER_H);
            medmCanvasMenuAddAction(sub, group, data, di, state,
                                    "Vertically in Display", MEDM_MENU_CENTER_V);
            medmCanvasMenuAddAction(sub, group, data, di, state,
                                    "Both", MEDM_MENU_CENTER_BOTH);
            medmCanvasMenuAddSubmenu(section, "Center", sub);
        }
        {
            GMenu *sub = g_menu_new();
            medmCanvasMenuAddAction(sub, group, data, di, state,
                                    "Flip Horizontally", MEDM_MENU_ORIENT_H);
            medmCanvasMenuAddAction(sub, group, data, di, state,
                                    "Flip Vertically", MEDM_MENU_ORIENT_V);
            medmCanvasMenuAddAction(sub, group, data, di, state,
                                    "Rotate Clockwise", MEDM_MENU_ORIENT_CW);
            medmCanvasMenuAddAction(sub, group, data, di, state,
                                    "Rotate Counterclockwise", MEDM_MENU_ORIENT_CCW);
            medmCanvasMenuAddSubmenu(section, "Orient", sub);
        }
        {
            GMenu *sub = g_menu_new();
            medmCanvasMenuAddAction(sub, group, data, di, state,
                                    "Same Size", MEDM_MENU_SIZE_SAME);
            medmCanvasMenuAddAction(sub, group, data, di, state,
                                    "Text to Contents", MEDM_MENU_SIZE_TEXT);
            medmCanvasMenuAddSubmenu(section, "Size", sub);
        }
        {
            GMenu *sub = g_menu_new();
            medmCanvasMenuAddAction(sub, group, data, di, state,
                                    "Toggle Show Grid", MEDM_MENU_GRID_ON);
            medmCanvasMenuAddAction(sub, group, data, di, state,
                                    "Toggle Snap To Grid", MEDM_MENU_GRID_SNAP);
            medmCanvasMenuAddAction(sub, group, data, di, state,
                                    "Grid Spacing...", MEDM_MENU_GRID_SPACING);
            medmCanvasMenuAddSubmenu(section, "Grid", sub);
        }
        medmCanvasMenuAddSection(menu, section);

        section = g_menu_new();
        medmCanvasMenuAddAction(section, group, data, di, state,
                                "Unselect", MEDM_MENU_UNSELECT);
        medmCanvasMenuAddAction(section, group, data, di, state,
                                "Select All", MEDM_MENU_SELECT_ALL);
        medmCanvasMenuAddAction(section, group, data, di, state,
                                "Select Display", MEDM_MENU_SELECT_DISPLAY);
        medmCanvasMenuAddSection(menu, section);

        section = g_menu_new();
        medmCanvasMenuAddAction(section, group, data, di, state,
                                "Find Outliers", MEDM_MENU_FIND_OUTLIERS);
        medmCanvasMenuAddAction(section, group, data, di, state,
                                "Refresh", MEDM_MENU_REFRESH);
        medmCanvasMenuAddAction(section, group, data, di, state,
                                "Edit Summary...", MEDM_MENU_SUMMARY);
        medmCanvasMenuAddSection(menu, section);
    } else {
        /* PV Info and PV Limits start a mouse picker, so they do not depend
           on the widget under the cursor at menu-open time. */
        section = g_menu_new();
        medmCanvasMenuAddAction(section, group, data, di, state,
                                "PV Info", MEDM_MENU_PVINFO);
        medmCanvasMenuAddAction(section, group, data, di, state,
                                "PV Limits", MEDM_MENU_PVLIMITS);
        medmCanvasMenuAddSection(menu, section);

        section = g_menu_new();
        medmCanvasMenuAddAction(section, group, data, di, state,
                                "Print", MEDM_MENU_PRINT);
        medmCanvasMenuAddAction(section, group, data, di, state,
                                "Export PNG...", MEDM_MENU_EXPORT_PNG);
        medmCanvasMenuAddAction(section, group, data, di, state,
                                "Message Window...", MEDM_MENU_MESSAGE_WINDOW);
        medmCanvasMenuAddAction(section, group, data, di, state,
                                "Statistics Window...",
                                MEDM_MENU_STATISTICS_WINDOW);
        medmCanvasMenuAddAction(section, group, data, di, state,
                                "Display List...", MEDM_MENU_DISPLAY_LIST);
        medmCanvasMenuAddAction(section, group, data, di, state,
                                "Toggle Hidden Button Markers",
                                MEDM_MENU_TOGGLE_HIDDEN);
        medmCanvasMenuAddAction(section, group, data, di, state,
                                "Main Window", MEDM_MENU_MAIN_WINDOW);
        medmCanvasMenuAddAction(section, group, data, di, state,
                                "Retry Connections",
                                MEDM_MENU_RETRY_CONNECTIONS);
        medmLoadExecList();
        if(medmExecListCount > 0) {
            GMenu *execMenu = g_menu_new();
            int ei;
            for(ei = 0; ei < medmExecListCount; ei++) {
                medmCanvasMenuAddExecAction(execMenu, group, data, di, state,
                    medmExecListItems[ei].label,
                    medmExecListItems[ei].command);
            }
            medmCanvasMenuAddSubmenu(section, "Execute", execMenu);
        }
        medmCanvasMenuAddAction(section, group, data, di, state,
                                "Refresh", MEDM_MENU_REFRESH);
        medmCanvasMenuAddAction(section, group, data, di, state,
                                "Close", MEDM_MENU_CLOSE);
        medmCanvasMenuAddSection(menu, section);
    }

    popover = gtk_popover_menu_new_from_model(G_MENU_MODEL(menu));
    g_object_unref(menu);
    g_object_set_data_full(G_OBJECT(popover), "medm-action-group", group,
                           (GDestroyNotify)g_object_unref);
    g_object_set_data_full(G_OBJECT(popover), "medm-menu-data", data,
                           (GDestroyNotify)free);
    gtk_widget_insert_action_group(popover, "medm", G_ACTION_GROUP(group));
    gtk_popover_set_has_arrow(GTK_POPOVER(popover), FALSE);
    gtk_widget_set_parent(popover, di->drawingArea);
    medmGtkRegisterTransientPopover(popover);
    g_signal_connect(popover, "closed",
                     G_CALLBACK(medmCanvasMenuClosed), NULL);
    rect.x = (int)x;
    rect.y = (int)y;
    rect.width = 1;
    rect.height = 1;
    gtk_popover_set_pointing_to(GTK_POPOVER(popover), &rect);
    gtk_popover_set_position(GTK_POPOVER(popover), GTK_POS_BOTTOM);
    gtk_popover_popup(GTK_POPOVER(popover));
}

void medmShowMessageDialog(DisplayInfo *di, const char *title,
                           const char *text)
{
    GtkWidget *win, *box, *label, *ok;

    win = medmGtkCreateUtilityWindow(title ? title : "MEDM");
    if(di && di->shell && GTK_IS_WINDOW(di->shell)) {
        gtk_window_set_transient_for(GTK_WINDOW(win), GTK_WINDOW(di->shell));
    }
    box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_margin_start(box, 10);
    gtk_widget_set_margin_end(box, 10);
    gtk_widget_set_margin_top(box, 10);
    gtk_widget_set_margin_bottom(box, 10);
    label = gtk_label_new(text ? text : "");
    gtk_label_set_xalign(GTK_LABEL(label), 0.0);
    gtk_label_set_selectable(GTK_LABEL(label), TRUE);
    gtk_box_append(GTK_BOX(box), label);
    ok = gtk_button_new_with_label("OK");
    gtk_widget_set_halign(ok, GTK_ALIGN_END);
    g_signal_connect_swapped(ok, "clicked",
                             G_CALLBACK(gtk_window_destroy), win);
    gtk_box_append(GTK_BOX(box), ok);
    gtk_window_set_child(GTK_WINDOW(win), box);
    gtk_window_present(GTK_WINDOW(win));
}

typedef struct {
    GMainLoop *loop;
    int result;
} MedmQuestionState;

static void medmQuestionButton(GtkButton *button, gpointer user_data)
{
    MedmQuestionState *state = (MedmQuestionState *)user_data;
    UNREFERENCED(button);
    if(state) {
        state->result = GPOINTER_TO_INT(g_object_get_data(
            G_OBJECT(button), "medm-question-result"));
        if(state->loop) g_main_loop_quit(state->loop);
    }
}

static gboolean medmQuestionCloseRequest(GtkWindow *window, gpointer user_data)
{
    MedmQuestionState *state = (MedmQuestionState *)user_data;
    UNREFERENCED(window);
    if(state) {
        state->result = 2;
        if(state->loop) g_main_loop_quit(state->loop);
    }
    return TRUE;
}

int medmGtkQuestionDialog(DisplayInfo *di, const char *message,
                          const char *okBtn, const char *cancelBtn,
                          const char *helpBtn)
{
    GtkWidget *win, *box, *label, *btnBox, *button;
    MedmQuestionState state;
    struct {
        const char *label;
        int result;
    } buttons[3];
    int nButtons = 0, i, result;

    win = medmGtkCreateUtilityWindow("MEDM");
    if(di && di->shell && GTK_IS_WINDOW(di->shell)) {
        gtk_window_set_transient_for(GTK_WINDOW(win), GTK_WINDOW(di->shell));
    }
    gtk_window_set_modal(GTK_WINDOW(win), TRUE);
    box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_margin_start(box, 10);
    gtk_widget_set_margin_end(box, 10);
    gtk_widget_set_margin_top(box, 10);
    gtk_widget_set_margin_bottom(box, 10);
    label = gtk_label_new(message ? message : "");
    gtk_label_set_xalign(GTK_LABEL(label), 0.0);
    gtk_label_set_selectable(GTK_LABEL(label), TRUE);
    gtk_box_append(GTK_BOX(box), label);
    btnBox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_halign(btnBox, GTK_ALIGN_END);
    if(okBtn) {
        buttons[nButtons].label = okBtn;
        buttons[nButtons].result = 1;
        nButtons++;
    }
    if(cancelBtn) {
        buttons[nButtons].label = cancelBtn;
        buttons[nButtons].result = 2;
        nButtons++;
    }
    if(helpBtn) {
        buttons[nButtons].label = helpBtn;
        buttons[nButtons].result = 3;
        nButtons++;
    }
    if(nButtons == 0) {
        buttons[0].label = "OK";
        buttons[0].result = 1;
        nButtons = 1;
    }
    state.loop = g_main_loop_new(NULL, FALSE);
    state.result = 2;
    for(i = 0; i < nButtons; i++) {
        button = gtk_button_new_with_label(buttons[i].label);
        g_object_set_data(G_OBJECT(button), "medm-question-result",
                          GINT_TO_POINTER(buttons[i].result));
        g_signal_connect(button, "clicked",
                         G_CALLBACK(medmQuestionButton), &state);
        gtk_box_append(GTK_BOX(btnBox), button);
    }
    gtk_box_append(GTK_BOX(box), btnBox);
    g_object_set_data(G_OBJECT(win), "medm-question-state", &state);
    g_signal_connect(win, "close-request",
                     G_CALLBACK(medmQuestionCloseRequest), &state);
    gtk_window_set_child(GTK_WINDOW(win), box);
    gtk_window_present(GTK_WINDOW(win));
    if(state.loop) {
        g_main_loop_run(state.loop);
        g_main_loop_unref(state.loop);
    }
    result = state.result;
    g_object_set_data(G_OBJECT(win), "medm-question-state", NULL);
    g_signal_handlers_disconnect_by_func(win,
        G_CALLBACK(medmQuestionCloseRequest), &state);
    if(GTK_IS_WINDOW(win)) gtk_window_destroy(GTK_WINDOW(win));
    return result;
}

static void medmDisplayWindowActiveCb(GtkWindow *window, GParamSpec *pspec,
                                      gpointer user_data)
{
    DisplayInfo *di = (DisplayInfo *)user_data;
    UNREFERENCED(pspec);
    if(di && window && gtk_window_is_active(window)) {
        currentDisplayInfo = di;
    }
}

static gboolean medmCanvasCloseRequest(GtkWindow *window, gpointer user_data)
{
    DisplayInfo *di = (DisplayInfo *)user_data;

    UNREFERENCED(window);
    if(!di) return TRUE;
    /* Match original closeDisplay(): the single Yes/No/Cancel prompt
       ("Save before closing display :") is handled inside closeDisplay.
       No/Discard must proceed directly to closing without an extra prompt. */
    if(di->drawingArea) {
        closeDisplay(di->drawingArea);
    } else {
        if(di == currentDisplayInfo) currentDisplayInfo = NULL;
        dmRemoveDisplayInfo(di);
        medmMainWindowSyncMode();
    }
    return TRUE; /* closeDisplay/dmRemoveDisplayInfo destroyed the window */
}

/* ------------------------------------------------------------------ */
/* Controller interaction on the display canvas                       */
/* ------------------------------------------------------------------ */
static GdkModifierType medmGestureModifiers(GtkGesture *gesture)
{
    GdkEvent *event = gtk_event_controller_get_current_event(
        GTK_EVENT_CONTROLLER(gesture));
    if(event) return gdk_event_get_modifier_state(event);
    return 0;
}

static DlElement *medmFindControllerInList(DisplayInfo *di, DlList *list,
                                           double x, double y)
{
    DlElement *pE;

    if(!list) return NULL;
    pE = list->tail;
    while(pE && pE != list->head) {
        if(!pE->hidden && pE->type != DL_Display) {
            if(pE->type == DL_Composite) {
                if(medmCompositeIsVisible(di, pE)) {
                    DlElement *found = medmFindControllerInList(di,
                        pE->structure.composite->dlElementList, x, y);
                    if(found) return found;
                }
            } else if(ELEMENT_IS_CONTROLLER(pE->type)) {
                DlObject *obj = &(pE->structure.composite->object);
                if(x >= obj->x && x < obj->x + (double)obj->width &&
                   y >= obj->y && y < obj->y + (double)obj->height) {
                    return pE;
                }
            }
        }
        pE = pE->prev;
    }
    return NULL;
}

static DlElement *medmFindControllerAt(DisplayInfo *di, double x, double y)
{
    if(!di || !di->dlElementList) return NULL;
    return medmFindControllerInList(di, di->dlElementList, x, y);
}

static void medmEntryHide(MedmCanvasState *state)
{
    if(!state) return;
    if(state->entry) gtk_widget_set_visible(state->entry, FALSE);
    state->entryElement = NULL;
}

static void medmEntryFocusLeave(GtkEventControllerFocus *controller,
                                gpointer user_data)
{
    MedmCanvasState *state = (MedmCanvasState *)user_data;
    UNREFERENCED(controller);
    if(state && state->entryElement) {
        /* Original loses focus by discarding uncommitted input and
           restoring the value from the record. */
        medmEntryHide(state);
        if(state->di) medmRequestRedraw(state->di);
    }
}

static void medmSetWheelTarget(MedmCanvasState *state, DisplayInfo *di,
                               DlElement *el)
{
    if(!state) return;
    if(state->wheelTarget && state->wheelTarget != el && state->di) {
        medmWheelSwitchSetFocus(state->di, state->wheelTarget, False);
    }
    state->wheelTarget = (el && el->type == DL_WheelSwitch) ? el : NULL;
    if(state->wheelTarget && state->di) {
        medmWheelSwitchSetFocus(state->di, state->wheelTarget, True);
    }
    UNREFERENCED(di);
}

static void medmEntryActivateCb(GtkEntry *entry, gpointer user_data)
{
    MedmCanvasState *state = (MedmCanvasState *)user_data;
    if(state && state->entryElement) {
        medmTextEntryCommit(state->entryElement,
                            gtk_editable_get_text(GTK_EDITABLE(entry)));
    }
    medmEntryHide(state);
}

static gboolean medmEntryKeyPressed(GtkEventControllerKey *controller,
                                    guint keyval, guint keycode,
                                    GdkModifierType modifiers, gpointer user_data)
{
    MedmCanvasState *state = (MedmCanvasState *)user_data;
    UNREFERENCED(controller);
    UNREFERENCED(keycode);
    UNREFERENCED(modifiers);
    if(keyval == GDK_KEY_Escape) {
        medmEntryHide(state);
        return TRUE;
    }
    return FALSE;
}

static void medmEntryShow(MedmCanvasState *state, DlElement *el)
{
    DlObject *obj;
    char buf[MAX_TOKEN_LENGTH];
    char css[512];
    Pixel fg = MEDM_RGB(0,0,0), bg = MEDM_RGB(255,255,255);
    int fontSize;

    if(!state || !el || !state->overlay) return;
    if(!state->entry) {
        GtkEventController *keyctl;
        state->entry = gtk_entry_new();
        gtk_editable_set_width_chars(GTK_EDITABLE(state->entry), 1);
        gtk_editable_set_max_width_chars(GTK_EDITABLE(state->entry), 1);
        gtk_widget_add_css_class(state->entry, "medm-text-entry");
        gtk_overlay_add_overlay(GTK_OVERLAY(state->overlay), state->entry);
        gtk_widget_set_halign(state->entry, GTK_ALIGN_START);
        gtk_widget_set_valign(state->entry, GTK_ALIGN_START);
        g_signal_connect(state->entry, "activate",
                         G_CALLBACK(medmEntryActivateCb), state);
        keyctl = gtk_event_controller_key_new();
        gtk_event_controller_set_propagation_phase(keyctl, GTK_PHASE_CAPTURE);
        g_signal_connect(keyctl, "key-pressed",
                         G_CALLBACK(medmEntryKeyPressed), state);
        gtk_widget_add_controller(state->entry, keyctl);
        {
            GtkEventController *focus = gtk_event_controller_focus_new();
            g_signal_connect(focus, "leave",
                             G_CALLBACK(medmEntryFocusLeave), state);
            gtk_widget_add_controller(state->entry, focus);
        }
    }
    obj = &(el->structure.composite->object);
    if(state->di && state->di->colormap && el->type == DL_TextEntry) {
        DlTextEntry *te = el->structure.textEntry;
        fg = state->di->colormap[te->control.clr];
        bg = state->di->colormap[te->control.bclr];
    }
    if(!state->entryCss) {
        state->entryCss = gtk_css_provider_new();
    }
    fontSize = (int)(obj->height * 0.75);
    if(fontSize < 6) fontSize = 6;
    snprintf(css, sizeof(css),
        "entry.medm-text-entry {"
        " background-color: #%06x;"
        " color: #%06x;"
        " background-image: none;"
        " border: 1px solid #%06x;"
        " border-radius: 0;"
        " box-shadow: none;"
        " padding: 0px 2px;"
        " margin: 0px;"
        " min-height: 0px;"
        " min-width: 0px;"
        " font-size: %dpx;"
        "}",
        (unsigned int)bg, (unsigned int)fg, (unsigned int)fg, fontSize);
    medmCssProviderLoadFromString(state->entryCss, css);
    if(!state->entryCssAdded && state->entry) {
        GdkDisplay *display = gtk_widget_get_display(state->entry);
        if(display) {
            gtk_style_context_add_provider_for_display(display,
                GTK_STYLE_PROVIDER(state->entryCss),
                GTK_STYLE_PROVIDER_PRIORITY_USER);
            state->entryCssAdded = TRUE;
        }
    }
    medmTextEntryGetText(el, buf, sizeof(buf));
    gtk_editable_set_text(GTK_EDITABLE(state->entry), buf);
    gtk_widget_set_margin_start(state->entry, (int)obj->x);
    gtk_widget_set_margin_top(state->entry, (int)obj->y);
    gtk_widget_set_size_request(state->entry, (int)obj->width,
                                (int)obj->height);
    state->entryElement = el;
    gtk_widget_set_visible(state->entry, TRUE);
    gtk_widget_grab_focus(state->entry);
}

static void medmCanvasButtonPress(GtkGestureClick *gesture, int n_press,
                                  double x, double y, gpointer user_data)
{
    MedmCanvasState *state = (MedmCanvasState *)user_data;
    DisplayInfo *di;
    DlElement *el;
    GdkModifierType mods;
    GtkWidget *widget;

    if(!state) return;
    di = state->di;
    if(!di) return;
    widget = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(gesture));
    mods = medmGestureModifiers(GTK_GESTURE(gesture));

    if(state->pickActive) {
        if(di->traversalMode == DL_EXECUTE) {
            DlElement *picked = medmFindExecuteElementAt(di, x, y);
            medmFinishPvPick(state, di, picked, widget);
        } else {
            state->pickActive = False;
            state->pickCallback = NULL;
            state->pickUser = NULL;
        }
        return;
    }

    if(di->traversalMode == DL_EDIT) {
        currentDisplayInfo = di;
        if(di->shell && !gtk_window_is_active(GTK_WINDOW(di->shell))) {
            gtk_window_present(GTK_WINDOW(di->shell));
        }
        if(widget && gtk_widget_get_focusable(widget)) {
            gtk_widget_grab_focus(widget);
        }
        medmEditButtonPress(di, &state->edit, x, y, 1, n_press, mods,
                            widget ? gtk_widget_get_width(widget) : 0,
                            widget ? gtk_widget_get_height(widget) : 0);
        medmEditUpdateCursor(di, &state->edit, widget, x, y);
        return;
    }

    currentDisplayInfo = di;
    if(state->entryElement) {
        /* Original only writes on Enter/activate; losing focus by clicking
           elsewhere discards the uncommitted text and reverts to PV value. */
        medmEntryHide(state);
        medmRequestRedraw(di);
    }
    el = medmFindControllerAt(di, x, y);
    if(el) {
        state->valuatorTarget = (el->type == DL_Valuator) ? el : NULL;
    }
    medmSetExecuteCursor(state, widget,
        medmExecuteCursorNameForElement(el));
    if(!el) {
        medmSetWheelTarget(state, di, NULL);
        return;
    }
    if(!medmControllerCanInteract(el)) {
        medmSetWheelTarget(state, di, NULL);
        return;
    }
    if(el->type == DL_TextEntry) {
        medmSetWheelTarget(state, di, NULL);
        if(!medmControllerCanInteract(el)) return;
        /* Read-only text entries keep the forbidden cursor and do not
           open an input field; writable entries open the GtkEntry overlay. */
        if(!medmControllerCanWrite(el)) return;
        medmEntryShow(state, el);
        return;
    }
    if(el->type == DL_WheelSwitch) {
        medmSetWheelTarget(state, di, NULL);
        if(!medmControllerCanInteract(el)) return;
        medmSetWheelTarget(state, di, el);
        if(widget && gtk_widget_get_focusable(widget)) {
            gtk_widget_grab_focus(widget);
        }
    } else {
        medmSetWheelTarget(state, di, NULL);
    }
    state->captured = el;
    medmControllerButtonPress(di, el, x, y, 1, mods);
}

static void medmCanvasButtonRelease(GtkGestureClick *gesture, int n_press,
                                    double x, double y, gpointer user_data)
{
    MedmCanvasState *state = (MedmCanvasState *)user_data;
    GdkModifierType mods;
    GtkWidget *widget;

    UNREFERENCED(n_press);
    if(!state || !state->di) return;
    widget = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(gesture));
    mods = medmGestureModifiers(GTK_GESTURE(gesture));
    if(state->di->traversalMode == DL_EDIT) {
        medmEditButtonRelease(state->di, &state->edit, x, y, 1, mods,
                              widget ? gtk_widget_get_width(widget) : 0,
                              widget ? gtk_widget_get_height(widget) : 0);
        medmEditUpdateCursor(state->di, &state->edit, widget, x, y);
        medmResourcePaletteRefresh();
        return;
    }
    if(!state->captured) return;
    {
        /* The release callback may replace/destroy this display; clear the
           captured element before invoking it so no state pointer is used
           after the callback returns. */
        DlElement *captured = state->captured;
        state->captured = NULL;
        medmControllerButtonRelease(state->di, captured, x, y, 1, mods);
    }
}

/* ------------------------------------------------------------------ */
/* Execute-mode middle-button drag/drop (original actions.c StartDrag) */
/* ------------------------------------------------------------------ */
#define MEDM_DRAG_FONT 6
#define MEDM_DRAG_X_SHIFT 8
#define MEDM_DRAG_MARGIN 2

static void medmSetClipboardNames(GtkWidget *widget, const char *text)
{
    GdkClipboard *clip;
    if(!widget || !text) return;
    clip = gdk_display_get_clipboard(gtk_widget_get_display(widget));
    if(clip) gdk_clipboard_set_text(clip, text);
}

static int medmDragSeverityForName(Record **recs, int nRecs,
                                   const char *name)
{
    int i;
    if(!recs || !name) return NO_ALARM;
    for(i = 0; i < nRecs; i++) {
        if(recs[i] && recs[i]->name && !strcmp(recs[i]->name, name))
            return recs[i]->severity;
    }
    return NO_ALARM;
}

/* Build a drag icon matching original StartDrag: black background with the
   PV names drawn in their alarm colors. */
static GdkPaintable *medmCreateDragIcon(DlElement *el, const char *namesText)
{
    char **names;
    int nNames, nRecs = 0, i, j = 0;
    Record *recs[64];
    int column, rows, textWidth = 0, fontHeight, ascent;
    int maxWidth, maxHeight, x, y, stride;
    cairo_surface_t *surface;
    cairo_t *cr;
    GBytes *bytes;
    GdkTexture *texture;

    if(!namesText || !*namesText) return NULL;
    names = g_strsplit(namesText, " ", -1);
    if(!names) return NULL;
    nNames = (int)g_strv_length(names);
    if(nNames <= 0) {
        g_strfreev(names);
        return NULL;
    }
    if(el) nRecs = medmCollectElementPvRecords(el, recs, 64);
    for(i = 0; i < nNames; i++) {
        int w = medmTextWidth(MEDM_DRAG_FONT, names[i]);
        if(w > textWidth) textWidth = w;
    }
    column = (el && el->type == DL_CartesianPlot) ? 2 : 1;
    rows = (nNames + column - 1) / column;
    if(rows < 2) rows = 2;
    fontHeight = medmFontAscent(MEDM_DRAG_FONT) +
        medmFontDescent(MEDM_DRAG_FONT);
    if(fontHeight < 1) fontHeight = 1;
    ascent = medmFontAscent(MEDM_DRAG_FONT);
    maxWidth = MEDM_DRAG_X_SHIFT +
        (textWidth + MEDM_DRAG_MARGIN) * column;
    maxHeight = rows * fontHeight + 2 * MEDM_DRAG_MARGIN;
    if(maxWidth < 1) maxWidth = 1;
    if(maxHeight < 1) maxHeight = 1;

    surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32,
                                         maxWidth, maxHeight);
    if(!surface) {
        g_strfreev(names);
        return NULL;
    }
    cr = cairo_create(surface);
    cairo_set_source_rgb(cr, 0.0, 0.0, 0.0);
    cairo_paint(cr);

    x = MEDM_DRAG_X_SHIFT;
    y = ascent + MEDM_DRAG_MARGIN;
    for(i = 0; i < nNames; i++) {
        int sev = medmDragSeverityForName(recs, nRecs, names[i]);
        medmDrawText(cr, MEDM_DRAG_FONT, x, y, names[i], alarmColor(sev));
        j++;
        if(j < column) {
            x += textWidth + MEDM_DRAG_MARGIN;
        } else {
            j = 0;
            x = MEDM_DRAG_X_SHIFT;
            y += fontHeight;
        }
    }
    cairo_surface_flush(surface);
    stride = cairo_image_surface_get_stride(surface);
    bytes = g_bytes_new(cairo_image_surface_get_data(surface),
                        (gsize)stride * (gsize)maxHeight);
    texture = gdk_memory_texture_new(maxWidth, maxHeight,
                                     GDK_MEMORY_DEFAULT, bytes, (gsize)stride);
    g_bytes_unref(bytes);
    cairo_destroy(cr);
    cairo_surface_destroy(surface);
    g_strfreev(names);
    return texture ? GDK_PAINTABLE(texture) : NULL;
}

static GdkContentProvider *medmCanvasDragPrepare(GtkDragSource *source,
                                                 double x, double y,
                                                 gpointer user_data)
{
    MedmCanvasState *state = (MedmCanvasState *)user_data;
    DisplayInfo *di;
    DlElement *el;
    GString *names;
    GdkPaintable *icon;
    GdkContentProvider *provider;
    GBytes *bytes;
    GtkWidget *widget;

    if(!state || !state->di) return NULL;
    di = state->di;
    if(di->traversalMode != DL_EXECUTE || state->pickActive) return NULL;
    el = medmFindExecuteElementAt(di, x, y);
    if(!el) return NULL;
    names = g_string_new(NULL);
    if(!names) return NULL;
    medmPvCollectElement(el, names);
    if(names->len == 0) {
        g_string_free(names, TRUE);
        return NULL;
    }
    widget = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(source));
    /* Original StartDrag also placed the PV names in the clipboard. */
    medmSetClipboardNames(widget, names->str);

    icon = medmCreateDragIcon(el, names->str);
    if(icon) {
        gtk_drag_source_set_icon(source, icon, 0, 0);
        g_object_unref(icon);
    }
    bytes = g_bytes_new(names->str, (gsize)names->len);
    provider = gdk_content_provider_new_for_bytes("text/plain", bytes);
    g_bytes_unref(bytes);
    g_string_free(names, TRUE);
    return provider;
}

static void medmCanvasButton2Press(GtkGestureClick *gesture, int n_press,
                                   double x, double y, gpointer user_data)
{
    MedmCanvasState *state = (MedmCanvasState *)user_data;
    GdkModifierType mods;
    GtkWidget *widget;

    if(!state || !state->di) return;
    if(state->pickActive) return;
    if(state->di->traversalMode == DL_EXECUTE) {
        /* Original StartDrag exposes the element's PV names on
           CLIPBOARD/PRIMARY on execute-mode Btn2 press. */
        DlElement *el = medmFindExecuteElementAt(state->di, x, y);
        GString *names = g_string_new(NULL);
        if(el) medmPvCollectElement(el, names);
        if(names->len > 0) {
            widget = gtk_event_controller_get_widget(
                GTK_EVENT_CONTROLLER(gesture));
            medmSetClipboardNames(widget, names->str);
        }
        g_string_free(names, TRUE);
        return;
    }
    if(state->di->traversalMode != DL_EDIT) return;
    widget = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(gesture));
    mods = medmGestureModifiers(GTK_GESTURE(gesture));
    currentDisplayInfo = state->di;
    if(widget && gtk_widget_get_focusable(widget)) {
        gtk_widget_grab_focus(widget);
    }
    medmEditButtonPress(state->di, &state->edit, x, y, 2, n_press, mods,
                        widget ? gtk_widget_get_width(widget) : 0,
                        widget ? gtk_widget_get_height(widget) : 0);
    medmEditUpdateCursor(state->di, &state->edit, widget, x, y);
}

static void medmCanvasButton2Release(GtkGestureClick *gesture, int n_press,
                                     double x, double y, gpointer user_data)
{
    MedmCanvasState *state = (MedmCanvasState *)user_data;
    GdkModifierType mods;
    GtkWidget *widget;

    UNREFERENCED(n_press);
    if(!state || !state->di) return;
    if(state->di->traversalMode != DL_EDIT) return;
    widget = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(gesture));
    mods = medmGestureModifiers(GTK_GESTURE(gesture));
    medmEditButtonRelease(state->di, &state->edit, x, y, 2, mods,
                          widget ? gtk_widget_get_width(widget) : 0,
                          widget ? gtk_widget_get_height(widget) : 0);
    medmEditUpdateCursor(state->di, &state->edit, widget, x, y);
    medmResourcePaletteRefresh();
}

static gboolean medmCanvasKeyPressed(GtkEventControllerKey *controller,
                                     guint keyval, guint keycode,
                                     GdkModifierType modifiers,
                                     gpointer user_data)
{
    MedmCanvasState *state = (MedmCanvasState *)user_data;

    UNREFERENCED(controller);
    UNREFERENCED(keycode);
    if(!state || !state->di) return FALSE;
    if(state->di->traversalMode == DL_EDIT) {
        if(medmEditKeyPress(state->di, &state->edit, keyval, modifiers)) {
            medmResourcePaletteRefresh();
            return TRUE;
        }
        return FALSE;
    }
    if(state->di->traversalMode == DL_EXECUTE && state->valuatorTarget &&
       state->valuatorTarget->type == DL_Valuator &&
       medmControllerCanInteract(state->valuatorTarget)) {
        if(medmValuatorKeyPress(state->di, state->valuatorTarget,
                                keyval, modifiers)) {
            return TRUE;
        }
    }
    if(state->di->traversalMode == DL_EXECUTE && state->wheelTarget &&
       state->wheelTarget->type == DL_WheelSwitch &&
       medmControllerCanInteract(state->wheelTarget)) {
        return medmWheelSwitchKeyPress(state->di, state->wheelTarget, keyval);
    }
    return FALSE;
}

static Boolean medmElementIsPvController(DlElement *el)
{
    if(!el) return False;
    switch(el->type) {
    case DL_Valuator:
    case DL_TextEntry:
    case DL_MessageButton:
    case DL_ChoiceButton:
    case DL_Menu:
    case DL_WheelSwitch:
        return True;
    default:
        return False;
    }
}

/* Original controller widgets use rubberband/forbidden cursors based on
   CA write access; only connected readable controllers are active. */
static const char *medmExecuteCursorNameForElement(DlElement *el)
{
    if(!medmElementIsPvController(el)) return NULL;
    if(!medmControllerCanInteract(el)) return NULL;
    return medmControllerCanWrite(el) ? "pointer" : "not-allowed";
}

/* Create a GTK cursor from the original 25x25 XBM cursor bitmaps. */
static GdkCursor *medmCreateBigCursor(const unsigned char *bits,
                                      const unsigned char *mask,
                                      int w, int h, int hotX, int hotY)
{
    int stride = (w + 7) / 8;
    int rowBytes = w * 4;
    guint8 *pixels = (guint8 *)g_malloc0((gsize)rowBytes * (gsize)h);
    GBytes *bytes;
    GdkTexture *texture;
    GdkCursor *cursor;
    int x, y;

    if(!pixels) return NULL;
    for(y = 0; y < h; y++) {
        for(x = 0; x < w; x++) {
            guchar m = (mask[y * stride + x / 8] >> (x & 7)) & 1;
            guint8 *p = pixels + y * rowBytes + x * 4;
            if(!m) continue; /* transparent */
            if((bits[y * stride + x / 8] >> (x & 7)) & 1) {
                p[0] = p[1] = p[2] = 0;
            } else {
                p[0] = p[1] = p[2] = 255;
            }
            p[3] = 255; /* GDK_MEMORY_B8G8R8A8_PREMULTIPLIED */
        }
    }
    if(hotX < 0) hotX = 0;
    if(hotY < 0) hotY = 0;
    if(hotX >= w) hotX = w - 1;
    if(hotY >= h) hotY = h - 1;
    bytes = g_bytes_new_take(pixels, (gsize)rowBytes * (gsize)h);
    texture = gdk_memory_texture_new(w, h,
        GDK_MEMORY_B8G8R8A8_PREMULTIPLIED, bytes, (gsize)rowBytes);
    g_bytes_unref(bytes);
    if(!texture) return NULL;
    cursor = gdk_cursor_new_from_texture(texture, hotX, hotY, NULL);
    g_object_unref(texture);
    return cursor;
}

static Boolean medmIsResizeCursorName(const char *name)
{
    static const char *names[] = {
        "nw-resize", "n-resize", "ne-resize", "e-resize",
        "se-resize", "s-resize", "sw-resize", "w-resize", NULL
    };
    int i;
    for(i = 0; names[i]; i++) {
        if(!strcmp(name, names[i])) return True;
    }
    return False;
}

void medmGtkSetCursor(GtkWidget *widget, const char *name)
{
    static GHashTable *cursorCache = NULL;
    GdkCursor *cursor = NULL;
    char key[64];

    if(!widget) return;
    if(!name) {
        gtk_widget_set_cursor(widget, NULL);
        return;
    }
    if(!cursorCache) cursorCache = g_hash_table_new(g_str_hash, g_str_equal);
    if(medmUseBigCursor) {
        const char *bigKey = NULL;
        if(!strcmp(name, "hand2") || !strcmp(name, "pointer")) {
            bigKey = "big-hand";
        } else if(!strcmp(name, "crosshair")) {
            bigKey = "big-cross";
        } else if(!strcmp(name, "fleur") || !strcmp(name, "move")) {
            bigKey = "big-4way";
        } else if(medmIsResizeCursorName(name)) {
            bigKey = "big-resize";
        } else if(!strcmp(name, "wait") || !strcmp(name, "progress")) {
            bigKey = "big-watch";
        }
        if(bigKey) {
            cursor = (GdkCursor *)g_hash_table_lookup(cursorCache, bigKey);
            if(!cursor) {
                if(!strcmp(bigKey, "big-hand"))
                    cursor = medmCreateBigCursor(bigHand25_bits,
                        bigHandMask25_bits, 25, 25, 1, 2);
                else if(!strcmp(bigKey, "big-cross"))
                    cursor = medmCreateBigCursor(bigCross25_bits,
                        bigCrossMask25_bits, 25, 25, 13, 13);
                else if(!strcmp(bigKey, "big-4way"))
                    cursor = medmCreateBigCursor(big4WayPtr25_bits,
                        big4WayPtrMask25_bits, 25, 25, 13, 13);
                else if(!strcmp(bigKey, "big-resize"))
                    cursor = medmCreateBigCursor(bigSizeCursor25_bits,
                        bigSizeCursorMask25_bits, 25, 25, 12, 12);
                else
                    cursor = medmCreateBigCursor(bigWatchCursor25_bits,
                        bigWatchCursorMask25_bits, 25, 25, 12, 12);
                if(cursor) {
                    g_hash_table_insert(cursorCache, g_strdup(bigKey), cursor);
                }
            }
            if(cursor) {
                gtk_widget_set_cursor(widget, cursor);
                return;
            }
        }
    }
    if(!medmUseBigCursor) {
        gtk_widget_set_cursor_from_name(widget, name);
        return;
    }
    g_snprintf(key, sizeof(key), "name:%s", name);
    cursor = (GdkCursor *)g_hash_table_lookup(cursorCache, key);
    if(!cursor) {
        cursor = gdk_cursor_new_from_name(name, NULL);
        if(cursor) {
            g_hash_table_insert(cursorCache, g_strdup(key), cursor);
        }
    }
    if(cursor) gtk_widget_set_cursor(widget, cursor);
    else gtk_widget_set_cursor_from_name(widget, name);
}

static void medmSetExecuteCursor(MedmCanvasState *state, GtkWidget *widget,
                                 const char *name)
{
    if(!state || !widget) return;
    if(state->executeCursorName == name) return;
    state->executeCursorName = name;
    medmGtkSetCursor(widget, name);
}

/* Original getPvInfoFromDisplay() uses a "PV" labeled cursor to pick a
   widget with a process variable in execute mode. */
static GdkCursor *medmPvPickCursor(void)
{
    static GdkCursor *cursor = NULL;
    cairo_surface_t *surface;
    cairo_t *cr;
    cairo_text_extents_t ext;
    int width, height, hotspotX, hotspotY, stride;
    unsigned char *data;
    GBytes *bytes;
    GdkTexture *texture;
    const char *label = "PV";
    double tx, ty;

    if(cursor) return cursor;
    surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 1, 1);
    cr = cairo_create(surface);
    cairo_select_font_face(cr, "monospace", CAIRO_FONT_SLANT_NORMAL,
                           CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 11.0);
    cairo_text_extents(cr, label, &ext);
    cairo_destroy(cr);
    cairo_surface_destroy(surface);
    width = (int)(ext.x_bearing + ext.width) + 16;
    if(width < 24) width = 24;
    height = 18;
    hotspotX = 5;
    hotspotY = height / 2;
    surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height);
    cr = cairo_create(surface);
    cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.95);
    cairo_arc(cr, hotspotX, hotspotY, 4.2, 0.0, 2.0 * M_PI);
    cairo_fill(cr);
    cairo_set_source_rgb(cr, 0.0, 0.0, 0.0);
    cairo_set_line_width(cr, 1.0);
    cairo_arc(cr, hotspotX, hotspotY, 4.2, 0.0, 2.0 * M_PI);
    cairo_stroke(cr);
    tx = hotspotX + 6.0;
    ty = hotspotY - (ext.y_bearing + ext.height / 2.0);
    cairo_move_to(cr, tx, ty);
    cairo_show_text(cr, label);
    cairo_surface_flush(surface);
    stride = cairo_image_surface_get_stride(surface);
    data = cairo_image_surface_get_data(surface);
    bytes = g_bytes_new(data, (gsize)stride * (gsize)height);
    texture = gdk_memory_texture_new(width, height,
        GDK_MEMORY_B8G8R8A8_PREMULTIPLIED, bytes, (gsize)stride);
    g_bytes_unref(bytes);
    cursor = gdk_cursor_new_from_texture(texture, hotspotX, hotspotY, NULL);
    g_object_unref(texture);
    cairo_destroy(cr);
    cairo_surface_destroy(surface);
    return cursor;
}

static void medmFinishPvPick(MedmCanvasState *state, DisplayInfo *di,
                             DlElement *el, GtkWidget *widget)
{
    MedmPvPickCallback cb;
    void *user;
    GString *names = NULL;
    Boolean ok = False;

    if(!state) return;
    cb = state->pickCallback;
    user = state->pickUser;
    state->pickActive = False;
    state->pickCallback = NULL;
    state->pickUser = NULL;
    if(widget) {
        state->executeCursorName = NULL;
        medmGtkSetCursor(widget, NULL);
    }
    if(el && medmElementHasPv(el)) {
        names = g_string_new(NULL);
        medmPvCollectElement(el, names);
        if(names->len > 0) ok = True;
    }
    if(!ok) {
        if(names) g_string_free(names, TRUE);
        names = NULL;
        el = NULL;
        medmPostMsg(1, "getPvInfoFromDisplay: Not on an object with a PV\n");
        medmShowMessageDialog(di,
            "getPvInfoFromDisplay: Not on an object with a PV",
            "Not on an object with a PV");
    }
    if(cb) cb(di, el, (names && names->len > 0) ? names->str : NULL, user);
    if(names) g_string_free(names, TRUE);
}

Boolean medmGtkStartPvPickEx(struct _DisplayInfo *di, MedmPvPickCallback cb,
                             void *user)
{
    MedmCanvasState *state;

    if(!di || !di->drawingArea) return False;
    state = (MedmCanvasState *)g_object_get_data(G_OBJECT(di->drawingArea),
                                                 "medm-canvas-state");
    if(!state) return False;
    if(state->pickActive) {
        medmPostMsg(1, "popupPvInfo: "
            "Another PV Info request is already in progress\n"
            "  It is probably having problems\n"
            "  Wait for it to finish\n");
        return False;
    }
    state->pickActive = True;
    state->pickCallback = cb;
    state->pickUser = user;
    gtk_widget_set_cursor(di->drawingArea, medmPvPickCursor());
    if(gtk_widget_get_focusable(di->drawingArea)) {
        gtk_widget_grab_focus(di->drawingArea);
    }
    return True;
}

void medmGtkStartPvPick(struct _DisplayInfo *di, MedmPvPickCallback cb,
                        void *user)
{
    medmGtkStartPvPickEx(di, cb, user);
}

static void medmCanvasMotion(GtkEventControllerMotion *controller,
                             double x, double y, gpointer user_data)
{
    MedmCanvasState *state = (MedmCanvasState *)user_data;
    GdkModifierType mods = 0;
    GdkEvent *event;
    GtkWidget *widget;

    if(!state || !state->di) return;
    widget = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(controller));
    if(state->pickActive) {
        if(widget) gtk_widget_set_cursor(widget, medmPvPickCursor());
        return;
    }
    event = gtk_event_controller_get_current_event(
        GTK_EVENT_CONTROLLER(controller));
    if(event) mods = gdk_event_get_modifier_state(event);
    if(state->di->traversalMode == DL_EDIT) {
        if(state->edit.action != MEDM_EDIT_NONE) {
            medmEditButtonMotion(state->di, &state->edit, x, y, mods,
                                 widget ? gtk_widget_get_width(widget) : 0,
                                 widget ? gtk_widget_get_height(widget) : 0);
        }
        medmEditUpdateCursor(state->di, &state->edit, widget, x, y);
        return;
    }
    if(state->captured) {
        medmControllerMotion(state->di, state->captured, x, y, mods);
        medmSetExecuteCursor(state, widget,
            medmExecuteCursorNameForElement(state->captured));
    } else {
        DlElement *el = medmFindControllerAt(state->di, x, y);
        medmSetExecuteCursor(state, widget,
            medmExecuteCursorNameForElement(el));
    }
}

static void medmDisplayDefaultSizeChanged(GObject *object, GParamSpec *pspec,
                                          gpointer user_data);
static void medmDisplayWindowMap(GtkWidget *win, gpointer user_data);

static void medmGtkBuildCanvas(DisplayInfo *di, int width, int height)
{
    GtkWidget *win, *area, *overlay;
    GtkGesture *click, *click1, *click2;
    GtkEventController *motion, *keyctl;
    MedmCanvasState *state;

    if(!di || !di->shell) return;
    win = di->shell;
    if(width < 1) width = 1;
    if(height < 1) height = 1;

    overlay = gtk_overlay_new();
    area = gtk_drawing_area_new();
    /* Do not use content-width/height to drive the toplevel size: that
       makes the current display size a minimum size hint and prevents the
       window manager from shrinking the window.  The window default size
       sets the initial size; the drawing area expands with the window. */
    gtk_widget_set_hexpand(area, TRUE);
    gtk_widget_set_vexpand(area, TRUE);
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(area),
                                   medmCanvasDraw, di, NULL);
    gtk_widget_set_size_request(area, 1, 1);
    gtk_overlay_set_child(GTK_OVERLAY(overlay), area);

    state = (MedmCanvasState *)calloc(1, sizeof(MedmCanvasState));
    state->di = di;
    state->overlay = overlay;
    medmEditStateInit(&state->edit);
    gtk_widget_set_focusable(area, TRUE);
    g_object_set_data(G_OBJECT(area), "medm-canvas-state", state);

    /* Right-click popup menu */
    click = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(click), GDK_BUTTON_SECONDARY);
    g_signal_connect(click, "pressed",
                     G_CALLBACK(medmCanvasRightClick), state);
    gtk_widget_add_controller(area, GTK_EVENT_CONTROLLER(click));

    /* Primary button press/release for controllers */
    click1 = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(click1), GDK_BUTTON_PRIMARY);
    g_signal_connect(click1, "pressed",
                     G_CALLBACK(medmCanvasButtonPress), state);
    g_signal_connect(click1, "released",
                     G_CALLBACK(medmCanvasButtonRelease), state);
    gtk_widget_add_controller(area, GTK_EVENT_CONTROLLER(click1));

    /* Middle button for edit-mode move/resize */
    click2 = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(click2), GDK_BUTTON_MIDDLE);
    g_signal_connect(click2, "pressed",
                     G_CALLBACK(medmCanvasButton2Press), state);
    g_signal_connect(click2, "released",
                     G_CALLBACK(medmCanvasButton2Release), state);
    gtk_widget_add_controller(area, GTK_EVENT_CONTROLLER(click2));

    /* Execute-mode middle-button drag and drop: export the element's PV
       names as MIME type text/plain via GTK DnD. */
    if(di->traversalMode == DL_EXECUTE) {
        GtkDragSource *drag = gtk_drag_source_new();
        gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(drag),
                                      GDK_BUTTON_MIDDLE);
        gtk_drag_source_set_actions(drag, GDK_ACTION_COPY);
        g_signal_connect(drag, "prepare",
                         G_CALLBACK(medmCanvasDragPrepare), state);
        gtk_widget_add_controller(area, GTK_EVENT_CONTROLLER(drag));
    }

    /* Pointer motion for dragging */
    motion = gtk_event_controller_motion_new();
    g_signal_connect(motion, "motion",
                     G_CALLBACK(medmCanvasMotion), state);
    gtk_widget_add_controller(area, motion);

    /* Keyboard for edit-mode operations */
    keyctl = gtk_event_controller_key_new();
    g_signal_connect(keyctl, "key-pressed",
                     G_CALLBACK(medmCanvasKeyPressed), state);
    gtk_widget_add_controller(area, keyctl);

    gtk_window_set_child(GTK_WINDOW(win), overlay);
    gtk_window_set_default_size(GTK_WINDOW(win), width, height);
    di->drawingArea = area;
}

void medmGtkCreateCanvas(DisplayInfo *di, int width, int height)
{
    if(!di) return;
    if(!di->shell) {
        medmGtkCreateDisplayWindow(di,
            (di->dlFile && di->dlFile->name[0]) ?
                di->dlFile->name : "Display", width, height);
        return;
    }
    medmGtkBuildCanvas(di, width, height);
}

Widget medmGtkCreateDisplayWindow(DisplayInfo *di, const char *title,
                                  int width, int height)
{
    GtkWidget *win;

    if(!di) return NULL;
    if(!medmGtkApp) medmGtkInit(0, NULL);

    if(width < 1) width = 1;
    if(height < 1) height = 1;

    win = gtk_application_window_new(medmGtkApp);
    gtk_window_set_title(GTK_WINDOW(win), title ? title : "Display");
    gtk_window_set_default_size(GTK_WINDOW(win), width, height);
    gtk_window_set_resizable(GTK_WINDOW(win), TRUE);

    di->shell = win;
    g_signal_connect(win, "close-request",
                     G_CALLBACK(medmCanvasCloseRequest), di);
    g_signal_connect(win, "notify::is-active",
                     G_CALLBACK(medmDisplayWindowActiveCb), di);
    g_signal_connect(win, "notify::default-width",
                     G_CALLBACK(medmDisplayDefaultSizeChanged), di);
    g_signal_connect(win, "notify::default-height",
                     G_CALLBACK(medmDisplayDefaultSizeChanged), di);
    g_signal_connect(win, "map",
                     G_CALLBACK(medmDisplayWindowMap), di);
    di->initialLayoutPending = True;
    medmGtkBuildCanvas(di, width, height);
    return win;
}

void medmGtkPresentWindow(DisplayInfo *di)
{
    if(di && di->shell) {
        gtk_window_present(GTK_WINDOW(di->shell));
        if(di->drawingArea) {
            if(di->traversalMode == DL_EDIT) {
                gtk_window_set_focus(GTK_WINDOW(di->shell), di->drawingArea);
                gtk_widget_grab_focus(di->drawingArea);
            }
            gtk_widget_queue_draw(di->drawingArea);
        }
    }
}

/* Present and raise a utility window.  On X11, gtk_window_present() relies
   on a window manager for restacking; without one (e.g. Xvfb), newly created
   windows presented from async CA callbacks can remain under existing MEDM
   windows.  XRaiseWindow guarantees the requested stacking directly. */
void medmGtkRaiseWindow(GtkWidget *win)
{
    if(!win || !GTK_IS_WINDOW(win)) return;
    gtk_window_present(GTK_WINDOW(win));
#if defined(GDK_WINDOWING_X11) && defined(MEDM_HAVE_GTK4_X11)
    {
        GdkSurface *surface;
        GdkDisplay *display;
        if(!gtk_widget_get_realized(win)) gtk_widget_realize(win);
        surface = gtk_native_get_surface(GTK_NATIVE(win));
        if(surface && MEDM_GDK_IS_X11_SURFACE(surface)) {
            display = gdk_surface_get_display(surface);
            if(display && MEDM_GDK_IS_X11_DISPLAY(display)) {
                gpointer xdisplay = gdk_x11_display_get_xdisplay(display);
                XRaiseWindow(xdisplay, gdk_x11_surface_get_xid(surface));
                XFlush(xdisplay);
            }
        }
    }
#endif
}

/* GTK4 has no portable API to position top-level windows.  On X11 we can
   apply the requested -dg position directly to the GdkSurface; Wayland
   forbids client-side toplevel positioning by design, and Windows/macOS
   have no public GTK4 API for it.  Window size is handled independently via
   gtk_window_set_default_size in medmGtkSetWindowSize(). */
int medmGtkRepositionWindow(DisplayInfo *di)
{
    DlElement *pE;
    DlDisplay *dlDisplay;

    if(!di || !di->shell || !di->dlElementList) return 0;
    pE = FirstDlElement(di->dlElementList);
    if(!pE || pE->type != DL_Display || !pE->structure.display) return 0;
    dlDisplay = pE->structure.display;

#if defined(GDK_WINDOWING_X11) && defined(MEDM_HAVE_GTK4_X11)
    {
        GtkWidget *win = GTK_WIDGET(di->shell);
        GdkSurface *surface;
        GdkDisplay *display;
        int x, y;

        if(!GTK_IS_WINDOW(win)) return 0;
        if(!gtk_widget_get_realized(win)) {
            gtk_widget_realize(win);
        }
        surface = gtk_native_get_surface(GTK_NATIVE(win));
        if(!surface || !MEDM_GDK_IS_X11_SURFACE(surface)) return 0;
        display = gdk_surface_get_display(surface);
        if(!display || !MEDM_GDK_IS_X11_DISPLAY(display)) return 0;
        x = dlDisplay->object.x;
        y = dlDisplay->object.y;
        if(x < 0) x = 0;
        if(y < 0) y = 0;
        XMoveWindow(gdk_x11_display_get_xdisplay(display),
                    gdk_x11_surface_get_xid(surface), x, y);
        XFlush(gdk_x11_display_get_xdisplay(display));
        di->lastWindowX = x;
        di->lastWindowY = y;
        di->lastWindowPosValid = True;
        return 1;
    }
#else
    UNREFERENCED(dlDisplay);
    return 0;
#endif
}

Boolean medmGtkGetWindowPosition(DisplayInfo *di, int *x, int *y)
{
#if defined(GDK_WINDOWING_X11) && defined(MEDM_HAVE_GTK4_X11)
    GtkWidget *win;
    GdkSurface *surface;
    GdkDisplay *display;
    gpointer xdisplay;
    unsigned long xid, root, child = 0;
    unsigned long parent = 0, root_return = 0;
    unsigned long *children = NULL;
    unsigned int nchildren = 0;
    unsigned long target;
    int dx = 0, dy = 0;

    if(!di || !di->shell || !GTK_IS_WINDOW(di->shell)) return False;
    win = GTK_WIDGET(di->shell);
    if(!gtk_widget_get_realized(win)) gtk_widget_realize(win);
    surface = gtk_native_get_surface(GTK_NATIVE(win));
    if(!surface || !MEDM_GDK_IS_X11_SURFACE(surface)) return False;
    display = gdk_surface_get_display(surface);
    if(!display || !MEDM_GDK_IS_X11_DISPLAY(display)) return False;
    xdisplay = gdk_x11_display_get_xdisplay(display);
    xid = (unsigned long)gdk_x11_surface_get_xid(surface);
    if(!xdisplay || !xid) return False;
    /* With a reparenting window manager the client window sits inside a
       frame whose origin is the recorded/opening position.  Query the
       frame origin so window-manager decoration offsets do not look like
       a user move. */
    target = xid;
    if(XQueryTree(xdisplay, xid, &root_return, &parent, &children,
                  &nchildren)) {
        if(children) XFree(children);
        if(parent && parent != root_return) target = parent;
    }
    root = root_return ? root_return : XDefaultRootWindow(xdisplay);
    if(!XTranslateCoordinates(xdisplay, target, root, 0, 0, &dx, &dy,
                              &child))
        return False;
    if(x) *x = dx;
    if(y) *y = dy;
    return True;
#else
    UNREFERENCED(di);
    UNREFERENCED(x);
    UNREFERENCED(y);
    return False;
#endif
}

Boolean medmGtkSyncDisplayPosition(DisplayInfo *di)
{
    DlElement *pD;
    DlDisplay *dlDisplay;
    int x = 0, y = 0;

    if(!di || !di->dlElementList) return False;
    if(!medmGtkGetWindowPosition(di, &x, &y)) return False;
    pD = FirstDlElement(di->dlElementList);
    if(!pD || pD->type != DL_Display || !pD->structure.display)
        return False;
    dlDisplay = pD->structure.display;
    if(!di->lastWindowPosValid) {
        di->lastWindowX = x;
        di->lastWindowY = y;
        di->lastWindowPosValid = True;
        return False;
    }
    if(x == di->lastWindowX && y == di->lastWindowY) return False;
    di->lastWindowX = x;
    di->lastWindowY = y;
    if(dlDisplay->object.x == x && dlDisplay->object.y == y) return False;
    dlDisplay->object.x = x;
    dlDisplay->object.y = y;
    return True;
}

unsigned long medmGtkGetWindowXid(DisplayInfo *di)
{
    if(!di || !di->shell || !GTK_IS_WINDOW(di->shell)) return 0;
#if defined(GDK_WINDOWING_X11) && defined(MEDM_HAVE_GTK4_X11)
    {
        GtkWidget *win = GTK_WIDGET(di->shell);
        GdkSurface *surface;
        GdkDisplay *display;
        if(!gtk_widget_get_realized(win)) gtk_widget_realize(win);
        surface = gtk_native_get_surface(GTK_NATIVE(win));
        if(!surface || !MEDM_GDK_IS_X11_SURFACE(surface)) return 0;
        display = gdk_surface_get_display(surface);
        if(!display || !MEDM_GDK_IS_X11_DISPLAY(display)) return 0;
        return (unsigned long)gdk_x11_surface_get_xid(surface);
    }
#else
    return 0;
#endif
}

static Boolean medmResizingDisplay = False;

void medmGtkSetWindowSize(DisplayInfo *di, int width, int height)
{
    Boolean prevResizing;

    if(!di || !di->drawingArea) return;
    if(width < 1) width = 1;
    if(height < 1) height = 1;
    /* gtk_window_set_default_size emits notify::default-width/height
       synchronously.  Guard the resize feedback handler so it does not
       treat the old widget size as a user resize and undo a shrink. */
    prevResizing = medmResizingDisplay;
    medmResizingDisplay = True;
    if(di->shell) {
        int curW = gtk_widget_get_width(GTK_WIDGET(di->shell));
        int curH = gtk_widget_get_height(GTK_WIDGET(di->shell));
        di->pendingWindowW = width;
        di->pendingWindowH = height;
        di->pendingWindowSize = (curW != width || curH != height) ?
            True : False;
        gtk_window_set_default_size(GTK_WINDOW(di->shell), width, height);
#if defined(GDK_WINDOWING_X11) && defined(MEDM_HAVE_GTK4_X11)
        {
            GtkWidget *win = GTK_WIDGET(di->shell);
            GdkSurface *surface;
            GdkDisplay *display;
            if(!gtk_widget_get_realized(win)) gtk_widget_realize(win);
            surface = gtk_native_get_surface(GTK_NATIVE(win));
            if(surface && MEDM_GDK_IS_X11_SURFACE(surface)) {
                display = gdk_surface_get_display(surface);
                if(display && MEDM_GDK_IS_X11_DISPLAY(display)) {
                    gpointer xdisplay = gdk_x11_display_get_xdisplay(display);
                    unsigned long xid =
                        (unsigned long)gdk_x11_surface_get_xid(surface);
                    if(xdisplay && xid) {
                        XResizeWindow(xdisplay, xid,
                                      (unsigned int)width,
                                      (unsigned int)height);
                        XFlush(xdisplay);
                    }
                }
            }
        }
#endif
    }
    medmResizingDisplay = prevResizing;
}

static Boolean medmResizeShiftHeld(void)
{
    GdkDisplay *display = gdk_display_get_default();
    GdkSeat *seat;
    GdkDevice *keyboard;
    if(!display) return False;
    seat = gdk_display_get_default_seat(display);
    if(!seat) return False;
    keyboard = gdk_seat_get_keyboard(seat);
    if(!keyboard) return False;
    return (gdk_device_get_modifier_state(keyboard) & GDK_SHIFT_MASK) ?
        True : False;
}

static void medmDisplayHandleResize(DisplayInfo *di, int newW, int newH)
{
    DlElement *pD;
    int oldW, oldH;
    void *undoToken = NULL;

    if(!di || !di->dlElementList || medmResizingDisplay) return;
    /* Ignore pre-map/initial-presentation layout events; GTK reports the
       canvas minimum size before the window default size is applied. */
    if(di->positionDisplay) return;
    if(di->shell && GTK_IS_WINDOW(di->shell) &&
       !gtk_widget_get_mapped(GTK_WIDGET(di->shell))) return;
    if(newW < 1 || newH < 1) return;
    pD = FirstDlElement(di->dlElementList);
    if(!pD || pD->type != DL_Display || !pD->structure.display) return;
    oldW = (int)pD->structure.display->object.width;
    oldH = (int)pD->structure.display->object.height;
    if(oldW < 1 || oldH < 1) return;
    if(di->initialLayoutPending) {
        di->initialLayoutPending = False;
        if(newW != oldW || newH != oldH) {
            /* A window manager may clamp the initial oversized window to
               the screen work area.  Remember the clamped size and do not
               treat it as a user resize or mark the display edited. */
            di->initialClampValid = True;
            di->initialClampW = newW;
            di->initialClampH = newH;
            return;
        }
    } else if(di->initialClampValid &&
              newW == di->initialClampW && newH == di->initialClampH) {
        return;
    }
    if(di->pendingWindowSize) {
        if(newW == di->pendingWindowW && newH == di->pendingWindowH) {
            di->pendingWindowSize = False;
        } else {
            /* Stale layout event from the previous window size; ignore it
               until the requested programmatic resize is reflected. */
            return;
        }
    }
    if(newW == oldW && newH == oldH) return;

    if(di->traversalMode == DL_EXECUTE && medmResizeShiftHeld()) {
        double aspect = (double)oldW / (double)oldH;
        int goodW, goodH;
        if((double)newW / (double)newH > aspect) {
            goodW = (int)(aspect * (double)newH);
            goodH = newH;
        } else {
            goodW = newW;
            goodH = (int)((double)newW / aspect);
        }
        if(goodW < 1) goodW = 1;
        if(goodH < 1) goodH = 1;
        if(goodW != newW || goodH != newH) {
            medmResizingDisplay = True;
            if(di->shell && GTK_IS_WINDOW(di->shell)) {
                gtk_window_set_default_size(GTK_WINDOW(di->shell),
                                            goodW, goodH);
            }
            medmResizingDisplay = False;
            return;
        }
    }

    medmResizingDisplay = True;
    /* Keep GtkWindow's default-size properties in sync with an external
       (window-manager) resize so later programmatic shrinking via
       medmGtkSetWindowSize() actually changes the window size. */
    if(di->shell && GTK_IS_WINDOW(di->shell)) {
        gtk_window_set_default_size(GTK_WINDOW(di->shell), newW, newH);
    }
    if(di->traversalMode == DL_EDIT) {
        undoToken = medmEditBeginDisplayResize(di, oldW, oldH);
        pD->structure.display->object.width = (unsigned int)newW;
        pD->structure.display->object.height = (unsigned int)newH;
        medmEditScaleDisplayResize(di, newW, newH);
        globalResourceBundle.width = (unsigned int)newW;
        globalResourceBundle.height = (unsigned int)newH;
        medmMarkDisplayBeingEdited(di);
        medmEditCommitDisplayResize(di, undoToken, oldW, oldH, newW, newH);
    } else {
        dmResizeDisplayList(di, (Dimension)newW, (Dimension)newH);
    }
    medmRequestRedraw(di);
    medmResizingDisplay = False;
}

static void medmDisplayDefaultSizeChanged(GObject *object, GParamSpec *pspec,
                                          gpointer user_data)
{
    DisplayInfo *di = (DisplayInfo *)user_data;
    GtkWidget *win = GTK_WIDGET(object);
    int w, h;

    UNREFERENCED(pspec);
    if(!di || medmResizingDisplay) return;
    w = gtk_widget_get_width(win);
    h = gtk_widget_get_height(win);
    if(w < 1 || h < 1) {
        GdkSurface *surface = gtk_native_get_surface(GTK_NATIVE(win));
        if(surface) {
            w = gdk_surface_get_width(surface);
            h = gdk_surface_get_height(surface);
        }
    }
    if(w > 0 && h > 0) medmDisplayHandleResize(di, w, h);
}

static void medmDisplaySurfaceLayout(GdkSurface *surface, int width, int height,
                                     gpointer user_data)
{
    DisplayInfo *di = (DisplayInfo *)user_data;
    UNREFERENCED(surface);
    if(!di || medmResizingDisplay) return;
    if(width > 0 && height > 0) medmDisplayHandleResize(di, width, height);
}

static void medmDisplayWindowMap(GtkWidget *win, gpointer user_data)
{
    DisplayInfo *di = (DisplayInfo *)user_data;
    GdkSurface *surface;

    if(!di || !win) return;
    surface = gtk_native_get_surface(GTK_NATIVE(win));
    if(surface &&
       !g_object_get_data(G_OBJECT(surface), "medm-resize-handler")) {
        g_object_set_data(G_OBJECT(surface), "medm-resize-handler",
                          GINT_TO_POINTER(1));
        g_signal_connect(surface, "layout",
                         G_CALLBACK(medmDisplaySurfaceLayout), di);
    }
}

Widget medmGtkCreateUtilityWindow(const char *title)
{
    GtkWidget *win;

    if(!medmGtkApp) medmGtkInit(0, NULL);
    win = gtk_application_window_new(medmGtkApp);
    gtk_window_set_title(GTK_WINDOW(win), title ? title : "MEDM");
    return win;
}

int medmGtkGetSelectionCount(DisplayInfo *di)
{
    MedmCanvasState *state;

    if(!di || !di->drawingArea) return 0;
    state = (MedmCanvasState *)g_object_get_data(G_OBJECT(di->drawingArea),
                                                 "medm-canvas-state");
    if(!state || !state->edit.selection) return 0;
    return (int)state->edit.selection->len;
}

GtkWidget *medmGtkGetDisplayOverlay(DisplayInfo *di)
{
    MedmCanvasState *state;

    if(!di || !di->drawingArea) return NULL;
    state = (MedmCanvasState *)g_object_get_data(G_OBJECT(di->drawingArea),
                                                 "medm-canvas-state");
    return state ? state->overlay : NULL;
}

void medmEditResetKeyboardResize(DisplayInfo *di)
{
    MedmCanvasState *state;

    if(!di || !di->drawingArea) return;
    state = (MedmCanvasState *)g_object_get_data(G_OBJECT(di->drawingArea),
                                                 "medm-canvas-state");
    if(state) medmEditDiscardKeyboardResize(&state->edit);
}

DlElement *medmGtkGetSelectedElement(DisplayInfo *di)
{
    MedmCanvasState *state;

    if(!di || !di->drawingArea) return NULL;
    state = (MedmCanvasState *)g_object_get_data(G_OBJECT(di->drawingArea),
                                                 "medm-canvas-state");
    if(!state || !state->edit.selection || state->edit.selection->len != 1)
        return NULL;
    return (DlElement *)g_ptr_array_index(state->edit.selection, 0);
}

DlElement *medmGtkGetSelectionElement(DisplayInfo *di, guint index)
{
    MedmCanvasState *state;

    if(!di || !di->drawingArea) return NULL;
    state = (MedmCanvasState *)g_object_get_data(G_OBJECT(di->drawingArea),
                                                 "medm-canvas-state");
    if(!state || !state->edit.selection ||
       index >= state->edit.selection->len) return NULL;
    return (DlElement *)g_ptr_array_index(state->edit.selection, index);
}

MedmEditState *medmGtkGetEditState(DisplayInfo *di)
{
    MedmCanvasState *state;

    if(!di || !di->drawingArea) return NULL;
    state = (MedmCanvasState *)g_object_get_data(G_OBJECT(di->drawingArea),
                                                 "medm-canvas-state");
    return state ? &state->edit : NULL;
}

void medmGtkSetEditMode(int elementType, Boolean selectMode)
{
    DisplayInfo *di;

    if(globalDisplayListTraversalMode != DL_EDIT) return;
    if(selectMode) {
        currentActionType = SELECT_ACTION;
    } else {
        currentActionType = CREATE_ACTION;
        currentElementType = (DlElementType)elementType;
    }
    if(displayInfoListHead) {
        for(di = displayInfoListHead->next; di; di = di->next) {
            MedmCanvasState *state;
            if(!di->drawingArea) continue;
            state = (MedmCanvasState *)g_object_get_data(
                G_OBJECT(di->drawingArea), "medm-canvas-state");
            if(!state) continue;
            medmEditCancelAction(di, &state->edit);
            if(!selectMode) medmEditClearSelection(di, &state->edit);
            medmEditUpdateCursor(di, &state->edit, di->drawingArea,
                                 -10000.0, -10000.0);
        }
    }
    medmPaletteSync();
}

void medmGtkCloseDisplayWindow(DisplayInfo *di)
{
    if(!di) return;
    if(di->shell && GTK_IS_WINDOW(di->shell)) {
        /* Goes through the window close-request handler, including the
           unsaved-changes prompt. */
        gtk_window_close(GTK_WINDOW(di->shell));
    } else if(di->drawingArea) {
        closeDisplay(di->drawingArea);
    }
}

void medmGtkSetTraversalMode(int mode)
{
    DisplayInfo *di;
    DisplayInfo *next;
    DlTraversalMode newMode = (DlTraversalMode)mode;

    if(globalDisplayListTraversalMode == newMode) return;
    globalDisplayListTraversalMode = newMode;

    /* Unselect/cancel edit operations and turn off hidden markers. */
    if(displayInfoListHead) {
        for(di = displayInfoListHead->next; di; di = di->next) {
            MedmCanvasState *state = NULL;
            if(di->drawingArea) {
                state = (MedmCanvasState *)g_object_get_data(
                    G_OBJECT(di->drawingArea), "medm-canvas-state");
            }
            if(state) {
                medmEditCancelAction(di, &state->edit);
                medmEditClearSelection(di, &state->edit);
                medmEditUpdateCursor(di, &state->edit, di->drawingArea,
                                     -10000.0, -10000.0);
            }
            medmHiddenMarkersCleanup(di);
        }
    }
    if(newMode == DL_EDIT && displayInfoSaveListHead) {
        /* Turn off hidden markers and restore displays that were replaced
           by Related Display execution, as original modeCallback does. */
        for(di = displayInfoSaveListHead->next; di; di = di->next) {
            medmHiddenMarkersCleanup(di);
        }
        while(displayInfoSaveListHead->next) {
            di = displayInfoSaveListHead->next;
            moveDisplayInfoSaveToDisplayInfo(di);
            if(di->shell && GTK_IS_WINDOW(di->shell)) {
                gtk_widget_set_visible(di->shell, TRUE);
            }
        }
    }

    executeTimeCartesianPlotWidget = NULL;
    resetCartesianPlotDialogsGtk();
    resetStripChartDataDialog();
    executeTimePvLimitsElement = NULL;
    executeTimeStripChartElement = NULL;
    currentDisplayInfo = NULL;

    /* Set new traversal mode, remove transient related-display windows and
       fully clean runtime/CA state for persistent displays. */
    if(displayInfoListHead) {
        di = displayInfoListHead->next;
        while(di) {
            next = di->next;
            di->traversalMode = newMode;
            if(di->fromRelatedDisplayExecution) {
                dmRemoveDisplayInfo(di);
            } else {
                dmCleanupDisplayInfo(di, FALSE);
            }
            di = next;
        }
    }

    /* Recreate widgets/CA records from the unchanged ADL structures. */
    if(displayInfoListHead && displayInfoListHead->next) {
        currentDisplayInfo = displayInfoListHead->next;
        dmTraverseAllDisplayLists();
    }

    if(newMode != DL_EDIT) {
        /* Palettes are edit-only; hide any that the user had opened. They
           are not re-shown automatically on return to edit: the Resource
           Palette appears again when a widget is selected/activated and
           the Object Palette is opened from the Palettes menu. */
        medmResourcePaletteHideWindow();
        medmPaletteHideWindow();
    }
    medmPvInfoHideWindow();
    currentDisplayInfo = (displayInfoListHead && displayInfoListHead->next) ?
        displayInfoListHead->next : NULL;
    medmPaletteSync();
    medmMainWindowSyncMode();
}

static void medmGtkFreeCanvasStateWidget(GtkWidget *area)
{
    MedmCanvasState *state;

    if(!area) return;
    state = (MedmCanvasState *)
        g_object_get_data(G_OBJECT(area), "medm-canvas-state");
    if(state) {
        if(state->entryCss) {
            if(state->entry && state->entryCssAdded) {
                GdkDisplay *display = gtk_widget_get_display(state->entry);
                if(display) {
                    gtk_style_context_remove_provider_for_display(display,
                        GTK_STYLE_PROVIDER(state->entryCss));
                }
            }
            g_object_unref(state->entryCss);
        }
        medmEditStateFree(&state->edit);
        free(state);
        g_object_set_data(G_OBJECT(area), "medm-canvas-state", NULL);
    }
}

static void medmGtkFreeCanvasState(DisplayInfo *di)
{
    if(!di || !di->drawingArea) return;
    medmGtkFreeCanvasStateWidget(GTK_WIDGET(di->drawingArea));
}

/* Destroy a specific canvas (equivalent to original XtDestroyWidget on the
   XmDrawingArea, destroying its child widgets/popovers while leaving the
   shell alive). */
void medmGtkDestroyCanvasWidget(DisplayInfo *di, GtkWidget *area)
{
    if(!di) return;
    if(area) {
        medmCloseTransientPopoversForParent(area);
        medmGtkFreeCanvasStateWidget(area);
    }
    if(di->shell && GTK_IS_WINDOW(di->shell)) {
        gtk_window_set_child(GTK_WINDOW(di->shell), NULL);
    }
    if(di->drawingArea == area) {
        di->drawingArea = NULL;
    }
}

void medmGtkDestroyCanvas(DisplayInfo *di)
{
    if(!di) return;
    medmHiddenMarkersCleanup(di);
    medmGtkDestroyCanvasWidget(di, GTK_WIDGET(di->drawingArea));
}

void medmGtkDestroyDisplayWindow(DisplayInfo *di)
{
    GtkWidget *win;

    if(!di) return;
    medmHiddenMarkersCleanup(di);
    if(di->drawingArea) {
        medmCloseTransientPopoversForParent(GTK_WIDGET(di->drawingArea));
    }
    medmGtkFreeCanvasState(di);
    win = di->shell;
    di->shell = NULL;
    di->drawingArea = NULL;
    if(win) {
        gtk_window_destroy(GTK_WINDOW(win));
    }
}


/* ------------------------------------------------------------------ */
/* Shared color palette popover                                       */
/* ------------------------------------------------------------------ */
typedef struct
{
    struct _DisplayInfo *di;
    MedmColorSelectedFunc cb;
    void *userData;
} MedmColorPaletteData;

static GtkCssProvider *medmColorSwatchCssProvider = NULL;

static Pixel medmColorPalettePixel(struct _DisplayInfo *di, int idx)
{
    if(idx < 0) idx = 0;
    if(idx >= DL_MAX_COLORS) idx = DL_MAX_COLORS - 1;
    if(di && di->colormap && idx < di->dlColormapSize)
        return di->colormap[idx];
    return defaultColormap[idx];
}

static void medmColorPaletteEnsureCss(GtkWidget *widget)
{
    GdkDisplay *display;

    if(medmColorSwatchCssProvider || !widget) return;
    display = gtk_widget_get_display(widget);
    if(!display) return;
    medmColorSwatchCssProvider = gtk_css_provider_new();
    medmCssProviderLoadFromString(medmColorSwatchCssProvider,
        "button.medm-color-swatch {"
        " padding: 0; margin: 0;"
        " min-width: 0; min-height: 0;"
        " border-radius: 0;"
        "}"
        "button.medm-color-swatch > box { padding: 0; }");
    gtk_style_context_add_provider_for_display(display,
        GTK_STYLE_PROVIDER(medmColorSwatchCssProvider),
        GTK_STYLE_PROVIDER_PRIORITY_USER);
}

static void medmColorPaletteSwatchDraw(GtkDrawingArea *area, cairo_t *cr,
                                       int width, int height,
                                       gpointer user_data)
{
    MedmColorPaletteData *pal = (MedmColorPaletteData *)user_data;
    int idx = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(area),
                                                "medm-color-index"));
    DisplayInfo *di = currentDisplayInfo ? currentDisplayInfo :
        (pal ? pal->di : NULL);
    Pixel p = medmColorPalettePixel(di, idx);

    medmSetSourcePixel(cr, p);
    cairo_rectangle(cr, 0, 0, width, height);
    cairo_fill(cr);
    cairo_set_source_rgb(cr, 0.35, 0.35, 0.35);
    cairo_set_line_width(cr, 1.0);
    cairo_rectangle(cr, 0.5, 0.5, width - 1.0, height - 1.0);
    cairo_stroke(cr);
}

static void medmColorPaletteSwatchClicked(GtkButton *button,
                                          gpointer user_data)
{
    MedmColorPaletteData *pal = (MedmColorPaletteData *)user_data;
    int idx = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button),
                                                "medm-color-index"));
    GtkWidget *pop = gtk_widget_get_ancestor(GTK_WIDGET(button),
                                             GTK_TYPE_POPOVER);

    if(pop) gtk_popover_popdown(GTK_POPOVER(pop));
    if(pal && pal->cb) pal->cb(idx, pal->userData);
}

GtkWidget *medmGtkCreateColorPalettePopover(struct _DisplayInfo *di,
                                            MedmColorSelectedFunc cb,
                                            void *userData)
{
    GtkWidget *popover, *grid;
    MedmColorPaletteData *pal;
    int i;

    popover = gtk_popover_new();
    medmColorPaletteEnsureCss(popover);
    grid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(grid), 1);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 1);
    gtk_widget_set_margin_start(grid, 4);
    gtk_widget_set_margin_end(grid, 4);
    gtk_widget_set_margin_top(grid, 4);
    gtk_widget_set_margin_bottom(grid, 4);

    pal = (MedmColorPaletteData *)calloc(1, sizeof(MedmColorPaletteData));
    if(!pal) return popover;
    pal->di = di;
    pal->cb = cb;
    pal->userData = userData;
    g_object_set_data_full(G_OBJECT(grid), "medm-color-palette-data", pal,
                           free);

    for(i = 0; i < DL_MAX_COLORS; i++) {
        GtkWidget *btn = gtk_button_new();
        GtkWidget *sa = gtk_drawing_area_new();
        int col = i / DL_COLORS_COLUMN_SIZE;
        int row = i % DL_COLORS_COLUMN_SIZE;
        Pixel p = medmColorPalettePixel(di, i);
        char tip[64];

        gtk_widget_add_css_class(btn, "medm-color-swatch");
        gtk_drawing_area_set_content_width(GTK_DRAWING_AREA(sa), 18);
        gtk_drawing_area_set_content_height(GTK_DRAWING_AREA(sa), 18);
        g_object_set_data(G_OBJECT(sa), "medm-color-index",
                          GINT_TO_POINTER(i));
        gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(sa),
            medmColorPaletteSwatchDraw, pal, NULL);
        gtk_button_set_child(GTK_BUTTON(btn), sa);
        snprintf(tip, sizeof(tip), "Color %d  #%06x", i, (unsigned int)p);
        gtk_widget_set_tooltip_text(btn, tip);
        g_object_set_data(G_OBJECT(btn), "medm-color-index",
                          GINT_TO_POINTER(i));
        g_signal_connect(btn, "clicked",
                         G_CALLBACK(medmColorPaletteSwatchClicked), pal);
        gtk_grid_attach(GTK_GRID(grid), btn, col, row, 1, 1);
    }
    gtk_popover_set_child(GTK_POPOVER(popover), grid);
    return popover;
}
