/*************************************************************************\
* Copyright (c) 2002 The University of Chicago, as Operator of Argonne
* National Laboratory.
* Copyright (c) 2002 The Regents of the University of California, as
* Operator of Los Alamos National Laboratory.
* This file is distributed subject to a Software License Agreement found
* in the file LICENSE that is included with this distribution.
\*************************************************************************/
/*
 * GTK4/Cairo implementations of MEDM Byte monitor, Wheel Switch and
 * Composite objects.
 */

#include "medm.h"
/*
 * GTK4/Cairo Wheel Switch (original medmWheelSwitch.c filename).
 */

#include "medm.h"
#include <float.h>

static DlDispatchTable wheelSwitchDlDispatchTableGtk;

/* ================================================================== */
/* Wheel Switch                                                       */
/* ================================================================== */
#define MEDM_WS_MAX_DIGITS 64
#define MEDM_WS_INPUT_MAX  128
#define MEDM_WS_SHADOW     2

typedef struct _MedmWheelSwitch {
    DlElement        *dlElement;
    Record           *record;
    DisplayInfo      *displayInfo;
    int              selectedDigit;
    Boolean          inputActive;
    char             inputBuf[MEDM_WS_INPUT_MAX];
    guint            repeatSource;
    int              repeatDigit;
    int              repeatDir;     /* +1 = up, -1 = down */
    Boolean          arrowPressed;
    int              pressedDigit;
    int              pressedDir;     /* +1 = up, -1 = down */
    Boolean          hasFocus;
    Boolean          localValueValid;
    double           localValue;
} MedmWheelSwitch;

typedef struct {
    char             format[MAX_TOKEN_LENGTH];
    char             zeroString[MAX_TOKEN_LENGTH];
    char             measureString[MAX_TOKEN_LENGTH];
    int              nbDigit;
    int              prefixSize;
    int              formatSize;
    int              postfixSize;
    int              digitSize;
    int              pointPosition;
    int              digitNumber;
    double           increments[MEDM_WS_MAX_DIGITS];
    double           formatMin;
    double           formatMax;
    PangoFontDescription *fontDesc;
    double           digitWidth;
    double           dotWidth;
    double           prefixWidth;
    double           digitStrWidth;
    double           prefixX;
    double           digitX;
    double           postfixX;
    double           upButtonY;
    double           digitY;
    double           stringBaseY;
    double           downButtonY;
    int              ascent;
    int              descent;
} MedmWheelLayout;

static void wheelSwitchUpdateValueCb(XtPointer cd)
{
    Record *pR = (Record *)cd;
    MedmWheelSwitch *pw = (MedmWheelSwitch *)pR->clientData;
    if(!pw || !pw->displayInfo) return;
    /* Original blocks incoming currentValue updates during held input. */
    if(pw->repeatSource || pw->inputActive) return;
    pw->localValueValid = False;
    medmRequestRedraw(pw->displayInfo);
}

static void wheelSwitchUpdateGraphicalInfoCb(XtPointer cd)
{
    Record *pr = (Record *)cd;
    MedmWheelSwitch *pw = (MedmWheelSwitch *)pr->clientData;
    DlLimits *limits;
    double hopr, lopr;
    short precision;

    if(!pw || !pw->dlElement) return;
    if(pw->repeatSource || pw->inputActive) return;
    limits = &pw->dlElement->structure.wheelSwitch->limits;
    if(pr->dataType == DBF_STRING) return;
    hopr = pr->hopr;
    lopr = pr->lopr;
    precision = pr->precision;
    if((hopr == 0.0) && (lopr == 0.0)) hopr += 1.0;
    if(precision < 0) precision = 0;
    if(precision > 17) precision = 17;
    limits->loprChannel = lopr;
    if(limits->loprSrc != PV_LIMITS_USER &&
       limits->loprUser == LOPR_DEFAULT) limits->loprUser = lopr;
    limits->hoprChannel = hopr;
    if(limits->hoprSrc != PV_LIMITS_USER &&
       limits->hoprUser == HOPR_DEFAULT) limits->hoprUser = hopr;
    limits->precChannel = precision;
    if(limits->precSrc != PV_LIMITS_USER &&
       limits->precUser == PREC_DEFAULT) limits->precUser = precision;
    if(limits->loprSrc == PV_LIMITS_CHANNEL) limits->lopr = lopr;
    if(limits->hoprSrc == PV_LIMITS_CHANNEL) limits->hopr = hopr;
    if(limits->precSrc == PV_LIMITS_CHANNEL) limits->prec = precision;
    if(pw->displayInfo) medmRequestRedraw(pw->displayInfo);
}

static void wheelSwitchStopRepeat(MedmWheelSwitch *pw)
{
    if(pw && pw->repeatSource) {
        medmRemoveSource(pw->repeatSource);
        pw->repeatSource = 0;
    }
}

static double wheelSwitchCurrentValue(MedmWheelSwitch *pw)
{
    if(!pw) return 0.0;
    if(pw->localValueValid) return pw->localValue;
    return pw->record ? pw->record->value : 0.0;
}

static void wheelSwitchCleanup(DlElement *dlElement)
{
    MedmWheelSwitch *pw;

    if(!dlElement) return;
    pw = (MedmWheelSwitch *)dlElement->data;
    if(pw) {
        wheelSwitchStopRepeat(pw);
        if(pw->record) medmDestroyRecord(pw->record);
        dlElement->data = NULL;
        free((char *)pw);
    }
    dlElement->widget = NULL;
}

static void wheelSwitchDestroy(DisplayInfo *displayInfo, DlElement *dlElement)
{
    DlWheelSwitch *ws;

    if(!dlElement) return;
    ws = dlElement->structure.wheelSwitch;
    wheelSwitchCleanup(dlElement);
    free((char *)ws);
    destroyDlElement(displayInfo, dlElement);
}

static void wheelSwitchDefaultFormat(DlWheelSwitch *ws, char *out, size_t n)
{
    int precision = ws ? ws->limits.prec : 0;
    int width;
    double maxAbs;

    if(globalDisplayListTraversalMode == DL_EDIT) {
        g_strlcpy(out, WHEEL_SWITCH_DEFAULT_FORMAT, n);
        return;
    }
    if(precision < 0) precision = 0;
    maxAbs = ws ? MAX(fabs(ws->limits.hopr), fabs(ws->limits.lopr)) : 1.0;
    if(maxAbs > 1.0) width = (int)log10(maxAbs) + 3 + precision;
    else width = 2 + precision;
    snprintf(out, n, "%% %d.%df", width, precision);
}

/* Reconstruct the canonical WheelSwitch format (%[+| ]width.precf). */
static void wheelSwitchCanonicalFormat(DlWheelSwitch *ws, char *out,
                                       size_t outSize)
{
    char defaultFmt[64];
    const char *in = (ws && ws->format[0]) ? ws->format : defaultFmt;
    const char *percent, *fpart, *ad;
    int prefixLen, width = 6, precision = 2, nparsed;
    Boolean flagPlus = False;

    if(!ws || !ws->format[0]) {
        wheelSwitchDefaultFormat(ws, defaultFmt, sizeof(defaultFmt));
        in = defaultFmt;
    }
    percent = strchr(in, '%');
    fpart = percent ? strchr(percent, 'f') : NULL;
    if(!percent || !fpart) {
        g_strlcpy(out, "% 6.2f", outSize);
        return;
    }
    prefixLen = (int)(percent - in);
    ad = percent + 1;
    while(*ad) {
        if(*ad == '+') {
            flagPlus = True;
            ad++;
        } else if(*ad == ' ' || *ad == '#' || *ad == '0' || *ad == '-') {
            ad++;
        } else {
            break;
        }
    }
    nparsed = sscanf(ad, "%d.%d", &width, &precision);
    if(nparsed == 2) {
        if(width < 0) width = 6;
        if(precision < 0) precision = 2;
        if(precision > width - 1) precision = width - 1;
        if(precision < 0) precision = 0;
    } else if(nparsed == 1) {
        if(width < 0) {
            width = 6;
            precision = 2;
        } else {
            precision = 0;
        }
    } else {
        width = 6;
        precision = 2;
    }
    snprintf(out, outSize, "%.*s%%%c%d.%d%s",
             prefixLen, in, flagPlus ? '+' : ' ', width, precision, fpart);
}

static PangoContext *wheelSwitchPangoContext(void)
{
    static PangoContext *context = NULL;
    if(!context) {
        context = pango_font_map_create_context(
            pango_cairo_font_map_get_default());
    }
    return context;
}

static int wheelSwitchPangoTextWidth(PangoFontDescription *desc,
                                     const char *text)
{
    PangoLayout *layout;
    int w = 0, h = 0;

    if(!desc || !text) return 0;
    layout = pango_layout_new(wheelSwitchPangoContext());
    if(!layout) return 0;
    pango_layout_set_font_description(layout, desc);
    pango_layout_set_text(layout, text, -1);
    pango_layout_get_pixel_size(layout, &w, &h);
    g_object_unref(layout);
    return w;
}

static void wheelSwitchPangoMetrics(PangoFontDescription *desc,
                                    int *ascent, int *descent)
{
    PangoContext *context = wheelSwitchPangoContext();
    PangoFontMetrics *metrics;

    *ascent = 0;
    *descent = 0;
    if(!context || !desc) return;
    metrics = pango_context_get_metrics(context, desc, NULL);
    if(!metrics) return;
    *ascent = PANGO_PIXELS(pango_font_metrics_get_ascent(metrics));
    *descent = PANGO_PIXELS(pango_font_metrics_get_descent(metrics));
    pango_font_metrics_unref(metrics);
}

static int wheelSwitchChooseFontSize(int reqW, int reqH, int innerW,
                                     const char *measure)
{
    static int cachedReqW = -1, cachedReqH = -1, cachedInnerW = -1;
    static int cachedSize = 0;
    static char cachedMeasure[MAX_TOKEN_LENGTH];
    PangoFontDescription *desc;
    int size, best = 4, chosen = 4, ascent, descent, cw, tw;

    if(cachedSize > 0 && reqW == cachedReqW && reqH == cachedReqH &&
       innerW == cachedInnerW && measure &&
       strcmp(measure, cachedMeasure) == 0) {
        return cachedSize;
    }
    desc = pango_font_description_new();
    if(!desc) return 12;
    pango_font_description_set_family(desc, "Monospace");
    pango_font_description_set_weight(desc, PANGO_WEIGHT_NORMAL);
    best = 4;
    for(size = 4; size <= 200; size++) {
        pango_font_description_set_absolute_size(desc, size * PANGO_SCALE);
        wheelSwitchPangoMetrics(desc, &ascent, &descent);
        if(ascent + 2 * descent > reqH) break;
        best = size;
    }
    chosen = 0;
    for(size = best; size >= 4; size--) {
        pango_font_description_set_absolute_size(desc, size * PANGO_SCALE);
        cw = wheelSwitchPangoTextWidth(desc, "0");
        tw = wheelSwitchPangoTextWidth(desc, measure);
        if(cw <= reqW && tw <= innerW) {
            chosen = size;
            break;
        }
    }
    if(chosen == 0) chosen = 4;
    pango_font_description_free(desc);
    cachedReqW = reqW;
    cachedReqH = reqH;
    cachedInnerW = innerW;
    cachedSize = chosen;
    if(measure) g_strlcpy(cachedMeasure, measure, sizeof(cachedMeasure));
    else cachedMeasure[0] = '\0';
    return chosen;
}

static void wheelSwitchLayoutFree(MedmWheelLayout *L)
{
    if(L && L->fontDesc) {
        pango_font_description_free(L->fontDesc);
        L->fontDesc = NULL;
    }
}

static void wheelSwitchBuildLayout(DlWheelSwitch *ws, MedmWheelLayout *L)
{
    DlObject *obj;
    char prefixBuf[MAX_TOKEN_LENGTH];
    char digitBuf[MAX_TOKEN_LENGTH];
    const char *percent, *fpart;
    int i, fontSize;
    int innerW, innerH, reqW, reqH;
    double inc, minmin, maxmax, textWidth, textHeight, xOff, yOff;

    memset(L, 0, sizeof(*L));
    if(!ws) return;
    obj = &ws->object;
    wheelSwitchCanonicalFormat(ws, L->format, sizeof(L->format));
    snprintf(L->zeroString, sizeof(L->zeroString), L->format, 0.0);
    L->nbDigit = (int)strlen(L->zeroString);
    percent = strchr(L->format, '%');
    L->prefixSize = percent ? (int)(percent - L->format) : 0;
    fpart = percent ? strchr(percent, 'f') : NULL;
    L->formatSize = fpart ?
        (int)(fpart - (L->format + L->prefixSize)) + 1 :
        (int)strlen(L->format) - L->prefixSize;
    L->postfixSize = (int)strlen(L->format) - L->formatSize - L->prefixSize;
    L->digitSize = L->nbDigit - L->prefixSize - L->postfixSize;
    if(L->digitSize < 0) L->digitSize = 0;

    L->pointPosition = 0;
    for(i = 0; i < L->digitSize; i++) {
        if(L->zeroString[L->prefixSize + L->digitSize - 1 - i] == '.') {
            L->pointPosition = i;
        }
    }
    L->digitNumber = L->digitSize - 1;
    if(L->pointPosition != 0) L->digitNumber--;
    if(L->digitNumber < 0) L->digitNumber = 0;
    if(L->digitNumber > MEDM_WS_MAX_DIGITS) {
        L->digitNumber = MEDM_WS_MAX_DIGITS;
    }

    inc = 1.0;
    for(i = 0; i < L->pointPosition; i++) inc /= 10.0;
    for(i = 0; i < L->digitNumber; i++) {
        L->increments[i] = inc;
        inc *= 10.0;
    }
    minmin = 0.0;
    maxmax = 0.0;
    for(i = 0; i < L->digitNumber; i++) {
        minmin -= L->increments[i] * 9.0;
        maxmax += L->increments[i] * 9.0;
    }
    if(globalDisplayListTraversalMode == DL_EDIT) {
        /* Original edit path passes value=0.5, min=-DBL_MAX,
           max=DBL_MAX so every digit arrow is visible in the editor. */
        L->formatMin = -DBL_MAX;
        L->formatMax = DBL_MAX;
    } else {
        L->formatMin = MAX(ws->limits.lopr, minmin);
        L->formatMax = MIN(ws->limits.hopr, maxmax);
    }

    /* Build the measurement string: sign '-' plus digits and decimal point. */
    g_strlcpy(L->measureString, L->zeroString, sizeof(L->measureString));
    {
        int len = (int)strlen(L->measureString);
        int imin = L->prefixSize;
        int imax = L->prefixSize + L->digitSize;
        if(imin >= 0 && imin < len) L->measureString[imin] = '-';
        for(i = imin + 1; i < imax && i < len; i++) L->measureString[i] = '0';
        if(L->pointPosition) {
            int ipoint = imax - L->pointPosition - 1;
            if(ipoint >= 0 && ipoint < len) L->measureString[ipoint] = '.';
        }
    }

    /* Prefix and digit portions of the string. */
    prefixBuf[0] = '\0';
    if(L->prefixSize > 0) {
        int n = MIN(L->prefixSize, (int)sizeof(prefixBuf) - 1);
        memcpy(prefixBuf, L->zeroString, (size_t)n);
        prefixBuf[n] = '\0';
    }
    digitBuf[0] = '\0';
    if(L->digitSize > 0) {
        int start = L->prefixSize;
        int avail = (int)strlen(L->zeroString) - start;
        int n = MIN(L->digitSize, avail);
        if(n > (int)sizeof(digitBuf) - 1) n = (int)sizeof(digitBuf) - 1;
        if(n > 0) memcpy(digitBuf, L->zeroString + start, (size_t)n);
        digitBuf[n > 0 ? n : 0] = '\0';
    }

    innerW = MAX(1, (int)obj->width - 2 * MEDM_WS_SHADOW);
    innerH = MAX(1, (int)obj->height - 2 * MEDM_WS_SHADOW);
    reqW = MAX(1, innerW / MAX(L->nbDigit, 1));
    reqH = MAX(1, innerH / 2);
    fontSize = wheelSwitchChooseFontSize(reqW, reqH, innerW,
                                         L->measureString);

    L->fontDesc = pango_font_description_new();
    if(L->fontDesc) {
        pango_font_description_set_family(L->fontDesc, "Monospace");
        pango_font_description_set_weight(L->fontDesc, PANGO_WEIGHT_NORMAL);
        pango_font_description_set_absolute_size(L->fontDesc,
                                                 fontSize * PANGO_SCALE);
        wheelSwitchPangoMetrics(L->fontDesc, &L->ascent, &L->descent);
    }
    L->digitWidth = MAX(1, wheelSwitchPangoTextWidth(L->fontDesc, "0"));
    L->dotWidth = MAX(1, wheelSwitchPangoTextWidth(L->fontDesc, "."));
    textWidth = wheelSwitchPangoTextWidth(L->fontDesc, L->measureString);
    textHeight = 2.0 * (L->digitWidth + L->descent) + L->ascent;
    L->prefixWidth = wheelSwitchPangoTextWidth(L->fontDesc, prefixBuf);
    L->digitStrWidth = wheelSwitchPangoTextWidth(L->fontDesc, digitBuf);

    xOff = (obj->width - textWidth) / 2.0 - MEDM_WS_SHADOW;
    yOff = (obj->height - textHeight) / 2.0 - MEDM_WS_SHADOW;
    L->prefixX = obj->x + xOff + MEDM_WS_SHADOW;
    L->digitX = L->prefixX + L->prefixWidth;
    L->postfixX = L->digitX + L->digitStrWidth;
    L->upButtonY = obj->y + yOff + MEDM_WS_SHADOW;
    L->digitY = L->upButtonY + L->digitWidth;
    L->stringBaseY = L->digitY + L->ascent + L->descent;
    L->downButtonY = L->stringBaseY + L->descent;

    if(L->upButtonY < obj->y + MEDM_WS_SHADOW) {
        L->upButtonY = obj->y + MEDM_WS_SHADOW;
    }
    if(L->downButtonY + L->digitWidth + MEDM_WS_SHADOW >
       obj->y + (double)obj->height) {
        L->downButtonY = obj->y + obj->height - MEDM_WS_SHADOW -
                         L->digitWidth;
    }
}

static double wheelSwitchArrowX(const MedmWheelLayout *L, int digit)
{
    double x = L->postfixX - (digit + 1) * L->digitWidth;
    if(L->pointPosition != 0 && digit >= L->pointPosition) {
        x -= L->dotWidth;
    }
    return x;
}

static void wheelSwitchValueString(const MedmWheelLayout *L, double value,
                                   char *buf, size_t n)
{
    double roff = (L->digitNumber > 0) ? 0.1 * L->increments[0] : 0.0;

    if(!buf || n == 0) return;
    if(value < L->formatMax + roff && value > L->formatMin - roff) {
        snprintf(buf, n, L->format, value);
    } else {
        int imin = L->prefixSize;
        int imax = L->prefixSize + L->digitSize;
        int i, ipoint;
        g_strlcpy(buf, L->zeroString, n);
        if(value < 0 && imin >= 0 && imin < (int)n - 1) buf[imin] = '-';
        for(i = imin + 1; i < imax && i < (int)n - 1; i++) buf[i] = '*';
        if(L->pointPosition) {
            ipoint = imax - L->pointPosition - 1;
            if(ipoint >= 0 && ipoint < (int)n - 1) buf[ipoint] = '.';
        }
        if(L->nbDigit < (int)n) buf[L->nbDigit] = '\0';
        else buf[n - 1] = '\0';
    }
}

static void wheelSwitchFillRun(cairo_t *cr, int x, int y,
                               int width, Pixel color)
{
    if(width <= 0) return;
    medmSetSourcePixel(cr, color);
    cairo_rectangle(cr, (double)x, (double)y, (double)width, 1.0);
    cairo_fill(cr);
}

/* Reproduce Motif's XmArrowButtonGadget 3-D arrow.  Highlighted (focused
   digit) arrows are drawn sunken: the bevel colors are inverted and the
   button cell gets a one-pixel highlight border, matching the original
   _XmHighlightBorder state. */
static void wheelSwitchDrawArrow(cairo_t *cr, double x, double y,
                                 double w, double h, Boolean up,
                                 Pixel fg, Pixel bg,
                                 Boolean highlightBorder, Boolean sunken)
{
    Pixel shade1, shade2;
    Pixel topLeft, bottomRight;
    int ix = (int)floor(x + 0.5);
    int iy = (int)floor(y + 0.5);
    int iw = MAX(1, (int)floor(w + 0.5));
    int ih = MAX(1, (int)floor(h + 0.5));
    int s, mx, my, bx, by, c, r;

    medmMotifShades(bg, &shade1, &shade2);
    topLeft = sunken ? shade2 : shade1;
    bottomRight = sunken ? shade1 : shade2;
    s = MIN(iw, ih) - 4;
    if(s < 1) s = 1;
    if((s & 1) == 0) s--;
    if(s < 1) s = 1;
    mx = (iw - s) / 2;
    my = (ih - s) / 2;
    if(!up) my = ih - s - my;
    bx = ix + mx;
    by = iy + my;
    c = (s - 1) / 2;

    cairo_save(cr);
    cairo_set_antialias(cr, CAIRO_ANTIALIAS_NONE);
    for(r = 0; r < s; r++) {
        int half = up ? (r + 1) / 2 : (s - r) / 2;
        int L = c - half;
        int R = (s - 1) - L;
        if(L < 0) L = 0;
        if(R >= s) R = s - 1;
        if(up) {
            if(r == s - 1) {
                wheelSwitchFillRun(cr, bx + L, by + r, 1, topLeft);
                wheelSwitchFillRun(cr, bx + L + 1, by + r,
                                   R - L, bottomRight);
            } else if(r == s - 2) {
                wheelSwitchFillRun(cr, bx + L, by + r,
                                   MIN(2, R - L + 1), topLeft);
                wheelSwitchFillRun(cr, bx + L + 2, by + r,
                                   R - L - 1, bottomRight);
            } else if(L == R) {
                wheelSwitchFillRun(cr, bx + L, by + r, 1, topLeft);
            } else if(R - L < 4) {
                wheelSwitchFillRun(cr, bx + L, by + r, 2, topLeft);
                wheelSwitchFillRun(cr, bx + L + 2, by + r,
                                   R - L - 1, bottomRight);
            } else {
                wheelSwitchFillRun(cr, bx + L, by + r, 2, topLeft);
                wheelSwitchFillRun(cr, bx + L + 2, by + r,
                                   R - L - 3, fg);
                wheelSwitchFillRun(cr, bx + R - 1, by + r,
                                   2, bottomRight);
            }
        } else {
            if(r == 0) {
                wheelSwitchFillRun(cr, bx + L, by + r,
                                   R - L + 1, topLeft);
            } else if(r == 1) {
                wheelSwitchFillRun(cr, bx + L, by + r,
                                   MAX(0, R - L - 1), topLeft);
                wheelSwitchFillRun(cr, bx + R - 1, by + r,
                                   2, bottomRight);
            } else if(r == s - 1) {
                wheelSwitchFillRun(cr, bx + L, by + r,
                                   R - L + 1, bottomRight);
            } else if(R - L < 4) {
                wheelSwitchFillRun(cr, bx + L, by + r, 1, topLeft);
                wheelSwitchFillRun(cr, bx + L + 1, by + r,
                                   R - L, bottomRight);
            } else {
                wheelSwitchFillRun(cr, bx + L, by + r, 2, topLeft);
                wheelSwitchFillRun(cr, bx + L + 2, by + r,
                                   R - L - 3, fg);
                wheelSwitchFillRun(cr, bx + R - 1, by + r,
                                   2, bottomRight);
            }
        }
    }
    if(highlightBorder) {
        medmSetSourcePixel(cr, MEDM_RGB(0, 0, 0));
        cairo_set_line_width(cr, 1.0);
        cairo_rectangle(cr, ix + 0.5, iy + 0.5,
                        (double)iw - 1.0, (double)ih - 1.0);
        cairo_stroke(cr);
    }
    cairo_restore(cr);
}

static void wheelSwitchDrawPangoText(cairo_t *cr,
                                     PangoFontDescription *desc,
                                     double x, double yBaseline,
                                     const char *text, Pixel fg)
{
    PangoLayout *layout;
    int baseline;

    if(!cr || !desc || !text || !*text) return;
    medmSetSourcePixel(cr, fg);
    layout = pango_cairo_create_layout(cr);
    if(!layout) return;
    pango_layout_set_font_description(layout, desc);
    pango_layout_set_text(layout, text, -1);
    baseline = pango_layout_get_baseline(layout) / PANGO_SCALE;
    cairo_move_to(cr, x, yBaseline - baseline);
    pango_cairo_show_layout(cr, layout);
    g_object_unref(layout);
}

static void wheelSwitchDrawText(const MedmWheelLayout *L,
                                const char *valueString,
                                const char *entryText,
                                cairo_t *cr, Pixel fg)
{
    char prefix[MAX_TOKEN_LENGTH], digit[MAX_TOKEN_LENGTH];
    char postfix[MAX_TOKEN_LENGTH];
    int n;

    if(!L || !cr || !L->fontDesc) return;
    prefix[0] = '\0';
    digit[0] = '\0';
    postfix[0] = '\0';
    if(L->prefixSize > 0) {
        n = MIN(L->prefixSize, (int)sizeof(prefix) - 1);
        memcpy(prefix, L->zeroString, (size_t)n);
        prefix[n] = '\0';
        wheelSwitchDrawPangoText(cr, L->fontDesc, L->prefixX, L->stringBaseY,
                                 prefix, fg);
    }
    if(L->postfixSize > 0) {
        const char *src = L->zeroString + L->prefixSize + L->digitSize;
        n = MIN(L->postfixSize, (int)sizeof(postfix) - 1);
        memcpy(postfix, src, (size_t)n);
        postfix[n] = '\0';
        wheelSwitchDrawPangoText(cr, L->fontDesc, L->postfixX, L->stringBaseY,
                                 postfix, fg);
    }
    if(entryText) {
        double w = wheelSwitchPangoTextWidth(L->fontDesc, entryText);
        wheelSwitchDrawPangoText(cr, L->fontDesc, L->postfixX - w,
                                 L->stringBaseY, entryText, fg);
        return;
    }
    if(valueString && L->digitSize > 0) {
        int avail = (int)strlen(valueString) - L->prefixSize;
        n = MIN(L->digitSize, avail);
        if(n < 0) n = 0;
        if(n > (int)sizeof(digit) - 1) n = (int)sizeof(digit) - 1;
        if(n > 0) {
            memcpy(digit, valueString + L->prefixSize, (size_t)n);
        }
        digit[n] = '\0';
        if(n > 0) {
            double w = wheelSwitchPangoTextWidth(L->fontDesc, digit);
            wheelSwitchDrawPangoText(cr, L->fontDesc, L->postfixX - w,
                                     L->stringBaseY, digit, fg);
        }
    }
}

static void wheelSwitchDrawElement(DisplayInfo *displayInfo,
                                   DlElement *dlElement, cairo_t *cr)
{
    DlWheelSwitch *ws;
    MedmWheelSwitch *pw;
    DlObject *obj;
    Record *pr;
    Pixel fg, bg;
    double value = 0.5;
    char valueString[MAX_TOKEN_LENGTH];
    MedmWheelLayout L;
    int digit;
    double clampedValue, roff;
    Boolean upVisible, downVisible;

    if(!displayInfo || !dlElement || !cr || dlElement->hidden) return;
    ws = dlElement->structure.wheelSwitch;
    pw = (MedmWheelSwitch *)dlElement->data;
    obj = &ws->object;
    pr = pw ? pw->record : NULL;

    fg = displayInfo->colormap ? displayInfo->colormap[ws->control.clr] :
        MEDM_RGB(0,0,0);
    bg = displayInfo->colormap ? displayInfo->colormap[ws->control.bclr] :
        MEDM_RGB(187,187,187);

    if(displayInfo->traversalMode == DL_EXECUTE) {
        if(!pr || !pr->connected) {
            cairo_set_source_rgb(cr, 1, 1, 1);
            cairo_rectangle(cr, obj->x, obj->y, obj->width, obj->height);
            cairo_fill(cr);
            return;
        }
        if(!pr->readAccess) {
            cairo_set_source_rgb(cr, 0, 0, 0);
            cairo_rectangle(cr, obj->x, obj->y, obj->width, obj->height);
            cairo_fill(cr);
            return;
        }
        if(ws->clrmod == ALARM) {
            pr->monitorSeverityChanged = True;
            fg = alarmColor(pr->severity);
        }
        value = pr->value;
        if(pw && pw->localValueValid) value = pw->localValue;
    }

    medmDrawBevel(cr, obj->x, obj->y, obj->width, obj->height, True, bg);
    medmSetSourcePixel(cr, bg);
    cairo_rectangle(cr, obj->x + MEDM_WS_SHADOW, obj->y + MEDM_WS_SHADOW,
                    obj->width - 2 * MEDM_WS_SHADOW,
                    obj->height - 2 * MEDM_WS_SHADOW);
    cairo_fill(cr);

    wheelSwitchBuildLayout(ws, &L);
    if(pw && pw->inputActive) {
        wheelSwitchDrawText(&L, L.zeroString, pw->inputBuf, cr, fg);
        wheelSwitchLayoutFree(&L);
        return;
    }
    wheelSwitchValueString(&L, value, valueString, sizeof(valueString));
    wheelSwitchDrawText(&L, valueString, NULL, cr, fg);

    if(L.digitNumber <= 0) {
        wheelSwitchLayoutFree(&L);
        return;
    }
    clampedValue = value;
    if(L.formatMax > L.formatMin) {
        if(clampedValue < L.formatMin) clampedValue = L.formatMin;
        if(clampedValue > L.formatMax) clampedValue = L.formatMax;
    }
    roff = 0.1 * L.increments[0];
    for(digit = 0; digit < L.digitNumber; digit++) {
        double ax = wheelSwitchArrowX(&L, digit);
        double aw = MAX(1.0, L.digitWidth - 1.0);
        Boolean selected = (pw && pw->hasFocus &&
                            digit == pw->selectedDigit) ? True : False;
        Boolean upSunken = (pw && pw->arrowPressed &&
                            pw->pressedDigit == digit &&
                            pw->pressedDir > 0) ? True : False;
        Boolean downSunken = (pw && pw->arrowPressed &&
                              pw->pressedDigit == digit &&
                              pw->pressedDir < 0) ? True : False;
        upVisible = (clampedValue + L.increments[digit] <=
                     L.formatMax + roff) ? True : False;
        downVisible = (clampedValue - L.increments[digit] >=
                       L.formatMin - roff) ? True : False;
        if(upVisible) {
            wheelSwitchDrawArrow(cr, ax, L.upButtonY, aw, L.digitWidth,
                                 True, fg, bg, selected, upSunken);
        }
        if(downVisible) {
            wheelSwitchDrawArrow(cr, ax, L.downButtonY, aw, L.digitWidth,
                                 False, fg, bg, selected, downSunken);
        }
    }
    wheelSwitchLayoutFree(&L);
}

static Boolean wheelSwitchCanWrite(MedmWheelSwitch *pw)
{
    if(!pw || !pw->record) return False;
    return (pw->record->connected && pw->record->readAccess &&
            pw->record->writeAccess) ? True : False;
}

Boolean medmWheelSwitchCanInteract(DlElement *el)
{
    MedmWheelSwitch *pw;

    if(!el || el->type != DL_WheelSwitch) return False;
    pw = (MedmWheelSwitch *)el->data;
    if(!pw || !pw->record) return False;
    return (pw->record->connected && pw->record->readAccess) ? True : False;
}

Boolean medmWheelSwitchCanWrite(DlElement *el)
{
    MedmWheelSwitch *pw;

    if(!el || el->type != DL_WheelSwitch) return False;
    pw = (MedmWheelSwitch *)el->data;
    return wheelSwitchCanWrite(pw);
}

static void wheelSwitchSetValue(MedmWheelSwitch *pw, double value)
{
    if(!pw || !pw->record) return;
    pw->record->value = value;
    pw->localValueValid = True;
    pw->localValue = value;
    medmSendDouble(pw->record, value);
    if(pw->displayInfo) medmRequestRedraw(pw->displayInfo);
}

static void wheelSwitchButtonVisible(const MedmWheelLayout *L, double value,
                                     int digit, Boolean *upVisible,
                                     Boolean *downVisible)
{
    double clampedValue = value;
    double roff = (L->digitNumber > 0) ? 0.1 * L->increments[0] : 0.0;

    if(L->formatMax > L->formatMin) {
        if(clampedValue < L->formatMin) clampedValue = L->formatMin;
        if(clampedValue > L->formatMax) clampedValue = L->formatMax;
    }
    if(upVisible) {
        *upVisible = (clampedValue + L->increments[digit] <=
                      L->formatMax + roff) ? True : False;
    }
    if(downVisible) {
        *downVisible = (clampedValue - L->increments[digit] >=
                        L->formatMin - roff) ? True : False;
    }
}

static Boolean wheelSwitchIncrement(MedmWheelSwitch *pw,
                                    const MedmWheelLayout *L,
                                    int digit, Boolean up)
{
    double inc, cur, newValue;
    char numberFormat[MAX_TOKEN_LENGTH];
    char tmp[MAX_TOKEN_LENGTH];
    int len;

    if(!pw || !pw->record || !L) return False;
    if(digit < 0 || digit >= L->digitNumber) return False;
    if(!wheelSwitchCanWrite(pw)) return False;
    cur = wheelSwitchCurrentValue(pw);
    inc = L->increments[digit];
    newValue = up ? (cur + inc) : (cur - inc);

    /* Truncate/round using the number part of the format, as the
       original WheelSwitch does. */
    len = L->formatSize;
    if(len < 1) len = 1;
    if(len > (int)sizeof(numberFormat) - 1) len = (int)sizeof(numberFormat) - 1;
    memcpy(numberFormat, L->format + L->prefixSize, (size_t)len);
    numberFormat[len] = '\0';
    if(strchr(numberFormat, '%') && strchr(numberFormat, 'f')) {
        snprintf(tmp, sizeof(tmp), numberFormat, newValue);
        newValue = g_ascii_strtod(tmp, NULL);
    }
    if(up && newValue > L->formatMax) return False;
    if(!up && newValue < L->formatMin) return False;
    if(newValue != cur) wheelSwitchSetValue(pw, newValue);
    return True;
}

static int wheelSwitchHitArrow(const MedmWheelLayout *L, double x, double y,
                               Boolean *isUp)
{
    int digit;
    double aw;

    if(!L || !isUp) return -1;
    aw = MAX(1.0, L->digitWidth - 1.0);
    for(digit = 0; digit < L->digitNumber; digit++) {
        double ax = wheelSwitchArrowX(L, digit);
        if(x < ax - 0.5 || x > ax + aw + 0.5) continue;
        if(y >= L->upButtonY && y < L->upButtonY + L->digitWidth) {
            *isUp = True;
            return digit;
        }
        if(y >= L->downButtonY && y < L->downButtonY + L->digitWidth) {
            *isUp = False;
            return digit;
        }
    }
    return -1;
}

static void wheelSwitchInputReset(MedmWheelSwitch *pw)
{
    if(!pw) return;
    pw->inputActive = False;
    pw->inputBuf[0] = ' ';
    pw->inputBuf[1] = '\0';
}

static gboolean wheelSwitchRepeatCb(gpointer data)
{
    MedmWheelSwitch *pw = (MedmWheelSwitch *)data;
    DlWheelSwitch *ws;
    MedmWheelLayout L;
    Boolean up, down;
    Boolean ok;

    if(!pw || !pw->dlElement) return G_SOURCE_REMOVE;
    pw->repeatSource = 0;
    ws = pw->dlElement->structure.wheelSwitch;
    if(!ws) return G_SOURCE_REMOVE;
    wheelSwitchBuildLayout(ws, &L);
    if(pw->repeatDigit < 0 || pw->repeatDigit >= L.digitNumber) {
        wheelSwitchLayoutFree(&L);
        return G_SOURCE_REMOVE;
    }
    wheelSwitchButtonVisible(&L, wheelSwitchCurrentValue(pw),
                             pw->repeatDigit, &up, &down);
    if((pw->repeatDir > 0 && !up) || (pw->repeatDir < 0 && !down)) {
        wheelSwitchLayoutFree(&L);
        return G_SOURCE_REMOVE;
    }
    ok = wheelSwitchIncrement(pw, &L, pw->repeatDigit, pw->repeatDir > 0);
    if(ok) {
        wheelSwitchButtonVisible(&L,
            wheelSwitchCurrentValue(pw),
            pw->repeatDigit, &up, &down);
        if((pw->repeatDir > 0 && up) || (pw->repeatDir < 0 && down)) {
            pw->repeatSource = medmAddTimeout(30, wheelSwitchRepeatCb, pw);
        }
    }
    wheelSwitchLayoutFree(&L);
    return G_SOURCE_REMOVE;
}

void medmWheelSwitchButtonPress(DisplayInfo *di, DlElement *el,
                                double x, double y)
{
    DlWheelSwitch *ws;
    MedmWheelSwitch *pw;
    MedmWheelLayout L;
    int digit;
    Boolean isUp = False, upVisible, downVisible;

    if(!di || !el || el->type != DL_WheelSwitch) return;
    if(di->traversalMode != DL_EXECUTE) return;
    ws = el->structure.wheelSwitch;
    pw = (MedmWheelSwitch *)el->data;
    if(!ws || !pw || !pw->record) return;
    if(!medmWheelSwitchCanInteract(el)) return;
    if(pw->inputActive) return;

    wheelSwitchBuildLayout(ws, &L);
    digit = wheelSwitchHitArrow(&L, x, y, &isUp);
    if(digit < 0) {
        wheelSwitchLayoutFree(&L);
        return;
    }
    pw->selectedDigit = digit;
    pw->hasFocus = True;
    wheelSwitchButtonVisible(&L, wheelSwitchCurrentValue(pw), digit,
                             &upVisible, &downVisible);
    if((isUp && !upVisible) || (!isUp && !downVisible)) {
        if(pw->displayInfo) medmRequestRedraw(pw->displayInfo);
        wheelSwitchLayoutFree(&L);
        return;
    }
    pw->arrowPressed = True;
    pw->pressedDigit = digit;
    pw->pressedDir = isUp ? 1 : -1;
    if(!wheelSwitchCanWrite(pw)) {
        if(pw->displayInfo) medmRequestRedraw(pw->displayInfo);
        wheelSwitchLayoutFree(&L);
        return;
    }
    wheelSwitchStopRepeat(pw);
    wheelSwitchIncrement(pw, &L, digit, isUp);
    pw->repeatDigit = digit;
    pw->repeatDir = isUp ? 1 : -1;
    if((pw->repeatDir > 0 && upVisible) ||
       (pw->repeatDir < 0 && downVisible)) {
        pw->repeatSource = medmAddTimeout(470, wheelSwitchRepeatCb, pw);
    }
    if(pw->displayInfo) medmRequestRedraw(pw->displayInfo);
    wheelSwitchLayoutFree(&L);
}

void medmWheelSwitchMotion(DisplayInfo *di, DlElement *el,
                           double x, double y)
{
    UNREFERENCED(di);
    UNREFERENCED(el);
    UNREFERENCED(x);
    UNREFERENCED(y);
}

void medmWheelSwitchButtonRelease(DisplayInfo *di, DlElement *el)
{
    MedmWheelSwitch *pw;

    if(!di || !el || el->type != DL_WheelSwitch) return;
    pw = (MedmWheelSwitch *)el->data;
    if(!pw) return;
    wheelSwitchStopRepeat(pw);
    if(pw->arrowPressed) {
        pw->arrowPressed = False;
        pw->pressedDigit = -1;
        pw->pressedDir = 0;
        if(pw->displayInfo) medmRequestRedraw(pw->displayInfo);
    }
}

void medmWheelSwitchSetFocus(DisplayInfo *di, DlElement *el, Boolean focused)
{
    MedmWheelSwitch *pw;

    if(!di || !el || el->type != DL_WheelSwitch) return;
    pw = (MedmWheelSwitch *)el->data;
    if(!pw) return;
    if(!focused) {
        wheelSwitchStopRepeat(pw);
        if(pw->arrowPressed) {
            pw->arrowPressed = False;
            pw->pressedDigit = -1;
            pw->pressedDir = 0;
        }
        if(pw->inputActive) wheelSwitchInputReset(pw);
    }
    if(pw->hasFocus != focused || !focused) {
        pw->hasFocus = focused ? True : False;
        if(pw->displayInfo) medmRequestRedraw(pw->displayInfo);
    }
}

static int wheelSwitchKeyDigit(guint keyval)
{
    if(keyval >= GDK_KEY_0 && keyval <= GDK_KEY_9) {
        return (int)(keyval - GDK_KEY_0);
    }
    if(keyval >= GDK_KEY_KP_0 && keyval <= GDK_KEY_KP_9) {
        return (int)(keyval - GDK_KEY_KP_0);
    }
    return -1;
}

static void wheelSwitchInputDigit(MedmWheelSwitch *pw,
                                  const MedmWheelLayout *L, int digitValue)
{
    char c = (char)('0' + digitValue);
    char *buf = pw->inputBuf;
    char *dot;
    int len;

    if(!pw->inputActive) {
        buf[0] = ' ';
        buf[1] = '\0';
        pw->inputActive = True;
    }
    len = (int)strlen(buf);
    dot = strchr(buf, '.');
    if(dot) {
        if((int)strlen(dot + 1) >= L->pointPosition) return;
    } else {
        if(len - 1 >= L->digitNumber - L->pointPosition) return;
    }
    if(buf[1] == '0' && buf[2] == '\0') {
        buf[1] = c;
    } else if(len < L->digitSize) {
        buf[len] = c;
        buf[len + 1] = '\0';
    }
}

static void wheelSwitchInputPeriod(MedmWheelSwitch *pw,
                                   const MedmWheelLayout *L)
{
    char *buf = pw->inputBuf;
    int len;

    if(L->pointPosition == 0) return;
    if(!pw->inputActive) {
        buf[0] = ' ';
        buf[1] = '\0';
        pw->inputActive = True;
    }
    len = (int)strlen(buf);
    if(strchr(buf, '.') || len >= L->digitSize) return;
    if(buf[1] == '\0') {
        if(len + 1 >= L->digitSize) return;
        buf[len++] = '0';
        buf[len] = '\0';
    }
    buf[len] = '.';
    buf[len + 1] = '\0';
}

static void wheelSwitchInputSign(MedmWheelSwitch *pw, Boolean negative)
{
    char *buf = pw->inputBuf;

    if(!pw->inputActive) {
        if(!negative) return;
        buf[0] = '-';
        buf[1] = '\0';
        pw->inputActive = True;
        return;
    }
    buf[0] = ((buf[0] == '-') || !negative) ? ' ' : '-';
    if(buf[0] == ' ' && buf[1] == '\0') pw->inputActive = False;
}

Boolean medmWheelSwitchKeyPress(DisplayInfo *di, DlElement *el, guint keyval)
{
    DlWheelSwitch *ws;
    MedmWheelSwitch *pw;
    MedmWheelLayout L;
    int digitKey;
    Boolean redraw = False;
    Boolean result = True;

    if(!di || !el || el->type != DL_WheelSwitch) return False;
    if(di->traversalMode != DL_EXECUTE) return False;
    ws = el->structure.wheelSwitch;
    pw = (MedmWheelSwitch *)el->data;
    if(!ws || !pw || !pw->record) return False;
    if(!medmWheelSwitchCanInteract(el)) return False;
    wheelSwitchBuildLayout(ws, &L);

    digitKey = wheelSwitchKeyDigit(keyval);
    if(digitKey >= 0) {
        wheelSwitchInputDigit(pw, &L, digitKey);
        redraw = True;
        goto done;
    }
    switch(keyval) {
    case GDK_KEY_Left:
        if(!pw->inputActive && pw->selectedDigit < L.digitNumber - 1) {
            pw->selectedDigit++;
            redraw = True;
        }
        break;
    case GDK_KEY_Right:
        if(!pw->inputActive && pw->selectedDigit > 0) {
            pw->selectedDigit--;
            redraw = True;
        }
        break;
    case GDK_KEY_Up:
    case GDK_KEY_KP_Up:
        if(!pw->inputActive) {
            wheelSwitchIncrement(pw, &L, pw->selectedDigit, True);
        }
        break;
    case GDK_KEY_Down:
    case GDK_KEY_KP_Down:
        if(!pw->inputActive) {
            wheelSwitchIncrement(pw, &L, pw->selectedDigit, False);
        }
        break;
    case GDK_KEY_period:
    case GDK_KEY_KP_Decimal:
    case GDK_KEY_KP_Separator:
        wheelSwitchInputPeriod(pw, &L);
        redraw = True;
        break;
    case GDK_KEY_minus:
    case GDK_KEY_KP_Subtract:
        wheelSwitchInputSign(pw, True);
        redraw = True;
        break;
    case GDK_KEY_plus:
    case GDK_KEY_KP_Add:
        wheelSwitchInputSign(pw, False);
        redraw = True;
        break;
    case GDK_KEY_BackSpace:
    case GDK_KEY_Delete:
        if(pw->inputActive) {
            int len = (int)strlen(pw->inputBuf);
            if(len <= 1) {
                wheelSwitchInputReset(pw);
            } else {
                pw->inputBuf[len - 1] = '\0';
                if(pw->inputBuf[1] == '\0') wheelSwitchInputReset(pw);
            }
            redraw = True;
        }
        break;
    case GDK_KEY_Escape:
        if(pw->inputActive) {
            wheelSwitchInputReset(pw);
            redraw = True;
        }
        break;
    case GDK_KEY_Return:
    case GDK_KEY_KP_Enter:
        if(pw->inputActive) {
            if(pw->inputBuf[1] != '\0') {
                double value = g_ascii_strtod(pw->inputBuf, NULL);
                wheelSwitchInputReset(pw);
                if(wheelSwitchCanWrite(pw)) {
                    /* Original keyboard Return sends raw atof() without
                       clamping to limits/format bounds. */
                    wheelSwitchSetValue(pw, value);
                } else {
                    redraw = True;
                }
            } else {
                wheelSwitchInputReset(pw);
                redraw = True;
            }
        }
        break;
    default:
        result = False;
        break;
    }
done:
    if(redraw && pw->displayInfo) medmRequestRedraw(pw->displayInfo);
    wheelSwitchLayoutFree(&L);
    return result;
}

void executeDlWheelSwitch(DisplayInfo *displayInfo, DlElement *dlElement)
{
    DlWheelSwitch *ws;
    MedmWheelSwitch *pw;

    if(!displayInfo || !dlElement) return;
    ws = dlElement->structure.wheelSwitch;
    if(dlElement->hidden) return;
    updatePvLimits(&ws->limits);
    if(displayInfo->traversalMode == DL_EXECUTE) {
        if(dlElement->data) {
            pw = (MedmWheelSwitch *)dlElement->data;
            pw->displayInfo = displayInfo;
        } else {
            pw = (MedmWheelSwitch *)calloc(1, sizeof(MedmWheelSwitch));
            if(!pw) return;
            dlElement->data = (void *)pw;
            pw->dlElement = dlElement;
            pw->displayInfo = displayInfo;
            pw->pressedDigit = -1;
            pw->pressedDir = 0;
            pw->inputBuf[0] = ' ';
            pw->inputBuf[1] = '\0';
            pw->record = medmAllocateRecord(ws->control.ctrl,
                wheelSwitchUpdateValueCb,
                wheelSwitchUpdateGraphicalInfoCb,
                (XtPointer)pw);
        }
        dlElement->updateType = DYNAMIC_GRAPHIC;
    } else {
        dlElement->updateType = STATIC_GRAPHIC;
    }
    medmRequestRedraw(displayInfo);
}

void hideDlWheelSwitch(DisplayInfo *displayInfo, DlElement *dlElement)
{
    hideWidgetElement(displayInfo, dlElement);
}

DlElement *createDlWheelSwitch(DlElement *p)
{
    DlWheelSwitch *ws;
    DlElement *dlElement;

    ws = (DlWheelSwitch *)malloc(sizeof(DlWheelSwitch));
    if(!ws) return 0;
    if(p) {
	*ws = *p->structure.wheelSwitch;
    } else {
	objectAttributeInit(&(ws->object));
	controlAttributeInit(&(ws->control));
	limitsAttributeInit(&(ws->limits));
	ws->clrmod = STATIC;
	*ws->format = '\0';
    }
    if(!(dlElement = createDlElement(DL_WheelSwitch, (XtPointer)ws,
      &wheelSwitchDlDispatchTableGtk))) {
	free(ws);
    }
    return(dlElement);
}

DlElement *parseWheelSwitch(DisplayInfo *displayInfo)
{
    char token[MAX_TOKEN_LENGTH];
    TOKEN tokenType;
    int nestingLevel = 0;
    DlWheelSwitch *ws;
    DlElement *dlElement = createDlWheelSwitch(NULL);
    int i = 0;

    if(!dlElement) return 0;
    ws = dlElement->structure.wheelSwitch;
    do {
	switch( (tokenType=getToken(displayInfo,token)) ) {
	case T_WORD:
	    if(!strcmp(token,"object")) {
	      parseObject(displayInfo,&(ws->object));
	    } else if(!strcmp(token,"control")) {
	      parseControl(displayInfo,&(ws->control));
	    } else if(!strcmp(token,"clrmod")) {
		getToken(displayInfo,token); getToken(displayInfo,token);
		for(i=FIRST_COLOR_MODE;i<FIRST_COLOR_MODE+NUM_COLOR_MODES;i++) {
		    if(!strcmp(token,stringValueTable[i])) {
			ws->clrmod = i;
			break;
		    }
		}
	    } else if(!strcmp(token,"limits")) {
		parseLimits(displayInfo,&(ws->limits));
	    } else if(!strcmp(token,"format")) {
		getToken(displayInfo,token); getToken(displayInfo,token);
		strcpy(ws->format,token);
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
    } while( (tokenType != T_RIGHT_BRACE) && (nestingLevel > 0)
      && (tokenType != T_EOF) );
    return dlElement;
}

void writeDlWheelSwitch(FILE *stream, DlElement *dlElement, int level)
{
    int i;
    char indent[16];
    DlWheelSwitch *ws = dlElement->structure.wheelSwitch;

    for(i = 0;  i < level; i++) indent[i] = '\t';
    indent[i] = '\0';
    fprintf(stream,"\n%s\"wheel switch\" {",indent);
    writeDlObject(stream,&(ws->object),level+1);
    writeDlControl(stream,&(ws->control),level+1);
#ifdef SUPPORT_0201XX_FILE_FORMAT
    if(MedmUseNewFileFormat) {
#endif
	if(ws->clrmod != STATIC)
	  fprintf(stream,"\n%s\tclrmod=\"%s\"",indent,stringValueTable[ws->clrmod]);
	if(ws->format[0] != '\0')
	  fprintf(stream,"\n%s\tformat=\"%s\"",indent,ws->format);
#ifdef SUPPORT_0201XX_FILE_FORMAT
    } else {
	fprintf(stream,"\n%s\tclrmod=\"%s\"",indent,stringValueTable[ws->clrmod]);
	fprintf(stream,"\n%s\tformat=\"%s\"",indent,ws->format);
    }
#endif
    writeDlLimits(stream,&(ws->limits),level+1);
    fprintf(stream,"\n%s}",indent);
}

static void wheelSwitchInheritValues(ResourceBundle *pRCB, DlElement *p)
{
    DlWheelSwitch *ws = p->structure.wheelSwitch;
    medmGetValues(pRCB,
      CTRL_RC,       &(ws->control.ctrl),
      CLR_RC,        &(ws->control.clr),
      BCLR_RC,       &(ws->control.bclr),
      CLRMOD_RC,     &(ws->clrmod),
      LIMITS_RC,     &(ws->limits),
      WS_FORMAT_RC,  &(ws->format),
      -1);
}

static void wheelSwitchGetLimits(DlElement *pE, DlLimits **ppL, char **pN)
{
    DlWheelSwitch *ws = pE->structure.wheelSwitch;
    *(ppL) = &(ws->limits);
    *(pN) = ws->control.ctrl;
}

static void wheelSwitchGetValues(ResourceBundle *pRCB, DlElement *p)
{
    DlWheelSwitch *ws = p->structure.wheelSwitch;
    medmGetValues(pRCB,
      X_RC,          &(ws->object.x),
      Y_RC,          &(ws->object.y),
      WIDTH_RC,      &(ws->object.width),
      HEIGHT_RC,     &(ws->object.height),
      CTRL_RC,       &(ws->control.ctrl),
      CLR_RC,        &(ws->control.clr),
      BCLR_RC,       &(ws->control.bclr),
      CLRMOD_RC,     &(ws->clrmod),
      LIMITS_RC,     &(ws->limits),
      WS_FORMAT_RC,  &(ws->format),
      -1);
}

static void wheelSwitchSetBackgroundColor(ResourceBundle *pRCB, DlElement *p)
{
    DlWheelSwitch *ws = p->structure.wheelSwitch;
    medmGetValues(pRCB, BCLR_RC, &(ws->control.bclr), -1);
}

static void wheelSwitchSetForegroundColor(ResourceBundle *pRCB, DlElement *p)
{
    DlWheelSwitch *ws = p->structure.wheelSwitch;
    medmGetValues(pRCB, CLR_RC, &(ws->control.clr), -1);
}

static DlDispatchTable wheelSwitchDlDispatchTableGtk = {
    createDlWheelSwitch,
    wheelSwitchDestroy,
    executeDlWheelSwitch,
    hideDlWheelSwitch,
    writeDlWheelSwitch,
    wheelSwitchGetLimits,
    wheelSwitchGetValues,
    wheelSwitchInheritValues,
    wheelSwitchSetBackgroundColor,
    wheelSwitchSetForegroundColor,
    genericMove,
    genericScale,
    genericOrient,
    NULL,
    wheelSwitchCleanup,
    wheelSwitchDrawElement
};

