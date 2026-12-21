/*************************************************************************\
 * GTK4/Cairo Cartesian plot backend (port of medmSciPlot.c + SciPlot.c).
 *
 * The plotting logic and geometry calculations follow the original SciPlot
 * code.  Xlib drawing primitives are replaced by integer-pixel Cairo helpers
 * so that the original pixel geometry is preserved.  Pango is used for glyph
 * rendering, using the exact X11 Helvetica metrics for layout and placement.
\*************************************************************************/

#include "medm.h"
#include <math.h>
#include <float.h>
#include <time.h>
#include "medmPlotGtk.h"

#ifndef MIN
#  define MIN(a, b) ((a) < (b) ? (a) : (b))
#endif
#ifndef MAX
#  define MAX(a, b) ((a) > (b) ? (a) : (b))
#endif
#define SCIPLOT_SKIP_VAL (-FLT_MAX)
#define powi(a, i) ((double)pow(a, (double)((int)(i))))
#define DEG2RAD (3.1415926535897931160E0 / 180.0)
#define NUMPLOTLINEALLOC 5
#define NUMPLOTDATAEXTRA 25
#define NOT_DRAGGING 0
#define DRAGGING_NOTHING 1

#define COMPUTE_MIN_MAX 0
#define COMPUTE_MIN_ONLY 1
#define COMPUTE_MAX_ONLY 2
#define NO_COMPUTE_MIN_MAX 3

#define MAX_MAJOR_X 6
#define MAX_MAJOR_Y 8
#define NUMBER_MINOR 8

typedef double real;

typedef struct { real x, y; } realpair;
typedef struct { real x, y, y2, y3, y4; } realset;

/* ------------------------------------------------------------------ */
/* X11 Helvetica font metrics (queried from the X11 fonts used by     */
/* original MEDM/SciPlot: -adobe-helvetica-medium-r-normal--N-...).   */
/* ascent/descent are max_bounds (used by SciPlot FontHeight/Ascent/  */
/* Descent); fAscent/fDescent are the font metrics. widths are ASCII  */
/* 32..126 character widths from XTextWidth.                           */
/* ------------------------------------------------------------------ */
typedef struct
{
    int size;
    int ascent, descent;
    int fAscent, fDescent;
    const unsigned char widths[95];
} PlotXFInfo;

static const PlotXFInfo plotXFonts[] = {
    { 8, 9, 2, 8, 2, {
      2, 2, 3, 5, 5, 7, 6, 2, 3, 3, 3, 5, 2, 3, 2, 2, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 2, 2, 5, 4, 5, 5,
      9, 6, 6, 6, 6, 6, 5, 6, 6, 2, 4, 6, 5, 7, 6, 6, 6, 6, 6, 6, 4, 6, 6, 7, 6, 6, 6, 2, 2, 2, 5, 5,
      3, 4, 5, 4, 5, 4, 3, 5, 5, 2, 2, 4, 2, 6, 5, 5, 5, 5, 3, 4, 3, 4, 5, 6, 5, 4, 4, 2, 2, 2, 6 } },
    { 10, 11, 2, 10, 2, {
      3, 3, 4, 6, 6, 9, 8, 2, 4, 4, 4, 6, 3, 4, 3, 3, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 3, 3, 6, 5, 6, 6,
      11, 7, 7, 8, 8, 7, 6, 8, 8, 3, 5, 7, 6, 9, 8, 8, 7, 8, 7, 7, 5, 8, 7, 9, 7, 7, 7, 3, 3, 3, 6, 6,
      3, 5, 6, 5, 6, 5, 4, 6, 6, 2, 2, 5, 2, 8, 6, 6, 6, 6, 4, 5, 4, 5, 6, 8, 6, 5, 5, 3, 3, 3, 7 } },
    { 11, 11, 2, 10, 2, {
      3, 3, 4, 6, 6, 9, 8, 2, 4, 4, 4, 6, 3, 4, 3, 3, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 3, 3, 6, 5, 6, 6,
      11, 7, 7, 8, 8, 7, 6, 8, 8, 3, 5, 7, 6, 9, 8, 8, 7, 8, 7, 7, 5, 8, 7, 9, 7, 7, 7, 3, 3, 3, 6, 6,
      3, 5, 6, 5, 6, 5, 4, 6, 6, 2, 2, 5, 2, 8, 6, 6, 6, 6, 4, 5, 4, 5, 6, 8, 6, 5, 5, 3, 3, 3, 7 } },
    { 12, 12, 3, 11, 3, {
      4, 3, 5, 7, 7, 11, 9, 3, 4, 4, 5, 7, 4, 5, 3, 4, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 3, 3, 7, 7, 7, 7,
      12, 9, 8, 9, 9, 8, 8, 9, 9, 3, 7, 8, 7, 11, 9, 10, 8, 10, 8, 8, 7, 8, 9, 11, 9, 9, 9, 3, 4, 3, 6, 7,
      2, 7, 7, 7, 7, 7, 3, 7, 7, 3, 3, 6, 3, 9, 7, 7, 7, 7, 4, 6, 3, 7, 7, 9, 6, 7, 6, 4, 3, 4, 7 } },
    { 14, 14, 3, 13, 3, {
      4, 4, 5, 8, 8, 12, 10, 3, 5, 5, 7, 9, 3, 5, 3, 4, 8, 8, 8, 8, 8, 8, 8, 8, 8, 8, 3, 4, 8, 9, 8, 8,
      13, 11, 9, 10, 10, 9, 9, 11, 10, 5, 8, 10, 8, 13, 10, 11, 9, 11, 9, 9, 9, 10, 11, 15, 10, 9, 9, 4, 4, 4, 7, 8,
      5, 8, 8, 8, 8, 8, 3, 8, 8, 3, 3, 7, 3, 11, 8, 8, 8, 8, 5, 8, 4, 8, 8, 10, 7, 7, 7, 5, 3, 5, 8 } },
    { 17, 16, 4, 14, 4, {
      5, 5, 6, 9, 9, 14, 11, 3, 6, 6, 6, 10, 4, 5, 4, 5, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 4, 4, 10, 10, 10, 9,
      17, 11, 11, 12, 12, 11, 10, 13, 12, 4, 8, 11, 9, 13, 12, 13, 11, 13, 12, 11, 10, 12, 11, 15, 11, 11, 10, 5, 5, 5, 8, 9,
      6, 9, 9, 8, 9, 9, 5, 9, 9, 3, 4, 8, 3, 14, 9, 9, 9, 9, 5, 8, 5, 9, 8, 12, 8, 8, 8, 6, 4, 6, 10 } },
    { 18, 18, 4, 16, 5, {
      5, 6, 5, 10, 10, 16, 13, 3, 6, 6, 7, 10, 5, 7, 5, 5, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 5, 5, 10, 11, 10, 10,
      18, 12, 13, 14, 13, 11, 11, 14, 13, 6, 10, 13, 10, 16, 13, 15, 12, 15, 12, 13, 12, 13, 14, 18, 13, 14, 12, 5, 5, 5, 9, 10,
      4, 9, 11, 10, 11, 10, 6, 11, 10, 4, 4, 9, 4, 14, 10, 11, 11, 11, 6, 9, 6, 10, 10, 14, 10, 10, 9, 6, 4, 6, 10 } },
    { 20, 18, 4, 16, 4, {
      5, 6, 5, 10, 10, 16, 13, 3, 6, 6, 7, 10, 5, 6, 5, 5, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 5, 5, 10, 11, 10, 10,
      18, 13, 13, 14, 14, 13, 12, 15, 14, 6, 10, 13, 11, 16, 14, 15, 13, 15, 14, 13, 12, 14, 13, 18, 13, 13, 12, 5, 5, 5, 9, 11,
      4, 11, 11, 10, 11, 10, 6, 11, 10, 4, 4, 9, 4, 16, 10, 11, 11, 11, 6, 9, 6, 10, 10, 14, 10, 10, 9, 6, 5, 6, 10 } },
    { 24, 24, 5, 22, 5, {
      6, 6, 8, 14, 13, 22, 17, 6, 8, 8, 10, 14, 6, 8, 6, 7, 13, 13, 13, 13, 13, 13, 13, 13, 13, 13, 6, 6, 15, 15, 15, 12,
      25, 17, 17, 18, 18, 16, 14, 19, 18, 8, 13, 18, 14, 21, 18, 18, 16, 18, 17, 16, 16, 18, 17, 22, 17, 16, 15, 7, 7, 7, 12, 14,
      7, 13, 14, 12, 14, 13, 8, 14, 13, 6, 6, 12, 6, 20, 14, 13, 14, 14, 9, 12, 8, 14, 13, 18, 12, 13, 12, 8, 6, 8, 14 } },
    { 25, 24, 5, 22, 5, {
      6, 6, 8, 14, 13, 22, 17, 6, 8, 8, 10, 14, 6, 8, 6, 7, 13, 13, 13, 13, 13, 13, 13, 13, 13, 13, 6, 6, 15, 15, 15, 12,
      25, 17, 17, 18, 18, 16, 14, 19, 18, 8, 13, 18, 14, 21, 18, 18, 16, 18, 17, 16, 16, 18, 17, 22, 17, 16, 15, 7, 7, 7, 12, 14,
      7, 13, 14, 12, 14, 13, 8, 14, 13, 6, 6, 12, 6, 20, 14, 13, 14, 14, 9, 12, 8, 14, 13, 18, 12, 13, 12, 8, 6, 8, 14 } },
    { 34, 31, 7, 28, 7, {
      9, 9, 12, 19, 18, 29, 22, 6, 11, 11, 13, 19, 9, 11, 9, 9, 18, 18, 18, 18, 18, 18, 18, 18, 18, 18, 9, 9, 19, 19, 19, 18,
      34, 22, 22, 24, 24, 22, 20, 25, 24, 9, 16, 22, 18, 27, 24, 25, 22, 26, 24, 22, 20, 24, 22, 31, 22, 22, 20, 9, 9, 9, 16, 18,
      11, 18, 18, 16, 18, 18, 9, 18, 18, 7, 7, 16, 7, 27, 18, 18, 18, 18, 11, 16, 9, 18, 16, 23, 16, 16, 16, 11, 9, 11, 19 } }
};
#define NUM_XFONTS ((int)(sizeof(plotXFonts) / sizeof(plotXFonts[0])))

typedef struct
{
    int id;
    const PlotXFInfo *xf;
    PangoFontDescription *desc;
} PlotFont;

static PangoFontDescription *plotFontDescs[NUM_XFONTS];
static Boolean plotFontsInitialized = False;

static int plotPangoMetrics(PangoContext *ctx, PangoFontDescription *desc)
{
    PangoFontMetrics *m = pango_context_get_metrics(ctx, desc, NULL);
    int a = PANGO_PIXELS(pango_font_metrics_get_ascent(m));
    int d = PANGO_PIXELS(pango_font_metrics_get_descent(m));
    pango_font_metrics_unref(m);
    return a + d;
}

static void plotInitFonts(void)
{
    PangoContext *ctx;
    int i;

    if(plotFontsInitialized) return;
    ctx = pango_font_map_create_context(pango_cairo_font_map_get_default());
    for(i = 0; i < NUM_XFONTS; i++) {
        PangoFontDescription *d = pango_font_description_new();
        const PlotXFInfo *xf = &plotXFonts[i];
        double lo = 1.0, hi = (double)xf->size * 2.0;
        int target = xf->fAscent + xf->fDescent;
        int iter;
        pango_font_description_set_family(d, "Helvetica");
        for(iter = 0; iter < 32 && ctx; iter++) {
            double mid = (lo + hi) / 2.0;
            pango_font_description_set_absolute_size(d, mid * PANGO_SCALE);
            if(plotPangoMetrics(ctx, d) < target) lo = mid;
            else hi = mid;
        }
        pango_font_description_set_absolute_size(d,
            ((lo + hi) / 2.0) * PANGO_SCALE);
        plotFontDescs[i] = d;
    }
    if(ctx) g_object_unref(ctx);
    plotFontsInitialized = True;
}

static const PlotXFInfo *plotFindXFInfo(int size)
{
    int i, best = 0, bestDiff = 1 << 30;
    for(i = 0; i < NUM_XFONTS; i++) {
        int diff = abs(plotXFonts[i].size - size);
        if(diff < bestDiff) { bestDiff = diff; best = i; }
    }
    return &plotXFonts[best];
}

static void plotFontInit(PlotFont *f, int id)
{
    plotInitFonts();
    f->id = id;
    f->xf = plotFindXFInfo(id & 0xff);
    f->desc = plotFontDescs[f->xf - plotXFonts];
}

static int FontnumHeight(const PlotFont *f)
{
    return f->xf->ascent + f->xf->descent;
}

static int FontnumAscent(const PlotFont *f)
{
    return f->xf->ascent;
}

static int FontnumDescent(const PlotFont *f)
{
    return f->xf->descent;
}

static int FontnumTextWidth(const PlotFont *f, const char *c)
{
    int w = 0;
    const unsigned char *p = (const unsigned char *)c;
    if(!p) return 0;
    while(*p) {
        unsigned char ch = *p++;
        if(ch >= 32 && ch <= 126) w += f->xf->widths[ch - 32];
        else w += f->xf->widths['?' - 32];
    }
    return w;
}

/* ------------------------------------------------------------------ */
/* Backend structures                                                 */
/* ------------------------------------------------------------------ */
typedef struct
{
    real Origin;
    real Size;
    real Center;
    real TitlePos;
    real AxisPos;
    real LabelPos;
    real LegendPos;
    real LegendSize;
    real DrawOrigin;
    real DrawSize;
    real DrawMax;
    real MajorInc;
    int MajorNum;
    int MinorNum;
    int Precision;
    int FixedMargin;
    real Left;
    real Right;
} PlotAxis;

typedef struct
{
    int LineStyle;
    int FillStyle;
    Pixel LineColor;
    int PointStyle;
    Pixel PointColor;
    int number;
    int allocated;
    realpair *data;
    real markersize;
    realpair min, max;
    Boolean draw, used;
    int axis;
    int yside;
} PlotList;

struct _MedmPlot
{
    DisplayInfo *displayInfo;
    void *userData;
    unsigned int width, height;
    char *plotTitle;
    char *xlabel;
    char *ylabel;
    char *y2label;
    char *y3label;
    char *y4label;

    int Margin;
    int TitleMargin;
    int DefaultMarkerSize;
    int shadowThickness;

    Boolean ShowTitle;
    Boolean ShowXLabel;
    Boolean ShowYLabel;
    Boolean ShowY2Label;
    Boolean ShowY3Label;
    Boolean ShowY4Label;
    Boolean YAxisShow;
    Boolean Y2AxisShow;
    Boolean Y3AxisShow;
    Boolean Y4AxisShow;
    Boolean YAxisLeft;
    Boolean Y2AxisLeft;
    Boolean Y3AxisLeft;
    Boolean Y4AxisLeft;
    Boolean XLog;
    Boolean YLog;
    Boolean Y2Log;
    Boolean Y3Log;
    Boolean Y4Log;
    Boolean XTime;
    time_t XTimeBase;
    char *XTimeFormat;
    Boolean XAutoScale;
    Boolean YAutoScale;
    Boolean Y2AutoScale;
    Boolean Y3AutoScale;
    Boolean Y4AutoScale;
    Boolean XOrigin;
    Boolean YOrigin;
    Boolean Y2Origin;
    Boolean Y3Origin;
    Boolean Y4Origin;
    Boolean XAxisNumbers;
    Boolean YAxisNumbers;
    int medmFileVersion;

    Pixel backgroundPixel;
    Pixel foregroundPixel;
    Pixel shadowColor1;
    Pixel shadowColor2;

    PlotFont fonts[3];
    int titleFont;
    int labelFont;
    int axisFont;

    realset Min, Max, UserMin, UserMax;
    PlotAxis x, y, y2, y3, y4;

    int alloc_plotlist;
    int num_plotlist;
    PlotList *plotlist;

    Boolean needsCompute;
    Boolean computed_once;
};

static void plotComputeAll(MedmPlot *w, int type);

/* ------------------------------------------------------------------ */
/* Xlib-compatible integer pixel drawing helpers                      */
/* ------------------------------------------------------------------ */
static void plotFillRect(cairo_t *cr, int x, int y, int w, int h,
                         Pixel color)
{
    if(w <= 0 || h <= 0) return;
    cairo_save(cr);
    cairo_set_antialias(cr, CAIRO_ANTIALIAS_NONE);
    medmSetSourcePixel(cr, color);
    cairo_rectangle(cr, x, y, w, h);
    cairo_fill(cr);
    cairo_restore(cr);
}

static void plotHLine(cairo_t *cr, int x1, int x2, int y, Pixel color)
{
    int t;
    if(x1 > x2) { t = x1; x1 = x2; x2 = t; }
    plotFillRect(cr, x1, y, x2 - x1 + 1, 1, color);
}

static void plotVLine(cairo_t *cr, int x, int y1, int y2, Pixel color)
{
    int t;
    if(y1 > y2) { t = y1; y1 = y2; y2 = t; }
    plotFillRect(cr, x, y1, 1, y2 - y1 + 1, color);
}

/* Bresenham endpoint-inclusive line (same rasterization as XDrawLine used
   by the rest of the GTK port). */
static void plotLine(cairo_t *cr, int x1, int y1, int x2, int y2,
                     Pixel color)
{
    int dx, sx, dy, sy, err;
    if(x1 == x2) { plotVLine(cr, x1, y1, y2, color); return; }
    if(y1 == y2) { plotHLine(cr, x1, x2, y1, color); return; }
    dx = abs(x2 - x1);
    sx = (x1 < x2) ? 1 : -1;
    dy = -abs(y2 - y1);
    sy = (y1 < y2) ? 1 : -1;
    err = dx + dy;
    for(;;) {
        plotFillRect(cr, x1, y1, 1, 1, color);
        if(x1 == x2 && y1 == y2) break;
        {
            int e2 = 2 * err;
            if(e2 >= dy) { err += dy; x1 += sx; }
            if(e2 <= dx) { err += dx; y1 += sy; }
        }
    }
}

/* XDrawRectangle: outline occupies x..x+width and y..y+height. */
static void plotDrawRect(cairo_t *cr, int x, int y, int w, int h,
                         Pixel color)
{
    if(w < 0) w = 0;
    if(h < 0) h = 0;
    plotFillRect(cr, x, y, w + 1, 1, color);
    plotFillRect(cr, x, y + h, w + 1, 1, color);
    plotFillRect(cr, x, y, 1, h + 1, color);
    plotFillRect(cr, x + w, y, 1, h + 1, color);
}

/* XFillPolygon scanline fill (sample at integer y, ceil intersections,
   even-odd).  Convex and self-intersecting polygons are supported. */
static void plotFillPolygon(cairo_t *cr, const int pts[][2], int n,
                            Pixel color)
{
    int minY, maxY, y, i;
    if(n < 3) return;
    minY = maxY = pts[0][1];
    for(i = 1; i < n; i++) {
        if(pts[i][1] < minY) minY = pts[i][1];
        if(pts[i][1] > maxY) maxY = pts[i][1];
    }
    for(y = minY; y < maxY; y++) {
        double xs[32];
        int nx = 0, k;
        for(i = 0; i < n; i++) {
            int j = (i + 1) % n;
            int y1 = pts[i][1], y2 = pts[j][1];
            int x1 = pts[i][0], x2 = pts[j][0];
            int lo, hi;
            if(y1 == y2) continue;
            lo = MIN(y1, y2);
            hi = MAX(y1, y2);
            if(y >= lo && y < hi) {
                double t = (double)(y - y1) / (double)(y2 - y1);
                xs[nx++] = (double)x1 + t * (double)(x2 - x1);
                if(nx >= 32) break;
            }
        }
        for(i = 0; i < nx; i++) {
            for(k = i + 1; k < nx; k++) {
                if(xs[k] < xs[i]) {
                    double tmp = xs[i]; xs[i] = xs[k]; xs[k] = tmp;
                }
            }
        }
        for(i = 0; i + 1 < nx; i += 2) {
            int xStart = (int)ceil(xs[i]);
            int xEnd = (int)ceil(xs[i + 1]) - 1;
            if(xEnd >= xStart)
                plotFillRect(cr, xStart, y, xEnd - xStart + 1, 1, color);
        }
    }
}

static void plotDrawPolyLine(cairo_t *cr, const int pts[][2], int n,
                             Pixel color)
{
    int i;
    if(n < 2) return;
    for(i = 0; i < n; i++) {
        int j = (i + 1) % n;
        plotLine(cr, pts[i][0], pts[i][1], pts[j][0], pts[j][1], color);
    }
}

/* Approximate XDrawArc/XFillArc with Cairo integer-pixel drawing. */
static void plotFillArc(cairo_t *cr, int x, int y, unsigned int w,
                        unsigned int h, Pixel color)
{
    double cx, cy, rx, ry;
    if((int)w <= 0 || (int)h <= 0) return;
    rx = w / 2.0;
    ry = h / 2.0;
    cx = x + rx;
    cy = y + ry;
    cairo_save(cr);
    cairo_set_antialias(cr, CAIRO_ANTIALIAS_NONE);
    medmSetSourcePixel(cr, color);
    cairo_translate(cr, cx + 0.5, cy + 0.5);
    cairo_scale(cr, rx, ry);
    cairo_arc(cr, 0.0, 0.0, 1.0, 0.0, 2.0 * M_PI);
    cairo_fill(cr);
    cairo_restore(cr);
}

static void plotDrawArc(cairo_t *cr, int x, int y, unsigned int w,
                        unsigned int h, Pixel color)
{
    double cx, cy, rx, ry;
    if((int)w <= 0 || (int)h <= 0) return;
    rx = w / 2.0;
    ry = h / 2.0;
    cx = x + rx;
    cy = y + ry;
    cairo_save(cr);
    cairo_set_antialias(cr, CAIRO_ANTIALIAS_NONE);
    medmSetSourcePixel(cr, color);
    cairo_set_line_width(cr, 1.0);
    cairo_translate(cr, cx, cy);
    cairo_scale(cr, rx, ry);
    cairo_arc(cr, 0.0, 0.0, 1.0, 0.0, 2.0 * M_PI);
    cairo_stroke(cr);
    cairo_restore(cr);
}

static void plotDrawString(cairo_t *cr, const PlotFont *f, int x, int y,
                           const char *text, Pixel color)
{
    PangoLayout *layout;
    int baseline;
    if(!text || !*text || !f->desc) return;
    medmSetSourcePixel(cr, color);
    layout = pango_cairo_create_layout(cr);
    pango_layout_set_font_description(layout, f->desc);
    pango_layout_set_text(layout, text, -1);
    baseline = pango_layout_get_baseline(layout) / PANGO_SCALE;
    cairo_move_to(cr, x, y - baseline);
    pango_cairo_show_layout(cr, layout);
    g_object_unref(layout);
}

/* Vertical text: XDrawVString draws the string rotated 90 degrees CCW,
   reading bottom-to-top with the baseline at x. */
static void plotDrawVString(cairo_t *cr, const PlotFont *f, int x, int y,
                            const char *text, Pixel color)
{
    PangoLayout *layout;
    int baseline;
    if(!text || !*text || !f->desc) return;
    cairo_save(cr);
    cairo_translate(cr, x, y - 1);
    cairo_rotate(cr, -M_PI / 2.0);
    medmSetSourcePixel(cr, color);
    layout = pango_cairo_create_layout(cr);
    pango_layout_set_font_description(layout, f->desc);
    pango_layout_set_text(layout, text, -1);
    baseline = pango_layout_get_baseline(layout) / PANGO_SCALE;
    cairo_move_to(cr, 0, -baseline);
    pango_cairo_show_layout(cr, layout);
    g_object_unref(layout);
    cairo_restore(cr);
}

/* ------------------------------------------------------------------ */
/* SciPlot list management                                            */
/* ------------------------------------------------------------------ */
static int _ListNew(MedmPlot *w)
{
    int index;
    PlotList *p;
    Boolean found = False;

    for(index = 0; index < w->num_plotlist; index++) {
        p = w->plotlist + index;
        if(!p->used) { found = True; break; }
    }
    if(!found) {
        w->num_plotlist++;
        if(w->alloc_plotlist == 0) {
            w->alloc_plotlist = NUMPLOTLINEALLOC;
            w->plotlist = (PlotList *)calloc(w->alloc_plotlist,
                                             sizeof(PlotList));
        } else if(w->num_plotlist > w->alloc_plotlist) {
            int old = w->alloc_plotlist;
            w->alloc_plotlist += NUMPLOTLINEALLOC;
            w->plotlist = (PlotList *)realloc(w->plotlist,
                w->alloc_plotlist * sizeof(PlotList));
            if(w->plotlist) {
                memset(w->plotlist + old, 0,
                    NUMPLOTLINEALLOC * sizeof(PlotList));
            }
        }
        index = w->num_plotlist - 1;
        p = w->plotlist + index;
    }
    memset(p, 0, sizeof(*p));
    p->LineStyle = p->FillStyle = p->PointStyle = XtLINE_NONE;
    p->LineColor = p->PointColor = w->foregroundPixel;
    p->number = p->allocated = 0;
    p->data = NULL;
    p->draw = p->used = True;
    p->markersize = (real)w->DefaultMarkerSize;
    return index;
}

static void _ListDelete(PlotList *p)
{
    if(!p) return;
    p->draw = p->used = False;
    p->number = p->allocated = 0;
    if(p->data) free(p->data);
    p->data = NULL;
}

static PlotList *_ListFind(MedmPlot *w, int id)
{
    if(id >= 0 && id < w->num_plotlist) {
        PlotList *p = w->plotlist + id;
        if(p->used) return p;
    }
    return NULL;
}

static void _ListSetStyle(PlotList *p, int pcolor, int pstyle,
                          int lcolor, int lstyle, int fstyle)
{
    if(lstyle >= 0) p->LineStyle = lstyle;
    if(fstyle >= 0) p->FillStyle = fstyle;
    if(lcolor >= 0) p->LineColor = (Pixel)lcolor;
    if(pstyle >= 0) p->PointStyle = pstyle;
    if(pcolor >= 0) p->PointColor = (Pixel)pcolor;
}

static void _ListAllocData(PlotList *p, int num)
{
    if(p->data) {
        free(p->data);
        p->data = NULL;
        p->allocated = 0;
    }
    p->allocated = num + NUMPLOTDATAEXTRA;
    if(p->allocated < NUMPLOTDATAEXTRA) p->allocated = NUMPLOTDATAEXTRA;
    p->data = (realpair *)calloc(p->allocated, sizeof(realpair));
    if(!p->data) p->number = p->allocated = 0;
}

static void _ListReallocData(PlotList *p, int more)
{
    if(!p->data) {
        _ListAllocData(p, more);
    } else if(p->number + more > p->allocated) {
        int newAlloc = 2 * (p->number + more);
        realpair *nd = (realpair *)realloc(p->data,
                                           (size_t)newAlloc * sizeof(realpair));
        if(!nd) {
            p->number = p->allocated = 0;
            return;
        }
        memset(nd + p->allocated, 0,
               (size_t)(newAlloc - p->allocated) * sizeof(realpair));
        p->data = nd;
        p->allocated = newAlloc;
    }
}

static void _ListAddDouble(PlotList *p, int num, double *xlist, double *ylist)
{
    int i;
    _ListReallocData(p, num);
    if(p->data) {
        for(i = 0; i < num; i++) {
            p->data[i + p->number].x = xlist[i];
            p->data[i + p->number].y = ylist[i];
        }
        p->number += num;
    }
}

static void _ListSetDouble(PlotList *p, int num, double *xlist, double *ylist)
{
    if(!p->data || p->allocated < num) _ListAllocData(p, num);
    p->number = 0;
    _ListAddDouble(p, num, xlist, ylist);
}

static int SciPlotListCreateDouble(MedmPlot *w, int num,
                                   double *xlist, double *ylist, int axis)
{
    int idnum = _ListNew(w);
    PlotList *p = w->plotlist + idnum;
    _ListSetDouble(p, num, xlist, ylist);
    _ListSetStyle(p, (int)w->foregroundPixel, XtMARKER_CIRCLE,
                  (int)w->foregroundPixel, XtLINE_SOLID, XtLINE_NONE);
    p->axis = axis;
    return idnum;
}

static void SciPlotListUpdateDouble(MedmPlot *w, int idnum, int num,
                                    double *xlist, double *ylist)
{
    PlotList *p = _ListFind(w, idnum);
    if(p) {
        _ListSetDouble(p, num, xlist, ylist);
        w->needsCompute = True;
    }
}

static void SciPlotListDelete(MedmPlot *w, int idnum)
{
    PlotList *p = _ListFind(w, idnum);
    if(p) _ListDelete(p);
}

static void SciPlotListSetStyle(MedmPlot *w, int idnum, int pcolor,
                                int pstyle, int lcolor, int lstyle,
                                int fstyle, int axis, int yside)
{
    PlotList *p = _ListFind(w, idnum);
    if(!p) return;
    _ListSetStyle(p, pcolor, pstyle, lcolor, lstyle, fstyle);
    p->yside = yside;
    if(yside == 0) {
        switch(axis) {
        case CP_Y:  w->YAxisLeft = True; break;
        case CP_Y2: w->Y2AxisLeft = True; break;
        case CP_Y3: w->Y3AxisLeft = True; break;
        case CP_Y4: w->Y4AxisLeft = True; break;
        }
    } else {
        switch(axis) {
        case CP_Y:  w->YAxisLeft = False; break;
        case CP_Y2: w->Y2AxisLeft = False; break;
        case CP_Y3: w->Y3AxisLeft = False; break;
        case CP_Y4: w->Y4AxisLeft = False; break;
        }
    }
}

static void SciPlotListSetMarkerSize(MedmPlot *w, int idnum, double size)
{
    PlotList *p = _ListFind(w, idnum);
    if(p) p->markersize = size;
}

/* ------------------------------------------------------------------ */
/* SciPlot coordinate conversion and axis calculation                 */
/* ------------------------------------------------------------------ */
static real PlotX(MedmPlot *w, real xin)
{
    if(w->XLog)
        return w->x.Origin +
            ((log10(xin) - log10(w->x.DrawOrigin)) *
             (w->x.Size / w->x.DrawSize));
    return w->x.Origin +
        ((xin - w->x.DrawOrigin) * (w->x.Size / w->x.DrawSize));
}

static real PlotY(MedmPlot *w, real yin, int axis)
{
    real drawOrigin = 0, drawSize = 0;
    Boolean log = 0;
    switch(axis) {
    case CP_Y:
        drawOrigin = w->y.DrawOrigin; drawSize = w->y.DrawSize;
        log = w->YLog; break;
    case CP_Y2:
        drawOrigin = w->y2.DrawOrigin; drawSize = w->y2.DrawSize;
        log = w->Y2Log; break;
    case CP_Y3:
        drawOrigin = w->y3.DrawOrigin; drawSize = w->y3.DrawSize;
        log = w->Y3Log; break;
    case CP_Y4:
        drawOrigin = w->y4.DrawOrigin; drawSize = w->y4.DrawSize;
        log = w->Y4Log; break;
    }
    if(log)
        return w->y.Origin + w->y.Size -
            ((log10(yin) - log10(drawOrigin)) *
             (w->y.Size / drawSize));
    return w->y.Origin + w->y.Size -
        ((yin - drawOrigin) * (w->y.Size / drawSize));
}

static real CAdeltas[8] = {0.1, 0.2, 0.25, 0.5, 1.0, 2.0, 2.5, 5.0};
static int CAdecimals[8] = {0, 0, 1, 0, 0, 0, 1, 0};
static int CAminors[8] = {4, 4, 4, 5, 4, 4, 4, 5};

static void ComputeAxis(PlotAxis *axis, real min, real max, Boolean log,
                        Boolean timeaxis, int type, int max_major)
{
    real range, rel_range, rnorm, min_mag, max_mag, mag, delta,
        delta_order, calcmin, calcmax;
    int i, nexp, minornum = 0, majornum, majordecimals = 0, prec = 0;
    real deltaN, calcminN, calcmaxN;
    int majornumN;

    if(timeaxis) {
        min = floor(min);
        max = ceil(max);
    }
    min_mag = fabs(min);
    max_mag = fabs(max);
    mag = (max_mag > min_mag) ? max_mag : min_mag;
    range = max - min;
    rel_range = (mag > 0.) ? range / mag : range;

    if(log) {
        if(rel_range < DBL_EPSILON) {
            calcmin = (min > 0.) ?
                powi(10.0, (int)floor(log10(min))) : 1;
            calcmax = 10.0 * calcmin;
        } else {
            calcmin = powi(10.0, (int)floor(log10(min)));
            calcmax = powi(10.0, (int)ceil(log10(max)));
        }
        delta = 10.0;
        if(type == COMPUTE_MIN_MAX) {
            axis->DrawOrigin = calcmin;
            axis->DrawMax = calcmax;
        } else if(type == COMPUTE_MIN_ONLY) {
            axis->DrawOrigin = calcmin;
            calcmax = axis->DrawMax;
        } else if(type == COMPUTE_MAX_ONLY) {
            calcmin = axis->DrawOrigin;
            axis->DrawMax = calcmax;
        } else if(type == NO_COMPUTE_MIN_MAX) {
            calcmin = axis->DrawOrigin;
            calcmax = axis->DrawMax;
        }
        axis->DrawSize = log10(calcmax) - log10(calcmin);
        axis->MajorInc = delta;
        axis->MajorNum = (int)log10(calcmax / calcmin * 1.0001);
        axis->MinorNum = 10;
        axis->Precision = -(int)(log10(calcmin) * 1.0001);
        if(axis->Precision < 0) axis->Precision = 0;
    } else {
        if(rel_range < DBL_EPSILON) {
            real half_range = (mag > 0.) ? mag * .02 : .5;
            range = 2. * half_range;
            min -= half_range;
            max += half_range;
        }
        nexp = (int)floor(log10(range));
        rnorm = range / powi(10.0, nexp);
        i = 0;
        delta = CAdeltas[0] * powi(10.0, nexp);
        majornum = (int)ceil(rnorm / CAdeltas[0]);
        while(i < NUMBER_MINOR) {
            delta = CAdeltas[i];
            majornum = (int)ceil(rnorm / delta);
            if(majornum <= max_major) {
                majordecimals = CAdecimals[i];
                minornum = CAminors[i];
                i++;
                break;
            }
            i++;
        }
        if(i >= NUMBER_MINOR) {
            i = NUMBER_MINOR - 1;
            delta = CAdeltas[i];
            majornum = (int)ceil(rnorm / delta);
            majordecimals = CAdecimals[i];
            minornum = CAminors[i];
        }
        delta *= pow(10.0, nexp);

        if(timeaxis) {
            calcmax = max;
            calcmin = min;
        } else {
            calcmax = ceil(max / delta) * delta;
            calcmin = floor(min / delta) * delta;
        }

        majornumN = (int)ceil(rnorm / CAdeltas[i]);
        if(majornumN > 2) {
            deltaN = CAdeltas[i] * pow(10.0, nexp);
            calcmaxN = ceil(max / deltaN) * deltaN;
            calcminN = floor(min / deltaN) * deltaN;
            if((calcmax - calcmin) > (calcmaxN - calcminN)) {
                delta = deltaN;
                majornum = majornumN;
                majordecimals = CAdecimals[i];
                minornum = CAminors[i];
                if(!timeaxis) {
                    calcmax = calcmaxN;
                    calcmin = calcminN;
                }
            }
        }

        if(type == COMPUTE_MIN_MAX) {
            axis->DrawOrigin = calcmin;
            axis->DrawMax = calcmax;
        } else if(type == COMPUTE_MIN_ONLY) {
            axis->DrawOrigin = calcmin;
            calcmax = axis->DrawMax;
        } else if(type == COMPUTE_MAX_ONLY) {
            calcmin = axis->DrawOrigin;
            axis->DrawMax = calcmax;
        } else if(type == NO_COMPUTE_MIN_MAX) {
            calcmin = min;
            calcmax = max;
            axis->DrawOrigin = calcmin;
            axis->DrawMax = calcmax;
        }

        axis->DrawSize = calcmax - calcmin;
        axis->MajorNum = (int)floor((calcmax - calcmin) / delta + .5);
        axis->MinorNum = minornum;
        axis->MajorInc = delta;

        delta_order = log10(delta);
        prec = (delta_order > 0.0) ?
            -(int)floor(delta_order) + majordecimals :
            (int)ceil(-delta_order) + majordecimals;
        axis->Precision = (prec > 0) ? prec : 0;
    }
}

static void ComputeDrawingRange(MedmPlot *w, int type)
{
    ComputeAxis(&w->x, w->Min.x, w->Max.x, w->XLog, w->XTime,
                type, MAX_MAJOR_X);
    ComputeAxis(&w->y, w->Min.y, w->Max.y, w->YLog, False,
                type, MAX_MAJOR_Y);
    if(w->Y2AxisShow)
        ComputeAxis(&w->y2, w->Min.y2, w->Max.y2, w->Y2Log, False,
                    type, MAX_MAJOR_Y);
    if(w->Y3AxisShow)
        ComputeAxis(&w->y3, w->Min.y3, w->Max.y3, w->Y3Log, False,
                    type, MAX_MAJOR_Y);
    if(w->Y4AxisShow)
        ComputeAxis(&w->y4, w->Min.y4, w->Max.y4, w->Y4Log, False,
                    type, MAX_MAJOR_Y);
}

static void ComputeMinMax(MedmPlot *w)
{
    int i, j;
    PlotList *p;
    real val;
    Boolean firstx = True, firsty = True, firsty2 = True,
        firsty3 = True, firsty4 = True;

    w->Max.x = w->Max.y = w->Max.y2 = w->Max.y3 = w->Max.y4 = 10.0;
    w->Min.x = (w->XLog) ? 1.0 : 0.0;
    w->Min.y = (w->YLog) ? 1.0 : -10.0;
    w->Min.y2 = (w->Y2Log) ? 1.0 : -10.0;
    w->Min.y3 = (w->Y3Log) ? 1.0 : -10.0;
    w->Min.y4 = (w->Y4Log) ? 1.0 : -10.0;

    for(i = 0; i < w->num_plotlist; i++) {
        p = w->plotlist + i;
        if(p->draw) {
            for(j = 0; j < p->number; j++) {
                if(p->data[j].x > SCIPLOT_SKIP_VAL &&
                   p->data[j].y > SCIPLOT_SKIP_VAL) {
                    val = p->data[j].x;
                    if(!w->XLog || (w->XLog && (val > 0.0))) {
                        if(firstx) {
                            w->Min.x = w->Max.x = val;
                            firstx = False;
                        } else {
                            if(val > w->Max.x) w->Max.x = val;
                            else if(val < w->Min.x) w->Min.x = val;
                        }
                    }
                    val = p->data[j].y;
                    if(p->axis == CP_Y) {
                        if(!w->YLog || (w->YLog && (val > 0.0))) {
                            if(firsty) {
                                w->Min.y = w->Max.y = val;
                                firsty = False;
                            } else {
                                if(val > w->Max.y) w->Max.y = val;
                                else if(val < w->Min.y) w->Min.y = val;
                            }
                        }
                    } else if(p->axis == CP_Y2) {
                        if(!w->Y2Log || (w->Y2Log && (val > 0.0))) {
                            if(firsty2) {
                                w->Min.y2 = w->Max.y2 = val;
                                firsty2 = False;
                            } else {
                                if(val > w->Max.y2) w->Max.y2 = val;
                                else if(val < w->Min.y2) w->Min.y2 = val;
                            }
                        }
                    } else if(p->axis == CP_Y3) {
                        if(!w->Y3Log || (w->Y3Log && (val > 0.0))) {
                            if(firsty3) {
                                w->Min.y3 = w->Max.y3 = val;
                                firsty3 = False;
                            } else {
                                if(val > w->Max.y3) w->Max.y3 = val;
                                else if(val < w->Min.y3) w->Min.y3 = val;
                            }
                        }
                    } else if(p->axis == CP_Y4) {
                        if(!w->Y4Log || (w->Y4Log && (val > 0.0))) {
                            if(firsty4) {
                                w->Min.y4 = w->Max.y4 = val;
                                firsty4 = False;
                            } else {
                                if(val > w->Max.y4) w->Max.y4 = val;
                                else if(val < w->Min.y4) w->Min.y4 = val;
                            }
                        }
                    }
                }
            }
        }
    }
    if(!w->XAutoScale) {
        w->Min.x = w->UserMin.x;
        w->Max.x = w->UserMax.x;
    } else if(!w->XLog && w->XOrigin) {
        if(w->Min.x > 0.0) w->Min.x = 0.0;
        if(w->Max.x < 0.0) w->Max.x = 0.0;
    }
    if(!w->YAutoScale) {
        w->Min.y = w->UserMin.y;
        w->Max.y = w->UserMax.y;
    } else if(w->YLog && w->YOrigin) {
        if(w->Min.y > 0.0) w->Min.y = 0.0;
        if(w->Max.y < 0.0) w->Max.y = 0.0;
    }
    if(!w->Y2AutoScale) {
        w->Min.y2 = w->UserMin.y2;
        w->Max.y2 = w->UserMax.y2;
    } else if(w->Y2Log && w->Y2Origin) {
        if(w->Min.y2 > 0.0) w->Min.y2 = 0.0;
        if(w->Max.y2 < 0.0) w->Max.y2 = 0.0;
    }
    if(!w->Y3AutoScale) {
        w->Min.y3 = w->UserMin.y3;
        w->Max.y3 = w->UserMax.y3;
    } else if(w->Y3Log && w->Y3Origin) {
        if(w->Min.y3 > 0.0) w->Min.y3 = 0.0;
        if(w->Max.y3 < 0.0) w->Max.y3 = 0.0;
    }
    if(!w->Y4AutoScale) {
        w->Min.y4 = w->UserMin.y4;
        w->Max.y4 = w->UserMax.y4;
    } else if(w->Y4Log && w->Y4Origin) {
        if(w->Min.y4 > 0.0) w->Min.y4 = 0.0;
        if(w->Max.y4 < 0.0) w->Max.y4 = 0.0;
    }
}

static void ComputeDimensions(MedmPlot *w)
{
    real xextra, yextra, val, labelval, label_width,
        max_label_width = 0, max_label_width2 = 0,
        max_label_width3 = 0, max_label_width4 = 0;
    real y_major_incr, x, y, width, height, axisnumbersize,
        axisXlabelsize, axisYlabelsize;
    char label[16];
    int i, num_y_major, xmargin, ymargin;
    Boolean AxisOnLeft = False;
    const PlotFont *af = &w->fonts[w->axisFont];
    const PlotFont *lf = &w->fonts[w->labelFont];
    const PlotFont *tf = &w->fonts[w->titleFont];

    xextra = yextra = 0.;
    if(w->XTime)
        snprintf(label, sizeof(label), "08:00:00");
    else {
        val = w->x.DrawMax;
        snprintf(label, sizeof(label), "%.6g", val);
    }
    xextra = FontnumTextWidth(af, label) / 2.;
    if(xextra < 0.) xextra = 0.;
    yextra = FontnumHeight(af) / 2.0;

    if(w->YAxisShow) {
        max_label_width = 0.0;
        num_y_major = w->y.MajorNum;
        y_major_incr = w->y.MajorInc;
        val = w->y.DrawOrigin;
        for(i = 0; i <= num_y_major; i++) {
            if(i) val = (w->YLog) ? val * y_major_incr : val + y_major_incr;
            labelval = (w->YLog) ? val :
                floor(val / y_major_incr + .5) * y_major_incr;
            if(fabs(labelval) < DBL_MIN) labelval = 0.;
            snprintf(label, sizeof(label), "%.6g", labelval);
            label_width = FontnumTextWidth(af, label);
            if(label_width > max_label_width) max_label_width = label_width;
        }
    }
    if(w->Y2AxisShow) {
        max_label_width2 = 0.0;
        num_y_major = w->y2.MajorNum;
        y_major_incr = w->y2.MajorInc;
        val = w->y2.DrawOrigin;
        for(i = 0; i <= num_y_major; i++) {
            if(i) val = (w->Y2Log) ? val * y_major_incr : val + y_major_incr;
            labelval = (w->Y2Log) ? val :
                floor(val / y_major_incr + .5) * y_major_incr;
            if(fabs(labelval) < DBL_MIN) labelval = 0.;
            snprintf(label, sizeof(label), "%.6g", labelval);
            label_width = FontnumTextWidth(af, label);
            if(label_width > max_label_width2) max_label_width2 = label_width;
        }
    }
    if(w->Y3AxisShow) {
        max_label_width3 = 0.0;
        num_y_major = w->y3.MajorNum;
        y_major_incr = w->y3.MajorInc;
        val = w->y3.DrawOrigin;
        for(i = 0; i <= num_y_major; i++) {
            if(i) val = (w->Y3Log) ? val * y_major_incr : val + y_major_incr;
            labelval = (w->Y3Log) ? val :
                floor(val / y_major_incr + .5) * y_major_incr;
            if(fabs(labelval) < DBL_MIN) labelval = 0.;
            snprintf(label, sizeof(label), "%.6g", labelval);
            label_width = FontnumTextWidth(af, label);
            if(label_width > max_label_width3) max_label_width3 = label_width;
        }
    }
    if(w->Y4AxisShow) {
        max_label_width4 = 0.0;
        num_y_major = w->y4.MajorNum;
        y_major_incr = w->y4.MajorInc;
        val = w->y4.DrawOrigin;
        for(i = 0; i <= num_y_major; i++) {
            if(i) val = (w->Y4Log) ? val * y_major_incr : val + y_major_incr;
            labelval = (w->Y4Log) ? val :
                floor(val / y_major_incr + .5) * y_major_incr;
            if(fabs(labelval) < DBL_MIN) labelval = 0.;
            snprintf(label, sizeof(label), "%.6g", labelval);
            label_width = FontnumTextWidth(af, label);
            if(label_width > max_label_width4) max_label_width4 = label_width;
        }
    }

    if((w->YAxisShow && w->YAxisLeft) ||
       (w->Y2AxisShow && w->Y2AxisLeft) ||
       (w->Y3AxisShow && w->Y3AxisLeft) ||
       (w->Y4AxisShow && w->Y4AxisLeft))
        AxisOnLeft = True;
    if(w->width <= 250) {
        xmargin = 0;
        ymargin = w->Margin;
        xextra = 0;
    } else {
        xmargin = w->Margin;
        ymargin = w->Margin;
    }
    if(AxisOnLeft) x = 0;
    else x = (real)xmargin * 2 + xextra;
    if((w->medmFileVersion <= 30114) && (w->width > 250))
        x += (.035 * (real)w->width);
    y = (real)ymargin + yextra;

    width = (real)w->width - (real)xmargin - x - xextra - (real)xmargin;
    if((w->medmFileVersion <= 30114) && (w->width > 250))
        width -= (.032 * (real)w->width);
    height = (real)w->height - y;
    width -= w->shadowThickness;
    height -= w->shadowThickness;

    w->x.Origin = x;
    w->y.Origin = y;

    if(w->ShowTitle)
        height -= FontnumHeight(tf);
    axisXlabelsize = 0.0;
    axisYlabelsize = 0.0;
    axisnumbersize = (real)ymargin + FontnumHeight(af);
    height -= axisnumbersize;

    if(w->ShowXLabel) {
        axisXlabelsize = FontnumHeight(lf);
        height -= axisXlabelsize;
    }
    axisYlabelsize = (real)xmargin + FontnumHeight(lf);

    if(w->Y4AxisShow) {
        width -= axisYlabelsize;
        if(w->Y4AxisLeft) {
            width -= max_label_width4 + 2 * (real)xmargin;
            w->x.Origin += axisYlabelsize + max_label_width4 +
                2 * (real)xmargin;
            w->y4.AxisPos = w->x.Origin;
            w->y4.LabelPos = w->y4.AxisPos - max_label_width4 -
                (real)xmargin - (FontnumHeight(lf) / 2.0);
        } else {
            width -= max_label_width4;
            w->y4.AxisPos = w->x.Origin + width;
            w->y4.LabelPos = w->y4.AxisPos + max_label_width4 +
                3 * (real)xmargin;
            width -= 2 * (real)xmargin;
        }
    }
    if(w->Y3AxisShow) {
        width -= axisYlabelsize;
        if(w->Y3AxisLeft) {
            width -= max_label_width3 + 2 * (real)xmargin;
            w->x.Origin += axisYlabelsize + max_label_width3 +
                2 * (real)xmargin;
            w->y3.AxisPos = w->x.Origin;
            w->y3.LabelPos = w->y3.AxisPos - max_label_width3 -
                (real)xmargin - (FontnumHeight(lf) / 2.0);
        } else {
            width -= max_label_width3;
            w->y3.AxisPos = w->x.Origin + width;
            w->y3.LabelPos = w->y3.AxisPos + max_label_width3 +
                3 * (real)xmargin;
            width -= 2 * (real)xmargin;
        }
    }
    if(w->Y2AxisShow) {
        width -= axisYlabelsize;
        if(w->Y2AxisLeft) {
            width -= max_label_width2 + 2 * (real)xmargin;
            w->x.Origin += axisYlabelsize + max_label_width2 +
                2 * (real)xmargin;
            w->y2.AxisPos = w->x.Origin;
            w->y2.LabelPos = w->y2.AxisPos - max_label_width2 -
                (real)xmargin - (FontnumHeight(lf) / 2.0);
        } else {
            width -= max_label_width2;
            w->y2.AxisPos = w->x.Origin + width;
            w->y2.LabelPos = w->y2.AxisPos + max_label_width2 +
                3 * (real)xmargin;
            width -= 2 * (real)xmargin;
        }
    }
    if(w->YAxisShow) {
        width -= axisYlabelsize;
        if(w->YAxisLeft) {
            width -= max_label_width + 2 * (real)xmargin;
            w->x.Origin += axisYlabelsize + max_label_width +
                2 * (real)xmargin;
            w->x.AxisPos = w->x.Origin;
            w->x.LabelPos = w->x.AxisPos - max_label_width -
                (real)xmargin - (FontnumHeight(lf) / 2.0);
        } else {
            width -= max_label_width;
            w->x.AxisPos = w->x.Origin + width;
            w->x.LabelPos = w->x.AxisPos + max_label_width +
                3 * (real)xmargin;
        }
    }

    w->x.Size = width;
    w->y.Size = height;

    w->y.AxisPos = w->y.Origin + w->y.Size + (real)ymargin +
        FontnumAscent(af);
    w->y.LabelPos = w->y.Origin + w->y.Size + (real)ymargin +
        axisnumbersize;
    if(w->ShowTitle) {
        w->y.TitlePos = (real)w->height - (real)ymargin;
        w->x.TitlePos = (real)xmargin;
        if(w->medmFileVersion <= 30114)
            w->x.TitlePos += (.035 * (real)w->width);
    }
}

static void plotComputeAll(MedmPlot *w, int type)
{
    ComputeMinMax(w);
    ComputeDrawingRange(w, type);
    if(type == COMPUTE_MIN_MAX)
        ComputeDimensions(w);
    w->needsCompute = False;
    w->computed_once = True;
}

/* ------------------------------------------------------------------ */
/* Direct drawing wrappers (replace SciPlot drawlist item creation)   */
/* ------------------------------------------------------------------ */
static cairo_t *gPlotCr = NULL;

static void plotStrokeDashed(cairo_t *cr, int x1, int y1, int x2, int y2,
                             Pixel color, int style)
{
    /* X11 dash patterns: dotted = {1,1}, widedot = {1,4} */
    int on = 1, off = (style == XtLINE_DOTTED) ? 1 : 4;
    int dx = x2 - x1, dy = y2 - y1;
    int steps = MAX(abs(dx), abs(dy));
    int i;
    if(steps <= 0) {
        plotLine(cr, x1, y1, x2, y2, color);
        return;
    }
    for(i = 0; i <= steps; i++) {
        int phase = i % (on + off);
        if(phase < on) {
            int px = x1 + (int)floor((double)dx * i / steps + 0.5);
            int py = y1 + (int)floor((double)dy * i / steps + 0.5);
            plotFillRect(cr, px, py, 1, 1, color);
        }
    }
}

static void LineSet(MedmPlot *w, real x1, real y1, real x2, real y2,
                    int color, int style)
{
    int ix1, iy1, ix2, iy2;
    cairo_t *cr = gPlotCr;
    if(!cr || !w) return;
    if(style != XtLINE_SOLID && style != XtLINE_DOTTED &&
       style != XtLINE_WIDEDOT)
        return;
    ix1 = (int)(short)x1; iy1 = (int)(short)y1;
    ix2 = (int)(short)x2; iy2 = (int)(short)y2;
    if(style == XtLINE_SOLID)
        plotLine(cr, ix1, iy1, ix2, iy2, (Pixel)color);
    else
        plotStrokeDashed(cr, ix1, iy1, ix2, iy2, (Pixel)color, style);
}

static void RectSet(MedmPlot *w, real x1, real y1, real x2, real y2,
                    int color, int style)
{
    real x, y, width, height;
    cairo_t *cr = gPlotCr;
    UNREFERENCED(w);
    if(!cr) return;
    if(style != XtLINE_SOLID && style != XtLINE_DOTTED &&
       style != XtLINE_WIDEDOT)
        return;
    if(x1 < x2) { x = x1; width = x2 - x1 + 1; }
    else { x = x2; width = x1 - x2 + 1; }
    if(y1 < y2) { y = y1; height = y2 - y1 + 1; }
    else { y = y2; height = y1 - y2 + 1; }
    plotDrawRect(cr, (int)x, (int)y, (int)(unsigned int)width,
                 (int)(unsigned int)height, (Pixel)color);
}

static void FilledRectSet(MedmPlot *w, real x1, real y1, real x2, real y2,
                          int color, int style)
{
    real x, y, width, height;
    cairo_t *cr = gPlotCr;
    UNREFERENCED(w);
    if(!cr) return;
    if(x1 < x2) { x = x1; width = x2 - x1 + 1; }
    else { x = x2; width = x1 - x2 + 1; }
    if(y1 < y2) { y = y1; height = y2 - y1 + 1; }
    else { y = y2; height = y1 - y2 + 1; }
    plotFillRect(cr, (int)x, (int)y, (int)(unsigned int)width,
                 (int)(unsigned int)height, (Pixel)color);
    plotDrawRect(cr, (int)x, (int)y, (int)(unsigned int)width,
                 (int)(unsigned int)height, (Pixel)color);
}

static void TriSet(MedmPlot *w, real x1, real y1, real x2, real y2,
                   real x3, real y3, int color, int style)
{
    int pts[3][2];
    cairo_t *cr = gPlotCr;
    UNREFERENCED(w);
    if(!cr || (style != XtLINE_SOLID && style != XtLINE_DOTTED &&
               style != XtLINE_WIDEDOT)) return;
    pts[0][0] = (int)x1; pts[0][1] = (int)y1;
    pts[1][0] = (int)x2; pts[1][1] = (int)y2;
    pts[2][0] = (int)x3; pts[2][1] = (int)y3;
    plotDrawPolyLine(cr, pts, 3, (Pixel)color);
}

static void FilledTriSet(MedmPlot *w, real x1, real y1, real x2, real y2,
                         real x3, real y3, int color, int style)
{
    int pts[3][2];
    cairo_t *cr = gPlotCr;
    UNREFERENCED(w);
    if(!cr) return;
    pts[0][0] = (int)x1; pts[0][1] = (int)y1;
    pts[1][0] = (int)x2; pts[1][1] = (int)y2;
    pts[2][0] = (int)x3; pts[2][1] = (int)y3;
    plotFillPolygon(cr, pts, 3, (Pixel)color);
    if(style == XtLINE_SOLID || style == XtLINE_DOTTED ||
       style == XtLINE_WIDEDOT)
        plotDrawPolyLine(cr, pts, 3, (Pixel)color);
}

static void QuadSet(MedmPlot *w, real x1, real y1, real x2, real y2,
                    real x3, real y3, real x4, real y4, int color, int style)
{
    int pts[4][2];
    cairo_t *cr = gPlotCr;
    UNREFERENCED(w);
    if(!cr || (style != XtLINE_SOLID && style != XtLINE_DOTTED &&
               style != XtLINE_WIDEDOT)) return;
    pts[0][0] = (int)x1; pts[0][1] = (int)y1;
    pts[1][0] = (int)x2; pts[1][1] = (int)y2;
    pts[2][0] = (int)x3; pts[2][1] = (int)y3;
    pts[3][0] = (int)x4; pts[3][1] = (int)y4;
    plotDrawPolyLine(cr, pts, 4, (Pixel)color);
}

static void FilledQuadSet(MedmPlot *w, real x1, real y1, real x2, real y2,
                          real x3, real y3, real x4, real y4,
                          int color, int style)
{
    int pts[4][2];
    cairo_t *cr = gPlotCr;
    UNREFERENCED(w);
    if(!cr) return;
    pts[0][0] = (int)x1; pts[0][1] = (int)y1;
    pts[1][0] = (int)x2; pts[1][1] = (int)y2;
    pts[2][0] = (int)x3; pts[2][1] = (int)y3;
    pts[3][0] = (int)x4; pts[3][1] = (int)y4;
    plotFillPolygon(cr, pts, 4, (Pixel)color);
    if(style == XtLINE_SOLID || style == XtLINE_DOTTED ||
       style == XtLINE_WIDEDOT)
        plotDrawPolyLine(cr, pts, 4, (Pixel)color);
}

static void CircleSet(MedmPlot *w, real x, real y, real r,
                      int color, int style)
{
    cairo_t *cr = gPlotCr;
    UNREFERENCED(w);
    UNREFERENCED(style);
    if(!cr) return;
    plotDrawArc(cr, (int)(x - r), (int)(y - r),
                (unsigned int)(r * 2), (unsigned int)(r * 2),
                (Pixel)color);
}

static void FilledCircleSet(MedmPlot *w, real x, real y, real r,
                            int color, int style)
{
    cairo_t *cr = gPlotCr;
    UNREFERENCED(w);
    UNREFERENCED(style);
    if(!cr) return;
    plotFillArc(cr, (int)(x - r), (int)(y - r),
                (unsigned int)(r * 2), (unsigned int)(r * 2),
                (Pixel)color);
}

static void TextSet(MedmPlot *w, real x, real y, const char *text,
                    int color, int font)
{
    cairo_t *cr = gPlotCr;
    if(!cr || !w) return;
    plotDrawString(cr, &w->fonts[font], (int)x, (int)y, text, (Pixel)color);
}

static void TextCenter(MedmPlot *w, real x, real y, const char *text,
                       int color, int font)
{
    const PlotFont *f = &w->fonts[font];
    x -= FontnumTextWidth(f, text) / 2.0;
    y += FontnumHeight(f) / 2.0 - FontnumDescent(f);
    TextSet(w, x, y, text, color, font);
}

static void VTextSet(MedmPlot *w, real x, real y, const char *text,
                     int color, int font)
{
    cairo_t *cr = gPlotCr;
    if(!cr || !w) return;
    plotDrawVString(cr, &w->fonts[font], (int)x, (int)y, text, (Pixel)color);
}

static void VTextCenter(MedmPlot *w, real x, real y, const char *text,
                        int color, int font)
{
    const PlotFont *f = &w->fonts[font];
    x += FontnumHeight(f) / 2.0 - FontnumDescent(f);
    y += FontnumTextWidth(f, text) / 2.0;
    VTextSet(w, x, y, text, color, font);
}

/* ------------------------------------------------------------------ */
/* SciPlot drawing routines                                           */
/* ------------------------------------------------------------------ */
static void DrawMarker(MedmPlot *w, real xpaper, real ypaper, real size,
                       int color, int style)
{
    real sizex, sizey;
    switch(style) {
    case XtMARKER_CIRCLE:
        CircleSet(w, xpaper, ypaper, size, color, XtLINE_SOLID); break;
    case XtMARKER_FCIRCLE:
        FilledCircleSet(w, xpaper, ypaper, size, color, XtLINE_SOLID); break;
    case XtMARKER_SQUARE:
        size -= .5;
        RectSet(w, xpaper - size, ypaper - size,
                xpaper + size, ypaper + size, color, XtLINE_SOLID);
        break;
    case XtMARKER_FSQUARE:
        size -= .5;
        FilledRectSet(w, xpaper - size, ypaper - size,
                      xpaper + size, ypaper + size, color, XtLINE_SOLID);
        break;
    case XtMARKER_UTRIANGLE:
        sizex = size * .866; sizey = size / 2.0;
        TriSet(w, xpaper, ypaper - size, xpaper + sizex, ypaper + sizey,
               xpaper - sizex, ypaper + sizey, color, XtLINE_SOLID);
        break;
    case XtMARKER_FUTRIANGLE:
        sizex = size * .866; sizey = size / 2.0;
        FilledTriSet(w, xpaper, ypaper - size,
                     xpaper + sizex, ypaper + sizey,
                     xpaper - sizex, ypaper + sizey,
                     color, XtLINE_SOLID);
        break;
    case XtMARKER_DTRIANGLE:
        sizex = size * .866; sizey = size / 2.0;
        TriSet(w, xpaper, ypaper + size, xpaper + sizex, ypaper - sizey,
               xpaper - sizex, ypaper - sizey, color, XtLINE_SOLID);
        break;
    case XtMARKER_FDTRIANGLE:
        sizex = size * .866; sizey = size / 2.0;
        FilledTriSet(w, xpaper, ypaper + size,
                     xpaper + sizex, ypaper - sizey,
                     xpaper - sizex, ypaper - sizey,
                     color, XtLINE_SOLID);
        break;
    case XtMARKER_RTRIANGLE:
        sizey = size * .866; sizex = size / 2.0;
        TriSet(w, xpaper + size, ypaper, xpaper - sizex, ypaper + sizey,
               xpaper - sizex, ypaper - sizey, color, XtLINE_SOLID);
        break;
    case XtMARKER_FRTRIANGLE:
        sizey = size * .866; sizex = size / 2.0;
        FilledTriSet(w, xpaper + size, ypaper,
                     xpaper - sizex, ypaper + sizey,
                     xpaper - sizex, ypaper - sizey,
                     color, XtLINE_SOLID);
        break;
    case XtMARKER_LTRIANGLE:
        sizey = size * .866; sizex = size / 2.0;
        TriSet(w, xpaper - size, ypaper, xpaper + sizex, ypaper + sizey,
               xpaper + sizex, ypaper - sizey, color, XtLINE_SOLID);
        break;
    case XtMARKER_FLTRIANGLE:
        sizey = size * .866; sizex = size / 2.0;
        FilledTriSet(w, xpaper - size, ypaper,
                     xpaper + sizex, ypaper + sizey,
                     xpaper + sizex, ypaper - sizey,
                     color, XtLINE_SOLID);
        break;
    case XtMARKER_DIAMOND:
        QuadSet(w, xpaper, ypaper - size, xpaper + size, ypaper,
                xpaper, ypaper + size, xpaper - size, ypaper,
                color, XtLINE_SOLID);
        break;
    case XtMARKER_FDIAMOND:
        FilledQuadSet(w, xpaper, ypaper - size, xpaper + size, ypaper,
                      xpaper, ypaper + size, xpaper - size, ypaper,
                      color, XtLINE_SOLID);
        break;
    case XtMARKER_HOURGLASS:
        QuadSet(w, xpaper - size, ypaper - size,
                xpaper + size, ypaper - size,
                xpaper - size, ypaper + size,
                xpaper + size, ypaper + size,
                color, XtLINE_SOLID);
        break;
    case XtMARKER_FHOURGLASS:
        FilledQuadSet(w, xpaper - size, ypaper - size,
                      xpaper + size, ypaper - size,
                      xpaper - size, ypaper + size,
                      xpaper + size, ypaper + size,
                      color, XtLINE_SOLID);
        break;
    case XtMARKER_BOWTIE:
        QuadSet(w, xpaper - size, ypaper - size,
                xpaper - size, ypaper + size,
                xpaper + size, ypaper - size,
                xpaper + size, ypaper + size,
                color, XtLINE_SOLID);
        break;
    case XtMARKER_FBOWTIE:
        FilledQuadSet(w, xpaper - size, ypaper - size,
                      xpaper - size, ypaper + size,
                      xpaper + size, ypaper - size,
                      xpaper + size, ypaper + size,
                      color, XtLINE_SOLID);
        break;
    case XtMARKER_DOT:
        FilledCircleSet(w, xpaper, ypaper, 1.5, color, XtLINE_SOLID);
        break;
    default:
        break;
    }
}

static void DrawCartesianXLabelAndTitle(MedmPlot *w)
{
    if(w->ShowTitle)
        TextSet(w, w->x.TitlePos, w->y.TitlePos, w->plotTitle,
                (int)w->foregroundPixel, w->titleFont);
    if(w->ShowXLabel)
        TextCenter(w, w->x.Origin + w->x.Size / 2.0, w->y.LabelPos,
                   w->xlabel, (int)w->foregroundPixel, w->labelFont);
}

static void DrawCartesianYLabel(MedmPlot *w, int axis)
{
    int i, width, j = 4;
    PlotList *p;
    real axisLabelPos;
    const PlotFont *lf = &w->fonts[w->labelFont];

    switch(axis) {
    case CP_Y:
        if(!w->ShowYLabel) width = -10;
        else {
            VTextCenter(w, w->x.LabelPos, w->y.Origin + w->y.Size / 2.0,
                        w->ylabel, (int)w->foregroundPixel, w->labelFont);
            width = FontnumTextWidth(lf, w->ylabel);
        }
        axisLabelPos = w->x.LabelPos;
        if(w->Y2AxisShow || w->Y3AxisShow || w->Y4AxisShow) {
            for(i = 0; i < w->num_plotlist; i++) {
                p = w->plotlist + i;
                if(p->draw && p->axis == axis && w->width > 250) {
                    LineSet(w, axisLabelPos + j, w->y.Origin,
                            axisLabelPos + j,
                            w->y.Origin + ((w->y.Size - width) / 2.0) - 5,
                            (int)p->LineColor, XtLINE_SOLID);
                    LineSet(w, axisLabelPos + j,
                            w->y.Origin + w->y.Size,
                            axisLabelPos + j,
                            w->y.Origin + ((w->y.Size + width) / 2.0) + 5,
                            (int)p->LineColor, XtLINE_SOLID);
                    j = j - 2;
                }
            }
        }
        break;
    case CP_Y2:
        if(!w->ShowY2Label) width = -10;
        else {
            VTextCenter(w, w->y2.LabelPos, w->y.Origin + w->y.Size / 2.0,
                        w->y2label, (int)w->foregroundPixel, w->labelFont);
            width = FontnumTextWidth(lf, w->y2label);
        }
        axisLabelPos = w->y2.LabelPos;
        if(w->YAxisShow || w->Y3AxisShow || w->Y4AxisShow) {
            for(i = 0; i < w->num_plotlist; i++) {
                p = w->plotlist + i;
                if(p->draw && p->axis == axis && w->width > 250) {
                    LineSet(w, axisLabelPos + j, w->y.Origin,
                            axisLabelPos + j,
                            w->y.Origin + ((w->y.Size - width) / 2.0) - 5,
                            (int)p->LineColor, XtLINE_SOLID);
                    LineSet(w, axisLabelPos + j,
                            w->y.Origin + w->y.Size, axisLabelPos + j,
                            w->y.Origin + ((w->y.Size + width) / 2.0) + 5,
                            (int)p->LineColor, XtLINE_SOLID);
                    j = j - 2;
                }
            }
        }
        break;
    case CP_Y3:
        if(!w->ShowY3Label) width = -10;
        else {
            VTextCenter(w, w->y3.LabelPos, w->y.Origin + w->y.Size / 2.0,
                        w->y3label, (int)w->foregroundPixel, w->labelFont);
            width = FontnumTextWidth(lf, w->y3label);
        }
        axisLabelPos = w->y3.LabelPos;
        if(w->YAxisShow || w->Y2AxisShow || w->Y4AxisShow) {
            for(i = 0; i < w->num_plotlist; i++) {
                p = w->plotlist + i;
                if(p->draw && p->axis == axis && w->width > 250) {
                    LineSet(w, axisLabelPos + j, w->y.Origin,
                            axisLabelPos + j,
                            w->y.Origin + ((w->y.Size - width) / 2.0) - 5,
                            (int)p->LineColor, XtLINE_SOLID);
                    LineSet(w, axisLabelPos + j,
                            w->y.Origin + w->y.Size, axisLabelPos + j,
                            w->y.Origin + ((w->y.Size + width) / 2.0) + 5,
                            (int)p->LineColor, XtLINE_SOLID);
                    j = j - 2;
                }
            }
        }
        break;
    case CP_Y4:
        if(!w->ShowY4Label) width = -10;
        else {
            VTextCenter(w, w->y4.LabelPos, w->y.Origin + w->y.Size / 2.0,
                        w->y4label, (int)w->foregroundPixel, w->labelFont);
            width = FontnumTextWidth(lf, w->y4label);
        }
        axisLabelPos = w->y4.LabelPos;
        if(w->YAxisShow || w->Y2AxisShow || w->Y3AxisShow) {
            for(i = 0; i < w->num_plotlist; i++) {
                p = w->plotlist + i;
                if(p->draw && p->axis == axis && w->width > 250) {
                    LineSet(w, axisLabelPos + j, w->y.Origin,
                            axisLabelPos + j,
                            w->y.Origin + ((w->y.Size - width) / 2.0) - 5,
                            (int)p->LineColor, XtLINE_SOLID);
                    LineSet(w, axisLabelPos + j,
                            w->y.Origin + w->y.Size, axisLabelPos + j,
                            w->y.Origin + ((w->y.Size + width) / 2.0) + 5,
                            (int)p->LineColor, XtLINE_SOLID);
                    j = j - 2;
                }
            }
        }
        break;
    }
}

static void DrawCartesianXMajorAndMinor(MedmPlot *w)
{
    real x, y0_pos, x1_pos, y1_pos, x1_val, y1_val, x_major_incr,
        minorval, majorval;
    int i, j, num_x_major;
    Pixel fg = w->foregroundPixel;

    if(w->XTime) {
        num_x_major = w->x.MajorNum + 1;
        x_major_incr = ceil(w->x.MajorInc);
    } else {
        num_x_major = w->x.MajorNum;
        x_major_incr = w->x.MajorInc;
    }
    x1_val = w->x.DrawOrigin;
    y1_val = w->y.DrawOrigin;
    x1_pos = PlotX(w, x1_val);
    y1_pos = PlotY(w, y1_val, CP_Y);
    y0_pos = y1_pos;

    LineSet(w, x1_pos, y0_pos + 4, x1_pos, y0_pos - 4,
            (int)fg, XtLINE_SOLID);

    majorval = x1_val;
    for(i = 0; i < num_x_major; i++) {
        if(w->XLog) {
            for(j = 2; j < w->x.MinorNum; j++) {
                minorval = majorval * (real)j;
                x = PlotX(w, minorval);
                LineSet(w, x, y0_pos + 2, x, y0_pos - 2,
                        (int)fg, XtLINE_SOLID);
            }
            majorval *= x_major_incr;
        } else {
            for(j = 1; j < w->x.MinorNum; j++) {
                minorval = majorval + x_major_incr * (real)j / w->x.MinorNum;
                x = PlotX(w, minorval);
                if(w->XTime && minorval > w->x.DrawMax) break;
                LineSet(w, x, y0_pos + 2, x, y0_pos - 2,
                        (int)fg, XtLINE_SOLID);
            }
            majorval += x_major_incr;
        }
        x = PlotX(w, majorval);
        if(w->XTime && majorval > w->x.DrawMax) break;
        LineSet(w, x, y0_pos + 4, x, y0_pos - 4, (int)fg, XtLINE_SOLID);
    }
}

static void DrawCartesianYMajorAndMinor(MedmPlot *w, int axis)
{
    real y, y1_pos, y1_val = 0, y_major_incr = 0, minorval, majorval,
        x = 0;
    int i, j, num_y_major = 0, num_y_minor = 0, log = 0, offset = 0;
    Boolean leftside = True;
    Pixel fg = w->foregroundPixel;

    switch(axis) {
    case CP_Y:
        num_y_minor = w->y.MinorNum; num_y_major = w->y.MajorNum;
        y_major_incr = w->y.MajorInc; y1_val = w->y.DrawOrigin;
        x = w->x.AxisPos; log = w->YLog; leftside = w->YAxisLeft; break;
    case CP_Y2:
        num_y_minor = w->y2.MinorNum; num_y_major = w->y2.MajorNum;
        y_major_incr = w->y2.MajorInc; y1_val = w->y2.DrawOrigin;
        x = w->y2.AxisPos; log = w->Y2Log; leftside = w->Y2AxisLeft; break;
    case CP_Y3:
        num_y_minor = w->y3.MinorNum; num_y_major = w->y3.MajorNum;
        y_major_incr = w->y3.MajorInc; y1_val = w->y3.DrawOrigin;
        x = w->y3.AxisPos; log = w->Y3Log; leftside = w->Y3AxisLeft; break;
    case CP_Y4:
        num_y_minor = w->y4.MinorNum; num_y_major = w->y4.MajorNum;
        y_major_incr = w->y4.MajorInc; y1_val = w->y4.DrawOrigin;
        x = w->y4.AxisPos; log = w->Y4Log; leftside = w->Y4AxisLeft; break;
    }
    y1_pos = PlotY(w, w->y.DrawOrigin, CP_Y);
    LineSet(w, x + 5, y1_pos, x - 5, y1_pos, (int)fg, XtLINE_SOLID);

    majorval = y1_val;
    for(i = 0; i < num_y_major; i++) {
        offset = leftside ? 3 : -3;
        if(log) {
            for(j = 2; j < num_y_minor; j++) {
                minorval = majorval * (real)j;
                y = PlotY(w, minorval, axis);
                LineSet(w, x, y, x + offset, y, (int)fg, XtLINE_SOLID);
            }
            majorval *= y_major_incr;
        } else {
            for(j = 1; j < num_y_minor; j++) {
                minorval = majorval + y_major_incr * (real)j / num_y_minor;
                y = PlotY(w, minorval, axis);
                LineSet(w, x, y, x + offset, y, (int)fg, XtLINE_SOLID);
            }
            majorval += y_major_incr;
        }
        y = PlotY(w, majorval, axis);
        LineSet(w, x - 5, y, x + 5, y, (int)fg, XtLINE_SOLID);
    }
}

static void DrawCartesianXAxis(MedmPlot *w, int type)
{
    real x, xx = 0, x1_pos, y1_pos, x2_pos, y0_pos, x1_val, y1_val,
        x_major_incr, majorval, labelval, xpos = 0;
    int i, num_x_major;
    char label[80];
    time_t tval;
    struct tm *ts;
    Pixel fg = w->foregroundPixel;
    const PlotFont *af = &w->fonts[w->axisFont];

    if(w->XTime) {
        num_x_major = w->x.MajorNum + 1;
        x_major_incr = ceil(w->x.MajorInc);
    } else {
        num_x_major = w->x.MajorNum;
        x_major_incr = w->x.MajorInc;
    }
    x1_val = w->x.DrawOrigin;
    y1_val = w->y.DrawOrigin;
    x1_pos = PlotX(w, x1_val);
    y1_pos = PlotY(w, y1_val, CP_Y);
    x2_pos = PlotX(w, w->x.DrawMax);
    y0_pos = y1_pos;
    w->y.AxisPos = y0_pos + (real)w->Margin + FontnumAscent(af);

    LineSet(w, x1_pos, y0_pos, x2_pos, y0_pos, (int)fg, XtLINE_SOLID);

    if(y0_pos == y1_pos) {
        if(w->XTime) {
            tval = (time_t)x1_val;
            ts = localtime(&tval);
            if(ts) strftime(label, sizeof(label),
                            w->XTimeFormat ? w->XTimeFormat : "", ts);
            else label[0] = '\0';
        } else {
            snprintf(label, sizeof(label), "%.6g", x1_val);
        }
        TextSet(w, ceil(x1_pos - FontnumTextWidth(af, label) / 2.),
                w->y.AxisPos, label, (int)fg, w->axisFont);
    }

    majorval = x1_val;
    for(i = 0; i < num_x_major; i++) {
        if(w->XLog) majorval *= x_major_incr;
        else majorval += x_major_incr;
        x = PlotX(w, majorval);
        if(w->XTime) {
            if(majorval > w->x.DrawMax) break;
            labelval = majorval;
            if(fabs(labelval) < DBL_MIN) labelval = 0.;
            tval = (time_t)labelval;
            ts = localtime(&tval);
            if(ts) strftime(label, sizeof(label),
                            w->XTimeFormat ? w->XTimeFormat : "", ts);
            else label[0] = '\0';
        } else {
            labelval = (w->XLog) ? majorval :
                floor(majorval / x_major_incr + .5) * x_major_incr;
            if(fabs(labelval) < DBL_MIN) labelval = 0.;
            snprintf(label, sizeof(label), "%.6g", labelval);
        }
        xx = FontnumTextWidth(af, label) / 2.;
        if((y0_pos == y1_pos) ||
           ((ceil(x + xx) < x2_pos) && (ceil(x - xx) > x1_pos))) {
            xpos = ceil(x - xx);
            TextSet(w, xpos, w->y.AxisPos, label, (int)fg, w->axisFont);
        }
    }
    if(w->XTime && xpos > 0) {
        Boolean AxisOnRight = False;
        if((w->YAxisShow && !w->YAxisLeft) ||
           (w->Y2AxisShow && !w->Y2AxisLeft) ||
           (w->Y3AxisShow && !w->Y3AxisLeft) ||
           (w->Y4AxisShow && !w->Y4AxisLeft))
            AxisOnRight = True;
        if(((xpos + xx * 2.) < (x2_pos - xx)) && AxisOnRight == False) {
            tval = (time_t)w->x.DrawMax;
            ts = localtime(&tval);
            if(ts) strftime(label, sizeof(label),
                            w->XTimeFormat ? w->XTimeFormat : "", ts);
            else label[0] = '\0';
            TextSet(w, ceil(x2_pos - FontnumTextWidth(af, label) / 2.),
                    w->y.AxisPos, label, (int)fg, w->axisFont);
        }
    }
    if(type == 0) { /* DRAW_ALL */
        DrawCartesianXMajorAndMinor(w);
        DrawCartesianXLabelAndTitle(w);
    } else if(type == 2) { /* DRAW_NO_LABELS */
        DrawCartesianXMajorAndMinor(w);
    }
}

static void DrawCartesianYAxis(MedmPlot *w, int type, int axis)
{
    real y, y1_pos, y2_pos, y1_val = 0, y_major_incr = 1,
        majorval, labelval, height, x = 0;
    int i, num_y_major = 0, offset = 0, log = 0;
    char label[16];
    Boolean leftside = True;
    Pixel fg = w->foregroundPixel;
    const PlotFont *af = &w->fonts[w->axisFont];

    height = FontnumHeight(af);
    switch(axis) {
    case CP_Y:
        num_y_major = w->y.MajorNum; y_major_incr = w->y.MajorInc;
        y1_val = w->y.DrawOrigin; x = w->x.AxisPos; log = w->YLog;
        leftside = w->YAxisLeft; break;
    case CP_Y2:
        num_y_major = w->y2.MajorNum; y_major_incr = w->y2.MajorInc;
        y1_val = w->y2.DrawOrigin; x = w->y2.AxisPos; log = w->Y2Log;
        leftside = w->Y2AxisLeft; break;
    case CP_Y3:
        num_y_major = w->y3.MajorNum; y_major_incr = w->y3.MajorInc;
        y1_val = w->y3.DrawOrigin; x = w->y3.AxisPos; log = w->Y3Log;
        leftside = w->Y3AxisLeft; break;
    case CP_Y4:
        num_y_major = w->y4.MajorNum; y_major_incr = w->y4.MajorInc;
        y1_val = w->y4.DrawOrigin; x = w->y4.AxisPos; log = w->Y4Log;
        leftside = w->Y4AxisLeft; break;
    }
    y1_pos = PlotY(w, w->y.DrawOrigin, CP_Y);
    y2_pos = PlotY(w, w->y.DrawMax, CP_Y);

    LineSet(w, x, y1_pos, x, y2_pos, (int)fg, XtLINE_SOLID);

    snprintf(label, sizeof(label), "%.6g", y1_val);
    if(leftside)
        offset = -5 - FontnumTextWidth(af, label);
    else
        offset = 8;
    y = y1_pos + height / 2.0 - FontnumDescent(af);
    TextSet(w, x + offset, y, label, (int)fg, w->axisFont);

    majorval = y1_val;
    for(i = 0; i < num_y_major; i++) {
        if(log) majorval *= y_major_incr;
        else majorval += y_major_incr;
        y = PlotY(w, majorval, axis);
        labelval = (log) ? majorval :
            floor(majorval / y_major_incr + .5) * y_major_incr;
        if(fabs(labelval) < DBL_MIN) labelval = 0.;
        snprintf(label, sizeof(label), "%.6g", labelval);
        if(leftside)
            offset = -5 - FontnumTextWidth(af, label);
        else
            offset = 8;
        y += height / 2.0 - FontnumDescent(af);
        TextSet(w, x + offset, y, label, (int)fg, w->axisFont);
    }
    if(type == 0) { /* DRAW_ALL */
        DrawCartesianYMajorAndMinor(w, axis);
        DrawCartesianYLabel(w, axis);
    } else if(type == 2) { /* DRAW_NO_LABELS */
        DrawCartesianYMajorAndMinor(w, axis);
    }
}

static void DrawCartesianAxes(MedmPlot *w, int type)
{
    DrawCartesianXAxis(w, type);
    if(w->YAxisShow) DrawCartesianYAxis(w, type, CP_Y);
    if(w->Y2AxisShow) DrawCartesianYAxis(w, type, CP_Y2);
    if(w->Y3AxisShow) DrawCartesianYAxis(w, type, CP_Y3);
    if(w->Y4AxisShow) DrawCartesianYAxis(w, type, CP_Y4);
}

static void DrawCartesianPlot(MedmPlot *w)
{
    int i, j, jstart;
    PlotList *p;
    Boolean AxisOnRight = False;
    cairo_t *cr = gPlotCr;

    if(!cr) return;
    if((w->YAxisShow && !w->YAxisLeft) ||
       (w->Y2AxisShow && !w->Y2AxisLeft) ||
       (w->Y3AxisShow && !w->Y3AxisLeft) ||
       (w->Y4AxisShow && !w->Y4AxisLeft))
        AxisOnRight = True;

    /* Original ClipSet clips lines (and fill-under) to plot rectangle */
    cairo_save(cr);
    /* Original SciPlot ClipSet stores the clip rectangle in short fields:
       x=Origin, y=Origin, width=x.Size, height=y.Size (truncated). */
    cairo_rectangle(cr, (int)(short)w->x.Origin, (int)(short)w->y.Origin,
                    (int)(short)w->x.Size, (int)(short)w->y.Size);
    cairo_clip(cr);

    for(i = 0; i < w->num_plotlist; i++) {
        p = w->plotlist + i;
        if(p->draw) {
            real x1 = 0, y1 = 0, x2 = 0, y2 = 0, y0 = 0;
            Boolean skipnext = False;
            jstart = 0;
            while(jstart < p->number &&
                  ((p->data[jstart].x <= SCIPLOT_SKIP_VAL ||
                    p->data[jstart].y <= SCIPLOT_SKIP_VAL) ||
                   (w->XLog && (p->data[jstart].x <= 0.0)) ||
                   ((p->axis == CP_Y) && w->YLog && (p->data[jstart].y <= 0.0)) ||
                   ((p->axis == CP_Y2) && w->Y2Log && (p->data[jstart].y <= 0.0)) ||
                   ((p->axis == CP_Y3) && w->Y3Log && (p->data[jstart].y <= 0.0)) ||
                   ((p->axis == CP_Y4) && w->Y4Log && (p->data[jstart].y <= 0.0))))
                jstart++;
            if(jstart < p->number) {
                x1 = PlotX(w, p->data[jstart].x);
                y1 = PlotY(w, p->data[jstart].y, p->axis);
            }
            for(j = jstart; j < p->number; j++) {
                if(p->data[j].x <= SCIPLOT_SKIP_VAL ||
                   p->data[j].y <= SCIPLOT_SKIP_VAL) {
                    skipnext = True;
                    continue;
                }
                if(!((w->XLog && (p->data[j].x <= 0.0)) ||
                     ((p->axis == CP_Y) && w->YLog && (p->data[j].y <= 0.0)) ||
                     ((p->axis == CP_Y2) && w->Y2Log && (p->data[j].y <= 0.0)) ||
                     ((p->axis == CP_Y3) && w->Y3Log && (p->data[j].y <= 0.0)) ||
                     ((p->axis == CP_Y4) && w->Y4Log && (p->data[j].y <= 0.0)))) {
                    x2 = PlotX(w, p->data[j].x);
                    y2 = PlotY(w, p->data[j].y, p->axis);
                    if(!skipnext) {
                        if(p->FillStyle == XtLINE_NONE) {
                            if(p->LineStyle == XtLINE_STEP) {
                                LineSet(w, x1, y1, x2, y1,
                                        (int)p->LineColor, XtLINE_SOLID);
                                if(AxisOnRight && p->data[j].x == w->x.DrawMax)
                                    x2--;
                                LineSet(w, x2, y1, x2, y2,
                                        (int)p->LineColor, XtLINE_SOLID);
                                if(j + 1 == p->number) {
                                    x1 = PlotX(w, w->x.DrawMax);
                                    LineSet(w, x2, y2, x1, y2,
                                            (int)p->LineColor, XtLINE_SOLID);
                                }
                            } else {
                                LineSet(w, x1, y1, x2, y2,
                                        (int)p->LineColor, p->LineStyle);
                            }
                        } else {
                            switch(p->axis) {
                            case CP_Y:
                                if(w->y.DrawOrigin > 0) y0 = w->y.DrawOrigin;
                                else if(w->y.DrawOrigin + w->y.DrawSize < 0)
                                    y0 = w->y.DrawOrigin + w->y.DrawSize;
                                else y0 = 0;
                                y0 = PlotY(w, y0, p->axis);
                                break;
                            case CP_Y2:
                                if(w->y2.DrawOrigin > 0) y0 = w->y2.DrawOrigin;
                                else if(w->y2.DrawOrigin + w->y2.DrawSize < 0)
                                    y0 = w->y2.DrawOrigin + w->y2.DrawSize;
                                else y0 = 0;
                                y0 = PlotY(w, y0, p->axis);
                                break;
                            case CP_Y3:
                                if(w->y3.DrawOrigin > 0) y0 = w->y3.DrawOrigin;
                                else if(w->y3.DrawOrigin + w->y3.DrawSize < 0)
                                    y0 = w->y3.DrawOrigin + w->y3.DrawSize;
                                else y0 = 0;
                                y0 = PlotY(w, y0, p->axis);
                                break;
                            case CP_Y4:
                                if(w->y4.DrawOrigin > 0) y0 = w->y4.DrawOrigin;
                                else if(w->y4.DrawOrigin + w->y4.DrawSize < 0)
                                    y0 = w->y4.DrawOrigin + w->y4.DrawSize;
                                else y0 = 0;
                                y0 = PlotY(w, y0, p->axis);
                                break;
                            }
                            FilledQuadSet(w, x1, y1, x2, y2, x2, y0, x1, y0,
                                          (int)p->LineColor, p->LineStyle);
                        }
                    }
                    x1 = x2;
                    y1 = y2;
                }
                skipnext = False;
            }
        }
    }
    cairo_restore(cr);

    for(i = 0; i < w->num_plotlist; i++) {
        p = w->plotlist + i;
        if(p->draw) {
            real x2, y2;
            for(j = 0; j < p->number; j++) {
                if(!((w->XLog && (p->data[j].x <= 0.0)) ||
                     ((p->axis == CP_Y) && w->YLog && (p->data[j].y <= 0.0)) ||
                     ((p->axis == CP_Y2) && w->Y2Log && (p->data[j].y <= 0.0)) ||
                     ((p->axis == CP_Y3) && w->Y3Log && (p->data[j].y <= 0.0)) ||
                     ((p->axis == CP_Y4) && w->Y4Log && (p->data[j].y <= 0.0)) ||
                     p->data[j].x <= SCIPLOT_SKIP_VAL ||
                     p->data[j].y <= SCIPLOT_SKIP_VAL)) {
                    x2 = PlotX(w, p->data[j].x);
                    y2 = PlotY(w, p->data[j].y, p->axis);
                    if(x2 >= w->x.Origin &&
                       x2 <= w->x.Origin + w->x.Size &&
                       y2 >= w->y.Origin &&
                       y2 <= w->y.Origin + w->y.Size) {
                        DrawMarker(w, x2, y2, p->markersize,
                                   (int)p->PointColor, p->PointStyle);
                    }
                }
            }
        }
    }
}

static void DrawShadow(MedmPlot *w, Boolean raised, real x, real y,
                       real width, real height)
{
    int i, color1, color2, color;
    if(w->shadowThickness <= 0) return;
    if(height > 0) height--;
    if(width > 0) width--;
    color1 = (int)w->shadowColor1;
    color2 = (int)w->shadowColor2;
    for(i = 0; i < w->shadowThickness; i++) {
        color = raised ? color1 : color2;
        LineSet(w, x + i, y + i, x + i, y + height - i,
                color, XtLINE_SOLID);
        LineSet(w, x + i, y + i, x + width - i, y + i,
                color, XtLINE_SOLID);
        color = raised ? color2 : color1;
        LineSet(w, x + i, y + height - i, x + width - i, y + height - i,
                color, XtLINE_SOLID);
        LineSet(w, x + width - i, y + i, x + width - i, y + height - i,
                color, XtLINE_SOLID);
    }
}

static void DrawAll(MedmPlot *w)
{
    if(w->shadowThickness > 0)
        DrawShadow(w, True, 0, 0, w->width, w->height);
    DrawCartesianPlot(w);
    DrawCartesianAxes(w, 0); /* DRAW_ALL */
}

/* ------------------------------------------------------------------ */
/* Plot creation / update / rendering                                 */
/* ------------------------------------------------------------------ */
static void plotUpdate(MedmPlot *w)
{
    if(!w) return;
    plotComputeAll(w, COMPUTE_MIN_MAX);
    if(w->displayInfo) medmRequestRedraw(w->displayInfo);
}

/* ------------------------------------------------------------------ */
/* Generic Cp* API (ports of medmSciPlot.c)                           */
/* ------------------------------------------------------------------ */
CpDataHandle CpDataCreate(MedmPlot *w, CpDataType type, int nsets,
                          int npoints, int axis)
{
    CpDataHandle hData;
    CpDataSet *ds;
    int i;
    UNREFERENCED(type);

    hData = (CpDataHandle)calloc(1, sizeof(CpData));
    if(!hData) return NULL;
    hData->nsets = nsets;
    hData->data = NULL;
    if(nsets <= 0) return hData;
    hData->data = (CpDataSet *)calloc((size_t)nsets, sizeof(CpDataSet));
    if(!hData->data) {
        CpDataDestroy(hData);
        return NULL;
    }
    for(i = 0; i < nsets; i++) {
        ds = hData->data + i;
        ds->npoints = npoints;
        ds->pointsUsed = MAX(npoints, 0);
        ds->listid = INVALID_LISTID;
        ds->xp = NULL;
        ds->yp = NULL;
        if(npoints > 0) {
            ds->xp = (double *)calloc((size_t)npoints, sizeof(double));
            ds->yp = (double *)calloc((size_t)npoints, sizeof(double));
            if(!ds->xp || !ds->yp) {
                CpDataDestroy(hData);
                return NULL;
            }
        }
        if(w)
            ds->listid = SciPlotListCreateDouble(w, ds->npoints,
                                                 ds->xp, ds->yp, axis);
    }
    return hData;
}

void CpDataDeleteCurves(MedmPlot *w, CpDataHandle hData)
{
    int i, nsets;
    if(!hData) return;
    nsets = hData->nsets;
    for(i = 0; i < nsets; i++) {
        int listid = hData->data[i].listid;
        if(listid != INVALID_LISTID) {
            if(w) SciPlotListDelete(w, listid);
            hData->data[i].listid = INVALID_LISTID;
        }
    }
}

int CpDataGetPointsUsed(CpDataHandle hData, int set)
{
    if(!hData || !hData->data) return 0;
    return hData->data[set].pointsUsed;
}

double CpDataGetXElement(CpDataHandle hData, int set, int point)
{
    return hData->data[set].xp[point];
}

double CpDataGetYElement(CpDataHandle hData, int set, int point)
{
    return hData->data[set].yp[point];
}

void CpDataDestroy(CpDataHandle hData)
{
    int i;
    if(!hData) return;
    if(hData->data) {
        for(i = 0; i < hData->nsets; i++) {
            CpDataSet *ds = hData->data + i;
            if(ds->xp) free(ds->xp);
            if(ds->yp) free(ds->yp);
        }
        free(hData->data);
    }
    free(hData);
}

int CpDataSetHole(CpDataHandle hData, double hole)
{
    UNREFERENCED(hData);
    UNREFERENCED(hole);
    return 1;
}

int CpDataSetPointsUsed(MedmPlot *w, CpDataHandle hData, int set, int point)
{
    int listid;
    if(!hData) return 0;
    hData->data[set].pointsUsed = MAX(point, 0);
    listid = hData->data[set].listid;
    if(w && listid != INVALID_LISTID) {
        SciPlotListUpdateDouble(w, listid,
                                hData->data[set].pointsUsed,
                                hData->data[set].xp,
                                hData->data[set].yp);
    }
    return 1;
}

int CpDataSetXElement(CpDataHandle hData, int set, int point, double x)
{
    hData->data[set].xp[point] = x;
    return 1;
}

int CpDataSetYElement(CpDataHandle hData, int set, int point, double y)
{
    hData->data[set].yp[point] = y;
    return 1;
}

static void getXScale(MedmPlot *w, double *min, double *max)
{
    if(w->XAutoScale) { *min = w->Min.x; *max = w->Max.x; }
    else { *min = w->UserMin.x; *max = w->UserMax.x; }
}

static void getYScale(MedmPlot *w, double *min, double *max, int axis)
{
    switch(axis) {
    case CP_Y:
        if(w->YAutoScale) { *min = w->Min.y; *max = w->Max.y; }
        else { *min = w->UserMin.y; *max = w->UserMax.y; }
        break;
    case CP_Y2:
        if(w->Y2AutoScale) { *min = w->Min.y2; *max = w->Max.y2; }
        else { *min = w->UserMin.y2; *max = w->UserMax.y2; }
        break;
    case CP_Y3:
        if(w->Y3AutoScale) { *min = w->Min.y3; *max = w->Max.y3; }
        else { *min = w->UserMin.y3; *max = w->UserMax.y3; }
        break;
    case CP_Y4:
        if(w->Y4AutoScale) { *min = w->Min.y4; *max = w->Max.y4; }
        else { *min = w->UserMin.y4; *max = w->UserMax.y4; }
        break;
    }
}

void CpGetAxisMaxMin(MedmPlot *w, int axis, XcVType *maxF, XcVType *minF)
{
    double min = 0, max = 0;
    if(!w) return;
    switch(axis) {
    case CP_X: getXScale(w, &min, &max); break;
    case CP_Y:
    case CP_Y2:
    case CP_Y3:
    case CP_Y4: getYScale(w, &min, &max, axis); break;
    }
    if(minF) minF->fval = (float)min;
    if(maxF) maxF->fval = (float)max;
}

void CpGetAxisInfo(MedmPlot *w,
                   XtPointer *userData, Boolean *xAxisIsTime,
                   char **timeFormat,
                   Boolean *xAxisIsLog, Boolean *yAxisIsLog,
                   Boolean *y2AxisIsLog, Boolean *y3AxisIsLog,
                   Boolean *y4AxisIsLog,
                   Boolean *xAxisIsAuto, Boolean *yAxisIsAuto,
                   Boolean *y2AxisIsAuto, Boolean *y3AxisIsAuto,
                   Boolean *y4AxisIsAuto,
                   XcVType *xMaxF, XcVType *yMaxF, XcVType *y2MaxF,
                   XcVType *y3MaxF, XcVType *y4MaxF,
                   XcVType *xMinF, XcVType *yMinF, XcVType *y2MinF,
                   XcVType *y3MinF, XcVType *y4MinF)
{
    double xMin = 0, yMin = 0, xMax = 0, yMax = 0;
    double y2Min = 0, y2Max = 0, y3Min = 0, y3Max = 0,
        y4Min = 0, y4Max = 0;
    if(!w) return;
    getXScale(w, &xMin, &xMax);
    if(xAxisIsLog) *xAxisIsLog = w->XLog;
    if(xAxisIsAuto) *xAxisIsAuto = w->XAutoScale;
    if(xAxisIsTime) *xAxisIsTime = w->XTime;
    if(timeFormat) *timeFormat = w->XTimeFormat;
    getYScale(w, &yMin, &yMax, CP_Y);
    getYScale(w, &y2Min, &y2Max, CP_Y2);
    getYScale(w, &y3Min, &y3Max, CP_Y3);
    getYScale(w, &y4Min, &y4Max, CP_Y4);
    if(yAxisIsLog) *yAxisIsLog = w->YLog;
    if(y2AxisIsLog) *y2AxisIsLog = w->Y2Log;
    if(y3AxisIsLog) *y3AxisIsLog = w->Y3Log;
    if(y4AxisIsLog) *y4AxisIsLog = w->Y4Log;
    if(yAxisIsAuto) *yAxisIsAuto = w->YAutoScale;
    if(y2AxisIsAuto) *y2AxisIsAuto = w->Y2AutoScale;
    if(y3AxisIsAuto) *y3AxisIsAuto = w->Y3AutoScale;
    if(y4AxisIsAuto) *y4AxisIsAuto = w->Y4AutoScale;
    if(xMinF) xMinF->fval = (float)xMin;
    if(yMinF) yMinF->fval = (float)yMin;
    if(y2MinF) y2MinF->fval = (float)y2Min;
    if(y3MinF) y3MinF->fval = (float)y3Min;
    if(y4MinF) y4MinF->fval = (float)y4Min;
    if(xMaxF) xMaxF->fval = (float)xMax;
    if(yMaxF) yMaxF->fval = (float)yMax;
    if(y2MaxF) y2MaxF->fval = (float)y2Max;
    if(y3MaxF) y3MaxF->fval = (float)y3Max;
    if(y4MaxF) y4MaxF->fval = (float)y4Max;
    if(userData) *userData = w->userData;
    (void)xAxisIsAuto;
}

void CpSetAxisStyle(MedmPlot *w, CpDataHandle hData, int trace,
                    int lineType, int fillType, XColor color,
                    int pointSize, int Yaxis, int nYaxis, int Yside)
{
    int pointStyle = XtMARKER_NONE;
    int lineStyle, fillStyle;
    int listid, set;
    Pixel colorid;

    if(!w || !hData) return;
    set = nYaxis;
    if(set < 0 || set >= hData->nsets) return;
    listid = hData->data[set].listid;
    if(listid == INVALID_LISTID) return;
    colorid = color.pixel;

    if(lineType == CP_LINE_NONE) {
        lineStyle = XtLINE_NONE;
        if(trace == 0) {
            pointStyle = XtMARKER_FCIRCLE;
        } else {
            switch(trace % 8) {
            case 0: pointStyle = XtMARKER_FCIRCLE; break;
            case 1:
                pointStyle = XtMARKER_FSQUARE;
                pointSize = pointSize * 3 / 4;
                break;
            case 2: pointStyle = XtMARKER_FUTRIANGLE; break;
            case 3: pointStyle = XtMARKER_FDIAMOND; break;
            case 4: pointStyle = XtMARKER_FDTRIANGLE; break;
            case 5: pointStyle = XtMARKER_FRTRIANGLE; break;
            case 6: pointStyle = XtMARKER_FLTRIANGLE; break;
            case 7: pointStyle = XtMARKER_FBOWTIE; break;
            default: pointStyle = XtMARKER_NONE; break;
            }
        }
    } else if(lineType == CP_LINE_STEP) {
        lineStyle = XtLINE_STEP;
        pointStyle = XtMARKER_NONE;
        pointSize = 0;
    } else {
        lineStyle = XtLINE_SOLID;
        pointStyle = XtMARKER_NONE;
        pointSize = 0;
    }
    if(fillType == CP_LINE_NONE) fillStyle = XtLINE_NONE;
    else fillStyle = XtLINE_SOLID;

    SciPlotListSetStyle(w, listid, (int)colorid, pointStyle,
                        (int)colorid, lineStyle, fillStyle,
                        Yaxis + 1, Yside);
    SciPlotListSetMarkerSize(w, listid, (double)pointSize * 2. / 3.);
    plotUpdate(w);
}

static void plotSetXAutoScale(MedmPlot *w) { w->XAutoScale = True; }
static void plotSetXUserScale(MedmPlot *w, double min, double max)
{
    if(min < max) {
        w->XAutoScale = False;
        w->UserMin.x = (real)min;
        w->UserMax.x = (real)max;
    }
}
static void plotSetXUserMin(MedmPlot *w, double min)
{
    w->XAutoScale = False;
    w->UserMin.x = (real)min;
}
static void plotSetXUserMax(MedmPlot *w, double max)
{
    w->XAutoScale = False;
    w->UserMax.x = (real)max;
}
static void plotSetYAutoScale(MedmPlot *w, int axis)
{
    switch(axis) {
    case CP_Y: w->YAutoScale = True; break;
    case CP_Y2: w->Y2AutoScale = True; break;
    case CP_Y3: w->Y3AutoScale = True; break;
    case CP_Y4: w->Y4AutoScale = True; break;
    }
}
static void plotSetYUserScale(MedmPlot *w, double min, double max, int axis)
{
    if(min >= max) return;
    switch(axis) {
    case CP_Y:
        w->YAutoScale = False; w->UserMin.y = (real)min;
        w->UserMax.y = (real)max; break;
    case CP_Y2:
        w->Y2AutoScale = False; w->UserMin.y2 = (real)min;
        w->UserMax.y2 = (real)max; break;
    case CP_Y3:
        w->Y3AutoScale = False; w->UserMin.y3 = (real)min;
        w->UserMax.y3 = (real)max; break;
    case CP_Y4:
        w->Y4AutoScale = False; w->UserMin.y4 = (real)min;
        w->UserMax.y4 = (real)max; break;
    }
}
static void plotSetYUserMin(MedmPlot *w, double min, int axis)
{
    switch(axis) {
    case CP_Y: w->YAutoScale = False; w->UserMin.y = (real)min; break;
    case CP_Y2: w->Y2AutoScale = False; w->UserMin.y2 = (real)min; break;
    case CP_Y3: w->Y3AutoScale = False; w->UserMin.y3 = (real)min; break;
    case CP_Y4: w->Y4AutoScale = False; w->UserMin.y4 = (real)min; break;
    }
}
static void plotSetYUserMax(MedmPlot *w, double max, int axis)
{
    switch(axis) {
    case CP_Y: w->YAutoScale = False; w->UserMax.y = (real)max; break;
    case CP_Y2: w->Y2AutoScale = False; w->UserMax.y2 = (real)max; break;
    case CP_Y3: w->Y3AutoScale = False; w->UserMax.y3 = (real)max; break;
    case CP_Y4: w->Y4AutoScale = False; w->UserMax.y4 = (real)max; break;
    }
}

void CpSetAxisAll(MedmPlot *w, int axis, XcVType max, XcVType min,
                  XcVType tick, XcVType num, int precision)
{
    UNREFERENCED(tick); UNREFERENCED(num); UNREFERENCED(precision);
    if(!w) return;
    switch(axis) {
    case CP_X: plotSetXUserScale(w, min.fval, max.fval); break;
    case CP_Y: case CP_Y2: case CP_Y3: case CP_Y4:
        plotSetYUserScale(w, min.fval, max.fval, axis); break;
    }
    plotUpdate(w);
}

void CpSetAxisAuto(MedmPlot *w, int axis)
{
    if(!w) return;
    switch(axis) {
    case CP_X: plotSetXAutoScale(w); break;
    case CP_Y: case CP_Y2: case CP_Y3: case CP_Y4:
        plotSetYAutoScale(w, axis); break;
    }
    plotUpdate(w);
}

void CpSetAxisChannel(MedmPlot *w, int axis, XcVType max, XcVType min)
{
    if(!w) return;
    switch(axis) {
    case CP_X: plotSetXUserScale(w, min.fval, max.fval); break;
    case CP_Y: case CP_Y2: case CP_Y3: case CP_Y4:
        plotSetYUserScale(w, min.fval, max.fval, axis); break;
    }
    plotUpdate(w);
}

void CpSetAxisLinear(MedmPlot *w, int axis)
{
    if(!w) return;
    switch(axis) {
    case CP_X: w->XLog = False; break;
    case CP_Y: w->YLog = False; break;
    case CP_Y2: w->Y2Log = False; break;
    case CP_Y3: w->Y3Log = False; break;
    case CP_Y4: w->Y4Log = False; break;
    }
    plotUpdate(w);
}

void CpSetAxisLog(MedmPlot *w, int axis)
{
    if(!w) return;
    switch(axis) {
    case CP_X: w->XLog = True; break;
    case CP_Y: w->YLog = True; break;
    case CP_Y2: w->Y2Log = True; break;
    case CP_Y3: w->Y3Log = True; break;
    case CP_Y4: w->Y4Log = True; break;
    }
    plotUpdate(w);
}

void CpSetAxisMaxMin(MedmPlot *w, int axis, XcVType max, XcVType min)
{
    if(!w) return;
    switch(axis) {
    case CP_X: plotSetXUserScale(w, min.fval, max.fval); break;
    case CP_Y: case CP_Y2: case CP_Y3: case CP_Y4:
        plotSetYUserScale(w, min.fval, max.fval, axis); break;
    }
    plotUpdate(w);
}

void CpSetAxisMax(MedmPlot *w, int axis, XcVType max, XcVType tick,
                  XcVType num, int precision)
{
    UNREFERENCED(tick); UNREFERENCED(num); UNREFERENCED(precision);
    if(!w) return;
    switch(axis) {
    case CP_X: plotSetXUserMax(w, max.fval); break;
    case CP_Y: case CP_Y2: case CP_Y3: case CP_Y4:
        plotSetYUserMax(w, max.fval, axis); break;
    }
    plotUpdate(w);
}

void CpSetAxisMin(MedmPlot *w, int axis, XcVType min, XcVType tick,
                  XcVType num, int precision)
{
    UNREFERENCED(tick); UNREFERENCED(num); UNREFERENCED(precision);
    if(!w) return;
    switch(axis) {
    case CP_X: plotSetXUserMin(w, min.fval); break;
    case CP_Y: case CP_Y2: case CP_Y3: case CP_Y4:
        plotSetYUserMin(w, min.fval, axis); break;
    }
    plotUpdate(w);
}

void CpSetAxisTime(MedmPlot *w, int axis, time_t base, char *format)
{
    if(!w) return;
    if(axis == CP_X) {
        w->XLog = False;
        w->XTime = True;
        w->XTimeBase = base;
        if(w->XTimeFormat) free(w->XTimeFormat);
        w->XTimeFormat = strdup(format ? format : "");
    }
    plotUpdate(w);
}

void CpSetData(MedmPlot *w, int axis, CpDataHandle hData)
{
    int i, listid, nsets;
    if(!w || !hData) return;
    nsets = hData->nsets;
    for(i = 0; i < nsets; i++) {
        CpDataSet *ds = hData->data + i;
        listid = ds->listid;
        if(listid == INVALID_LISTID) {
            listid = SciPlotListCreateDouble(w, ds->npoints,
                                             ds->xp, ds->yp, axis);
            ds->listid = listid;
        }
        SciPlotListUpdateDouble(w, listid, ds->pointsUsed, ds->xp, ds->yp);
    }
}

void CpEraseData(MedmPlot *w, int axis, CpDataHandle hData)
{
    int i, listid, nsets;
    if(!w || !hData) return;
    nsets = hData->nsets;
    for(i = 0; i < nsets; i++) {
        CpDataSet *ds = hData->data + i;
        listid = ds->listid;
        if(listid == INVALID_LISTID) {
            listid = SciPlotListCreateDouble(w, ds->npoints,
                                             ds->xp, ds->yp, axis);
            ds->listid = listid;
        }
        SciPlotListUpdateDouble(w, listid, 0, ds->xp, ds->yp);
    }
}

void CpSetTimeBase(MedmPlot *w, time_t base)
{
    if(w) w->XTimeBase = base;
}

void CpUpdateWidget(MedmPlot *w, int full)
{
    UNREFERENCED(full);
    if(w) plotUpdate(w);
}

void CpSetTimeFormat(MedmPlot *w, char *format)
{
    if(!w) return;
    if(w->XTimeFormat) free(w->XTimeFormat);
    w->XTimeFormat = strdup(format ? format : "");
    plotUpdate(w);
}

/* ------------------------------------------------------------------ */
/* medmPlot creation, rendering, destruction                          */
/* ------------------------------------------------------------------ */
static int plotPreferredHeight(unsigned int width, unsigned int height,
                               int scale)
{
    int preferredHeight = (int)(MIN(width, height) / (unsigned int)scale);
    switch(preferredHeight) {
    case 9: preferredHeight = 10; break;
    case 13: preferredHeight = 14; break;
    case 15:
    case 16: preferredHeight = 17; break;
    case 19: preferredHeight = 20; break;
    case 21:
    case 22:
    case 23: preferredHeight = 24; break;
    case 26:
    case 27:
    case 28:
    case 29: preferredHeight = 25; break;
    case 30:
    case 31:
    case 32:
    case 33: preferredHeight = 34; break;
    default: break;
    }
    return MAX(preferredHeight, 8);
}

MedmPlot *medmPlotCreate(DisplayInfo *displayInfo,
                         DlCartesianPlot *dlCartesianPlot,
                         MedmCartesianPlot *pcp)
{
    MedmPlot *w;
    int titleH, axesH;

    if(!dlCartesianPlot) return NULL;
    w = (MedmPlot *)calloc(1, sizeof(MedmPlot));
    if(!w) return NULL;
    w->displayInfo = displayInfo;
    w->userData = pcp;
    w->width = dlCartesianPlot->object.width;
    w->height = dlCartesianPlot->object.height;
    w->Margin = 5;
    w->TitleMargin = 16;
    w->DefaultMarkerSize = 3;
    w->shadowThickness = 2;
    w->XAutoScale = w->YAutoScale = w->Y2AutoScale =
        w->Y3AutoScale = w->Y4AutoScale = True;
    w->XAxisNumbers = w->YAxisNumbers = True;

    w->plotTitle = strdup(dlCartesianPlot->plotcom.title);
    w->xlabel = strdup(dlCartesianPlot->plotcom.xlabel);
    w->ylabel = strdup(dlCartesianPlot->plotcom.ylabel);
    w->y2label = strdup(dlCartesianPlot->plotcom.y2label);
    w->y3label = strdup(dlCartesianPlot->plotcom.y3label);
    w->y4label = strdup(dlCartesianPlot->plotcom.y4label);
    w->XTimeFormat = strdup("");

    w->ShowTitle = (dlCartesianPlot->plotcom.title[0] != '\0');
    w->ShowXLabel = (dlCartesianPlot->plotcom.xlabel[0] != '\0');
    w->ShowYLabel = (dlCartesianPlot->plotcom.ylabel[0] != '\0');
    w->ShowY2Label = (dlCartesianPlot->plotcom.y2label[0] != '\0');
    w->ShowY3Label = (dlCartesianPlot->plotcom.y3label[0] != '\0');
    w->ShowY4Label = (dlCartesianPlot->plotcom.y4label[0] != '\0');

    if(pcp && pcp->nTracesY1 > 0) w->YAxisShow = True;
    else w->YAxisShow = False;
    if(pcp && pcp->nTracesY2 > 0) w->Y2AxisShow = True;
    if(pcp && pcp->nTracesY3 > 0) w->Y3AxisShow = True;
    if(pcp && pcp->nTracesY4 > 0) w->Y4AxisShow = True;

    titleH = plotPreferredHeight(w->width, w->height, TITLE_SCALE_FACTOR);
    axesH = plotPreferredHeight(w->width, w->height, AXES_SCALE_FACTOR);
    plotFontInit(&w->fonts[0], titleH);
    plotFontInit(&w->fonts[1], axesH);
    plotFontInit(&w->fonts[2], axesH);
    w->titleFont = 0;
    w->labelFont = 1;
    w->axisFont = 2;

    /* User min/max defaults from SciPlot Initialize */
    w->UserMin.x = 0.0; w->UserMax.x = 10.0;
    w->UserMin.y = 0.0; w->UserMax.y = 10.0;
    w->UserMin.y2 = 0.0; w->UserMax.y2 = 10.0;
    w->UserMin.y3 = 0.0; w->UserMax.y3 = 10.0;
    w->UserMin.y4 = 0.0; w->UserMax.y4 = 10.0;

    if(displayInfo) {
        if(displayInfo->colormap) {
            w->foregroundPixel = displayInfo->colormap[dlCartesianPlot->plotcom.clr];
            w->backgroundPixel = displayInfo->colormap[dlCartesianPlot->plotcom.bclr];
        } else {
            w->foregroundPixel = MEDM_RGB(0, 0, 0);
            w->backgroundPixel = MEDM_RGB(187, 187, 187);
        }
        if(displayInfo->dlFile)
            w->medmFileVersion = displayInfo->dlFile->versionNumber;
    } else {
        w->foregroundPixel = MEDM_RGB(0, 0, 0);
        w->backgroundPixel = MEDM_RGB(187, 187, 187);
    }
    medmMotifShades(w->backgroundPixel, &w->shadowColor1, &w->shadowColor2);

    /* X Axis style */
    switch(dlCartesianPlot->axis[X_AXIS_ELEMENT].axisStyle) {
    case LINEAR_AXIS:
        w->XLog = False;
        break;
    case LOG10_AXIS:
        w->XLog = True;
        break;
    case TIME_AXIS:
        w->XLog = False;
        w->XTime = True;
        w->XTimeBase = time900101;
        {
            int idx = (int)dlCartesianPlot->axis[0].timeFormat -
                (int)FIRST_CP_TIME_FORMAT;
            if(idx < 0 || idx >= NUM_CP_TIME_FORMAT) idx = 0;
            if(w->XTimeFormat) free(w->XTimeFormat);
            w->XTimeFormat = strdup(cpTimeFormatString[idx]);
        }
        if(pcp) pcp->timeScale = True;
        break;
    default:
        medmPrintf(1, "\nmedmPlotCreate: Unknown X axis style\n");
        break;
    }

    /* Y1..Y4 Axis styles */
    switch(dlCartesianPlot->axis[Y1_AXIS_ELEMENT].axisStyle) {
    case LINEAR_AXIS: w->YLog = False; break;
    case LOG10_AXIS: w->YLog = True; break;
    default: medmPrintf(1, "\nmedmPlotCreate: Unknown Y1 axis style\n"); break;
    }
    switch(dlCartesianPlot->axis[Y2_AXIS_ELEMENT].axisStyle) {
    case LINEAR_AXIS: w->Y2Log = False; break;
    case LOG10_AXIS: w->Y2Log = True; break;
    default: medmPrintf(1, "\nmedmPlotCreate: Unknown Y2 axis style\n"); break;
    }
    switch(dlCartesianPlot->axis[Y3_AXIS_ELEMENT].axisStyle) {
    case LINEAR_AXIS: w->Y3Log = False; break;
    case LOG10_AXIS: w->Y3Log = True; break;
    default: medmPrintf(1, "\nmedmPlotCreate: Unknown Y3 axis style\n"); break;
    }
    switch(dlCartesianPlot->axis[Y4_AXIS_ELEMENT].axisStyle) {
    case LINEAR_AXIS: w->Y4Log = False; break;
    case LOG10_AXIS: w->Y4Log = True; break;
    default: medmPrintf(1, "\nmedmPlotCreate: Unknown Y4 axis style\n"); break;
    }

    /* Axis range styles */
    switch(dlCartesianPlot->axis[X_AXIS_ELEMENT].rangeStyle) {
    case CHANNEL_RANGE:
    case AUTO_SCALE_RANGE:
        plotSetXAutoScale(w); break;
    case USER_SPECIFIED_RANGE:
        plotSetXUserScale(w,
            dlCartesianPlot->axis[X_AXIS_ELEMENT].minRange,
            dlCartesianPlot->axis[X_AXIS_ELEMENT].maxRange);
        break;
    default:
        medmPrintf(1, "\nmedmPlotCreate: Unknown X range style\n"); break;
    }
    switch(dlCartesianPlot->axis[Y1_AXIS_ELEMENT].rangeStyle) {
    case CHANNEL_RANGE:
    case AUTO_SCALE_RANGE:
        plotSetYAutoScale(w, CP_Y); break;
    case USER_SPECIFIED_RANGE:
        plotSetYUserScale(w,
            dlCartesianPlot->axis[Y1_AXIS_ELEMENT].minRange,
            dlCartesianPlot->axis[Y1_AXIS_ELEMENT].maxRange, CP_Y);
        break;
    default:
        medmPrintf(1, "\nmedmPlotCreate: Unknown Y1 range style\n"); break;
    }
    switch(dlCartesianPlot->axis[Y2_AXIS_ELEMENT].rangeStyle) {
    case CHANNEL_RANGE:
    case AUTO_SCALE_RANGE:
        plotSetYAutoScale(w, CP_Y2); break;
    case USER_SPECIFIED_RANGE:
        plotSetYUserScale(w,
            dlCartesianPlot->axis[Y2_AXIS_ELEMENT].minRange,
            dlCartesianPlot->axis[Y2_AXIS_ELEMENT].maxRange, CP_Y2);
        break;
    default:
        medmPrintf(1, "\nmedmPlotCreate: Unknown Y2 range style\n"); break;
    }
    switch(dlCartesianPlot->axis[Y3_AXIS_ELEMENT].rangeStyle) {
    case CHANNEL_RANGE:
    case AUTO_SCALE_RANGE:
        plotSetYAutoScale(w, CP_Y3); break;
    case USER_SPECIFIED_RANGE:
        plotSetYUserScale(w,
            dlCartesianPlot->axis[Y3_AXIS_ELEMENT].minRange,
            dlCartesianPlot->axis[Y3_AXIS_ELEMENT].maxRange, CP_Y3);
        break;
    default:
        medmPrintf(1, "\nmedmPlotCreate: Unknown Y3 range style\n"); break;
    }
    switch(dlCartesianPlot->axis[Y4_AXIS_ELEMENT].rangeStyle) {
    case CHANNEL_RANGE:
    case AUTO_SCALE_RANGE:
        plotSetYAutoScale(w, CP_Y4); break;
    case USER_SPECIFIED_RANGE:
        plotSetYUserScale(w,
            dlCartesianPlot->axis[Y4_AXIS_ELEMENT].minRange,
            dlCartesianPlot->axis[Y4_AXIS_ELEMENT].maxRange, CP_Y4);
        break;
    default:
        medmPrintf(1, "\nmedmPlotCreate: Unknown Y4 range style\n"); break;
    }

    plotComputeAll(w, COMPUTE_MIN_MAX);
    return w;
}

void medmPlotDestroy(MedmPlot *w)
{
    int i;
    if(!w) return;
    if(w->plotTitle) free(w->plotTitle);
    if(w->xlabel) free(w->xlabel);
    if(w->ylabel) free(w->ylabel);
    if(w->y2label) free(w->y2label);
    if(w->y3label) free(w->y3label);
    if(w->y4label) free(w->y4label);
    if(w->XTimeFormat) free(w->XTimeFormat);
    if(w->plotlist) {
        for(i = 0; i < w->num_plotlist; i++) {
            if(w->plotlist[i].data) free(w->plotlist[i].data);
        }
        free(w->plotlist);
    }
    free(w);
}

void medmPlotResize(MedmPlot *w, unsigned int width, unsigned int height)
{
    if(!w) return;
    if(width < 1) width = 1;
    if(height < 1) height = 1;
    if(w->width != width || w->height != height) {
        w->width = width;
        w->height = height;
        w->needsCompute = True;
    }
}

void medmPlotSetDisplayInfo(MedmPlot *w, DisplayInfo *displayInfo)
{
    if(w) w->displayInfo = displayInfo;
}

void medmPlotRender(MedmPlot *w, cairo_t *cr)
{
    if(!w || !cr) return;
    if(w->needsCompute || !w->computed_once)
        plotComputeAll(w, COMPUTE_MIN_MAX);
    gPlotCr = cr;
    plotFillRect(cr, 0, 0, (int)w->width, (int)w->height,
                 w->backgroundPixel);
    DrawAll(w);
    gPlotCr = NULL;
}

