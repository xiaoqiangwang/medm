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
/* Indicator (Scale Monitor)                                          */
/* ------------------------------------------------------------------ */
static void indicatorDrawElement(DisplayInfo *displayInfo,
                                 DlElement *dlElement, cairo_t *cr);
static void indicatorDestroy(DisplayInfo *displayInfo, DlElement *dlElement);
static void indicatorInheritValues(ResourceBundle *pRCB, DlElement *p);
static void indicatorSetBackgroundColor(ResourceBundle *pRCB, DlElement *p);
static void indicatorSetForegroundColor(ResourceBundle *pRCB, DlElement *p);
static void indicatorGetLimits(DlElement *pE, DlLimits **ppL, char **pN);
static void indicatorGetValues(ResourceBundle *pRCB, DlElement *p);

static DlDispatchTable indicatorDlDispatchTable = {
    createDlIndicator,
    indicatorDestroy,
    executeDlIndicator,
    hideDlIndicator,
    writeDlIndicator,
    indicatorGetLimits,
    indicatorGetValues,
    indicatorInheritValues,
    indicatorSetBackgroundColor,
    indicatorSetForegroundColor,
    genericMove,
    genericScale,
    genericOrient,
    NULL,
    monitorCleanup,
    indicatorDrawElement
};

void executeDlIndicator(DisplayInfo *displayInfo, DlElement *dlElement)
{
    DlIndicator *dlIndicator = dlElement->structure.indicator;
    monitorExecute(displayInfo, dlElement, &dlIndicator->monitor,
                   &dlIndicator->limits);
}

void hideDlIndicator(DisplayInfo *displayInfo, DlElement *dlElement)
{
    hideWidgetElement(displayInfo, dlElement);
}

static void indicatorDestroy(DisplayInfo *displayInfo, DlElement *dlElement)
{
    monitorDestroy(displayInfo, dlElement, sizeof(DlIndicator));
}

/* Exact Xc Indicator Resize/Redisplay/Draw_display port. */
static void indicatorDrawElement(DisplayInfo *displayInfo,
                                 DlElement *dlElement, cairo_t *cr)
{
    DlIndicator *ind = dlElement->structure.indicator;
    MedmMonitor *mm = (MedmMonitor *)dlElement->data;
    DlObject *obj = &ind->object;
    double value = 0.0;
    Pixel fg, bg, featureFg;
    Boolean valueVisible, isVert;
    int W = (int)obj->width, H = (int)obj->height;
    int faceX = 2, faceY = 2, faceW = W - 4, faceH = H - 4;
    char upper[64], lower[64], valStr[64];
    int fontIdx, ascent, descent, fontHeight;
    int maxValWidth, minValWidth, maxWidth;
    int boxX = 0, boxY = 0, boxW = 0, boxH = 0;
    int lblX, lblY;
    int indX, indY, indW, indH;
    int sx1, sy1, sx2, sy2, segLen = 0;
    int segX[24], segY[24];
    int maxValX, maxValY, minValX, minValY;
    const char *labelStr;
    int numSeg, j;
    const Pixel textFg = MEDM_RGB(0, 0, 0);

    if(!displayInfo || !dlElement || !cr || dlElement->hidden) return;

    if(!mm) {
        MedmMonitor tmp;
        memset(&tmp, 0, sizeof(tmp));
        tmp.dlElement = dlElement;
        tmp.monitor = &ind->monitor;
        tmp.limits = &ind->limits;
        monitorGetStatus(displayInfo, dlElement, &tmp, &value, &fg, &bg, cr);
        bg = displayInfo->colormap ? displayInfo->colormap[ind->monitor.bclr] :
             MEDM_RGB(187,187,187);
        featureFg = displayInfo->colormap ?
            displayInfo->colormap[ind->monitor.clr] : MEDM_RGB(0,0,0);
        value = 0.0;
        if(value < ind->limits.lopr) value = ind->limits.lopr;
        if(value > ind->limits.hopr) value = ind->limits.hopr;
    } else {
        if(!monitorGetStatus(displayInfo, dlElement, mm, &value, &fg, &bg, cr))
            return;
        featureFg = fg;
    }

    /* Xc monitor widgets are real children positioned at obj->x/y; the Cairo
       canvas draws them in display coordinates via a local origin translate. */
    cairo_save(cr);
    cairo_translate(cr, obj->x, obj->y);

    valueVisible = (ind->label == LIMITS || ind->label == CHANNEL) ?
        True : False;
    /* Original Scale Monitor maps DOWN->UP and LEFT->RIGHT. */
    isVert = (ind->direction == UP || ind->direction == DOWN) ?
        True : False;
    labelStr = (ind->label == CHANNEL) ? ind->monitor.rdbk : "";

    fontIdx = monitorFontIndex(H / INDICATOR_FONT_DIVISOR);
    ascent = medmFontAscent(fontIdx);
    descent = medmFontDescent(fontIdx);
    fontHeight = ascent;

    monitorFormatValue(ind->limits.hopr, ind->limits.prec,
                       upper, sizeof(upper));
    monitorFormatValue(ind->limits.lopr, ind->limits.prec,
                       lower, sizeof(lower));

    numSeg = 0;
    if(ind->label != LABEL_NONE && ind->label != NO_DECORATIONS) {
        if(isVert)
            numSeg = (obj->width > INDICATOR_OKAY_SIZE) ? 11 : 5;
        else
            numSeg = (obj->height > INDICATOR_OKAY_SIZE) ? 11 : 5;
    }

    maxValWidth = medmTextWidth(fontIdx, upper);
    minValWidth = medmTextWidth(fontIdx, lower);
    maxWidth = MAX(minValWidth, maxValWidth) + 4;
    if(numSeg == 0) maxWidth = faceW - 4;

    if(valueVisible) {
        boxX = W / 2 - maxWidth / 2;
        if(isVert)
            boxY = H - fontHeight - 3 * 2;
        else
            boxY = H - fontHeight - 2 * 2 - 2;
        boxW = maxWidth;
        boxH = fontHeight;
    } else {
        boxX = 0;
        boxY = H - 4;
        boxW = boxH = 0;
    }

    if(labelStr && labelStr[0] && strcmp(labelStr, " ") != 0) {
        lblX = W / 2 - medmTextWidth(fontIdx, labelStr) / 2;
        lblY = faceY + ascent + 1;
    } else {
        lblX = faceX;
        lblY = faceY;
    }

    if(isVert) {
        indX = faceX + (numSeg > 0 ? maxWidth + faceW / 32 : 0) + 4;
        indY = lblY + descent + 4;
        indW = MAX(0, faceW - indX - 2);
        indH = boxY - indY - (valueVisible ? fontHeight - descent : 4);
    } else {
        indX = faceX + faceW / 16 + 2;
        indY = lblY + (numSeg > 0 ? fontHeight / 2 + faceH / 8 + 1 : 0) + 4;
        indW = (9 * faceW) / 10 - 4;
        indH = MAX(1, boxY - indY - (valueVisible ? fontHeight : 0) - 2);
    }
    if(indW < 0) indW = 0;

    if(isVert) {
        sx1 = indX - 2 - faceW / 32;
        sy1 = indY;
        sx2 = sx1;
        sy2 = indY + indH;
    } else {
        sx1 = indX;
        sy1 = indY - 2 - faceH / 32;
        sx2 = indX + indW;
        sy2 = sy1;
    }

    if(numSeg > 0) {
        int spacing;
        if(isVert) {
            segLen = faceW / 16;
            spacing = indH / (numSeg + 1);
            for(j = 0; j < numSeg; j++) {
                segX[j] = sx1 - segLen;
                segY[j] = sy1 + (j + 1) * spacing;
            }
        } else {
            segLen = faceH / 16;
            spacing = indW / (numSeg + 1);
            for(j = 0; j < numSeg; j++) {
                segX[j] = sx1 + (j + 1) * spacing;
                segY[j] = sy1 - segLen;
            }
        }
    }

    if(isVert) {
        int fontCenter = ((ascent + descent) / 2) - descent;
        maxValX = MAX(2, sx2 - maxValWidth);
        maxValY = sy1 + fontCenter;
        minValX = MAX(2, sx2 - minValWidth);
        minValY = sy2 + fontCenter;
    } else {
        maxValX = MIN(faceW + 2 - maxValWidth, sx2 - maxValWidth / 2);
        maxValY = minValY = sy1 - segLen - 1;
        minValX = MAX(2, sx1 - minValWidth / 2);
    }

    /* Redisplay */
    medmDrawBevel(cr, 0, 0, W, H, True, bg);
    cairo_save(cr);
    cairo_rectangle(cr, faceX, faceY, faceW, faceH);
    cairo_clip(cr);
    if(labelStr && labelStr[0] && strcmp(labelStr, " ") != 0) {
        medmDrawText(cr, fontIdx, lblX, lblY, labelStr, textFg);
    }
    if(numSeg > 0) {
        if(isVert) {
            monitorVLine(cr, sx1, sy1, sy2, textFg);
        } else {
            monitorHLine(cr, sx1, sx2, sy1, textFg);
            monitorVLine(cr, sx1, sy1 - segLen, sy1, textFg);
            monitorVLine(cr, sx2, sy2 - segLen, sy2, textFg);
        }
        for(j = 0; j < numSeg; j++) {
            if(isVert)
                monitorHLine(cr, segX[j], sx1, segY[j], textFg);
            else
                monitorVLine(cr, segX[j], segY[j], sy1, textFg);
        }
        medmDrawText(cr, fontIdx, maxValX, maxValY, upper, textFg);
        medmDrawText(cr, fontIdx, minValX, minValY, lower, textFg);
    }
    cairo_restore(cr);

    medmDrawBevel(cr, indX - 2, indY - 2, indW + 4, indH + 4, False, bg);
    if(valueVisible) {
        medmDrawBevel(cr, boxX - 2, boxY - 2, boxW + 4, boxH + 4,
                      False, bg);
    }

    /* Draw_display */
    monitorFillRect(cr, indX, indY, indW, indH, bg);
    {
        int range = isVert ? indH : indW;
        float valf = (float)value;
        float lof = (float)ind->limits.lopr;
        float hif = (float)ind->limits.hopr;
        float dim = monitorCorrelateF(valf - lof, hif - lof, (float)range);
        int indicatorSize = isVert ? MAX(5, indH / 10) : MAX(5, indW / 10);
        int pts[4][2];
        if((int)dim < 1) dim = 1.0f;
        if(isVert) {
            pts[0][0] = indX;
            pts[0][1] = indY + indH - (int)dim;
            pts[1][0] = pts[0][0] + indW / 2;
            pts[1][1] = pts[0][1] - indicatorSize / 2;
            pts[2][0] = pts[1][0] + (pts[1][0] - pts[0][0]);
            pts[2][1] = pts[0][1];
            pts[3][0] = pts[1][0];
            pts[3][1] = pts[0][1] + (pts[0][1] - pts[1][1]);
        } else {
            pts[0][0] = indX + (int)dim - indicatorSize / 2 - 1;
            pts[0][1] = indY + indH / 2;
            pts[1][0] = pts[0][0] + indicatorSize / 2;
            pts[1][1] = pts[0][1] - indH / 2;
            pts[2][0] = pts[1][0] + (pts[1][0] - pts[0][0]);
            pts[2][1] = pts[0][1];
            pts[3][0] = pts[1][0];
            pts[3][1] = pts[0][1] + (pts[0][1] - pts[1][1]);
        }
        monitorFillPolygon(cr, pts, 4, indX, indY, indW, indH, featureFg);
    }
    if(valueVisible) {
        monitorFormatValue(value, ind->limits.prec, valStr, sizeof(valStr));
        monitorDrawValueText(cr, fontIdx, boxX, boxY, boxW, boxH, valStr);
    }
    cairo_restore(cr);
}

DlElement *createDlIndicator(DlElement *p)
{
    DlIndicator *dlIndicator;
    DlElement *dlElement;

    dlIndicator = (DlIndicator *)malloc(sizeof(DlIndicator));
    if(!dlIndicator) return 0;
    if(p) {
	*dlIndicator = *p->structure.indicator;
    } else {
	objectAttributeInit(&(dlIndicator->object));
	monitorAttributeInit(&(dlIndicator->monitor));
	limitsAttributeInit(&(dlIndicator->limits));
	dlIndicator->label = LABEL_NONE;
	dlIndicator->clrmod = STATIC;
	dlIndicator->direction = RIGHT;
    }

    if(!(dlElement = createDlElement(DL_Indicator,
      (XtPointer)      dlIndicator,
      &indicatorDlDispatchTable))) {
	free(dlIndicator);
    }
    return(dlElement);
}

DlElement *parseIndicator(DisplayInfo *displayInfo)
{
    char token[MAX_TOKEN_LENGTH];
    TOKEN tokenType;
    int nestingLevel = 0;
    DlIndicator *dlIndicator;
    DlElement *dlElement = createDlIndicator(NULL);

    if(!dlElement) return 0;
    dlIndicator = dlElement->structure.indicator;

    do {
	switch( (tokenType=getToken(displayInfo,token)) ) {
	case T_WORD:
	    if(!strcmp(token,"object")) {
		parseObject(displayInfo,&(dlIndicator->object));
	    } else if(!strcmp(token,"monitor")) {
		parseMonitor(displayInfo,&(dlIndicator->monitor));
	    } else if(!strcmp(token,"label")) {
		getToken(displayInfo,token);
		getToken(displayInfo,token);
		if(!strcmp(token,"none"))
		  dlIndicator->label = LABEL_NONE;
		else if(!strcmp(token,"no decorations"))
		  dlIndicator->label = NO_DECORATIONS;
		else if(!strcmp(token,"outline"))
		  dlIndicator->label = OUTLINE;
		else if(!strcmp(token,"limits"))
		  dlIndicator->label = LIMITS;
		else if(!strcmp(token,"channel"))
		  dlIndicator->label = CHANNEL;
	    } else if(!strcmp(token,"clrmod")) {
		getToken(displayInfo,token);
		getToken(displayInfo,token);
		if(!strcmp(token,"static"))
		  dlIndicator->clrmod = STATIC;
		else if(!strcmp(token,"alarm"))
		  dlIndicator->clrmod = ALARM;
		else if(!strcmp(token,"discrete"))
		  dlIndicator->clrmod = DISCRETE;
	    } else if(!strcmp(token,"direction")) {
		getToken(displayInfo,token);
		getToken(displayInfo,token);
		if(!strcmp(token,"up")) dlIndicator->direction = UP;
		else if(!strcmp(token,"right")) dlIndicator->direction = RIGHT;
		else if(!strcmp(token,"down")) dlIndicator->direction = DOWN;
		else if(!strcmp(token,"left")) dlIndicator->direction = LEFT;
	    } else if(!strcmp(token,"limits")) {
	      parseLimits(displayInfo,&(dlIndicator->limits));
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

void writeDlIndicator(FILE *stream, DlElement *dlElement, int level)
{
    int i;
    char indent[16];
    DlIndicator *dlIndicator = dlElement->structure.indicator;

    for(i = 0;  i < level; i++) indent[i] = '\t';
    indent[i] = '\0';

    fprintf(stream,"\n%sindicator {",indent);
    writeDlObject(stream,&(dlIndicator->object),level+1);
    writeDlMonitor(stream,&(dlIndicator->monitor),level+1);
    if(dlIndicator->label != LABEL_NONE)
      fprintf(stream,"\n%s\tlabel=\"%s\"",indent,
        stringValueTable[dlIndicator->label]);
    if(dlIndicator->clrmod != STATIC)
      fprintf(stream,"\n%s\tclrmod=\"%s\"",indent,
        stringValueTable[dlIndicator->clrmod]);
#ifdef SUPPORT_0201XX_FILE_FORMAT
    if(dlIndicator->direction != RIGHT)
      fprintf(stream,"\n%s\tdirection=\"%s\"",indent,
        stringValueTable[dlIndicator->direction]);
#else
    if((dlIndicator->direction != RIGHT) || (!MedmUseNewFileFormat))
      fprintf(stream,"\n%s\tdirection=\"%s\"",indent,
        stringValueTable[dlIndicator->direction]);
#endif
    writeDlLimits(stream,&(dlIndicator->limits),level+1);
    fprintf(stream,"\n%s}",indent);
}

static void indicatorInheritValues(ResourceBundle *pRCB, DlElement *p)
{
    DlIndicator *dlIndicator = p->structure.indicator;
    medmGetValues(pRCB,
      RDBK_RC,       &(dlIndicator->monitor.rdbk),
      CLR_RC,        &(dlIndicator->monitor.clr),
      BCLR_RC,       &(dlIndicator->monitor.bclr),
      LABEL_RC,      &(dlIndicator->label),
      DIRECTION_RC,  &(dlIndicator->direction),
      CLRMOD_RC,     &(dlIndicator->clrmod),
      LIMITS_RC,     &(dlIndicator->limits),
      -1);
}

static void indicatorGetLimits(DlElement *pE, DlLimits **ppL, char **pN)
{
    DlIndicator *dlIndicator = pE->structure.indicator;
    *(ppL) = &(dlIndicator->limits);
    *(pN) = dlIndicator->monitor.rdbk;
}

static void indicatorGetValues(ResourceBundle *pRCB, DlElement *p)
{
    DlIndicator *dlIndicator = p->structure.indicator;
    medmGetValues(pRCB,
      X_RC,          &(dlIndicator->object.x),
      Y_RC,          &(dlIndicator->object.y),
      WIDTH_RC,      &(dlIndicator->object.width),
      HEIGHT_RC,     &(dlIndicator->object.height),
      RDBK_RC,       &(dlIndicator->monitor.rdbk),
      CLR_RC,        &(dlIndicator->monitor.clr),
      BCLR_RC,       &(dlIndicator->monitor.bclr),
      LABEL_RC,      &(dlIndicator->label),
      DIRECTION_RC,  &(dlIndicator->direction),
      CLRMOD_RC,     &(dlIndicator->clrmod),
      LIMITS_RC,     &(dlIndicator->limits),
      -1);
}

static void indicatorSetBackgroundColor(ResourceBundle *pRCB, DlElement *p)
{
    DlIndicator *dlIndicator = p->structure.indicator;
    medmGetValues(pRCB, BCLR_RC, &(dlIndicator->monitor.bclr), -1);
}

static void indicatorSetForegroundColor(ResourceBundle *pRCB, DlElement *p)
{
    DlIndicator *dlIndicator = p->structure.indicator;
    medmGetValues(pRCB, CLR_RC, &(dlIndicator->monitor.clr), -1);
}

