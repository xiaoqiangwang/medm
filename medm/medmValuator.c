/*************************************************************************\
* Copyright (c) 2002 The University of Chicago, as Operator of Argonne
* National Laboratory.
* Copyright (c) 2002 The Regents of the University of California, as
* Operator of Los Alamos National Laboratory.
* This file is distributed subject to a Software License Agreement found
* in the file LICENSE that is included with this distribution.
\*************************************************************************/
/*
 * GTK4/Cairo Valuator controller (original medmValuator.c filename).
 */

#include "medm.h"
#include "cvtFast.h"
#include <gio/gio.h>
#include <ctype.h>

/* ================================================================== */
/* Valuator                                                           */
/* ================================================================== */
static void valuatorGetLimits(DlElement *pE, DlLimits **ppL, char **pN);
static void valuatorInheritValues(ResourceBundle *pRCB, DlElement *p);
static void valuatorSetBackgroundColor(ResourceBundle *pRCB, DlElement *p);
static void valuatorSetForegroundColor(ResourceBundle *pRCB, DlElement *p);
static void valuatorGetValues(ResourceBundle *pRCB, DlElement *p);
static void valuatorDrawElement(DisplayInfo *displayInfo, DlElement *dlElement,
                                cairo_t *cr);

static DlDispatchTable valuatorDlDispatchTable = {
    createDlValuator,
    controllerDestroy,
    executeDlValuator,
    hideDlValuator,
    writeDlValuator,
    valuatorGetLimits,
    valuatorGetValues,
    valuatorInheritValues,
    valuatorSetBackgroundColor,
    valuatorSetForegroundColor,
    genericMove,
    genericScale,
    genericOrient,
    NULL,
    controllerCleanup,
    valuatorDrawElement
};

static int valuatorFontIndex(DlValuator *v)
{
    int i;
    for(i = MAX_FONTS - 1; i >= 0; i--) {
        switch(v->direction) {
        case UP:
        case DOWN:
            switch(v->label) {
            case LABEL_NONE:
            case NO_DECORATIONS:
                if((int)(0.30 * v->object.width) >=
                   fontTable[i]->max_bounds.width)
                    return i;
                break;
            case OUTLINE:
            case LIMITS:
                if((int)(0.20 * v->object.width) >=
                   fontTable[i]->max_bounds.width)
                    return i;
                break;
            case CHANNEL:
                if((int)(0.10 * v->object.width) >=
                   fontTable[i]->max_bounds.width)
                    return i;
                break;
            }
            break;
        case RIGHT:
        case LEFT:
            switch(v->label) {
            case LABEL_NONE:
            case NO_DECORATIONS:
            case OUTLINE:
            case LIMITS:
                if((int)(0.45 * v->object.height) >=
                   fontTable[i]->ascent + fontTable[i]->descent)
                    return i;
                break;
            case CHANNEL:
                if((int)(0.32 * v->object.height) >=
                   fontTable[i]->ascent + fontTable[i]->descent)
                    return i;
                break;
            }
            break;
        }
    }
    return 0;
}

typedef struct {
    Boolean horizontal;
    int childX, childY, childW, childH;
    int shadowX, shadowY, shadowW, shadowH;
    double tx, ty, tw, th;
} ValuatorGeom;

static void valuatorGeometry(DlValuator *v, ValuatorGeom *g)
{
    int heightDivisor = 1, scalePopupBorder = 0;
    int scale, ox, oy, ow, oh;

    ox = (int)v->object.x;
    oy = (int)v->object.y;
    ow = (int)v->object.width;
    oh = (int)v->object.height;
    g->horizontal = (v->direction == LEFT || v->direction == RIGHT);

    switch(v->label) {
    case LABEL_NONE:
    case NO_DECORATIONS:
        scalePopupBorder = BORDER_WIDTH;
        heightDivisor = 1;
        break;
    case OUTLINE:
    case LIMITS:
        scalePopupBorder = 0;
        heightDivisor = 2;
        break;
    case CHANNEL:
        scalePopupBorder = 0;
        heightDivisor = 3;
        break;
    }

    if(g->horizontal)
        scale = oh / heightDivisor - scalePopupBorder;
    else
        scale = ow / heightDivisor - scalePopupBorder;
    if(scale < 0) scale = 0;

    if(g->horizontal) {
        g->childX = ox;
        g->childY = oy + oh - scale;
        g->childW = ow;
        g->childH = scale;
    } else {
        g->childX = ox + ow - scale;
        g->childY = oy;
        g->childW = scale;
        g->childH = oh;
    }
    /* XmScrollBar has highlightThickness 1; its 3D trough is drawn in the
       remaining rectangle, with 2-pixel raised/depressed border. */
    g->shadowX = g->childX + 1;
    g->shadowY = g->childY + 1;
    g->shadowW = g->childW - 2;
    g->shadowH = g->childH - 2;
    g->tx = g->shadowX + 2;
    g->ty = g->shadowY + 2;
    g->tw = g->shadowW - 4;
    g->th = g->shadowH - 4;
    if(g->tw < 0) g->tw = 0;
    if(g->th < 0) g->th = 0;
}

static void valuatorTrackRect(DlValuator *v, double *tx, double *ty,
                              double *tw, double *th, Boolean *horizontal)
{
    ValuatorGeom g;
    valuatorGeometry(v, &g);
    *horizontal = g.horizontal;
    *tx = g.tx;
    *ty = g.ty;
    *tw = g.tw;
    *th = g.th;
}

static void valuatorFormatValue(double val, short prec, char *buf, size_t n)
{
    if(prec < 0) prec = 0;
    if(prec > 17) prec = 17;
    cvtDoubleToString(val, buf, (unsigned short)prec);
    buf[n - 1] = '\0';
}

static double valuatorCurrentValue(DlElement *el, MedmController *pc)
{
    DlValuator *v = el ? el->structure.valuator : NULL;
    if(pc && pc->localValueValid) return pc->localValue;
    if(pc && pc->record && pc->record->connected) return pc->record->value;
    return v ? v->limits.lopr : 0.0;
}

/* Return pointer position as a value fraction 0..1 in increasing-value
   order (already accounting for LEFT/DOWN reversing the physical axis). */
static double valuatorPointerFrac(DlValuator *v, double x, double y,
                                  double tx, double ty, double tw, double th,
                                  Boolean horizontal, double thumbLen)
{
    double frac;
    if(horizontal) {
        frac = (x - tx - thumbLen / 2.0) / MAX(1.0, tw - thumbLen);
        if(v->direction == LEFT) frac = 1.0 - frac;
    } else {
        frac = 1.0 - (y - ty - thumbLen / 2.0) / MAX(1.0, th - thumbLen);
        if(v->direction == DOWN) frac = 1.0 - frac;
    }
    if(frac < 0.0) frac = 0.0;
    if(frac > 1.0) frac = 1.0;
    return frac;
}

static void valuatorThumbGeometry(DlValuator *v, double value,
                                  double tx, double ty, double tw, double th,
                                  Boolean horizontal, double lo, double hi,
                                  double *thumbLen, double *thumbPos)
{
    double trackLen = horizontal ? tw : th;
    double len, frac = 0.0;
    UNREFERENCED(tx);
    UNREFERENCED(ty);

    /* Motif XmScale default sliderSize is 30 pixels along the scale. */
    len = MIN(30.0, trackLen);
    if(len < 1.0) len = 1.0;
    if(hi != lo) {
        double raw = (value - lo) / (hi - lo);
        /* MEDM maps the real value to an integer 0..1000000 XmScale value. */
        int iValue = (int)(raw * (double)(VALUATOR_MAX - VALUATOR_MIN));
        if(iValue < VALUATOR_MIN) iValue = VALUATOR_MIN;
        if(iValue > VALUATOR_MAX) iValue = VALUATOR_MAX;
        frac = (double)iValue /
            (double)(VALUATOR_MAX - VALUATOR_MIN);
    }
    *thumbLen = len;
    if(horizontal) {
        if(v->direction == LEFT) frac = 1.0 - frac;
    } else {
        if(v->direction == UP) frac = 1.0 - frac;
    }
    /* Motif XmScrollBar rounds the slider offset to nearest pixel. */
    *thumbPos = (double)(int)(frac * MAX(0.0, trackLen - len) + 0.5);
}

static void valuatorFillRect(cairo_t *cr, int x, int y, int w, int h,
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

/* Motif XmScale trough: depressed 2-pixel shadow with mitered corners. */
static void valuatorDrawTrough(cairo_t *cr, int x, int y, int w, int h,
                               Pixel trough, Pixel shade1, Pixel shade2)
{
    if(w < 4 || h < 4) {
        valuatorFillRect(cr, x, y, MAX(0, w), MAX(0, h), trough);
        return;
    }
    valuatorFillRect(cr, x + 2, y + 2, w - 4, h - 4, trough);
    valuatorFillRect(cr, x, y, w, 1, shade2);
    valuatorFillRect(cr, x, y + 1, w - 1, 1, shade2);
    valuatorFillRect(cr, x, y + 2, 2, h - 3, shade2);
    valuatorFillRect(cr, x, y + h - 1, 1, 1, shade2);
    valuatorFillRect(cr, x + w - 1, y + 1, 1, 1, shade1);
    valuatorFillRect(cr, x + w - 2, y + 2, 2, h - 4, shade1);
    valuatorFillRect(cr, x + 2, y + h - 2, w - 2, 1, shade1);
    valuatorFillRect(cr, x + 1, y + h - 1, w - 1, 1, shade1);
}

/* Motif XmScale slider (XmSHADOWED_BACKGROUND + XmETCHED_LINE). */
static void valuatorDrawThumb(cairo_t *cr, int x, int y, int w, int h,
                              Boolean horizontal, Pixel bg,
                              Pixel shade1, Pixel shade2)
{
    int cx, cy;

    if(w < 4 || h < 4) {
        valuatorFillRect(cr, x, y, MAX(0, w), MAX(0, h), bg);
        return;
    }
    valuatorFillRect(cr, x, y, w, h, bg);
    valuatorFillRect(cr, x, y, w, 1, shade1);
    valuatorFillRect(cr, x, y + 1, w - 1, 1, shade1);
    valuatorFillRect(cr, x, y + 2, 2, h - 3, shade1);
    valuatorFillRect(cr, x, y + h - 1, 1, 1, shade1);
    valuatorFillRect(cr, x + w - 1, y + 1, 1, 1, shade2);
    valuatorFillRect(cr, x + w - 2, y + 2, 2, h - 4, shade2);
    valuatorFillRect(cr, x + 2, y + h - 2, w - 2, 1, shade2);
    valuatorFillRect(cr, x + 1, y + h - 1, w - 1, 1, shade2);

    if(horizontal) {
        cx = x + w / 2;
        valuatorFillRect(cr, cx - 1, y + 1, 1, h - 2, shade2);
        valuatorFillRect(cr, cx, y + 1, 1, h - 2, shade1);
    } else {
        cy = y + h / 2;
        valuatorFillRect(cr, x + 1, cy - 1, w - 1, 1, shade2);
        valuatorFillRect(cr, x, cy, w - 1, 1, shade1);
    }
}

static void valuatorDrawTextAt(cairo_t *cr, int fontIdx, int x, int y,
                               const char *text, Pixel color)
{
    medmDrawText(cr, fontIdx, x, y, text, color);
}

static void valuatorDrawElement(DisplayInfo *displayInfo, DlElement *dlElement,
                                cairo_t *cr)
{
    DlValuator *v = dlElement->structure.valuator;
    MedmController *pc = controllerGet(dlElement);
    DlObject *obj = &v->object;
    ValuatorGeom g;
    Pixel fg, bg, baseFg, shade1, shade2, trough;
    Boolean real;
    int fontIdx, ox, oy, ow, oh, ascent, descent, fontH;
    double lo, hi, val, thumbLen, thumbPos;
    char lobuf[64], hibuf[64], valbuf[64];

    if(!displayInfo || !dlElement || !cr || dlElement->hidden) return;
    if(!controllerStateCheck(displayInfo, dlElement, pc, cr, &fg, &bg,
                             alarmColor(0), NULL))
        return;
    baseFg = displayInfo->colormap ?
        displayInfo->colormap[v->control.clr] : MEDM_RGB(0,0,0);
    ox = (int)obj->x;
    oy = (int)obj->y;
    ow = (int)obj->width;
    oh = (int)obj->height;

    /* XmScale background (no outer bevel). */
    valuatorFillRect(cr, ox, oy, ow, oh, bg);

    valuatorGeometry(v, &g);
    medmMotifShades(bg, &shade1, &shade2);
    trough = medmMotifSelect(bg);

    if(g.shadowW >= 4 && g.shadowH >= 4) {
        valuatorDrawTrough(cr, g.shadowX, g.shadowY, g.shadowW, g.shadowH,
                           trough, shade1, shade2);
    }
    if(g.tw >= 1.0 && g.th >= 1.0 &&
       g.childW >= 1 && g.childH >= 1) {
        real = (displayInfo->traversalMode == DL_EXECUTE) &&
               pc != NULL && pc->record != NULL;
        if(real) {
            lo = v->limits.lopr;
            hi = v->limits.hopr;
            val = valuatorCurrentValue(dlElement, pc);
        } else {
            /* Edit-mode scale has default XmScale value 0, min 0. */
            lo = 0.0;
            hi = 1.0;
            val = 0.0;
        }
        valuatorThumbGeometry(v, val, g.tx, g.ty, g.tw, g.th, g.horizontal,
                              lo, hi, &thumbLen, &thumbPos);
        {
            int tsx, tsy, tsw, tsh;
            if(g.horizontal) {
                tsx = (int)g.tx + (int)thumbPos;
                tsy = (int)g.ty;
                tsw = (int)thumbLen;
                tsh = (int)g.th;
            } else {
                tsx = (int)g.tx;
                tsy = (int)g.ty + (int)thumbPos;
                tsw = (int)g.tw;
                tsh = (int)thumbLen;
            }
            valuatorDrawThumb(cr, tsx, tsy, tsw, tsh, g.horizontal, bg,
                              shade1, shade2);
        }
    }

    if(v->label == LABEL_NONE || v->label == NO_DECORATIONS) return;

    real = (displayInfo->traversalMode == DL_EXECUTE) &&
           pc != NULL && pc->record != NULL;
    fontIdx = valuatorFontIndex(v);
    ascent = medmFontAscent(fontIdx);
    descent = medmFontDescent(fontIdx);
    fontH = ascent + descent;

    if(real) {
        double lower, upper;
        short precision;
        if(v->direction == LEFT || v->direction == DOWN) {
            lower = v->limits.hopr;
            upper = v->limits.lopr;
        } else {
            lower = v->limits.lopr;
            upper = v->limits.hopr;
        }
        precision = MAX(0, v->limits.prec);
        if(precision > 17) precision = 17;
        valuatorFormatValue(lower, precision, lobuf, sizeof(lobuf));
        valuatorFormatValue(upper, precision, hibuf, sizeof(hibuf));
    } else {
        valuatorFormatValue(0.0, 0, lobuf, sizeof(lobuf));
        valuatorFormatValue(0.0, 0, hibuf, sizeof(hibuf));
    }

    if(g.horizontal) {
        int useableHeight = oh - g.childH;
        int startY = useableHeight - descent;
        int tw;

        valuatorFillRect(cr, ox, oy, ow, useableHeight, bg);
        tw = medmTextWidth(fontIdx, lobuf);
        valuatorFillRect(cr, ox + 2, oy + MAX(1, startY - ascent),
                         tw, fontH, bg);
        valuatorDrawTextAt(cr, fontIdx, ox + 2, oy + startY, lobuf, baseFg);
        tw = medmTextWidth(fontIdx, hibuf);
        {
            int startX = ow - tw - 2;
            valuatorFillRect(cr, ox + startX, oy + MAX(1, startY - ascent),
                             tw, fontH, bg);
            valuatorDrawTextAt(cr, fontIdx, ox + startX, oy + startY,
                               hibuf, baseFg);
        }
        if(v->label == CHANNEL && v->control.ctrl[0]) {
            valuatorDrawTextAt(cr, fontIdx, ox + 2, oy + ascent + 2,
                               v->control.ctrl, baseFg);
        }
        if(real && (v->label == LIMITS || v->label == CHANNEL)) {
            short precision;
            int tw, startX, startYv;
            if(v->limits.prec >= 0) {
                precision = v->limits.prec;
                if(precision > 17) precision = 17;
            } else {
                precision = 0;
            }
            val = valuatorCurrentValue(dlElement, pc);
            valuatorFormatValue(val, precision, valbuf, sizeof(valbuf));
            tw = medmTextWidth(fontIdx, valbuf);
            startX = ow / 2 - tw / 2;
            startYv = useableHeight - descent;
            valuatorFillRect(cr, ox + ow / 3, oy + startYv - ascent,
                             ow / 3, fontH, bg);
            valuatorDrawTextAt(cr, fontIdx, ox + startX, oy + startYv,
                               valbuf, fg);
        }
    } else {
        int useableWidth = ow - g.childW;
        int upperY;
        int tw, startX, startY;

        valuatorFillRect(cr, ox, oy, useableWidth, oh, bg);
        tw = medmTextWidth(fontIdx, lobuf);
        startX = MAX(1, useableWidth - tw);
        startY = oh - descent - 3;
        valuatorFillRect(cr, ox + startX, oy + MAX(1, startY - ascent),
                         tw, fontH, bg);
        valuatorDrawTextAt(cr, fontIdx, ox + startX, oy + startY,
                           lobuf, baseFg);
        tw = medmTextWidth(fontIdx, hibuf);
        startX = MAX(1, useableWidth - tw);
        if(v->label == CHANNEL)
            upperY = (int)(1.3 * fontH + ascent);
        else
            upperY = ascent + 3;
        valuatorFillRect(cr, ox + startX, oy + MAX(1, upperY - ascent),
                         tw, fontH, bg);
        valuatorDrawTextAt(cr, fontIdx, ox + startX, oy + upperY,
                           hibuf, baseFg);
        if(v->label == CHANNEL && v->control.ctrl[0]) {
            tw = medmTextWidth(fontIdx, v->control.ctrl);
            startX = MAX(1, useableWidth - tw);
            valuatorDrawTextAt(cr, fontIdx, ox + startX, oy + ascent + 2,
                               v->control.ctrl, baseFg);
        }
        if(real && (v->label == LIMITS || v->label == CHANNEL)) {
            short precision;
            int tw, startXv, startYv;
            if(v->limits.prec >= 0) {
                precision = v->limits.prec;
                if(precision > 17) precision = 17;
            } else {
                precision = 0;
            }
            val = valuatorCurrentValue(dlElement, pc);
            valuatorFormatValue(val, precision, valbuf, sizeof(valbuf));
            tw = medmTextWidth(fontIdx, valbuf);
            startXv = MAX(1, useableWidth - tw);
            startYv = (oh + ascent) / 2;
            valuatorFillRect(cr, ox, oy + MAX(1, startYv - ascent),
                             useableWidth, fontH, bg);
            valuatorDrawTextAt(cr, fontIdx, ox + startXv, oy + startYv,
                               valbuf, fg);
        }
    }
}

void executeDlValuator(DisplayInfo *displayInfo, DlElement *dlElement)
{
    DlValuator *v;

    if(!displayInfo || !dlElement) return;
    v = dlElement->structure.valuator;
    if(dlElement->hidden) return;
    updatePvLimits(&v->limits);
    if(displayInfo->traversalMode == DL_EXECUTE) {
        controllerCreate(displayInfo, dlElement, v->control.ctrl, True);
        dlElement->updateType = DYNAMIC_GRAPHIC;
    } else {
        dlElement->updateType = STATIC_GRAPHIC;
    }
    medmRequestRedraw(displayInfo);
}

void hideDlValuator(DisplayInfo *displayInfo, DlElement *dlElement)
{
    hideWidgetElement(displayInfo, dlElement);
}

static void valuatorApplyValue(DisplayInfo *di, MedmController *pc,
                               double value, double lo, double hi)
{
    if(!pc || !pc->record) return;
    if(value < lo) value = lo;
    if(value > hi) value = hi;
    pc->localValueValid = True;
    pc->localValue = value;
    medmSendDouble(pc->record, value);
    if(di) medmRequestRedraw(di);
}

void valuatorPress(DisplayInfo *di, DlElement *el, double x, double y,
                          GdkModifierType state)
{
    DlValuator *v = el->structure.valuator;
    MedmController *pc = controllerGet(el);
    Boolean horizontal;
    double tx, ty, tw, th, lo, hi, range, current, thumbLen, thumbPos;
    double tx0, ty0, tw0, th0, center;

    if(!pc || !pc->record || !pc->record->connected ||
       !pc->record->writeAccess) return;
    valuatorTrackRect(v, &tx, &ty, &tw, &th, &horizontal);
    lo = v->limits.lopr;
    hi = v->limits.hopr;
    range = hi - lo;
    if(range == 0.0) return;
    current = valuatorCurrentValue(el, pc);
    valuatorThumbGeometry(v, current, tx, ty, tw, th, horizontal,
                          lo, hi, &thumbLen, &thumbPos);
    if(horizontal) {
        tx0 = tx + thumbPos;
        ty0 = ty;
        tw0 = thumbLen;
        th0 = th;
        center = tx0 + thumbLen / 2.0;
    } else {
        tx0 = tx;
        ty0 = ty + thumbPos;
        tw0 = tw;
        th0 = thumbLen;
        center = ty0 + thumbLen / 2.0;
    }
    pc->updatesDisabled = True;
    if(x >= tx0 && x < tx0 + tw0 && y >= ty0 && y < ty0 + th0) {
        /* Inside thumb: begin drag preserving grab offset like XmScale. */
        double pointerFrac = valuatorPointerFrac(v, x, y, tx, ty, tw, th,
                                                 horizontal, thumbLen);
        double currentFrac = (current - lo) / range;
        pc->dragging = True;
        pc->dragOffsetFrac = pointerFrac - currentFrac;
        pc->pressValue = current;
        return;
    }
    /* Trough click: one precision step (Ctrl = 10x) toward click side. */
    {
        Boolean increase;
        double step = v->dPrecision;
        double newValue;
        if(horizontal) {
            increase = (v->direction == LEFT) ? (x < center) : (x > center);
        } else {
            increase = (v->direction == DOWN) ? (y > center) : (y < center);
        }
        if(step <= 0.0) step = 1.0;
        if(state & GDK_CONTROL_MASK) step *= 10.0;
        newValue = current + (increase ? step : -step);
        if(newValue != current) {
            valuatorApplyValue(di, pc, newValue, lo, hi);
        } else if(di) {
            medmRequestRedraw(di);
        }
    }
}

void valuatorMotion(DisplayInfo *di, DlElement *el, double x, double y)
{
    DlValuator *v = el->structure.valuator;
    MedmController *pc = controllerGet(el);
    Boolean horizontal;
    double tx, ty, tw, th, lo, hi, range, thumbLen, thumbPos;
    double pointerFrac, targetFrac, val;

    if(!pc || !pc->dragging || !pc->record || !pc->record->connected ||
       !pc->record->writeAccess) return;
    valuatorTrackRect(v, &tx, &ty, &tw, &th, &horizontal);
    lo = v->limits.lopr;
    hi = v->limits.hopr;
    range = hi - lo;
    if(range == 0.0) return;
    valuatorThumbGeometry(v, valuatorCurrentValue(el, pc),
                          tx, ty, tw, th, horizontal, lo, hi,
                          &thumbLen, &thumbPos);
    pointerFrac = valuatorPointerFrac(v, x, y, tx, ty, tw, th,
                                      horizontal, thumbLen);
    targetFrac = pointerFrac - pc->dragOffsetFrac;
    if(targetFrac < 0.0) targetFrac = 0.0;
    if(targetFrac > 1.0) targetFrac = 1.0;
    val = lo + targetFrac * range;
    if(pc->localValueValid && val == pc->localValue) return;
    valuatorApplyValue(di, pc, val, lo, hi);
}

void valuatorRelease(DisplayInfo *di, DlElement *el)
{
    MedmController *pc = controllerGet(el);
    UNREFERENCED(di);
    if(pc) {
        pc->dragging = False;
        pc->updatesDisabled = False;
        if(pc->displayInfo) medmRequestRedraw(pc->displayInfo);
    }
}

typedef struct {
    DisplayInfo *di;
    MedmController *pc;
    DlValuator *v;
    GtkWidget *win;
    GtkWidget *valueEntry;
    GtkWidget *precisionEntry;
} ValuatorDialogCtx;

static void valuatorDialogDestroy(GtkWidget *win, gpointer user_data)
{
    UNREFERENCED(user_data);
    gtk_window_destroy(GTK_WINDOW(win));
}

static void valuatorDialogValueOk(GtkWidget *widget, gpointer user_data)
{
    ValuatorDialogCtx *ctx = (ValuatorDialogCtx *)user_data;
    double value;

    UNREFERENCED(widget);
    if(!ctx) return;
    if(ctx->pc && ctx->pc->record && ctx->pc->record->connected &&
       ctx->pc->record->writeAccess) {
        value = g_ascii_strtod(
            gtk_editable_get_text(GTK_EDITABLE(ctx->valueEntry)), NULL);
        ctx->pc->localValueValid = True;
        ctx->pc->localValue = value;
        medmSendDouble(ctx->pc->record, value);
        if(ctx->di) medmRequestRedraw(ctx->di);
    }
    gtk_window_destroy(GTK_WINDOW(ctx->win));
}

static void valuatorDialogPrecisionOk(GtkWidget *widget, gpointer user_data)
{
    ValuatorDialogCtx *ctx = (ValuatorDialogCtx *)user_data;
    UNREFERENCED(widget);
    if(!ctx) return;
    if(ctx->v && ctx->precisionEntry) {
        ctx->v->dPrecision = g_ascii_strtod(
            gtk_editable_get_text(GTK_EDITABLE(ctx->precisionEntry)), NULL);
    }
    gtk_window_destroy(GTK_WINDOW(ctx->win));
}

static void valuatorDialogPrecisionFocusLeave(GtkEventControllerFocus *ctl,
                                              gpointer user_data)
{
    ValuatorDialogCtx *ctx = (ValuatorDialogCtx *)user_data;
    char buf[64];
    UNREFERENCED(ctl);
    if(!ctx || !ctx->v || !ctx->precisionEntry) return;
    snprintf(buf, sizeof(buf), "%f", ctx->v->dPrecision);
    {
        int tail = (int)strlen(buf);
        while(tail > 1 && buf[tail - 1] == '0') buf[--tail] = '\0';
        if(buf[tail - 1] == '.') buf[tail - 1] = '\0';
    }
    gtk_editable_set_text(GTK_EDITABLE(ctx->precisionEntry), buf);
}

static void valuatorDialogPrecisionToggled(GtkCheckButton *button,
                                           gpointer user_data)
{
    ValuatorDialogCtx *ctx = (ValuatorDialogCtx *)user_data;
    int n;
    if(!ctx || !gtk_check_button_get_active(button)) return;
    n = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "medm-vn"));
    if(ctx->v) ctx->v->dPrecision = pow(10.0, (double)n);
    gtk_window_destroy(GTK_WINDOW(ctx->win));
}

void medmShowValuatorKeyboardDialog(DisplayInfo *di, DlElement *el)
{
    DlValuator *v;
    MedmController *pc;
    Record *pr;
    ValuatorDialogCtx *ctx;
    GtkWidget *win, *box, *label, *entry, *grid, *frameLabel;
    GtkWidget *btnBox, *cancel, *ok;
    char valueString[64], valueLabel[MAX_TOKEN_LENGTH + 16];
    char precString[64];
    int i, n = 0, numPlus, numMinus, numColumns;
    double hoprLoprAbs;
    GtkCheckButton *firstToggle = NULL;

    if(!di || !el || el->type != DL_Valuator) return;
    if(globalDisplayListTraversalMode == DL_EDIT) return;
    v = el->structure.valuator;
    pc = controllerGet(el);
    if(!pc || !pc->record || !pc->record->connected ||
       !pc->record->writeAccess || !v->control.ctrl[0]) return;
    pr = pc->record;

    ctx = (ValuatorDialogCtx *)calloc(1, sizeof(*ctx));
    if(!ctx) return;
    ctx->di = di;
    ctx->pc = pc;
    ctx->v = v;
    win = medmGtkCreateUtilityWindow(v->control.ctrl);
    ctx->win = win;
    g_object_set_data_full(G_OBJECT(win), "medm-valuator-dialog", ctx, free);
    if(di->shell && GTK_IS_WINDOW(di->shell)) {
        gtk_window_set_transient_for(GTK_WINDOW(win), GTK_WINDOW(di->shell));
    }
    gtk_window_set_modal(GTK_WINDOW(win), TRUE);

    box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_margin_start(box, 10);
    gtk_widget_set_margin_end(box, 10);
    gtk_widget_set_margin_top(box, 10);
    gtk_widget_set_margin_bottom(box, 10);

    snprintf(valueLabel, sizeof(valueLabel), "VALUE: %s", v->control.ctrl);
    label = gtk_label_new(valueLabel);
    gtk_label_set_xalign(GTK_LABEL(label), 0.0);
    gtk_box_append(GTK_BOX(box), label);
    entry = gtk_entry_new();
    ctx->valueEntry = entry;
    cvtDoubleToString(pr->value, valueString,
                      (unsigned short)MAX(0, MIN(17, (int)v->limits.prec)));
    gtk_editable_set_text(GTK_EDITABLE(entry), valueString);
    gtk_widget_set_hexpand(entry, TRUE);
    gtk_box_append(GTK_BOX(box), entry);

    frameLabel = gtk_label_new("Increment (Buttons set 10^N)");
    gtk_label_set_xalign(GTK_LABEL(frameLabel), 0.0);
    gtk_box_append(GTK_BOX(box), frameLabel);

    grid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(grid), 2);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 8);
    hoprLoprAbs = MAX(fabs(v->limits.hopr), fabs(v->limits.lopr));
    numPlus = 1;
    if(hoprLoprAbs > 0.0) numPlus = (int)log10(hoprLoprAbs) + 1;
    if(numPlus < 1) numPlus = 1;
    numMinus = v->limits.prec;
    if(numMinus < 0) numMinus = 0;
    numColumns = numPlus + 1 + numMinus;
    if(numColumns > 20) {
        numColumns = 20;
        if(numMinus < 20) numPlus = numColumns - 1 - numMinus;
        else numMinus = numColumns - 1;
    }
    /* Original radio buttons: digits left of decimal, '.', then digits
       right of decimal; clicking one sets dPrecision = 10^N and closes. */
    for(i = 0; i < numPlus; i++) {
        int nval = numPlus - 1 - i;
        char labelText[16];
        GtkCheckButton *toggle;
        snprintf(labelText, sizeof(labelText), "%d", nval);
        toggle = GTK_CHECK_BUTTON(gtk_check_button_new_with_label(labelText));
        if(firstToggle) gtk_check_button_set_group(toggle, firstToggle);
        else firstToggle = toggle;
        g_object_set_data(G_OBJECT(toggle), "medm-vn",
                          GINT_TO_POINTER(nval));
        if(v->dPrecision > 0.0 &&
           fabs(log10(v->dPrecision) - (double)nval) < 0.5) {
            gtk_check_button_set_active(toggle, TRUE);
        }
        g_signal_connect(toggle, "toggled",
                         G_CALLBACK(valuatorDialogPrecisionToggled), ctx);
        gtk_grid_attach(GTK_GRID(grid), GTK_WIDGET(toggle),
                        n % 10, n / 10, 1, 1);
        n++;
    }
    {
        GtkWidget *dot = gtk_label_new(".");
        gtk_widget_set_sensitive(dot, FALSE);
        gtk_grid_attach(GTK_GRID(grid), dot, n % 10, n / 10, 1, 1);
        n++;
    }
    for(i = 1; i <= numMinus; i++) {
        int nval = -i;
        char labelText[16];
        GtkCheckButton *toggle;
        snprintf(labelText, sizeof(labelText), "%d", nval);
        toggle = GTK_CHECK_BUTTON(gtk_check_button_new_with_label(labelText));
        if(firstToggle) gtk_check_button_set_group(toggle, firstToggle);
        else firstToggle = toggle;
        g_object_set_data(G_OBJECT(toggle), "medm-vn",
                          GINT_TO_POINTER(nval));
        if(v->dPrecision > 0.0 &&
           fabs(log10(v->dPrecision) - (double)nval) < 0.5) {
            gtk_check_button_set_active(toggle, TRUE);
        }
        g_signal_connect(toggle, "toggled",
                         G_CALLBACK(valuatorDialogPrecisionToggled), ctx);
        gtk_grid_attach(GTK_GRID(grid), GTK_WIDGET(toggle),
                        n % 10, n / 10, 1, 1);
        n++;
    }
    gtk_box_append(GTK_BOX(box), grid);

    entry = gtk_entry_new();
    ctx->precisionEntry = entry;
    snprintf(precString, sizeof(precString), "%f", v->dPrecision);
    {
        int tail = (int)strlen(precString);
        while(tail > 1 && precString[tail - 1] == '0') precString[--tail] = '\0';
        if(precString[tail - 1] == '.') precString[tail - 1] = '\0';
    }
    gtk_editable_set_text(GTK_EDITABLE(entry), precString);
    gtk_widget_set_hexpand(entry, TRUE);
    gtk_box_append(GTK_BOX(box), entry);
    {
        GtkEventController *focus = gtk_event_controller_focus_new();
        g_signal_connect(focus, "leave",
                         G_CALLBACK(valuatorDialogPrecisionFocusLeave), ctx);
        gtk_widget_add_controller(entry, focus);
    }

    btnBox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_halign(btnBox, GTK_ALIGN_END);
    cancel = gtk_button_new_with_label("Cancel");
    ok = gtk_button_new_with_label("OK");
    gtk_box_append(GTK_BOX(btnBox), cancel);
    gtk_box_append(GTK_BOX(btnBox), ok);
    gtk_box_append(GTK_BOX(box), btnBox);
    g_signal_connect_swapped(cancel, "clicked",
                             G_CALLBACK(valuatorDialogDestroy), win);
    g_signal_connect(ok, "clicked",
                     G_CALLBACK(valuatorDialogValueOk), ctx);
    g_signal_connect(ctx->valueEntry, "activate",
                     G_CALLBACK(valuatorDialogValueOk), ctx);
    g_signal_connect(ctx->precisionEntry, "activate",
                     G_CALLBACK(valuatorDialogPrecisionOk), ctx);
    gtk_window_set_child(GTK_WINDOW(win), box);
    gtk_window_present(GTK_WINDOW(win));
}

Boolean medmValuatorKeyPress(DisplayInfo *di, DlElement *el, guint keyval,
                             GdkModifierType modifiers)
{
    DlValuator *v;
    MedmController *pc;
    Boolean horizontal, increase = False, matched = False;
    double step, current, newValue, lo, hi;

    if(!di || !el || el->type != DL_Valuator) return False;
    v = el->structure.valuator;
    pc = controllerGet(el);
    if(!pc || !pc->record || !pc->record->connected ||
       !pc->record->writeAccess) return False;
    horizontal = (v->direction == LEFT || v->direction == RIGHT);
    if(horizontal) {
        if(keyval == GDK_KEY_Left || keyval == GDK_KEY_KP_Left) {
            increase = (v->direction == LEFT);
            matched = True;
        } else if(keyval == GDK_KEY_Right || keyval == GDK_KEY_KP_Right) {
            increase = (v->direction == RIGHT);
            matched = True;
        }
    } else {
        if(keyval == GDK_KEY_Up || keyval == GDK_KEY_KP_Up) {
            increase = (v->direction == UP);
            matched = True;
        } else if(keyval == GDK_KEY_Down || keyval == GDK_KEY_KP_Down) {
            increase = (v->direction == DOWN);
            matched = True;
        }
    }
    if(!matched) return False;
    step = v->dPrecision;
    if(step <= 0.0) step = 1.0;
    if(modifiers & GDK_CONTROL_MASK) step *= 10.0;
    lo = v->limits.lopr;
    hi = v->limits.hopr;
    current = valuatorCurrentValue(el, pc);
    newValue = current + (increase ? step : -step);
    if(newValue == current) return True;
    pc->updatesDisabled = True;
    valuatorApplyValue(di, pc, newValue, lo, hi);
    pc->updatesDisabled = False;
    return True;
}

static void valuatorGetLimits(DlElement *pE, DlLimits **ppL, char **pN)
{
    DlValuator *dlValuator = pE->structure.valuator;
    *(ppL) = &(dlValuator->limits);
    *(pN) = dlValuator->control.ctrl;
}

static void valuatorInheritValues(ResourceBundle *pRCB, DlElement *p)
{
    DlValuator *dlValuator = p->structure.valuator;
    medmGetValues(pRCB,
      CTRL_RC,       &(dlValuator->control.ctrl),
      CLR_RC,        &(dlValuator->control.clr),
      BCLR_RC,       &(dlValuator->control.bclr),
      LABEL_RC,      &(dlValuator->label),
      DIRECTION_RC,  &(dlValuator->direction),
      CLRMOD_RC,     &(dlValuator->clrmod),
      PRECISION_RC,  &(dlValuator->dPrecision),
      LIMITS_RC,     &(dlValuator->limits),
      -1);
}

static void valuatorGetValues(ResourceBundle *pRCB, DlElement *p)
{
    DlValuator *dlValuator = p->structure.valuator;
    medmGetValues(pRCB,
      X_RC,          &(dlValuator->object.x),
      Y_RC,          &(dlValuator->object.y),
      WIDTH_RC,      &(dlValuator->object.width),
      HEIGHT_RC,     &(dlValuator->object.height),
      CTRL_RC,       &(dlValuator->control.ctrl),
      CLR_RC,        &(dlValuator->control.clr),
      BCLR_RC,       &(dlValuator->control.bclr),
      LABEL_RC,      &(dlValuator->label),
      DIRECTION_RC,  &(dlValuator->direction),
      CLRMOD_RC,     &(dlValuator->clrmod),
      PRECISION_RC,  &(dlValuator->dPrecision),
      LIMITS_RC,     &(dlValuator->limits),
      -1);
}

static void valuatorSetBackgroundColor(ResourceBundle *pRCB, DlElement *p)
{
    DlValuator *dlValuator = p->structure.valuator;
    medmGetValues(pRCB, BCLR_RC, &(dlValuator->control.bclr), -1);
}

static void valuatorSetForegroundColor(ResourceBundle *pRCB, DlElement *p)
{
    DlValuator *dlValuator = p->structure.valuator;
    medmGetValues(pRCB, CLR_RC, &(dlValuator->control.clr), -1);
}

DlElement *createDlValuator(DlElement *p)
{
    DlValuator *dlValuator;
    DlElement *dlElement;

    dlValuator = (DlValuator *)malloc(sizeof(DlValuator));
    if(!dlValuator) return 0;
    if(p) {
	*dlValuator = *(p->structure.valuator);
    } else {
	objectAttributeInit(&(dlValuator->object));
	controlAttributeInit(&(dlValuator->control));
	limitsAttributeInit(&(dlValuator->limits));
	dlValuator->label = LABEL_NONE;
	dlValuator->clrmod = STATIC;
	dlValuator->direction = RIGHT;
	dlValuator->dPrecision = 1.;
    }
    dlValuator->enableUpdates = True;
    dlValuator->dragging = False;
    if(!(dlElement = createDlElement(DL_Valuator,
      (XtPointer)dlValuator,
      &valuatorDlDispatchTable))) {
	free(dlValuator);
    }
    return(dlElement);
}

DlElement *parseValuator(DisplayInfo *displayInfo)
{
    char token[MAX_TOKEN_LENGTH];
    TOKEN tokenType;
    int nestingLevel = 0;
    DlValuator *dlValuator;
    DlElement *dlElement = createDlValuator(NULL);
    if(!dlElement) return 0;
    dlValuator = dlElement->structure.valuator;

    do {
	switch((tokenType=getToken(displayInfo,token)) ) {
	case T_WORD:
	    if(!strcmp(token,"object"))
	      parseObject(displayInfo,&(dlValuator->object));
	    else if(!strcmp(token,"control"))
	      parseControl(displayInfo,&(dlValuator->control));
	    else if(!strcmp(token,"label")) {
		getToken(displayInfo,token);
		getToken(displayInfo,token);
		if(!strcmp(token,"none"))
		  dlValuator->label = LABEL_NONE;
		else if(!strcmp(token,"no decorations"))
		  dlValuator->label = NO_DECORATIONS;
		else if(!strcmp(token,"outline"))
		  dlValuator->label = OUTLINE;
		else if(!strcmp(token,"limits"))
		  dlValuator->label = LIMITS;
		else if(!strcmp(token,"channel"))
		  dlValuator->label = CHANNEL;
	    } else if(!strcmp(token,"clrmod")) {
		getToken(displayInfo,token);
		getToken(displayInfo,token);
		if(!strcmp(token,"static"))
		  dlValuator->clrmod = STATIC;
		else if(!strcmp(token,"alarm"))
		  dlValuator->clrmod = ALARM;
		else if(!strcmp(token,"discrete"))
		  dlValuator->clrmod = DISCRETE;
	    } else  if(!strcmp(token,"direction")) {
		getToken(displayInfo,token);
		getToken(displayInfo,token);
		if(!strcmp(token,"up")) dlValuator->direction = UP;
		else if(!strcmp(token,"right")) dlValuator->direction = RIGHT;
		else if(!strcmp(token,"down")) dlValuator->direction = DOWN;
		else if(!strcmp(token,"left")) dlValuator->direction = LEFT;
	    } else if(!strcmp(token,"dPrecision")) {
		getToken(displayInfo,token);
		getToken(displayInfo,token);
		dlValuator->dPrecision = atof(token);
	    } else if(!strcmp(token,"limits")) {
		parseLimits(displayInfo,&(dlValuator->limits));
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
    } while((tokenType != T_RIGHT_BRACE) && (nestingLevel > 0)
      && (tokenType != T_EOF) );

    return dlElement;
}

void writeDlValuator(FILE *stream, DlElement *dlElement, int level)
{
    char indent[16];
    DlValuator *dlValuator = dlElement->structure.valuator;

    memset(indent,'\t',level);
    indent[level] = '\0';

#ifdef SUPPORT_0201XX_FILE_FORMAT
    if(MedmUseNewFileFormat) {
#endif
	fprintf(stream,"\n%svaluator {",indent);
	writeDlObject(stream,&(dlValuator->object),level+1);
	writeDlControl(stream,&(dlValuator->control),level+1);
	if(dlValuator->label != LABEL_NONE)
	  fprintf(stream,"\n%s\tlabel=\"%s\"",indent,
	    stringValueTable[dlValuator->label]);
	if(dlValuator->clrmod != STATIC)
	  fprintf(stream,"\n%s\tclrmod=\"%s\"",indent,
	    stringValueTable[dlValuator->clrmod]);
	if(dlValuator->direction != RIGHT)
	  fprintf(stream,"\n%s\tdirection=\"%s\"",indent,
	    stringValueTable[dlValuator->direction]);
	if(dlValuator->dPrecision != 1.)
	  fprintf(stream,"\n%s\tdPrecision=%f",indent,dlValuator->dPrecision);
	writeDlLimits(stream,&(dlValuator->limits),level+1);
	fprintf(stream,"\n%s}",indent);
#ifdef SUPPORT_0201XX_FILE_FORMAT
    } else {
	fprintf(stream,"\n%svaluator {",indent);
	writeDlObject(stream,&(dlValuator->object),level+1);
	writeDlControl(stream,&(dlValuator->control),level+1);
	fprintf(stream,"\n%s\tlabel=\"%s\"",indent,
	  stringValueTable[dlValuator->label]);
	fprintf(stream,"\n%s\tclrmod=\"%s\"",indent,
	  stringValueTable[dlValuator->clrmod]);
	fprintf(stream,"\n%s\tdirection=\"%s\"",indent,
	  stringValueTable[dlValuator->direction]);
	fprintf(stream,"\n%s\tdPrecision=%f",indent,dlValuator->dPrecision);
	writeDlLimits(stream,&(dlValuator->limits),level+1);
	fprintf(stream,"\n%s}",indent);
    }
#endif
}

