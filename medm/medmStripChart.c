/*************************************************************************\
 * GTK4/Cairo Strip Chart object (port of medmStripChart.c).
 * Loop/data/CA logic follows original; Xlib drawing primitives replaced by
 * integer-pixel Cairo helpers to preserve MEDM pixel geometry.
\*************************************************************************/

#include "medm.h"
#include <math.h>
#include <cvtFast.h>

#define STRIP_MARGIN 0.18
#define SC_DEFAULT_CLR 4
#define SC_DEFAULT_PERIOD 60.0
#define SC_DEFAULT_UNITS SECONDS
#define SC_PREC(pL) ((short)((pL)->prec > 2 ? (pL)->prec : 2))

typedef struct _MedmStripChart
{
    DlElement       *dlElement;
    DisplayInfo     *displayInfo;
    Record          *record[MAX_PENS];
    int              nChannels;
    Boolean          updateEnable;
    unsigned int     w, h;
    unsigned int     dataX0, dataY0, dataX1, dataY1;
    unsigned int     dataWidth, dataHeight;
    int              shadowThickness;
    double           timeInterval;
    double           nextAdvanceTime;
    cairo_surface_t *surface;
    Boolean          configured;
    double           value[MAX_PENS];
    double           maxVal[MAX_PENS];
    double           minVal[MAX_PENS];
    int              nextSlot;
    /* Per-column historical min/max values for each pen (ring buffer).
       This is the source of truth for the plotted curves so resizing can
       redraw crisp lines instead of scaling a rendered pixel canvas. */
    double          *histMin;
    double          *histMax;
    int              histCap;
    Boolean          dataDirty;
    guint            timerId;
} MedmStripChart;

typedef struct
{
    double hi;
    double lo;
    unsigned int numDot;
    unsigned int mask;
    char format;
    int decimal;
    int width;
    double value;
    double step;
} Range;

typedef struct
{
    int axisLabelFont;
    int axisLabelFontHeight;
    int xAxisLabelWidth;
    int xAxisLabelHeight;
    int yAxisLabelWidth;
    int yAxisLabelHeight;
    int titleFont;
    int titleFontHeight;
    int margin;
    int markerHeight;
    int numYAxisLabel;
    int lineSpace;
    int yAxisLabelOffset;
    int yAxisLabelTextWidth;
    int shadowThickness;
} StripChartConfigData;

static StripChartConfigData sccd;
static Range range[MAX_PENS];
static Range nullRange = {0.0, 0.0, 0, 0, 0, 0, 0, 0.0, 0.0};
static const char *titleStr = "Strip Chart";

/* ------------------------------------------------------------------ */
/* Xlib-compatible pixel drawing helpers                              */
/* ------------------------------------------------------------------ */
static void scFillRect(cairo_t *cr, int x, int y, int w, int h, Pixel color)
{
    if(w <= 0 || h <= 0) return;
    cairo_save(cr);
    cairo_set_antialias(cr, CAIRO_ANTIALIAS_NONE);
    medmSetSourcePixel(cr, color);
    cairo_rectangle(cr, x, y, w, h);
    cairo_fill(cr);
    cairo_restore(cr);
}

static void scHLine(cairo_t *cr, int x1, int x2, int y, Pixel color)
{
    int t;
    if(x1 > x2) { t = x1; x1 = x2; x2 = t; }
    scFillRect(cr, x1, y, x2 - x1 + 1, 1, color);
}

static void scVLine(cairo_t *cr, int x, int y1, int y2, Pixel color)
{
    int t;
    if(y1 > y2) { t = y1; y1 = y2; y2 = t; }
    scFillRect(cr, x, y1, 1, y2 - y1 + 1, color);
}

/* XDrawLine endpoint-inclusive Bresenham. */
static void scLine(cairo_t *cr, int x1, int y1, int x2, int y2, Pixel color)
{
    int dx, sx, dy, sy, err;
    if(x1 == x2) { scVLine(cr, x1, y1, y2, color); return; }
    if(y1 == y2) { scHLine(cr, x1, x2, y1, color); return; }
    dx = abs(x2 - x1);
    sx = (x1 < x2) ? 1 : -1;
    dy = -abs(y2 - y1);
    sy = (y1 < y2) ? 1 : -1;
    err = dx + dy;
    for(;;) {
        scFillRect(cr, x1, y1, 1, 1, color);
        if(x1 == x2 && y1 == y2) break;
        {
            int e2 = 2 * err;
            if(e2 >= dy) { err += dy; x1 += sx; }
            if(e2 <= dx) { err += dx; y1 += sy; }
        }
    }
}

/* XDrawRectangle: lines are inclusively covered. */
static void scDrawRect(cairo_t *cr, int x, int y, int w, int h, Pixel color)
{
    scFillRect(cr, x, y, w + 1, 1, color);
    scFillRect(cr, x, y + h, w + 1, 1, color);
    scFillRect(cr, x, y, 1, h + 1, color);
    scFillRect(cr, x + w, y, 1, h + 1, color);
}

/* Draw Motif XmeDrawShadows SHADOW_OUT border (depth 2) without clearing
   the face; uses the same mitered corner pattern as Motif 3D shadows. */
static void scDrawShadow(cairo_t *cr, int x, int y, int w, int h,
                         Pixel bg, int depth)
{
    Pixel shade1, shade2;

    if(w < 4 || h < 4) return;
    medmMotifShades(bg, &shade1, &shade2);
    if(depth <= 0) return;
    if(depth == 1) {
        scFillRect(cr, x, y, w, 1, shade1);
        scFillRect(cr, x, y, 1, h, shade1);
        scFillRect(cr, x, y + h - 1, w, 1, shade2);
        scFillRect(cr, x + w - 1, y, 1, h, shade2);
        return;
    }
    /* top/left light */
    scFillRect(cr, x, y, w, 1, shade1);
    scFillRect(cr, x, y + 1, w - 1, 1, shade1);
    scFillRect(cr, x, y + 2, 2, h - 3, shade1);
    scFillRect(cr, x, y + h - 1, 1, 1, shade1);
    /* bottom/right dark */
    scFillRect(cr, x + w - 1, y + 1, 1, 1, shade2);
    scFillRect(cr, x + w - 2, y + 2, 2, h - 4, shade2);
    scFillRect(cr, x + 2, y + h - 2, w - 2, 1, shade2);
    scFillRect(cr, x + 1, y + h - 1, w - 1, 1, shade2);
}

static int scTextWidth(int fontIdx, const char *text)
{
    return medmFontTextWidth(fontTable[fontIdx], text);
}

/* Equivalent to XTextWidth(font, text, nChars): measure only the first
   nChars characters of text. */
static int scTextWidthPrefix(int fontIdx, const char *text, int nChars)
{
    char buf[128];
    size_t len;
    if(!text) return 0;
    if(nChars < 0) nChars = 0;
    len = strlen(text);
    if((size_t)nChars > len) nChars = (int)len;
    if(nChars >= (int)sizeof(buf)) nChars = (int)sizeof(buf) - 1;
    memcpy(buf, text, (size_t)nChars);
    buf[nChars] = '\0';
    return medmFontTextWidth(fontTable[fontIdx], buf);
}

/* ------------------------------------------------------------------ */
/* Geometry/layout calculation (ported from medmStripChart.c)         */
/* ------------------------------------------------------------------ */
static int calcLabelFontSize(MedmStripChart *psc)
{
    int width, fontHeight, i;

    width = (psc->w < psc->h) ? (int)psc->w : (int)psc->h;
    if(width > 1000) fontHeight = 18;
    else if(width > 900) fontHeight = 16;
    else if(width > 750) fontHeight = 14;
    else if(width > 600) fontHeight = 12;
    else if(width > 400) fontHeight = 10;
    else fontHeight = 8;
    for(i = MAX_FONTS - 1; i >= 0; i--) {
        if((fontTable[i]->ascent + fontTable[i]->descent) <= fontHeight)
            break;
    }
    if(i < 0) i = 0;
    return i;
}

static int calcTitleFontSize(MedmStripChart *psc)
{
    int width, fontHeight, i;

    width = (psc->w < psc->h) ? (int)psc->w : (int)psc->h;
    if(width > 1000) fontHeight = 26;
    else if(width > 900) fontHeight = 24;
    else if(width > 750) fontHeight = 22;
    else if(width > 600) fontHeight = 20;
    else if(width > 500) fontHeight = 18;
    else if(width > 400) fontHeight = 16;
    else if(width > 300) fontHeight = 14;
    else if(width > 250) fontHeight = 12;
    else if(width > 200) fontHeight = 10;
    else fontHeight = 8;
    for(i = MAX_FONTS - 1; i >= 0; i--) {
        if((fontTable[i]->ascent + fontTable[i]->descent) <= fontHeight)
            break;
    }
    if(i < 0) i = 0;
    return i;
}

static void calcFormat(double value, char *format, int *decimal, int *width)
{
    double order = 0.0;
    if(value == 0.0) {
        *format = 'f';
        *decimal = 1;
        *width = 3;
        return;
    }
    order = log10(fabs(value));
    if(order > 5.0 || order < -4.0) {
        *format = 'e';
        *decimal = 1;
    } else {
        *format = 'f';
        if(order < 0.0) *decimal = (int)(order) * -1 + 2;
        else *decimal = 1;
    }
    if(order >= 4.0) *width = 7;
    else if(order >= 3.0) *width = 6;
    else if(order >= 2.0) *width = 5;
    else if(order >= 1.0) *width = 4;
    else if(order >= 0.0) *width = 3;
    else if(order >= -1.0) *width = 4;
    else if(order >= -2.0) *width = 5;
    else if(order >= -3.0) *width = 6;
    else *width = 7;
}

static int calcMargin(MedmStripChart *psc)
{
    int width = (psc->h < psc->w) ? (int)psc->h : (int)psc->w;
    if(width > 1000) return 6;
    if(width > 800) return 5;
    if(width > 600) return 4;
    if(width > 400) return 3;
    if(width > 300) return 2;
    if(width > 200) return 1;
    return 0;
}

static int calcMarkerHeight(MedmStripChart *psc)
{
    int width = (psc->h < psc->w) ? (int)psc->h : (int)psc->w;
    if(width > 1000) return 6;
    if(width > 800) return 5;
    if(width > 600) return 4;
    if(width > 400) return 3;
    if(width > 300) return 2;
    return 1;
}

static void calcYAxisLabelWidth(MedmStripChart *psc)
{
    DlStripChart *dlStripChart = psc->dlElement->structure.stripChart;
    int i, cnt = 0, maxWidth = 0, maxDot = 0;
    double lopr, hopr;

    sccd.axisLabelFont = calcLabelFontSize(psc);
    sccd.axisLabelFontHeight = fontTable[sccd.axisLabelFont]->ascent +
        fontTable[sccd.axisLabelFont]->descent;
    sccd.markerHeight = calcMarkerHeight(psc);
    sccd.lineSpace = 3;
    sccd.margin = calcMargin(psc);
    sccd.shadowThickness = 3;

    for(i = 0; i < psc->nChannels; i++) range[i] = nullRange;

    for(i = 0; i < psc->nChannels; i++) {
        int found = 0, j;
        updatePvLimits(&dlStripChart->pen[i].limits);
        lopr = dlStripChart->pen[i].limits.lopr;
        hopr = dlStripChart->pen[i].limits.hopr;
        for(j = 0; j < cnt; j++) {
            if(hopr == range[j].hi && lopr == range[j].lo) {
                found = 1;
                range[j].numDot++;
                range[j].mask |= (0x0001u << i);
                break;
            }
        }
        if(!found) {
            char f1, f2;
            int d1, d2, w1, w2;
            range[cnt].hi = hopr;
            range[cnt].lo = lopr;
            range[cnt].mask |= (0x0001u << i);
            range[cnt].numDot = 1;
            calcFormat(range[cnt].hi, &f1, &d1, &w1);
            calcFormat(range[cnt].lo, &f2, &d2, &w2);
            range[cnt].format = (f1 == 'e' || f2 == 'e') ? 'e' : 'f';
            range[cnt].decimal = (d1 > d2) ? d1 : d2;
            if(range[cnt].hi < 0.0) w1++;
            if(range[cnt].lo < 0.0) w2++;
            range[cnt].width = (w1 > w2) ? w1 : w2;
            cnt++;
        }
    }
    sccd.numYAxisLabel = cnt;
    if(sccd.numYAxisLabel == 1) range[0].numDot = 0;
    for(i = 0; i < sccd.numYAxisLabel; i++) {
        int width = scTextWidth(sccd.axisLabelFont, "-8.8888888888");
        /* Original asks XTextWidth for range[i].width characters; equivalent
           to width * range[i].width for fixed/approx metrics; use prefix
           string length match for variable fonts. */
        char sample[64];
        int k, n = range[i].width;
        if(n < 0) n = 0;
        if(n > 40) n = 40;
        for(k = 0; k < n; k++) sample[k] = '-';
        sample[n] = '\0';
        width = scTextWidth(sccd.axisLabelFont, sample);
        if(width > maxWidth) maxWidth = width;
        if((int)range[i].numDot > maxDot)
            maxDot = (int)range[i].numDot;
    }
    sccd.yAxisLabelWidth = maxWidth + maxDot * sccd.lineSpace;
    sccd.yAxisLabelTextWidth = maxWidth;
}

static void calcTitleHeight(MedmStripChart *psc)
{
    sccd.titleFont = calcTitleFontSize(psc);
    sccd.titleFontHeight = fontTable[sccd.titleFont]->ascent +
        fontTable[sccd.titleFont]->descent;
}

static void calcXAxisLabelWidth(MedmStripChart *psc)
{
    char format;
    int decimal, width;
    calcFormat(psc->dlElement->structure.stripChart->period,
               &format, &decimal, &width);
    width = width + 1;
    sccd.xAxisLabelWidth = scTextWidthPrefix(sccd.axisLabelFont,
                                              "-0.0000000", width) +
        (int)psc->dataWidth;
}

static void calcYAxisLabelHeight(MedmStripChart *psc)
{
    sccd.yAxisLabelHeight = sccd.axisLabelFontHeight *
        sccd.numYAxisLabel + (int)psc->dataHeight;
}

static void linear_scale(double xmin, double xmax, int n,
                         double *xminp, double *xmaxp, double *dist)
{
    static double vint[4] = {1.0, 2.0, 5.0, 10.0};
    static double sqr[3] = {1.414214, 3.162278, 7.071068};
    double del = 0.0000002;
    int nal, i, m1, m2;
    double fn, a, al, b, fm1, fm2;

    if(!(xmin <= xmax && n > 0)) {
        fprintf(stderr, "\nlinear_scale: improper input values supplied!");
        return;
    }
    if(xmax == xmin) { xmax *= 1.05; xmin *= 0.95; }
    fn = n;
    a = (xmax - xmin) / fn;
    al = log10(a);
    nal = (int)al;
    if(a < 1.0) nal -= 1;
    b = a / pow(10.0, (double)nal);
    for(i = 1; i < 4; i++) {
        if(b < sqr[i - 1]) goto label30;
    }
    i = 4;
label30:
    *dist = vint[i - 1] * pow(10.0, (double)nal);
    fm1 = xmin / (*dist);
    m1 = (int)fm1;
    if(fm1 < 0.0) m1 -= 1;
    if(fabs((double)m1 + 1.0 - fm1) < del) m1 += 1;
    *xminp = (*dist) * (double)m1;
    fm2 = xmax / (*dist);
    m2 = ((int)fm2) + 1;
    if(fm2 < -1.0) m2 -= 1;
    if(fabs((double)fm2 + 1.0 - (double)m2) < del) m2 -= 1;
    *xmaxp = (*dist) * (double)m2;
    if(*xminp > xmin) *xminp = xmin;
    if(*xmaxp < xmax) *xmaxp = xmax;
}

/* ------------------------------------------------------------------ */
/* Runtime state                                                      */
/* ------------------------------------------------------------------ */
static void stripChartRedraw(MedmStripChart *psc)
{
    if(psc && psc->displayInfo) medmRequestRedraw(psc->displayInfo);
}

static void stripChartStopTimer(MedmStripChart *psc)
{
    if(psc && psc->timerId) {
        medmRemoveSource(psc->timerId);
        psc->timerId = 0;
    }
}

static gboolean stripChartTimerCb(gpointer data);

static void stripChartStartTimer(MedmStripChart *psc)
{
    guint ms;
    if(!psc || !psc->updateEnable) return;
    stripChartStopTimer(psc);
    ms = (guint)(psc->timeInterval * 1000.0);
    if(ms < 10) ms = 10;
    psc->timerId = g_timeout_add(ms, stripChartTimerCb, psc);
}

/* Allocate/reset history storage for the given column width. */
static void stripChartHistoryEnsure(MedmStripChart *psc, int width)
{
    size_t count;

    if(!psc) return;
    if(width < 1) width = 1;
    count = (size_t)MAX_PENS * (size_t)width;
    if(psc->histCap != width || !psc->histMin || !psc->histMax) {
        free(psc->histMin);
        free(psc->histMax);
        psc->histMin = (double *)malloc(count * sizeof(double));
        psc->histMax = (double *)malloc(count * sizeof(double));
        psc->histCap = (psc->histMin && psc->histMax) ? width : 0;
        if(!psc->histCap) {
            free(psc->histMin);
            free(psc->histMax);
            psc->histMin = NULL;
            psc->histMax = NULL;
            return;
        }
    }
    for(size_t i = 0; i < count; i++) {
        psc->histMin[i] = HUGE_VAL;
        psc->histMax[i] = -HUGE_VAL;
    }
    psc->nextSlot = 0;
    psc->dataDirty = True;
}

static void stripChartHistoryStore(MedmStripChart *psc, int slot, int pen,
                                   double mn, double mx)
{
    int idx;

    if(!psc || !psc->histMin || !psc->histMax || psc->histCap <= 0) return;
    if(slot < 0 || slot >= psc->histCap) return;
    if(pen < 0 || pen >= psc->nChannels) return;
    idx = pen * psc->histCap + slot;
    psc->histMin[idx] = mn;
    psc->histMax[idx] = mx;
}

/* Render the entire history from stored values into the data region of the
   offscreen surface.  Curves are redrawn at exact integer pixel geometry. */
static void stripChartRenderHistory(MedmStripChart *psc)
{
    DisplayInfo *displayInfo;
    DlStripChart *dlStripChart;
    Pixel bg;
    cairo_t *cr;
    int W, H, x, i;

    if(!psc || !psc->surface || !psc->configured || !psc->dlElement)
        return;
    psc->dataDirty = False;
    if(!psc->histMin || !psc->histMax || psc->histCap <= 0) return;
    displayInfo = psc->displayInfo;
    dlStripChart = psc->dlElement->structure.stripChart;
    if(!displayInfo || !dlStripChart) return;
    W = (int)psc->dataWidth;
    H = (int)psc->dataHeight;
    if(W <= 0 || H <= 0) return;
    bg = displayInfo->colormap ?
        displayInfo->colormap[dlStripChart->plotcom.bclr] :
        MEDM_RGB(187,187,187);
    cr = cairo_create(psc->surface);
    cairo_save(cr);
    cairo_set_antialias(cr, CAIRO_ANTIALIAS_NONE);
    cairo_rectangle(cr, (double)psc->dataX0, (double)psc->dataY0,
                    (double)W, (double)H);
    cairo_clip(cr);
    scFillRect(cr, (int)psc->dataX0, (int)psc->dataY0, W, H, bg);
    {
        int histW = psc->histCap;
        for(x = 0; x < W; x++) {
            int c0, c1, c;
            if(W <= histW) {
                c0 = (int)floor((double)x * histW / W);
                c1 = (int)ceil((double)(x + 1) * histW / W);
            } else {
                c0 = (int)floor(((double)x + 0.5) * histW / W);
                c1 = c0 + 1;
            }
            if(c0 < 0) c0 = 0;
            if(c0 >= histW) c0 = histW - 1;
            if(c1 <= c0) c1 = c0 + 1;
            if(c1 > histW) c1 = histW;
            for(i = 0; i < psc->nChannels && i < MAX_PENS; i++) {
                double mn = HUGE_VAL, mx = -HUGE_VAL;
                double lopr, hopr, base;
                Pixel penClr;
                int y1, y2;
                Boolean any = False;
                for(c = c0; c < c1; c++) {
                    int slot = (psc->nextSlot + c) % histW;
                    int idx;
                    double a, b;
                    if(slot < 0) slot += histW;
                    idx = i * histW + slot;
                    a = psc->histMin[idx];
                    b = psc->histMax[idx];
                    if(a <= b) {
                        if(a < mn) mn = a;
                        if(b > mx) mx = b;
                        any = True;
                    }
                }
                if(!any) continue;
                updatePvLimits(&dlStripChart->pen[i].limits);
                lopr = dlStripChart->pen[i].limits.lopr;
                hopr = dlStripChart->pen[i].limits.hopr;
                base = hopr - lopr;
                if(base == 0.0) base = 1.0;
                y1 = (int)psc->dataY0 + (int)((double)(H - 1) *
                    (1.0 - ((mn - lopr) / base)));
                y2 = (int)psc->dataY0 + (int)((double)(H - 1) *
                    (1.0 - ((mx - lopr) / base)));
                penClr = displayInfo->colormap ?
                    displayInfo->colormap[dlStripChart->pen[i].clr] :
                    MEDM_RGB(0,0,0);
                scVLine(cr, (int)psc->dataX0 + x, y1, y2, penClr);
            }
        }
    }
    cairo_restore(cr);
    cairo_destroy(cr);
    cairo_surface_flush(psc->surface);
}

static void stripChartUpdateGraph(MedmStripChart *psc, Record *pR)
{
    double currentTime;
    int n = 0;

    if(!psc || !psc->displayInfo || !psc->surface) return;
    currentTime = medmTime();
    while(n < psc->nChannels && psc->record[n] != pR) n++;
    if(n >= psc->nChannels) n = 0;

    if(currentTime > psc->nextAdvanceTime) {
        int i, k;
        int totalPixel;
        int W = psc->histCap;
        int stored = 0;

        totalPixel = 1 + (int)((currentTime - psc->nextAdvanceTime) /
                               psc->timeInterval);
        psc->nextAdvanceTime += psc->timeInterval * totalPixel;
        if(totalPixel > 0) {
            if(W > 0 && psc->histMin && psc->histMax) {
                int count = (totalPixel > W) ? W : totalPixel;
                for(i = 0; i < psc->nChannels; i++) {
                    int slot = psc->nextSlot % W;
                    stripChartHistoryStore(psc, slot, i,
                                           psc->minVal[i], psc->maxVal[i]);
                    for(k = 1; k < count; k++) {
                        slot = (psc->nextSlot + k) % W;
                        stripChartHistoryStore(psc, slot, i,
                                               psc->value[i], psc->value[i]);
                    }
                    psc->maxVal[i] = psc->minVal[i] = psc->value[i];
                }
                stored = count;
            }
            if(stored > 0) psc->dataDirty = True;
            psc->nextSlot += totalPixel;
            if(W > 0) psc->nextSlot %= W;
            else psc->nextSlot = 0;
        }
    }
    if(pR) {
        psc->value[n] = pR->value;
        if(pR->value > psc->maxVal[n]) psc->maxVal[n] = pR->value;
        if(pR->value < psc->minVal[n]) psc->minVal[n] = pR->value;
    }
}

static void stripChartUpdateValueCb(XtPointer cd)
{
    Record *pR = (Record *)cd;
    MedmStripChart *psc = (MedmStripChart *)pR->clientData;
    Boolean connected = True, readAccess = True, validPrecision = True;
    int i;

    if(!psc) return;
    for(i = 0; i < psc->nChannels; i++) {
        Record *ptmp = psc->record[i];
        if(!ptmp) continue;
        if(!ptmp->connected) connected = False;
        if(!ptmp->readAccess) readAccess = False;
        if(ptmp->precision < 0) validPrecision = False;
    }
    if(connected && readAccess && validPrecision && psc->updateEnable)
        stripChartUpdateGraph(psc, pR);
    stripChartRedraw(psc);
}

static void stripChartUpdateGraphicalInfoCb(XtPointer cd)
{
    Record *pR = (Record *)cd;
    MedmStripChart *psc = (MedmStripChart *)pR->clientData;
    DlStripChart *dlStripChart;
    int i, row = -1;
    double hopr, lopr;
    short precision = 0;

    if(!psc) return;
    dlStripChart = psc->dlElement->structure.stripChart;
    for(i = 0; i < psc->nChannels; i++) {
        if(pR == psc->record[i]) { row = i; break; }
    }
    if(row < 0) return;
    switch(pR->dataType) {
    case DBF_STRING:
        medmPostMsg(1, "stripChartUpdateGraphicalInfoCb:\n"
            "  Illegal channel type for %s\n"
            "  Cannot attach stripChart\n", dlStripChart->pen[row].chan);
        return;
    case DBF_ENUM:
    case DBF_CHAR:
    case DBF_INT:
    case DBF_LONG:
    case DBF_FLOAT:
    case DBF_DOUBLE:
        hopr = pR->hopr;
        lopr = pR->lopr;
        precision = pR->precision;
        break;
    default:
        hopr = lopr = 0.0;
        break;
    }
    if(hopr == 0.0 && lopr == 0.0) hopr += 1.0;
    dlStripChart->pen[row].limits.loprChannel = lopr;
    if(dlStripChart->pen[row].limits.loprSrc != PV_LIMITS_USER &&
       dlStripChart->pen[row].limits.loprUser == LOPR_DEFAULT)
        dlStripChart->pen[row].limits.loprUser = lopr;
    dlStripChart->pen[row].limits.hoprChannel = hopr;
    if(dlStripChart->pen[row].limits.hoprSrc != PV_LIMITS_USER &&
       dlStripChart->pen[row].limits.hoprUser == HOPR_DEFAULT)
        dlStripChart->pen[row].limits.hoprUser = hopr;
    dlStripChart->pen[row].limits.precChannel = precision;
    if(dlStripChart->pen[row].limits.precSrc != PV_LIMITS_USER &&
       dlStripChart->pen[row].limits.precUser == PREC_DEFAULT)
        dlStripChart->pen[row].limits.precUser = precision;
    stripChartRedraw(psc);
}

/* ------------------------------------------------------------------ */
/* Config/frame rendering into offscreen surface                      */
/* ------------------------------------------------------------------ */
static void stripChartFreeSurface(MedmStripChart *psc)
{
    if(psc->surface) {
        cairo_surface_destroy(psc->surface);
        psc->surface = NULL;
    }
    psc->configured = False;
}

static void stripChartUpdateTimeInterval(MedmStripChart *psc)
{
    DlStripChart *dlStripChart;
    double width;

    if(!psc || !psc->dlElement) return;
    dlStripChart = psc->dlElement->structure.stripChart;
    if(!dlStripChart) return;
    width = (psc->histCap > 0) ? (double)psc->histCap :
        (double)psc->dataWidth;
    if(width < 1.0) width = 1.0;
    switch(dlStripChart->units) {
    case MILLISECONDS:
        psc->timeInterval = dlStripChart->period * 0.001 / width;
        break;
    case SECONDS:
        psc->timeInterval = dlStripChart->period / width;
        break;
    case MINUTES:
        psc->timeInterval = dlStripChart->period * 60.0 / width;
        break;
    default:
        psc->timeInterval = 60.0 / width;
        break;
    }
}

static void stripChartDrawStaticFrame(MedmStripChart *psc)
{
    DlStripChart *dlStripChart = psc->dlElement->structure.stripChart;
    DisplayInfo *displayInfo = psc->displayInfo;
    cairo_t *cr;
    Pixel bg, fg;
    int i;
    Boolean dropXAxisUnitLabel = False;
    Boolean squeezeSpace = False;
    int width, height, widthExt, heightExt;

    if(!psc->surface) {
        psc->surface = cairo_image_surface_create(CAIRO_FORMAT_RGB24,
                                                  (int)psc->w, (int)psc->h);
        if(!psc->surface) return;
    }
    bg = displayInfo && displayInfo->colormap ?
        displayInfo->colormap[dlStripChart->plotcom.bclr] :
        MEDM_RGB(187,187,187);
    fg = displayInfo && displayInfo->colormap ?
        displayInfo->colormap[dlStripChart->plotcom.clr] :
        MEDM_RGB(0,0,0);

    calcYAxisLabelWidth(psc);
    width = sccd.shadowThickness + sccd.yAxisLabelWidth +
        sccd.margin * 2 + sccd.markerHeight + 1;
    psc->dataX0 = width;
    psc->dataY0 = width;
    psc->dataX1 = psc->w - psc->dataX0 - 1;
    psc->dataY1 = psc->h - psc->dataY0 - 1;
    psc->dataWidth = psc->dataX1 - psc->dataX0 + 1;
    psc->dataHeight = psc->dataY1 - psc->dataY0 + 1;

    calcTitleHeight(psc);
    height = sccd.shadowThickness + sccd.titleFontHeight +
        sccd.axisLabelFontHeight + sccd.margin * 3 + 1;
    psc->dataY0 = height;
    psc->dataHeight = psc->dataY1 - psc->dataY0 + 1;
    if(psc->dataY0 < psc->dataX0) {
        psc->dataX1 = psc->w - psc->dataY0 - 1;
        psc->dataY1 = psc->h - psc->dataY0;
        psc->dataWidth = psc->dataX1 - psc->dataX0 + 1;
        psc->dataHeight = psc->dataY1 - psc->dataY0 + 1;
    }
    height = sccd.shadowThickness + sccd.axisLabelFontHeight * 2 +
        sccd.margin * 3 + sccd.markerHeight + 2;
    if((int)(psc->h - psc->dataY1 - 1) < height) {
        psc->dataY1 = psc->h - height - 1;
        psc->dataHeight = psc->dataY1 - psc->dataY0 + 1;
    }
    if((int)(psc->w - psc->dataX1 - 1) < height) {
        psc->dataX1 = psc->w - height - 1;
        psc->dataWidth = psc->dataX1 - psc->dataX0 + 1;
    }
    calcYAxisLabelHeight(psc);
    heightExt = (sccd.yAxisLabelHeight - (int)psc->dataHeight + 1) / 2;
    if(heightExt + sccd.shadowThickness > (int)psc->dataY0) {
        psc->dataY0 = heightExt + sccd.shadowThickness;
        psc->dataHeight = psc->dataY1 - psc->dataY0 + 1;
    }
    if(heightExt + sccd.shadowThickness > (int)(psc->h - psc->dataY1)) {
        psc->dataY1 = psc->h - heightExt - sccd.shadowThickness - 1;
        psc->dataHeight = psc->dataY1 - psc->dataY0 + 1;
    }
    calcXAxisLabelWidth(psc);
    widthExt = (sccd.xAxisLabelWidth - (int)psc->dataWidth + 1) / 2;
    if(widthExt > (sccd.margin + sccd.markerHeight) &&
       height > (sccd.margin + sccd.markerHeight)) {
        sccd.yAxisLabelOffset = widthExt - sccd.margin - sccd.markerHeight;
        psc->dataX0 += sccd.yAxisLabelOffset;
        psc->dataWidth = psc->dataX1 - psc->dataX0 + 1;
    }
    if(widthExt + sccd.shadowThickness > (int)(psc->w - psc->dataX1 - 1)) {
        psc->dataX1 = psc->w - widthExt - sccd.shadowThickness - 1;
        psc->dataWidth = psc->dataX1 - psc->dataX0 + 1;
    }
    if(psc->dataHeight < psc->h / 2U) {
        squeezeSpace = True;
        if(strlen(dlStripChart->plotcom.title) == 0) {
            psc->dataY0 -= sccd.titleFontHeight;
            psc->dataHeight = psc->dataY1 - psc->dataY0 + 1;
            if((psc->w - psc->dataX1 - 1) > psc->dataY0) {
                psc->dataX1 = psc->w - psc->dataY0 - 1;
                psc->dataWidth = psc->dataX1 - psc->dataX0 + 1;
            }
        }
        if(strlen(dlStripChart->plotcom.xlabel) == 0) {
            dropXAxisUnitLabel = True;
            psc->dataY1 += sccd.axisLabelFontHeight;
            psc->dataHeight = psc->dataY1 - psc->dataY0 + 1;
            if((psc->w - psc->dataX1 - 1) > (psc->h - psc->dataY1 - 1)) {
                psc->dataX1 = psc->w - (psc->h - psc->dataY1 - 1) - 1;
                psc->dataWidth = psc->dataX1 - psc->dataX0 + 1;
            }
        }
        if(strlen(dlStripChart->plotcom.ylabel) == 0) {
            psc->dataY0 -= sccd.axisLabelFontHeight;
            psc->dataHeight = psc->dataY1 - psc->dataY0 + 1;
            if((psc->w - psc->dataX1 - 1) > psc->dataY0) {
                psc->dataX1 = psc->w - psc->dataY0 - 1;
                psc->dataWidth = psc->dataX1 - psc->dataX0 + 1;
            }
        }
        if(heightExt + sccd.shadowThickness > (int)psc->dataY0) {
            psc->dataY0 = heightExt + sccd.shadowThickness;
            psc->dataHeight = psc->dataY1 - psc->dataY0 + 1;
        }
        if(heightExt + sccd.shadowThickness > (int)(psc->h - psc->dataY1)) {
            psc->dataY1 = psc->h - heightExt - sccd.shadowThickness - 1;
            psc->dataHeight = psc->dataY1 - psc->dataY0 + 1;
        }
        if(widthExt + sccd.shadowThickness > (int)(psc->w - psc->dataX1 - 1)) {
            psc->dataX1 = psc->w - widthExt - sccd.shadowThickness - 1;
            psc->dataWidth = psc->dataX1 - psc->dataX0 + 1;
        }
    }
    if(psc->dataX1 <= psc->dataX0) {
        psc->dataWidth = 2;
        psc->dataX1 = psc->dataX0 + 1;
    }
    if(psc->dataY1 <= psc->dataY0) {
        psc->dataHeight = 2;
        psc->dataY1 = psc->dataY0 + 1;
    }
    if(psc->histCap <= 0 || !psc->histMin || !psc->histMax) {
        stripChartHistoryEnsure(psc, (int)psc->dataWidth);
    }

    cr = cairo_create(psc->surface);
    cairo_set_antialias(cr, CAIRO_ANTIALIAS_NONE);
    scFillRect(cr, 0, 0, (int)psc->w, (int)psc->h, bg);

    /* graph enclosing rectangle */
    scDrawRect(cr, (int)psc->dataX0 - 1, (int)psc->dataY0 - 1,
               (int)psc->dataWidth + 1, (int)psc->dataHeight + 1, fg);

    /* title */
    {
        int textWidth = scTextWidth(sccd.titleFont, dlStripChart->plotcom.title);
        medmDrawText(cr, sccd.titleFont,
                     ((int)psc->w - textWidth) / 2,
                     sccd.shadowThickness + sccd.margin +
                     fontTable[sccd.titleFont]->ascent,
                     dlStripChart->plotcom.title, fg);
    }
    /* y-axis label */
    medmDrawText(cr, sccd.axisLabelFont, (int)psc->dataX0,
                 sccd.shadowThickness + sccd.margin * 2 +
                 sccd.titleFontHeight + fontTable[sccd.axisLabelFont]->ascent,
                 dlStripChart->plotcom.ylabel, fg);

    /* y-axis scale */
    {
        int labelHeight, nDiv, j;
        Pixel scaleFg = fg;
        double interval, nextTick, verticalSpacing;
        verticalSpacing = squeezeSpace ? 1.0 : 2.0;
        labelHeight = (int)(((double)sccd.numYAxisLabel + verticalSpacing) *
                            (double)sccd.axisLabelFontHeight);
        nDiv = ((int)psc->dataHeight - 1) / (labelHeight ? labelHeight : 1);
        if(nDiv > 10) nDiv = 10;
        else if(nDiv == 9) nDiv = 8;
        else if(nDiv == 7) nDiv = 6;
        if(nDiv < 1) nDiv = 1;
        interval = (double)((int)psc->dataHeight - 1) / (double)nDiv;
        nextTick = 0.0;
        for(i = 0; i < sccd.numYAxisLabel; i++) {
            range[i].step = (range[i].hi - range[i].lo) / (double)nDiv;
            range[i].value = range[i].hi;
        }
        for(i = 0; i <= nDiv; i++) {
            for(j = 0; j < sccd.numYAxisLabel; j++) {
                double yoffset;
                int w, x, y;
                char text[32];
                if(i == nDiv) range[j].value = range[j].lo;
                if(range[j].format == 'e')
                    snprintf(text, sizeof(text), "%.1e", range[j].value);
                else
                    snprintf(text, sizeof(text), "%.*f", range[j].decimal,
                             range[j].value);
                w = scTextWidth(sccd.axisLabelFont, text);
                x = (int)psc->dataX0 - 1 - sccd.markerHeight -
                    sccd.yAxisLabelOffset - sccd.margin - w;
                yoffset = nextTick - (double)labelHeight / 2.0 +
                    ((double)j + verticalSpacing / 2.0) *
                    sccd.axisLabelFontHeight +
                    fontTable[sccd.axisLabelFont]->ascent;
                y = (int)psc->dataY0 + (int)yoffset;
                medmDrawText(cr, sccd.axisLabelFont, x, y, text, fg);
                range[j].value -= range[j].step;
                if(range[j].numDot > 0) {
                    int k, count = 0;
                    for(k = MAX_PENS - 1; k >= 0; k--) {
                        if(range[j].mask & (0x1u << k)) {
                            Pixel penClr = displayInfo && displayInfo->colormap ?
                                displayInfo->colormap[dlStripChart->pen[k].clr] :
                                MEDM_RGB(0,0,0);
                            x = (int)psc->dataX0 - sccd.yAxisLabelTextWidth -
                                sccd.markerHeight - sccd.margin -
                                sccd.yAxisLabelOffset;
                            scFillRect(cr, x - (count + 1) * sccd.lineSpace,
                                       y - fontTable[sccd.axisLabelFont]->ascent,
                                       2, fontTable[sccd.axisLabelFont]->ascent,
                                       penClr);
                            count++;
                        }
                    }
                }
            }
            scLine(cr, (int)psc->dataX0 - 2 - (sccd.markerHeight - 1),
                   (int)psc->dataY0 + (int)nextTick,
                   (int)psc->dataX0 - 2,
                   (int)psc->dataY0 + (int)nextTick, scaleFg);
            nextTick += interval;
        }
    }

    stripChartUpdateTimeInterval(psc);

    /* x-axis scale and label */
    {
        char text[32], format;
        int decimal, w, nDiv, x, y, tw;
        double step, value = 0.0, nextTick;
        calcFormat(dlStripChart->period, &format, &decimal, &w);
        w += 1;
        tw = scTextWidthPrefix(sccd.axisLabelFont, "-0.000000", w);
        nDiv = ((int)psc->dataWidth - 1) / (tw ? tw : 1);
        if(nDiv > 10) nDiv = 10;
        else if(nDiv == 9) nDiv = 8;
        else if(nDiv == 7) nDiv = 6;
        if(nDiv < 1) nDiv = 1;
        step = dlStripChart->period / nDiv;
        y = (int)psc->dataY1 + 1 + sccd.axisLabelFontHeight +
            sccd.margin + sccd.markerHeight + 1;
        for(i = 0; i <= nDiv; i++) {
            int xoff;
            nextTick = (double)((int)psc->dataWidth - 1) *
                       ((double)i / (double)nDiv);
            if(format == 'e') snprintf(text, sizeof(text), "%.1e", value);
            else snprintf(text, sizeof(text), "%.*f", decimal, value);
            w = scTextWidth(sccd.axisLabelFont, text);
            xoff = (int)(nextTick + (double)w / 2.0);
            x = (int)psc->dataX1 - xoff;
            scVLine(cr, (int)psc->dataX1 - (int)nextTick,
                    (int)psc->dataY1 + 2,
                    (int)psc->dataY1 + 2 + sccd.markerHeight, fg);
            medmDrawText(cr, sccd.axisLabelFont, x, y, text, fg);
            value -= step;
        }
        if(!dropXAxisUnitLabel) {
            const char *label;
            int textWidth;
            if(strlen(dlStripChart->plotcom.xlabel) > 0) {
                label = dlStripChart->plotcom.xlabel;
            } else {
                switch(dlStripChart->units) {
                case MILLISECONDS: label = "time (ms)"; break;
                case MINUTES: label = "time (min)"; break;
                default: label = "time (sec)"; break;
                }
            }
            textWidth = scTextWidth(sccd.axisLabelFont, label);
            x = (int)psc->dataX0 + ((int)psc->dataWidth - textWidth) / 2;
            y = (int)psc->dataY1 + 1 + sccd.axisLabelFontHeight +
                sccd.margin * 2 + sccd.markerHeight +
                fontTable[sccd.axisLabelFont]->ascent + 1;
            medmDrawText(cr, sccd.axisLabelFont, x, y, label, fg);
        }
    }

    /* outer raised shadow */
    scDrawShadow(cr, 0, 0, (int)psc->w, (int)psc->h, bg,
                 sccd.shadowThickness > 1 ? 2 : sccd.shadowThickness);
    cairo_surface_flush(psc->surface);

    for(i = 0; i < psc->nChannels; i++) {
        Record *r = psc->record[i];
        double v = r ? r->value : 0.0;
        psc->maxVal[i] = psc->minVal[i] = psc->value[i] = v;
    }
    psc->nextAdvanceTime = medmTime() + psc->timeInterval;
    psc->updateEnable = True;
    psc->configured = True;
    cairo_destroy(cr);
    stripChartStartTimer(psc);
}

/* Expand history resolution when the display becomes wider than the stored
   history.  Existing samples are mapped in chronological order into the
   larger buffer (never collapsed when shrinking). */
static void stripChartGrowHistory(MedmStripChart *psc, int newW)
{
    double *oldMin, *oldMax;
    int oldCap, oldNextSlot;
    double *newMin, *newMax;
    int x, i, c;

    if(!psc || newW <= 0) return;
    oldMin = psc->histMin;
    oldMax = psc->histMax;
    oldCap = psc->histCap;
    oldNextSlot = psc->nextSlot;
    if(newW <= oldCap) return;
    newMin = (double *)malloc((size_t)MAX_PENS * (size_t)newW *
                              sizeof(double));
    newMax = (double *)malloc((size_t)MAX_PENS * (size_t)newW *
                              sizeof(double));
    if(!newMin || !newMax) {
        free(newMin);
        free(newMax);
        return;
    }
    for(x = 0; x < MAX_PENS * newW; x++) {
        newMin[x] = HUGE_VAL;
        newMax[x] = -HUGE_VAL;
    }
    if(oldMin && oldMax && oldCap > 0) {
        if(oldNextSlot < 0 || oldNextSlot >= oldCap) oldNextSlot = 0;
        for(x = 0; x < newW; x++) {
            int oc = (int)floor(((double)x + 0.5) * oldCap / newW);
            int os;
            if(oc < 0) oc = 0;
            if(oc >= oldCap) oc = oldCap - 1;
            os = (oldNextSlot + oc) % oldCap;
            for(i = 0; i < psc->nChannels && i < MAX_PENS; i++) {
                double a = oldMin[i * oldCap + os];
                double b = oldMax[i * oldCap + os];
                if(a <= b) {
                    newMin[i * newW + x] = a;
                    newMax[i * newW + x] = b;
                }
            }
        }
    }
    free(oldMin);
    free(oldMax);
    psc->histMin = newMin;
    psc->histMax = newMax;
    psc->histCap = newW;
    psc->nextSlot = 0;
}

/* Rebuild the static frame for a new widget size without touching the
   stored sample history.  Rendering maps the fixed-resolution history onto
   the current display width at draw time. */
static void stripChartResizeKeepData(MedmStripChart *psc,
                                     unsigned int newW, unsigned int newH)
{
    int i;
    double savedValue[MAX_PENS], savedMin[MAX_PENS], savedMax[MAX_PENS];
    double savedNextAdvance = 0.0;
    Boolean haveSaved = False;

    if(!psc) return;
    if(psc->configured) {
        savedNextAdvance = psc->nextAdvanceTime;
        for(i = 0; i < MAX_PENS; i++) {
            savedValue[i] = psc->value[i];
            savedMin[i] = psc->minVal[i];
            savedMax[i] = psc->maxVal[i];
        }
        haveSaved = True;
    }

    psc->w = newW;
    psc->h = newH;
    stripChartFreeSurface(psc);
    stripChartDrawStaticFrame(psc);
    if(psc->histCap <= 0 || !psc->histMin || !psc->histMax) {
        stripChartHistoryEnsure(psc, (int)psc->dataWidth);
    } else if((int)psc->dataWidth > psc->histCap) {
        stripChartGrowHistory(psc, (int)psc->dataWidth);
        stripChartUpdateTimeInterval(psc);
    }
    if(haveSaved) {
        psc->nextAdvanceTime = savedNextAdvance;
        for(i = 0; i < MAX_PENS; i++) {
            psc->value[i] = savedValue[i];
            psc->minVal[i] = savedMin[i];
            psc->maxVal[i] = savedMax[i];
        }
    }
    psc->dataDirty = True;
}

static Boolean stripChartCheckReady(MedmStripChart *psc,
                                    Boolean *connected, Boolean *readAccess)
{
    int i;
    *connected = True;
    *readAccess = True;
    if(!psc || psc->nChannels <= 0) {
        *connected = False;
        return False;
    }
    for(i = 0; i < psc->nChannels; i++) {
        Record *r = psc->record[i];
        if(!r) { *connected = False; return False; }
        if(!r->connected) *connected = False;
        if(!r->readAccess) *readAccess = False;
        if(r->precision < 0) return False;
    }
    return *connected && *readAccess;
}

static gboolean stripChartTimerCb(gpointer data)
{
    MedmStripChart *psc = (MedmStripChart *)data;
    if(!psc) return G_SOURCE_REMOVE;
    psc->timerId = 0;
    if(!psc->dlElement || psc->dlElement->hidden ||
       psc->dlElement->structure.stripChart == NULL) return G_SOURCE_REMOVE;
    if(psc->updateEnable && psc->record[0]) {
        stripChartUpdateGraph(psc, psc->record[0]);
        stripChartRedraw(psc);
    }
    if(psc->updateEnable) {
        guint ms = (guint)(psc->timeInterval * 1000.0);
        if(ms < 10) ms = 10;
        psc->timerId = g_timeout_add(ms, stripChartTimerCb, psc);
    }
    return G_SOURCE_REMOVE;
}

/* ------------------------------------------------------------------ */
/* Drawing on MEDM canvas                                             */
/* ------------------------------------------------------------------ */
static void stripChartCopySurface(cairo_t *cr, cairo_surface_t *surface,
                                  int ox, int oy, int sx, int sy,
                                  int w, int h, int dx, int dy)
{
    if(w <= 0 || h <= 0) return;
    cairo_save(cr);
    cairo_set_antialias(cr, CAIRO_ANTIALIAS_NONE);
    cairo_set_source_surface(cr, surface, ox + dx - sx, oy + dy - sy);
    cairo_rectangle(cr, ox + dx, oy + dy, w, h);
    cairo_fill(cr);
    cairo_restore(cr);
}

static void stripChartDrawFake(cairo_t *cr, DlStripChart *dlStripChart,
                               DisplayInfo *displayInfo)
{
    DlObject *obj = &dlStripChart->object;
    Pixel bg = displayInfo && displayInfo->colormap ?
        displayInfo->colormap[dlStripChart->plotcom.bclr] :
        MEDM_RGB(187,187,187);
    Pixel fg = displayInfo && displayInfo->colormap ?
        displayInfo->colormap[dlStripChart->plotcom.clr] :
        MEDM_RGB(0,0,0);
    int w = (int)obj->width, h = (int)obj->height;
    int x, y, iw, ih, usedH = 0, usedW = 0, textWidth;
    int fontIdx;

    cairo_save(cr);
    cairo_translate(cr, (int)obj->x, (int)obj->y);
    scFillRect(cr, 0, 0, w, h, bg);
    x = (int)(STRIP_MARGIN * w);
    y = (int)(STRIP_MARGIN * h);
    iw = (int)((1.0 - STRIP_MARGIN * 2.0) * w);
    ih = (int)((1.0 - STRIP_MARGIN * 2.0) * h);
    scDrawRect(cr, x, y, iw, ih, fg);
    fontIdx = dmGetBestFontWithInfo(fontTable, MAX_FONTS, (char *)titleStr,
                                    y, iw, &usedH, &usedW, TRUE);
    textWidth = scTextWidth(fontIdx, titleStr);
    x = (w - textWidth) / 2;
    y = (int)(0.15 * h);
    medmDrawText(cr, fontIdx, x, y, titleStr, fg);
    scDrawShadow(cr, 0, 0, w, h, bg, 2);
    cairo_restore(cr);
}

static void stripChartDrawElement(DisplayInfo *displayInfo,
                                  DlElement *dlElement, cairo_t *cr)
{
    DlStripChart *dlStripChart;
    MedmStripChart *psc;
    DlObject *obj;
    Boolean connected = True, readAccess = True;

    if(!displayInfo || !dlElement || !cr || dlElement->hidden) return;
    dlStripChart = dlElement->structure.stripChart;
    obj = &dlStripChart->object;

    if(displayInfo->traversalMode != DL_EXECUTE) {
        stripChartDrawFake(cr, dlStripChart, displayInfo);
        return;
    }
    psc = (MedmStripChart *)dlElement->data;
    if(!psc) {
        /* In execute mode with no runtime state (e.g., disconnected before
           allocation): leave background. */
        return;
    }
    /* The displayed widget size follows the resized display element; the
       cached static frame surface must be rebuilt for the new dimensions. */
    if((unsigned int)obj->width != psc->w ||
       (unsigned int)obj->height != psc->h) {
        if(psc->configured && psc->surface) {
            stripChartResizeKeepData(psc, obj->width, obj->height);
        } else {
            psc->w = obj->width;
            psc->h = obj->height;
            stripChartFreeSurface(psc);
        }
    }
    if(!stripChartCheckReady(psc, &connected, &readAccess)) {
        Pixel bg = displayInfo->colormap ?
            displayInfo->colormap[dlStripChart->plotcom.bclr] :
            MEDM_RGB(187,187,187);
        if(!connected || !readAccess) {
            Pixel over = connected ? MEDM_RGB(0,0,0) : MEDM_RGB(255,255,255);
            scFillRect(cr, (int)obj->x, (int)obj->y,
                       (int)obj->width, (int)obj->height, over);
            return;
        }
        scFillRect(cr, (int)obj->x, (int)obj->y,
                   (int)obj->width, (int)obj->height, bg);
        return;
    }
    if(!psc->configured || !psc->surface) {
        stripChartFreeSurface(psc);
        stripChartDrawStaticFrame(psc);
        if(!psc->surface) return;
    }
    if(psc->dataDirty) stripChartRenderHistory(psc);
    {
        int ox = (int)obj->x, oy = (int)obj->y;
        cairo_save(cr);
        cairo_set_antialias(cr, CAIRO_ANTIALIAS_NONE);
        /* Top, left, bottom, right static regions */
        stripChartCopySurface(cr, psc->surface, ox, oy, 0, 0,
                              (int)psc->w, (int)psc->dataY0,
                              0, 0);
        stripChartCopySurface(cr, psc->surface, ox, oy, 0,
                              (int)psc->dataY0, (int)psc->dataX0,
                              (int)psc->dataHeight, 0,
                              (int)psc->dataY0);
        stripChartCopySurface(cr, psc->surface, ox, oy, 0,
                              (int)psc->dataY1 + 1, (int)psc->w,
                              (int)(psc->h - psc->dataY1),
                              0, (int)psc->dataY1 + 1);
        stripChartCopySurface(cr, psc->surface, ox, oy,
                              (int)psc->dataX1 + 1, (int)psc->dataY0,
                              (int)(psc->w - psc->dataX1),
                              (int)psc->dataHeight,
                              (int)psc->dataX1 + 1, (int)psc->dataY0);
        /* Data region is rendered chronologically from stored history. */
        stripChartCopySurface(cr, psc->surface, ox, oy,
                              (int)psc->dataX0, (int)psc->dataY0,
                              (int)psc->dataWidth, (int)psc->dataHeight,
                              (int)psc->dataX0, (int)psc->dataY0);
        cairo_restore(cr);
    }
}

/* ------------------------------------------------------------------ */
/* Element lifecycle / dispatch                                       */
/* ------------------------------------------------------------------ */
static void stripChartCleanup(DlElement *dlElement)
{
    MedmStripChart *psc;
    int i;

    if(!dlElement) return;
    psc = (MedmStripChart *)dlElement->data;
    if(psc) {
        stripChartStopTimer(psc);
        for(i = 0; i < psc->nChannels && i < MAX_PENS; i++) {
            if(psc->record[i]) medmDestroyRecord(psc->record[i]);
        }
        stripChartFreeSurface(psc);
        free(psc->histMin);
        free(psc->histMax);
        psc->histMin = NULL;
        psc->histMax = NULL;
        dlElement->data = NULL;
        free(psc);
    }
    dlElement->widget = NULL;
}

static void stripChartDestroy(DisplayInfo *displayInfo, DlElement *dlElement)
{
    if(!dlElement) return;
    stripChartCleanup(dlElement);
    if(dlElement->structure.stripChart) {
        free((char *)dlElement->structure.stripChart);
    }
    destroyDlElement(displayInfo, dlElement);
}

static void stripChartInheritValues(ResourceBundle *pRCB, DlElement *p)
{
    DlStripChart *dlStripChart = p->structure.stripChart;
    medmGetValues(pRCB,
                  CLR_RC, &(dlStripChart->plotcom.clr),
                  BCLR_RC, &(dlStripChart->plotcom.bclr),
                  -1);
}

static void stripChartSetBackgroundColor(ResourceBundle *pRCB, DlElement *p)
{
    DlStripChart *dlStripChart = p->structure.stripChart;
    medmGetValues(pRCB, BCLR_RC, &(dlStripChart->plotcom.bclr), -1);
}

static void stripChartSetForegroundColor(ResourceBundle *pRCB, DlElement *p)
{
    DlStripChart *dlStripChart = p->structure.stripChart;
    medmGetValues(pRCB, CLR_RC, &(dlStripChart->plotcom.clr), -1);
}

static void stripChartGetLimits(DlElement *pE, DlLimits **ppL, char **pN)
{
    DlStripChart *dlStripChart = pE->structure.stripChart;
    int i;
    if(!ppL && !pN) return;
    for(i = 0; i < MAX_PENS; i++) {
        ppL[i] = &(dlStripChart->pen[i].limits);
        pN[i] = dlStripChart->pen[i].chan;
    }
}

static void stripChartGetValues(ResourceBundle *pRCB, DlElement *p)
{
    DlStripChart *dlStripChart = p->structure.stripChart;
    medmGetValues(pRCB,
                  X_RC, &(dlStripChart->object.x),
                  Y_RC, &(dlStripChart->object.y),
                  WIDTH_RC, &(dlStripChart->object.width),
                  HEIGHT_RC, &(dlStripChart->object.height),
                  TITLE_RC, &(dlStripChart->plotcom.title),
                  XLABEL_RC, &(dlStripChart->plotcom.xlabel),
                  YLABEL_RC, &(dlStripChart->plotcom.ylabel),
                  CLR_RC, &(dlStripChart->plotcom.clr),
                  BCLR_RC, &(dlStripChart->plotcom.bclr),
                  PERIOD_RC, &(dlStripChart->period),
                  UNITS_RC, &(dlStripChart->units),
                  SCDATA_RC, &(dlStripChart->pen),
                  -1);
}

static DlDispatchTable stripChartDlDispatchTable = {
    createDlStripChart,
    stripChartDestroy,
    executeDlStripChart,
    hideDlStripChart,
    writeDlStripChart,
    stripChartGetLimits,
    stripChartGetValues,
    stripChartInheritValues,
    stripChartSetBackgroundColor,
    stripChartSetForegroundColor,
    genericMove,
    genericScale,
    genericOrient,
    NULL,
    stripChartCleanup,
    stripChartDrawElement
};

void executeDlStripChart(DisplayInfo *displayInfo, DlElement *dlElement)
{
    DlStripChart *dlStripChart;
    MedmStripChart *psc;
    int i, j;

    if(!displayInfo || !dlElement || dlElement->hidden) return;
    dlStripChart = dlElement->structure.stripChart;
    if(displayInfo->traversalMode == DL_EXECUTE) {
        if(dlElement->data) {
            psc = (MedmStripChart *)dlElement->data;
            psc->displayInfo = displayInfo;
        } else {
            psc = (MedmStripChart *)calloc(1, sizeof(MedmStripChart));
            if(!psc) {
                medmPostMsg(1, "executeDlStripChart: Memory allocation error\n");
                return;
            }
            dlElement->data = (void *)psc;
            psc->dlElement = dlElement;
            psc->displayInfo = displayInfo;
            psc->w = dlStripChart->object.width;
            psc->h = dlStripChart->object.height;
            psc->dataX0 = (unsigned int)(STRIP_MARGIN * psc->w);
            psc->dataY0 = (unsigned int)(STRIP_MARGIN * psc->h);
            psc->dataX1 = (unsigned int)((1.0 - STRIP_MARGIN) * psc->w);
            psc->dataY1 = (unsigned int)((1.0 - STRIP_MARGIN) * psc->h);
            psc->dataWidth = psc->dataX1 - psc->dataX0;
            psc->dataHeight = psc->dataY1 - psc->dataY0;
            switch(dlStripChart->units) {
            case MILLISECONDS:
                psc->timeInterval = dlStripChart->period * 0.001 /
                    (double)(psc->dataWidth ? psc->dataWidth : 1);
                break;
            case MINUTES:
                psc->timeInterval = dlStripChart->period * 60 /
                    (double)(psc->dataWidth ? psc->dataWidth : 1);
                break;
            default:
                psc->timeInterval = dlStripChart->period /
                    (double)(psc->dataWidth ? psc->dataWidth : 1);
                break;
            }
            psc->nextAdvanceTime = medmTime();
            psc->shadowThickness = 3;
            psc->configured = False;
            j = 0;
            for(i = 0; i < MAX_PENS; i++) {
                if(dlStripChart->pen[i].chan[0] != '\0') {
                    psc->record[j] = medmAllocateRecord(
                        dlStripChart->pen[i].chan,
                        stripChartUpdateValueCb,
                        stripChartUpdateGraphicalInfoCb,
                        (XtPointer)psc);
                    j++;
                }
            }
            psc->nChannels = j;
            if(psc->nChannels == 0) {
                psc->nChannels = 1;
                psc->record[0] = medmAllocateRecord(" ", NULL,
                    stripChartUpdateGraphicalInfoCb, (XtPointer)psc);
            }
        }
        dlElement->updateType = DYNAMIC_GRAPHIC;
    } else {
        stripChartCleanup(dlElement);
        dlElement->updateType = STATIC_GRAPHIC;
    }
    medmRequestRedraw(displayInfo);
}

void hideDlStripChart(DisplayInfo *displayInfo, DlElement *dlElement)
{
    hideWidgetElement(displayInfo, dlElement);
}

DlElement *parseStripChart(DisplayInfo *displayInfo);

DlElement *createDlStripChart(DlElement *p)
{
    DlStripChart *dlStripChart;
    DlElement *dlElement;
    int penNumber;

    dlStripChart = (DlStripChart *)malloc(sizeof(DlStripChart));
    if(!dlStripChart) return 0;
    if(p) {
        *dlStripChart = *p->structure.stripChart;
    } else {
        objectAttributeInit(&(dlStripChart->object));
        plotcomAttributeInit(&(dlStripChart->plotcom));
        dlStripChart->period = SC_DEFAULT_PERIOD;
        dlStripChart->units = SC_DEFAULT_UNITS;
        dlStripChart->delay = -1.0;
        dlStripChart->oldUnits = SC_DEFAULT_UNITS;
        for(penNumber = 0; penNumber < MAX_PENS; penNumber++)
            penAttributeInit(&(dlStripChart->pen[penNumber]));
    }
    if(!(dlElement = createDlElement(DL_StripChart, (XtPointer)dlStripChart,
                                     &stripChartDlDispatchTable))) {
        free(dlStripChart);
    }
    return dlElement;
}

DlElement *parseStripChart(DisplayInfo *displayInfo)
{
    char token[MAX_TOKEN_LENGTH];
    TOKEN tokenType;
    int nestingLevel = 0;
    DlStripChart *dlStripChart;
    DlElement *dlElement = createDlStripChart(NULL);
    int penNumber;
    int isVersion2_1_x = False;

    if(!dlElement) return 0;
    dlStripChart = dlElement->structure.stripChart;
    do {
        switch((tokenType = getToken(displayInfo, token))) {
        case T_WORD:
            if(!strcmp(token, "object"))
                parseObject(displayInfo, &(dlStripChart->object));
            else if(!strcmp(token, "plotcom"))
                parsePlotcom(displayInfo, &(dlStripChart->plotcom));
            else if(!strcmp(token, "period")) {
                getToken(displayInfo, token);
                getToken(displayInfo, token);
                dlStripChart->period = atof(token);
                isVersion2_1_x = True;
            } else if(!strcmp(token, "delay")) {
                getToken(displayInfo, token);
                getToken(displayInfo, token);
                dlStripChart->delay = atoi(token);
            } else if(!strcmp(token, "units")) {
                getToken(displayInfo, token);
                getToken(displayInfo, token);
                if(!strcmp(token, "minute")) dlStripChart->units = MINUTES;
                else if(!strcmp(token, "second")) dlStripChart->units = SECONDS;
                else if(!strcmp(token, "milli second") ||
                        !strcmp(token, "milli-second"))
                    dlStripChart->units = MILLISECONDS;
                else
                    medmPostMsg(1, "parseStripChart: Illegal units %s\n"
                        "  Using: %s\n", token,
                        stringValueTable[SC_DEFAULT_UNITS]);
            } else if(!strncmp(token, "pen", 3)) {
                penNumber = MIN(token[4] - '0', MAX_PENS - 1);
                if(penNumber < 0) penNumber = 0;
                parsePen(displayInfo, &(dlStripChart->pen[penNumber]));
            }
            break;
        case T_EQUAL:
            break;
        case T_LEFT_BRACE:
            nestingLevel++;
            break;
        case T_RIGHT_BRACE:
            nestingLevel--;
            break;
        default:
            break;
        }
    } while((tokenType != T_RIGHT_BRACE) && (nestingLevel > 0) &&
            (tokenType != T_EOF));

    if(isVersion2_1_x) {
        dlStripChart->delay = -1.0;
    } else if(dlStripChart->delay > 0) {
        double val = 0, dummy1, dummy2;
        switch(dlStripChart->units) {
        case MILLISECONDS: dummy1 = -0.060 * dlStripChart->delay; break;
        case SECONDS:      dummy1 = -60 * dlStripChart->delay; break;
        case MINUTES:      dummy1 = -3600.0 * dlStripChart->delay; break;
        default:           dummy1 = -60 * dlStripChart->delay; break;
        }
        linear_scale(dummy1, 0.0, 2, &val, &dummy1, &dummy2);
        dlStripChart->period = -val;
        dlStripChart->oldUnits = dlStripChart->units;
        dlStripChart->units = SC_DEFAULT_UNITS;
    }
    return dlElement;
}

void writeDlStripChart(FILE *stream, DlElement *dlElement, int level)
{
    int i;
    char indent[16];
    DlStripChart *dlStripChart = dlElement->structure.stripChart;

    if(dlStripChart->delay > 0.0) {
        double val = 0, dummy1, dummy2;
        switch(dlStripChart->oldUnits) {
        case MILLISECONDS: dummy1 = -0.060 * dlStripChart->delay; break;
        case SECONDS:      dummy1 = -60 * dlStripChart->delay; break;
        case MINUTES:      dummy1 = -3600.0 * dlStripChart->delay; break;
        default:           dummy1 = -60 * dlStripChart->delay; break;
        }
        linear_scale(dummy1, 0.0, 2, &val, &dummy1, &dummy2);
        if(dlStripChart->period != -val ||
           dlStripChart->units != SC_DEFAULT_UNITS)
            dlStripChart->delay = -1;
    }
    memset(indent, '\t', (size_t)level);
    indent[level] = '\0';
    fprintf(stream, "\n%s\"strip chart\" {", indent);
    writeDlObject(stream, &(dlStripChart->object), level + 1);
    writeDlPlotcom(stream, &(dlStripChart->plotcom), level + 1);
    if(dlStripChart->delay < 0.0) {
        if(dlStripChart->period != SC_DEFAULT_PERIOD)
            fprintf(stream, "\n%s\tperiod=%f", indent, dlStripChart->period);
        if(dlStripChart->units != SC_DEFAULT_UNITS)
            fprintf(stream, "\n%s\tunits=\"%s\"", indent,
                    stringValueTable[dlStripChart->units]);
    } else {
        fprintf(stream, "\n%s\tdelay=%f", indent, dlStripChart->delay);
        fprintf(stream, "\n%s\tunits=\"%s\"", indent,
                stringValueTable[dlStripChart->oldUnits]);
    }
    for(i = 0; i < MAX_PENS; i++)
        writeDlPen(stream, &(dlStripChart->pen[i]), i, level + 1);
    fprintf(stream, "\n%s}", indent);
}

/* Rebuild runtime state after the Strip Chart Data dialog changes pens,
   period or units in execute mode. */
void medmStripChartReconfigureElement(DisplayInfo *displayInfo,
                                      DlElement *dlElement)
{
    if(!displayInfo || !dlElement || dlElement->type != DL_StripChart) return;
    stripChartCleanup(dlElement);
    executeDlStripChart(displayInfo, dlElement);
}

/* ==== merged from medmStripChartDialogGtk.c ==== */
/*************************************************************************\
 * GTK4 Strip Chart Data dialog (port of the dialog in medmStripChart.c).
\*************************************************************************/

#include "medm.h"
#include <math.h>
#include <cvtFast.h>

#define SC_DEFAULT_CLR 4
#define SC_DEFAULT_PERIOD 60.0
#define SC_DEFAULT_UNITS SECONDS
#define SC_PREC(pL) ((short)((pL)->prec > 2 ? (pL)->prec : 2))

typedef struct
{
    DlPen tempPen[MAX_PENS];
    double tempPeriod;
    TimeUnits tempUnits;
    GtkWidget *window;
    GtkWidget *chanEntry[MAX_PENS];
    GtkWidget *colorArea[MAX_PENS];
    GtkWidget *colorPopover[MAX_PENS];
    GtkWidget *lowSrcDrop[MAX_PENS];
    GtkWidget *lowEntry[MAX_PENS];
    GtkWidget *highSrcDrop[MAX_PENS];
    GtkWidget *highEntry[MAX_PENS];
    GtkWidget *periodEntry;
    GtkWidget *unitsDrop;
    GtkWidget *execControls;
    Boolean updating;
} StripChartDialog;

static StripChartDialog *scDialog = NULL;

static const char *scSrcStrings[] = {
    "Channel", "Default", "User Specified", NULL
};
static const char *scUnitStrings[] = {
    "milli-second", "second", "minute", NULL
};
static const char *scHeaders[6] = {
    "Channel", "Color", "Low Source", "Low Limit",
    "High Source", "High Limit"
};

extern void medmStripChartReconfigureElement(DisplayInfo *di, DlElement *el);

/* ------------------------------------------------------------------ */
/* Color swatch popover                                               */
/* ------------------------------------------------------------------ */
static void scColorDraw(GtkDrawingArea *area, cairo_t *cr,
                        int width, int height, gpointer user_data)
{
    DisplayInfo *di = currentDisplayInfo;
    int clr = GPOINTER_TO_INT(user_data);
    int showColor = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(area),
                                                      "medm-sc-show-color"));
    Pixel p;
    UNREFERENCED(area);
    if(!showColor) {
        p = MEDM_RGB(238, 238, 238);
    } else if(di && di->colormap && clr >= 0 && clr < DL_MAX_COLORS) {
        p = di->colormap[clr];
    } else {
        p = MEDM_RGB(187, 187, 187);
    }
    cairo_set_source_rgb(cr, ((p >> 16) & 0xff) / 255.0,
                         ((p >> 8) & 0xff) / 255.0,
                         (p & 0xff) / 255.0);
    cairo_rectangle(cr, 0, 0, width, height);
    cairo_fill(cr);
    cairo_set_source_rgb(cr, 0.25, 0.25, 0.25);
    cairo_set_line_width(cr, 1.0);
    cairo_rectangle(cr, 0.5, 0.5, width - 1.0, height - 1.0);
    cairo_stroke(cr);
}

static void scColorSelected(int clr, void *user_data)
{
    StripChartDialog *dlg = scDialog;
    int row = GPOINTER_TO_INT(user_data);

    if(!dlg || row < 0 || row >= MAX_PENS) return;
    dlg->tempPen[row].clr = clr;
    if(dlg->colorArea[row]) {
        g_object_set_data(G_OBJECT(dlg->colorArea[row]),
                          "medm-sc-show-color", GINT_TO_POINTER(1));
        gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(dlg->colorArea[row]),
                                       scColorDraw, GINT_TO_POINTER(clr), NULL);
        gtk_widget_queue_draw(dlg->colorArea[row]);
    }
}

static GtkWidget *scCreateColorButton(StripChartDialog *dlg, int row)
{
    GtkWidget *btn, *area, *pop;

    btn = gtk_menu_button_new();
    area = gtk_drawing_area_new();
    gtk_drawing_area_set_content_width(GTK_DRAWING_AREA(area), 30);
    gtk_drawing_area_set_content_height(GTK_DRAWING_AREA(area), 18);
    gtk_widget_set_hexpand(area, TRUE);
    dlg->colorArea[row] = area;
    g_object_set_data(G_OBJECT(area), "medm-sc-show-color",
                      GINT_TO_POINTER(dlg->tempPen[row].chan[0] != '\0'));
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(area), scColorDraw,
        GINT_TO_POINTER(dlg->tempPen[row].clr), NULL);
    gtk_menu_button_set_child(GTK_MENU_BUTTON(btn), area);
    pop = medmGtkCreateColorPalettePopover(currentDisplayInfo,
                                           scColorSelected,
                                           GINT_TO_POINTER(row));
    gtk_menu_button_set_popover(GTK_MENU_BUTTON(btn), pop);
    dlg->colorPopover[row] = pop;
    return btn;
}

/* ------------------------------------------------------------------ */
/* Temp pen data handling                                             */
/* ------------------------------------------------------------------ */
static void scStoreTextEntries(StripChartDialog *dlg)
{
    int i;
    if(!dlg) return;
    for(i = 0; i < MAX_PENS; i++) {
        DlLimits *pL = &dlg->tempPen[i].limits;
        const char *s;
        double val;

        updatePvLimits(pL);
        if(dlg->chanEntry[i]) {
            s = gtk_editable_get_text(GTK_EDITABLE(dlg->chanEntry[i]));
            g_strlcpy(dlg->tempPen[i].chan, s ? s : "",
                      sizeof(dlg->tempPen[i].chan));
        }
        if(dlg->lowEntry[i]) {
            s = gtk_editable_get_text(GTK_EDITABLE(dlg->lowEntry[i]));
            val = s ? atof(s) : 0.0;
            if(globalDisplayListTraversalMode == DL_EDIT) {
                if(pL->loprSrc == PV_LIMITS_DEFAULT) {
                    pL->loprDefault = val;
                    pL->lopr = val;
                }
            } else {
                if(pL->loprSrc == PV_LIMITS_USER) {
                    pL->loprUser = val;
                    pL->lopr = val;
                }
            }
        }
        if(dlg->highEntry[i]) {
            s = gtk_editable_get_text(GTK_EDITABLE(dlg->highEntry[i]));
            val = s ? atof(s) : 0.0;
            if(globalDisplayListTraversalMode == DL_EDIT) {
                if(pL->hoprSrc == PV_LIMITS_DEFAULT) {
                    pL->hoprDefault = val;
                    pL->hopr = val;
                }
            } else {
                if(pL->hoprSrc == PV_LIMITS_USER) {
                    pL->hoprUser = val;
                    pL->hopr = val;
                }
            }
        }
    }
    if(globalDisplayListTraversalMode == DL_EXECUTE && dlg->periodEntry) {
        const char *s = gtk_editable_get_text(GTK_EDITABLE(dlg->periodEntry));
        if(s) dlg->tempPeriod = atof(s);
    }
}

static void scResetDialog(StripChartDialog *dlg)
{
    int i;
    Boolean edit = (globalDisplayListTraversalMode == DL_EDIT);
    if(!dlg) return;
    dlg->updating = True;
    for(i = 0; i < MAX_PENS; i++) {
        DlPen *pPen = &dlg->tempPen[i];
        DlLimits *pL = &pPen->limits;
        char string[MAX_TOKEN_LENGTH];

        updatePvLimits(pL);
        if(edit) {
            if(pL->loprSrc == PV_LIMITS_USER) {
                pL->loprSrc = pL->loprSrc0 = PV_LIMITS_DEFAULT;
                pL->lopr = pL->loprDefault;
            }
            if(pL->hoprSrc == PV_LIMITS_USER) {
                pL->hoprSrc = pL->hoprSrc0 = PV_LIMITS_DEFAULT;
                pL->hopr = pL->hoprDefault;
            }
            updatePvLimits(pL);
        }
        if(dlg->chanEntry[i]) {
            gtk_editable_set_text(GTK_EDITABLE(dlg->chanEntry[i]),
                                  pPen->chan);
            gtk_editable_set_editable(GTK_EDITABLE(dlg->chanEntry[i]), edit);
        }
        if(dlg->colorArea[i]) {
            g_object_set_data(G_OBJECT(dlg->colorArea[i]),
                              "medm-sc-show-color",
                              GINT_TO_POINTER(pPen->chan[0] != '\0'));
            gtk_drawing_area_set_draw_func(
                GTK_DRAWING_AREA(dlg->colorArea[i]), scColorDraw,
                GINT_TO_POINTER(pPen->clr), NULL);
            gtk_widget_queue_draw(dlg->colorArea[i]);
        }
        /* Low limit */
        if(pL->loprSrc == PV_LIMITS_UNUSED) {
            if(dlg->lowSrcDrop[i]) {
                gtk_drop_down_set_selected(GTK_DROP_DOWN(dlg->lowSrcDrop[i]), 0);
                gtk_widget_set_sensitive(dlg->lowSrcDrop[i], FALSE);
            }
            if(dlg->lowEntry[i]) {
                cvtDoubleToString(pL->loprChannel, string, SC_PREC(pL));
                gtk_editable_set_text(GTK_EDITABLE(dlg->lowEntry[i]), string);
                gtk_widget_set_sensitive(dlg->lowEntry[i], FALSE);
                gtk_editable_set_editable(GTK_EDITABLE(dlg->lowEntry[i]),
                                          FALSE);
            }
        } else {
            int srcIdx = (int)pL->loprSrc - (int)FIRST_PV_LIMITS_SRC;
            if(srcIdx < 0 || srcIdx > 2) srcIdx = 0;
            if(dlg->lowSrcDrop[i]) {
                gtk_widget_set_sensitive(dlg->lowSrcDrop[i], TRUE);
                gtk_drop_down_set_selected(GTK_DROP_DOWN(dlg->lowSrcDrop[i]),
                                           (guint)srcIdx);
            }
            if(dlg->lowEntry[i]) {
                gtk_widget_set_sensitive(dlg->lowEntry[i], TRUE);
                gtk_editable_set_editable(GTK_EDITABLE(dlg->lowEntry[i]),
                    edit ? (pL->loprSrc == PV_LIMITS_DEFAULT) :
                           (pL->loprSrc == PV_LIMITS_USER));
                cvtDoubleToString(pL->lopr, string, SC_PREC(pL));
                gtk_editable_set_text(GTK_EDITABLE(dlg->lowEntry[i]), string);
            }
        }
        /* High limit */
        if(pL->hoprSrc == PV_LIMITS_UNUSED) {
            if(dlg->highSrcDrop[i]) {
                gtk_drop_down_set_selected(GTK_DROP_DOWN(dlg->highSrcDrop[i]), 0);
                gtk_widget_set_sensitive(dlg->highSrcDrop[i], FALSE);
            }
            if(dlg->highEntry[i]) {
                cvtDoubleToString(pL->hoprChannel, string, SC_PREC(pL));
                gtk_editable_set_text(GTK_EDITABLE(dlg->highEntry[i]), string);
                gtk_widget_set_sensitive(dlg->highEntry[i], FALSE);
                gtk_editable_set_editable(GTK_EDITABLE(dlg->highEntry[i]),
                                          FALSE);
            }
        } else {
            int srcIdx = (int)pL->hoprSrc - (int)FIRST_PV_LIMITS_SRC;
            if(srcIdx < 0 || srcIdx > 2) srcIdx = 0;
            if(dlg->highSrcDrop[i]) {
                gtk_widget_set_sensitive(dlg->highSrcDrop[i], TRUE);
                gtk_drop_down_set_selected(GTK_DROP_DOWN(dlg->highSrcDrop[i]),
                                           (guint)srcIdx);
            }
            if(dlg->highEntry[i]) {
                gtk_widget_set_sensitive(dlg->highEntry[i], TRUE);
                gtk_editable_set_editable(GTK_EDITABLE(dlg->highEntry[i]),
                    edit ? (pL->hoprSrc == PV_LIMITS_DEFAULT) :
                           (pL->hoprSrc == PV_LIMITS_USER));
                cvtDoubleToString(pL->hopr, string, SC_PREC(pL));
                gtk_editable_set_text(GTK_EDITABLE(dlg->highEntry[i]), string);
            }
        }
    }
    if(!edit) {
        if(dlg->periodEntry) {
            char string[MAX_TOKEN_LENGTH];
            cvtDoubleToString(dlg->tempPeriod, string, 0);
            gtk_editable_set_text(GTK_EDITABLE(dlg->periodEntry), string);
        }
        if(dlg->unitsDrop) {
            int idx = (int)dlg->tempUnits - (int)FIRST_TIME_UNIT;
            if(idx < 0 || idx > 2) idx = 0;
            gtk_drop_down_set_selected(GTK_DROP_DOWN(dlg->unitsDrop),
                                       (guint)idx);
        }
    }
    if(dlg->execControls)
        gtk_widget_set_visible(dlg->execControls, !edit);
    dlg->updating = False;
}

/* ------------------------------------------------------------------ */
/* Widget callbacks                                                   */
/* ------------------------------------------------------------------ */
static void scChanActivate(GtkEditable *editable, gpointer user_data)
{
    StripChartDialog *dlg = scDialog;
    UNREFERENCED(editable);
    UNREFERENCED(user_data);
    if(!dlg) return;
    scStoreTextEntries(dlg);
    scResetDialog(dlg);
}

static void scSrcChanged(GObject *obj, GParamSpec *pspec, gpointer user_data)
{
    StripChartDialog *dlg = scDialog;
    int arg = GPOINTER_TO_INT(user_data);
    int row = arg >> 1;
    int isHigh = arg & 1;
    guint sel;
    DlLimits *pL;
    int src;
    UNREFERENCED(pspec);
    if(!dlg || dlg->updating || row < 0 || row >= MAX_PENS) return;
    scStoreTextEntries(dlg);
    sel = gtk_drop_down_get_selected(GTK_DROP_DOWN(obj));
    if(sel > 2) return;
    if(globalDisplayListTraversalMode == DL_EDIT && sel == 2) {
        /* Original disallows user-specified limits in EDIT mode */
        sel = 0;
        dlg->updating = True;
        gtk_drop_down_set_selected(GTK_DROP_DOWN(obj), 0);
        dlg->updating = False;
    }
    src = (int)FIRST_PV_LIMITS_SRC + (int)sel;
    pL = &dlg->tempPen[row].limits;
    if(isHigh) {
        if(globalDisplayListTraversalMode == DL_EDIT) pL->hoprSrc0 = src;
        pL->hoprSrc = src;
    } else {
        if(globalDisplayListTraversalMode == DL_EDIT) pL->loprSrc0 = src;
        pL->loprSrc = src;
    }
    updatePvLimits(pL);
    scResetDialog(dlg);
}

static void scLimitActivate(GtkEditable *editable, gpointer user_data)
{
    StripChartDialog *dlg = scDialog;
    UNREFERENCED(editable);
    UNREFERENCED(user_data);
    if(!dlg) return;
    scStoreTextEntries(dlg);
    scResetDialog(dlg);
}

static void scPeriodActivate(GtkEditable *editable, gpointer user_data)
{
    StripChartDialog *dlg = scDialog;
    UNREFERENCED(editable);
    UNREFERENCED(user_data);
    if(!dlg) return;
    if(globalDisplayListTraversalMode == DL_EXECUTE) {
        const char *s = gtk_editable_get_text(GTK_EDITABLE(dlg->periodEntry));
        if(s) dlg->tempPeriod = atof(s);
    }
    scResetDialog(dlg);
}

static void scUnitsChanged(GObject *obj, GParamSpec *pspec, gpointer user_data)
{
    StripChartDialog *dlg = scDialog;
    guint sel;
    UNREFERENCED(pspec);
    UNREFERENCED(user_data);
    if(!dlg || dlg->updating) return;
    if(globalDisplayListTraversalMode != DL_EXECUTE) return;
    sel = gtk_drop_down_get_selected(GTK_DROP_DOWN(obj));
    if(sel > 2) return;
    dlg->tempUnits =
        (TimeUnits)((int)FIRST_TIME_UNIT + (int)sel);
}

static void scApplyClicked(GtkButton *button, gpointer user_data)
{
    StripChartDialog *dlg = scDialog;
    DisplayInfo *di = currentDisplayInfo;
    UNREFERENCED(button);
    UNREFERENCED(user_data);
    if(!dlg) return;
    scStoreTextEntries(dlg);
    if(globalDisplayListTraversalMode == DL_EDIT) {
        guint n, j;
        Boolean changed = False;
        int i;
        DlPen oldPens[MAX_PENS];
        MedmUndoPatchBuilder *undo;
        for(i = 0; i < MAX_PENS; i++) {
            if(memcmp(&globalResourceBundle.scData[i], &dlg->tempPen[i],
                      sizeof(DlPen)) != 0) {
                changed = True;
                break;
            }
        }
        memcpy(oldPens, globalResourceBundle.scData, sizeof(oldPens));
        for(i = 0; i < MAX_PENS; i++)
            globalResourceBundle.scData[i] = dlg->tempPen[i];
        if(di && changed) {
            n = (guint)medmGtkGetSelectionCount(di);
            undo = medmUndoPatchBuilderNew(di, medmUndoRefreshDisplay, NULL);
            if(undo && memcmp(oldPens, globalResourceBundle.scData,
                              sizeof(oldPens)) != 0) {
                medmUndoPatchBuilderAdd(undo, globalResourceBundle.scData,
                    oldPens, globalResourceBundle.scData, sizeof(oldPens));
            }
            for(j = 0; j < n; j++) {
                DlElement *el = medmGtkGetSelectionElement(di, j);
                DlStripChart *sc;
                if(!el || el->type != DL_StripChart) continue;
                sc = el->structure.stripChart;
                if(undo) {
                    DlPen oldSel[MAX_PENS];
                    memcpy(oldSel, sc->pen, sizeof(oldSel));
                    if(memcmp(oldSel, globalResourceBundle.scData,
                              sizeof(oldSel)) != 0) {
                        medmUndoPatchBuilderAdd(undo, sc->pen, oldSel,
                            globalResourceBundle.scData, sizeof(oldSel));
                    }
                }
                memcpy(sc->pen, globalResourceBundle.scData,
                       sizeof(sc->pen));
            }
            if(undo) medmUndoPatchBuilderCommit(undo);
            medmMarkDisplayBeingEdited(di);
            medmRequestRedraw(di);
            medmResourcePaletteRefresh();
        }
        scResetDialog(dlg);
    } else {
        DlElement *pE = executeTimeStripChartElement;
        if(!pE || pE->type != DL_StripChart) {
            medmPostMsg(1, "stripChartDialog: Element is no longer valid\n");
            return;
        }
        {
            DlStripChart *sc = pE->structure.stripChart;
            int i;
            for(i = 0; i < MAX_PENS; i++)
                sc->pen[i] = dlg->tempPen[i];
            sc->period = dlg->tempPeriod;
            sc->units = dlg->tempUnits;
        }
        if(di) medmStripChartReconfigureElement(di, pE);
        scResetDialog(dlg);
    }
}

static void scCancelClicked(GtkButton *button, gpointer user_data)
{
    UNREFERENCED(button);
    UNREFERENCED(user_data);
    if(globalDisplayListTraversalMode == DL_EXECUTE)
        executeTimeStripChartElement = NULL;
    if(scDialog && scDialog->window)
        gtk_widget_set_visible(scDialog->window, FALSE);
}

static void scHelpClicked(GtkButton *button, gpointer user_data)
{
    UNREFERENCED(button);
    UNREFERENCED(user_data);
    medmOpenHelpBookmark("#StripChartDataDialog");
}

static gboolean scCloseRequest(GtkWindow *window, gpointer data)
{
    UNREFERENCED(window);
    UNREFERENCED(data);
    scCancelClicked(NULL, NULL);
    return TRUE;
}

/* ------------------------------------------------------------------ */
/* Dialog construction and popup                                      */
/* ------------------------------------------------------------------ */
static void scBuildDialog(void)
{
    StripChartDialog *dlg;
    GtkWidget *win, *outer, *grid, *footer, *apply, *cancel, *help;
    GtkWidget *scroll, *exec, *plabel;
    int i;

    dlg = (StripChartDialog *)calloc(1, sizeof(StripChartDialog));
    if(!dlg) return;
    scDialog = dlg;
    for(i = 0; i < MAX_PENS; i++) dlg->tempPen[i].clr = SC_DEFAULT_CLR;
    dlg->tempPeriod = SC_DEFAULT_PERIOD;
    dlg->tempUnits = SC_DEFAULT_UNITS;

    win = medmGtkCreateUtilityWindow("Strip Chart Data");
    dlg->window = win;
    gtk_window_set_default_size(GTK_WINDOW(win), 691, 372);
    gtk_window_set_resizable(GTK_WINDOW(win), TRUE);
    outer = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_margin_start(outer, 8);
    gtk_widget_set_margin_end(outer, 8);
    gtk_widget_set_margin_top(outer, 8);
    gtk_widget_set_margin_bottom(outer, 8);

    scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll),
                                   GTK_POLICY_AUTOMATIC,
                                   GTK_POLICY_AUTOMATIC);
    grid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(grid), 2);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 4);
    gtk_widget_set_hexpand(grid, TRUE);
    for(i = 0; i < 6; i++) {
        GtkWidget *lbl = gtk_label_new(scHeaders[i]);
        gtk_grid_attach(GTK_GRID(grid), lbl, i, 0, 1, 1);
    }
    for(i = 0; i < MAX_PENS; i++) {
        GtkWidget *w;
        w = gtk_entry_new();
        gtk_entry_set_max_length(GTK_ENTRY(w), MAX_TOKEN_LENGTH - 1);
        gtk_editable_set_width_chars(GTK_EDITABLE(w), 16);
        gtk_widget_set_hexpand(w, TRUE);
        g_signal_connect(w, "activate", G_CALLBACK(scChanActivate), NULL);
        gtk_grid_attach(GTK_GRID(grid), w, 0, i + 1, 1, 1);
        dlg->chanEntry[i] = w;

        w = scCreateColorButton(dlg, i);
        gtk_grid_attach(GTK_GRID(grid), w, 1, i + 1, 1, 1);

        dlg->lowSrcDrop[i] =
            gtk_drop_down_new_from_strings(scSrcStrings);
        gtk_grid_attach(GTK_GRID(grid), dlg->lowSrcDrop[i], 2, i + 1, 1, 1);
        g_signal_connect(dlg->lowSrcDrop[i], "notify::selected",
                         G_CALLBACK(scSrcChanged), GINT_TO_POINTER(i << 1));

        w = gtk_entry_new();
        gtk_entry_set_max_length(GTK_ENTRY(w), MAX_TOKEN_LENGTH - 1);
        gtk_editable_set_width_chars(GTK_EDITABLE(w), 8);
        gtk_widget_set_hexpand(w, TRUE);
        g_signal_connect(w, "activate", G_CALLBACK(scLimitActivate), NULL);
        gtk_grid_attach(GTK_GRID(grid), w, 3, i + 1, 1, 1);
        dlg->lowEntry[i] = w;

        dlg->highSrcDrop[i] =
            gtk_drop_down_new_from_strings(scSrcStrings);
        gtk_grid_attach(GTK_GRID(grid), dlg->highSrcDrop[i], 4, i + 1, 1, 1);
        g_signal_connect(dlg->highSrcDrop[i], "notify::selected",
                         G_CALLBACK(scSrcChanged),
                         GINT_TO_POINTER((i << 1) | 1));

        w = gtk_entry_new();
        gtk_entry_set_max_length(GTK_ENTRY(w), MAX_TOKEN_LENGTH - 1);
        gtk_editable_set_width_chars(GTK_EDITABLE(w), 8);
        gtk_widget_set_hexpand(w, TRUE);
        g_signal_connect(w, "activate", G_CALLBACK(scLimitActivate), NULL);
        gtk_grid_attach(GTK_GRID(grid), w, 5, i + 1, 1, 1);
        dlg->highEntry[i] = w;
    }
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), grid);
    gtk_widget_set_vexpand(scroll, TRUE);
    gtk_box_append(GTK_BOX(outer), scroll);

    exec = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    plabel = gtk_label_new("Period:");
    dlg->periodEntry = gtk_entry_new();
    gtk_entry_set_max_length(GTK_ENTRY(dlg->periodEntry),
                             MAX_TOKEN_LENGTH - 1);
    gtk_editable_set_width_chars(GTK_EDITABLE(dlg->periodEntry), 8);
    g_signal_connect(dlg->periodEntry, "activate",
                     G_CALLBACK(scPeriodActivate), NULL);
    dlg->unitsDrop = gtk_drop_down_new_from_strings(scUnitStrings);
    g_signal_connect(dlg->unitsDrop, "notify::selected",
                     G_CALLBACK(scUnitsChanged), NULL);
    gtk_box_append(GTK_BOX(exec), plabel);
    gtk_box_append(GTK_BOX(exec), dlg->periodEntry);
    gtk_box_append(GTK_BOX(exec), gtk_label_new("Units"));
    gtk_box_append(GTK_BOX(exec), dlg->unitsDrop);
    dlg->execControls = exec;
    gtk_box_append(GTK_BOX(outer), exec);

    footer = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_halign(footer, GTK_ALIGN_END);
    apply = gtk_button_new_with_label("Apply");
    cancel = gtk_button_new_with_label("Cancel");
    help = gtk_button_new_with_label("Help");
    gtk_box_append(GTK_BOX(footer), apply);
    gtk_box_append(GTK_BOX(footer), cancel);
    gtk_box_append(GTK_BOX(footer), help);
    gtk_box_append(GTK_BOX(outer), footer);
    gtk_window_set_child(GTK_WINDOW(win), outer);

    g_signal_connect(apply, "clicked", G_CALLBACK(scApplyClicked), NULL);
    g_signal_connect(cancel, "clicked", G_CALLBACK(scCancelClicked), NULL);
    g_signal_connect(help, "clicked", G_CALLBACK(scHelpClicked), NULL);
    g_signal_connect(win, "close-request",
                     G_CALLBACK(scCloseRequest), NULL);
}

void popupStripChartDataDialog(void)
{
    StripChartDialog *dlg;
    int i;

    if(!scDialog) scBuildDialog();
    dlg = scDialog;
    if(!dlg || !dlg->window) {
        medmPostMsg(1, "popupStripChartDataDialog: "
                    "Cannot create Strip Chart data dialog\n");
        return;
    }
    if(globalDisplayListTraversalMode == DL_EDIT) {
        for(i = 0; i < MAX_PENS; i++)
            dlg->tempPen[i] = globalResourceBundle.scData[i];
    } else {
        DlElement *pE = executeTimeStripChartElement;
        DlStripChart *sc;
        if(!pE || pE->type != DL_StripChart) {
            medmPostMsg(1, "stripChartDialog: Element is no longer valid\n");
            return;
        }
        sc = pE->structure.stripChart;
        for(i = 0; i < MAX_PENS; i++)
            dlg->tempPen[i] = sc->pen[i];
        dlg->tempPeriod = sc->period;
        dlg->tempUnits = sc->units;
    }
    scResetDialog(dlg);
    gtk_window_present(GTK_WINDOW(dlg->window));
}

void resetStripChartDataDialog(void)
{
    if(scDialog && scDialog->window)
        gtk_widget_set_visible(scDialog->window, FALSE);
    executeTimeStripChartElement = NULL;
}
