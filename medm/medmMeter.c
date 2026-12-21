/*************************************************************************\
* Copyright (c) 2002 The University of Chicago, as Operator of Argonne
* National Laboratory.
* Copyright (c) 2002 The Regents of the University of California, as
* Operator of Los Alamos National Laboratory.
* This file is distributed subject to a Software License Agreement found
* in the file LICENSE that is included with this distribution.
\*************************************************************************/
/*
 * GTK4/Cairo implementations of MEDM Bar, Indicator (scale monitor) and
 * Meter objects.  Geometry and value scaling follow the original Xc Motif
 * widgets (xc/BarGraph.c, Indicator.c, Meter.c).
 */

#include "medm.h"
#include "cvtFast.h"

/* ------------------------------------------------------------------ */
/* Meter                                                              */
/* ------------------------------------------------------------------ */
static void meterDrawElement(DisplayInfo *displayInfo, DlElement *dlElement,
                             cairo_t *cr);
static void meterDestroy(DisplayInfo *displayInfo, DlElement *dlElement);
static void meterInheritValues(ResourceBundle *pRCB, DlElement *p);
static void meterSetBackgroundColor(ResourceBundle *pRCB, DlElement *p);
static void meterSetForegroundColor(ResourceBundle *pRCB, DlElement *p);
static void meterGetLimits(DlElement *pE, DlLimits **ppL, char **pN);
static void meterGetValues(ResourceBundle *pRCB, DlElement *p);

static DlDispatchTable meterDlDispatchTable = {
    createDlMeter,
    meterDestroy,
    executeDlMeter,
    hideDlMeter,
    writeDlMeter,
    meterGetLimits,
    meterGetValues,
    meterInheritValues,
    meterSetBackgroundColor,
    meterSetForegroundColor,
    genericMove,
    genericScale,
    genericOrient,
    NULL,
    monitorCleanup,
    meterDrawElement
};

void executeDlMeter(DisplayInfo *displayInfo, DlElement *dlElement)
{
    DlMeter *dlMeter = dlElement->structure.meter;
    monitorExecute(displayInfo, dlElement, &dlMeter->monitor,
                   &dlMeter->limits);
}

void hideDlMeter(DisplayInfo *displayInfo, DlElement *dlElement)
{
    hideWidgetElement(displayInfo, dlElement);
}

static void meterDestroy(DisplayInfo *displayInfo, DlElement *dlElement)
{
    monitorDestroy(displayInfo, dlElement, sizeof(DlMeter));
}

/* Exact Xc Meter Resize/Redisplay/Draw_display port. */
static void meterDrawElement(DisplayInfo *displayInfo, DlElement *dlElement,
                             cairo_t *cr)
{
    DlMeter *met = dlElement->structure.meter;
    MedmMonitor *mm = (MedmMonitor *)dlElement->data;
    DlObject *obj = &met->object;
    double value = 0.0;
    Pixel fg, bg, featureFg;
    Boolean valueVisible;
    int W = (int)obj->width, H = (int)obj->height;
    int faceX = 2, faceY = 2, faceW = W - 4, faceH = H - 4;
    char upper[64], lower[64], valStr[64];
    int fontIdx, ascent, descent, fontHeight;
    int maxValWidth, minValWidth, maxWidth;
    int boxX, boxY, boxW = 0, boxH = 0;
    int lblX, lblY;
    int meterX, meterY, meterW, meterH;
    int centerX, centerY;
    int markerWidth, innerRadius, outerRadius;
    int segX1[24], segY1[24], segX2[24], segY2[24];
    int maxValX, maxValY, minValX, minValY;
    const char *labelStr;
    int numSeg, j;
    const Pixel textFg = MEDM_RGB(0, 0, 0);

    if(!displayInfo || !dlElement || !cr || dlElement->hidden) return;

    if(!mm) {
        MedmMonitor tmp;
        memset(&tmp, 0, sizeof(tmp));
        tmp.dlElement = dlElement;
        tmp.monitor = &met->monitor;
        tmp.limits = &met->limits;
        monitorGetStatus(displayInfo, dlElement, &tmp, &value, &fg, &bg, cr);
        bg = displayInfo->colormap ? displayInfo->colormap[met->monitor.bclr] :
             MEDM_RGB(187,187,187);
        featureFg = displayInfo->colormap ?
            displayInfo->colormap[met->monitor.clr] : MEDM_RGB(0,0,0);
        value = 0.0;
        if(value < met->limits.lopr) value = met->limits.lopr;
        if(value > met->limits.hopr) value = met->limits.hopr;
    } else {
        if(!monitorGetStatus(displayInfo, dlElement, mm, &value, &fg, &bg, cr))
            return;
        featureFg = fg;
    }

    /* Xc monitor widgets are real children positioned at obj->x/y; the Cairo
       canvas draws them in display coordinates via a local origin translate. */
    cairo_save(cr);
    cairo_translate(cr, obj->x, obj->y);

    valueVisible = (met->label == LIMITS || met->label == CHANNEL) ?
        True : False;
    labelStr = (met->label == CHANNEL) ? met->monitor.rdbk : "";

    fontIdx = monitorFontIndex(H / METER_FONT_DIVISOR);
    ascent = medmFontAscent(fontIdx);
    descent = medmFontDescent(fontIdx);
    fontHeight = ascent;
    numSeg = (obj->width > METER_OKAY_SIZE) ? 11 : 5;

    monitorFormatValue(met->limits.hopr, met->limits.prec,
                       upper, sizeof(upper));
    monitorFormatValue(met->limits.lopr, met->limits.prec,
                       lower, sizeof(lower));
    maxValWidth = medmTextWidth(fontIdx, upper);
    minValWidth = medmTextWidth(fontIdx, lower);
    maxWidth = MAX(minValWidth, maxValWidth) + 4;

    if(valueVisible) {
        boxX = W / 2 - maxWidth / 2;
        boxY = H - fontHeight - 2 * 2 - 2;
        boxW = maxWidth;
        boxH = fontHeight;
    } else {
        boxX = 0;
        boxY = H;
        boxW = boxH = 0;
    }

    if(labelStr && labelStr[0] && strcmp(labelStr, " ") != 0) {
        lblX = W / 2 - medmTextWidth(fontIdx, labelStr) / 2;
        lblY = faceY + ascent;
    } else {
        lblX = lblY = 2;
    }

    meterW = faceW - 4;
    meterH = MAX(0, boxY - fontHeight - lblY);
    meterH = MIN(meterW / 2, meterH);
    meterW = MIN(meterW, 2 * meterH);
    meterX = W / 2 - meterW / 2;
    meterY = lblY + descent + 2;
    centerY = meterY + meterH - 2;
    centerX = W / 2;
    markerWidth = MAX(3, meterW / 15);
    innerRadius = meterH - 2 * 2 - markerWidth;
    outerRadius = innerRadius + markerWidth;

    if(numSeg > 0) {
        int segCenterX = centerX;
        int segCenterY = centerY - 2;
        for(j = 0; j < numSeg; j++) {
            double angle;
            double cosine, sine;
            if(numSeg > 1) {
                angle = M_PI * 2.0 *
                    (180.0 - ((double)(float)j / (double)(float)(numSeg - 1)) *
                     (180.0 - 0.0)) / 360.0;
            } else {
                angle = M_PI * 2.0 * 180.0 / 360.0;
            }
            cosine = cos(angle);
            sine = sin(angle);
            segX1[j] = (short)(segCenterX + outerRadius * cosine);
            segY1[j] = (short)(segCenterY - outerRadius * sine);
            segX2[j] = (short)(segCenterX + innerRadius * cosine);
            segY2[j] = (short)(segCenterY - innerRadius * sine);
        }
    }

    maxValX = MIN(W - 2 - maxValWidth, segX1[numSeg - 1]);
    minValX = MAX(2, segX1[0] - minValWidth);
    maxValY = minValY = meterY + meterH + fontHeight + 1;

    /* Redisplay */
    medmDrawBevel(cr, 0, 0, W, H, True, bg);
    cairo_save(cr);
    cairo_rectangle(cr, faceX, faceY, faceW, faceH);
    cairo_clip(cr);
    if(labelStr && labelStr[0] && strcmp(labelStr, " ") != 0) {
        medmDrawText(cr, fontIdx, lblX, lblY, labelStr, textFg);
    }
    medmDrawBevel(cr, centerX - meterW / 2, centerY - meterH,
                  meterW, meterH + 1, False, bg);
    for(j = 0; j < numSeg; j++) {
        monitorLine(cr, segX1[j], segY1[j], segX2[j], segY2[j], textFg);
    }
    medmDrawText(cr, fontIdx, maxValX, maxValY, upper, textFg);
    medmDrawText(cr, fontIdx, minValX, minValY, lower, textFg);
    cairo_restore(cr);

    if(valueVisible) {
        medmDrawBevel(cr, boxX - 2, boxY - 2, boxW + 4, boxH + 4,
                      False, bg);
    }

    /* Draw_display */
    {
        int shift = outerRadius - innerRadius + 1;
        int diameter = meterW - 2 * (2 + shift);
        int radius = meterH - 2 * (2 + shift);
        int clipX = meterX + 2;
        int clipY = meterY + 2;
        int clipW = meterW - 2 * 2;
        int clipH = meterH - 3 * 2;
        int arcX = centerX - diameter / 2 + 2;
        int arcY = centerY - radius - shift;
        int arcW = diameter - 2;
        int arcH = diameter;

        cairo_save(cr);
        cairo_set_antialias(cr, CAIRO_ANTIALIAS_NONE);
        cairo_rectangle(cr, clipX, clipY, clipW, clipH);
        cairo_clip(cr);
        if(arcW > 0 && arcH > 0) {
            double cx = arcX + arcW / 2.0;
            double cy = arcY + arcH / 2.0;
            double rx = arcW / 2.0;
            double ry = arcH / 2.0;
            medmSetSourcePixel(cr, bg);
            cairo_save(cr);
            /* XFillArc rasterizes at integer pixel coordinates; shift the
               ellipse by half a pixel so Cairo's pixel-center sampling
               matches X11's pixel-coordinate sampling. */
            cairo_translate(cr, cx + 0.5, cy + 0.5);
            cairo_scale(cr, rx, ry);
            cairo_arc(cr, 0.0, 0.0, 1.0, M_PI, 2.0 * M_PI);
            cairo_close_path(cr);
            cairo_fill(cr);
            cairo_restore(cr);
        }
        cairo_restore(cr);
    }

    {
        float valf = (float)value;
        float lof = (float)met->limits.lopr;
        float hif = (float)met->limits.hopr;
        float dim = monitorCorrelateF(valf - lof, hif - lof, 180.0f);
        double angle = M_PI * 2.0 * (180.0 - dim) / 360.0;
        double cosine = cos(angle);
        double sine = sin(angle);
        int px, py, baseMultiplier;
        int tri[3][2];
        px = (short)(centerX + (innerRadius - 4) * cosine);
        py = (short)((centerY - 2) - (innerRadius - 4) * sine);
        baseMultiplier = (short)MAX(3, innerRadius / 15);
        tri[0][0] = px;
        tri[0][1] = py;
        tri[1][0] = centerX - (int)(baseMultiplier * sine);
        tri[1][1] = (centerY - 2) - 2 - (int)(baseMultiplier * cosine);
        tri[2][0] = centerX + (int)(baseMultiplier * sine);
        tri[2][1] = (centerY - 2) - 2 + (int)(baseMultiplier * cosine);
        {
            int clipX = meterX + 2;
            int clipY = meterY + 2;
            int clipW = meterW - 2 * 2;
            int clipH = meterH - 3 * 2;
            monitorFillPolygon(cr, tri, 3, clipX, clipY, clipW, clipH,
                               featureFg);
        }
    }

    if(valueVisible) {
        monitorFormatValue(value, met->limits.prec, valStr, sizeof(valStr));
        monitorDrawValueText(cr, fontIdx, boxX, boxY, boxW, boxH, valStr);
    }
    cairo_restore(cr);
}

DlElement *createDlMeter(DlElement *p)
{
    DlMeter *dlMeter;
    DlElement *dlElement;

    dlMeter = (DlMeter *)malloc(sizeof(DlMeter));
    if(!dlMeter) return 0;
    if(p) {
	*dlMeter = *p->structure.meter;
    } else {
	objectAttributeInit(&(dlMeter->object));
	monitorAttributeInit(&(dlMeter->monitor));
	limitsAttributeInit(&(dlMeter->limits));
	dlMeter->label = LABEL_NONE;
	dlMeter->clrmod = STATIC;
    }

    if(!(dlElement = createDlElement(DL_Meter, (XtPointer)dlMeter,
      &meterDlDispatchTable))) {
	free(dlMeter);
    }
    return(dlElement);
}

DlElement *parseMeter(DisplayInfo *displayInfo)
{
    char token[MAX_TOKEN_LENGTH];
    TOKEN tokenType;
    int nestingLevel = 0;
    DlMeter *dlMeter;
    DlElement *dlElement = createDlMeter(NULL);
    int i = 0;

    if(!dlElement) return 0;
    dlMeter = dlElement->structure.meter;

    do {
	switch( (tokenType=getToken(displayInfo,token)) ) {
	case T_WORD:
	    if(!strcmp(token,"object"))
	      parseObject(displayInfo,&(dlMeter->object));
	    else if(!strcmp(token,"monitor"))
	      parseMonitor(displayInfo,&(dlMeter->monitor));
	    else if(!strcmp(token,"label")) {
		getToken(displayInfo,token);
		getToken(displayInfo,token);
		for(i=FIRST_LABEL_TYPE;i<FIRST_LABEL_TYPE+NUM_LABEL_TYPES;i++) {
		    if(!strcmp(token,stringValueTable[i])) {
			dlMeter->label = i;
			break;
		    }
		}
	    } else if(!strcmp(token,"clrmod")) {
		getToken(displayInfo,token);
		getToken(displayInfo,token);
		for(i=FIRST_COLOR_MODE;i<FIRST_COLOR_MODE+NUM_COLOR_MODES;i++) {
		    if(!strcmp(token,stringValueTable[i])) {
			dlMeter->clrmod = i;
			break;
		    }
		}
	    } else if(!strcmp(token,"limits")) {
	      parseLimits(displayInfo,&(dlMeter->limits));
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

void writeDlMeter(FILE *stream, DlElement *dlElement, int level)
{
    int i;
    char indent[16];
    DlMeter *dlMeter = dlElement->structure.meter;

    for(i = 0;  i < level; i++) indent[i] = '\t';
    indent[i] = '\0';

    fprintf(stream,"\n%smeter {",indent);
    writeDlObject(stream,&(dlMeter->object),level+1);
    writeDlMonitor(stream,&(dlMeter->monitor),level+1);
#ifdef SUPPORT_0201XX_FILE_FORMAT
    if(MedmUseNewFileFormat) {
#endif
	if(dlMeter->label != LABEL_NONE)
	  fprintf(stream,"\n%s\tlabel=\"%s\"",indent,stringValueTable[dlMeter->label]);
	if(dlMeter->clrmod != STATIC)
	  fprintf(stream,"\n%s\tclrmod=\"%s\"",indent,stringValueTable[dlMeter->clrmod]);
#ifdef SUPPORT_0201XX_FILE_FORMAT
    } else {
	fprintf(stream,"\n%s\tlabel=\"%s\"",indent,stringValueTable[dlMeter->label]);
	fprintf(stream,"\n%s\tclrmod=\"%s\"",indent,stringValueTable[dlMeter->clrmod]);
    }
#endif
    writeDlLimits(stream,&(dlMeter->limits),level+1);
    fprintf(stream,"\n%s}",indent);
}

static void meterInheritValues(ResourceBundle *pRCB, DlElement *p)
{
    DlMeter *dlMeter = p->structure.meter;
    medmGetValues(pRCB,
      RDBK_RC,       &(dlMeter->monitor.rdbk),
      CLR_RC,        &(dlMeter->monitor.clr),
      BCLR_RC,       &(dlMeter->monitor.bclr),
      LABEL_RC,      &(dlMeter->label),
      CLRMOD_RC,     &(dlMeter->clrmod),
      LIMITS_RC,     &(dlMeter->limits),
      -1);
}

static void meterGetLimits(DlElement *pE, DlLimits **ppL, char **pN)
{
    DlMeter *dlMeter = pE->structure.meter;
    *(ppL) = &(dlMeter->limits);
    *(pN) = dlMeter->monitor.rdbk;
}

static void meterGetValues(ResourceBundle *pRCB, DlElement *p)
{
    DlMeter *dlMeter = p->structure.meter;
    medmGetValues(pRCB,
      X_RC,          &(dlMeter->object.x),
      Y_RC,          &(dlMeter->object.y),
      WIDTH_RC,      &(dlMeter->object.width),
      HEIGHT_RC,     &(dlMeter->object.height),
      RDBK_RC,       &(dlMeter->monitor.rdbk),
      CLR_RC,        &(dlMeter->monitor.clr),
      BCLR_RC,       &(dlMeter->monitor.bclr),
      LABEL_RC,      &(dlMeter->label),
      CLRMOD_RC,     &(dlMeter->clrmod),
      LIMITS_RC,     &(dlMeter->limits),
      -1);
}

static void meterSetBackgroundColor(ResourceBundle *pRCB, DlElement *p)
{
    DlMeter *dlMeter = p->structure.meter;
    medmGetValues(pRCB, BCLR_RC, &(dlMeter->monitor.bclr), -1);
}

static void meterSetForegroundColor(ResourceBundle *pRCB, DlElement *p)
{
    DlMeter *dlMeter = p->structure.meter;
    medmGetValues(pRCB, CLR_RC, &(dlMeter->monitor.clr), -1);
}
