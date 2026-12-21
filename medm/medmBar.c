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
/* Bar                                                                */
/* ------------------------------------------------------------------ */
static void barDrawElement(DisplayInfo *displayInfo, DlElement *dlElement,
                           cairo_t *cr);
static void barDestroy(DisplayInfo *displayInfo, DlElement *dlElement);
static void barInheritValues(ResourceBundle *pRCB, DlElement *p);
static void barSetBackgroundColor(ResourceBundle *pRCB, DlElement *p);
static void barSetForegroundColor(ResourceBundle *pRCB, DlElement *p);
static void barGetLimits(DlElement *pE, DlLimits **ppL, char **pN);
static void barGetValues(ResourceBundle *pRCB, DlElement *p);

static DlDispatchTable barDlDispatchTable = {
    createDlBar,
    barDestroy,
    executeDlBar,
    hideDlBar,
    writeDlBar,
    barGetLimits,
    barGetValues,
    barInheritValues,
    barSetBackgroundColor,
    barSetForegroundColor,
    genericMove,
    genericScale,
    genericOrient,
    NULL,
    monitorCleanup,
    barDrawElement
};

void executeDlBar(DisplayInfo *displayInfo, DlElement *dlElement)
{
    DlBar *dlBar = dlElement->structure.bar;
    monitorExecute(displayInfo, dlElement, &dlBar->monitor, &dlBar->limits);
}

void hideDlBar(DisplayInfo *displayInfo, DlElement *dlElement)
{
    hideWidgetElement(displayInfo, dlElement);
}

static void barDestroy(DisplayInfo *displayInfo, DlElement *dlElement)
{
    monitorDestroy(displayInfo, dlElement, sizeof(DlBar));
}

/* Exact Xc BarGraph Resize/Redisplay/Draw_display port. */
static void barDrawElement(DisplayInfo *displayInfo, DlElement *dlElement,
                           cairo_t *cr)
{
    DlBar *dlBar = dlElement->structure.bar;
    MedmMonitor *mm = (MedmMonitor *)dlElement->data;
    DlObject *obj = &dlBar->object;
    double value = 0.0;
    Pixel fg, bg, featureFg;
    Boolean decorations, valueVisible, isVert, reversed;
    int W = (int)obj->width, H = (int)obj->height;
    int faceX, faceY, faceW, faceH;
    char upper[64], lower[64], valStr[64];
    int fontIdx, ascent, descent, fontHeight;
    int maxValWidth, minValWidth, maxWidth;
    int boxX = 0, boxY = 0, boxW = 0, boxH = 0;
    int lblX = 0, lblY = 0;
    int barX = 0, barY = 0, barW = 1, barH = 1;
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
        tmp.monitor = &dlBar->monitor;
        tmp.limits = &dlBar->limits;
        monitorGetStatus(displayInfo, dlElement, &tmp, &value, &fg, &bg, cr);
        bg = displayInfo->colormap ? displayInfo->colormap[dlBar->monitor.bclr] :
             MEDM_RGB(187,187,187);
        featureFg = displayInfo->colormap ?
            displayInfo->colormap[dlBar->monitor.clr] : MEDM_RGB(0,0,0);
        value = 0.0;
        if(value < dlBar->limits.lopr) value = dlBar->limits.lopr;
        if(value > dlBar->limits.hopr) value = dlBar->limits.hopr;
    } else {
        if(!monitorGetStatus(displayInfo, dlElement, mm, &value, &fg, &bg, cr))
            return;
        featureFg = fg;
    }

    /* Xc monitor widgets are real children positioned at obj->x/y; the Cairo
       canvas draws them in display coordinates via a local origin translate. */
    cairo_save(cr);
    cairo_translate(cr, obj->x, obj->y);

    decorations = (dlBar->label == NO_DECORATIONS) ? False : True;
    valueVisible = (dlBar->label == LIMITS || dlBar->label == CHANNEL) ?
        True : False;
    isVert = (dlBar->direction == UP || dlBar->direction == DOWN) ?
        True : False;
    reversed = (dlBar->direction == DOWN || dlBar->direction == LEFT) ?
        True : False;
    labelStr = (dlBar->label == CHANNEL) ? dlBar->monitor.rdbk : "";

    fontIdx = monitorFontIndex(H / INDICATOR_FONT_DIVISOR);
    ascent = medmFontAscent(fontIdx);
    descent = medmFontDescent(fontIdx);
    fontHeight = ascent;

    monitorFormatValue(dlBar->limits.hopr, dlBar->limits.prec,
                       upper, sizeof(upper));
    monitorFormatValue(dlBar->limits.lopr, dlBar->limits.prec,
                       lower, sizeof(lower));

    numSeg = 0;
    if(dlBar->label != LABEL_NONE && dlBar->label != NO_DECORATIONS) {
        if(isVert)
            numSeg = (obj->height > INDICATOR_OKAY_SIZE) ? 11 : 5;
        else
            numSeg = (obj->width > INDICATOR_OKAY_SIZE) ? 11 : 5;
    }

    if(decorations) {
        faceX = faceY = 2;
        faceW = W - 4;
        faceH = H - 4;
    } else {
        faceX = faceY = 0;
        faceW = W;
        faceH = H;
    }

    if(isVert) {
        maxValWidth = medmTextWidth(fontIdx, upper);
        minValWidth = medmTextWidth(fontIdx, lower);
    } else {
        maxValWidth = medmTextWidth(fontIdx, lower);
        minValWidth = medmTextWidth(fontIdx, upper);
    }
    maxWidth = MAX(minValWidth, maxValWidth) + 2 * 2;
    if(numSeg == 0) maxWidth = faceW - 2 * 2;

    if(valueVisible) {
        boxX = W / 2 - maxWidth / 2;
        if(isVert)
            boxY = H - fontHeight - 3 * 2;
        else
            boxY = H - fontHeight - 2 * 2 - 2;
        boxW = maxWidth;
        boxH = fontHeight;
    } else {
        /* Original Xc BarGraph still reserves the hidden value box y at
           height - 2*shade_depth; bar geometry depends on it. */
        boxX = 0;
        boxY = H - 2 * 2;
        boxW = 0;
        boxH = 0;
    }

    if(labelStr && labelStr[0] && strcmp(labelStr, " ") != 0) {
        lblX = W / 2 - medmTextWidth(fontIdx, labelStr) / 2;
        lblY = faceY + ascent + 1;
    } else {
        lblX = faceX;
        lblY = faceY;
    }

    if(decorations) {
        if(isVert) {
            barX = faceX + (numSeg > 0 ? maxWidth + faceW / 32 : 0) + 2 * 2;
            barY = lblY + descent + 2 * 2;
            barW = MAX(0, faceW - barX - 2);
            barH = boxY - barY - (valueVisible ? fontHeight - descent : 2 * 2);
        } else {
            barX = faceX + faceW / 16 + 2;
            barY = lblY + (numSeg > 0 ? fontHeight / 2 + faceH / 8 + 1 : 0)
                   + 2 * 2;
            barW = (9 * faceW) / 10 - 2 * 2;
            barH = MAX(1, boxY - barY - (valueVisible ? fontHeight : 0) - 2);
        }
    } else {
        barX = 0;
        barY = 0;
        barW = faceW;
        barH = faceH;
    }
    if(barW < 0) barW = 0;

    if(isVert) {
        sx1 = barX - 2 - faceW / 32;
        sy1 = barY;
        sx2 = sx1;
        sy2 = barY + barH;
    } else {
        sx1 = barX;
        sy1 = barY - 2 - faceH / 32;
        sx2 = barX + barW;
        sy2 = sy1;
    }

    if(numSeg > 0) {
        int spacing;
        if(isVert) {
            segLen = faceW / 16;
            spacing = barH / (numSeg + 1);
            for(j = 0; j < numSeg; j++) {
                segX[j] = sx1 - segLen;
                segY[j] = sy1 + (j + 1) * spacing;
            }
        } else {
            segLen = faceH / 16;
            spacing = barW / (numSeg + 1);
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
    if(decorations) {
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
            if(!reversed) {
                medmDrawText(cr, fontIdx, maxValX, maxValY, upper, textFg);
                medmDrawText(cr, fontIdx, minValX, minValY, lower, textFg);
            } else {
                medmDrawText(cr, fontIdx, maxValX, maxValY, lower, textFg);
                medmDrawText(cr, fontIdx, minValX, minValY, upper, textFg);
            }
        }
        cairo_restore(cr);

        medmDrawBevel(cr, barX - 2, barY - 2, barW + 4, barH + 4, False, bg);
        if(valueVisible) {
            medmDrawBevel(cr, boxX - 2, boxY - 2, boxW + 4, boxH + 4,
                          False, bg);
        }
    }

    /* Draw_display */
    monitorFillRect(cr, barX, barY, barW, barH, bg);
    {
        int len = isVert ? barH : barW;
        int mid = len / 2;
        int d, x = barX, y = barY, w = barW, h = barH;
        float valf = (float)value;
        float lof = (float)dlBar->limits.lopr;
        float hif = (float)dlBar->limits.hopr;
        float dim = monitorCorrelateF(valf - lof, hif - lof, (float)len);
        d = (int)(dim + .49);
        if(d < 0) d = 0;
        if(d > len) d = len;
        if(dlBar->fillmod == FROM_CENTER) {
            if(isVert) {
                if(d > mid) {
                    y = reversed ? barY + mid : barY + len - d;
                    h = d - mid;
                } else {
                    y = reversed ? barY + d : barY + mid;
                    h = mid - d;
                }
            } else {
                if(d > mid) {
                    x = reversed ? barX + len - d : barX + mid;
                    w = d - mid;
                } else {
                    x = reversed ? barX + mid : barX + d;
                    w = mid - d;
                }
            }
        } else {
            if(isVert) {
                y = reversed ? barY : barY + len - d;
                h = d;
            } else {
                x = reversed ? barX + len - d : barX;
                w = d;
            }
        }
        if(w > 0 && h > 0) monitorFillRect(cr, x, y, w, h, featureFg);
    }
    if(decorations && valueVisible) {
        monitorFormatValue(value, dlBar->limits.prec, valStr, sizeof(valStr));
        monitorDrawValueText(cr, fontIdx, boxX, boxY, boxW, boxH, valStr);
    }
    cairo_restore(cr);
}

DlElement *createDlBar(DlElement *p)
{
    DlBar *dlBar;
    DlElement *dlElement;

    dlBar = (DlBar *)malloc(sizeof(DlBar));
    if(!dlBar) return 0;
    if(p) {
	*dlBar = *p->structure.bar;
    } else {
	objectAttributeInit(&(dlBar->object));
	monitorAttributeInit(&(dlBar->monitor));
	limitsAttributeInit(&(dlBar->limits));
	dlBar->label = LABEL_NONE;
	dlBar->clrmod = STATIC;
	dlBar->direction = RIGHT;
	dlBar->fillmod = FROM_EDGE;
    }

    if(!(dlElement = createDlElement(DL_Bar,
      (XtPointer)      dlBar,
      &barDlDispatchTable))) {
	free(dlBar);
    }
    return(dlElement);
}

DlElement *parseBar(DisplayInfo *displayInfo)
{
    char token[MAX_TOKEN_LENGTH];
    TOKEN tokenType;
    int nestingLevel = 0;
    DlBar *dlBar;
    DlElement *dlElement = createDlBar(NULL);

    if(!dlElement) return 0;
    dlBar = dlElement->structure.bar;

    do {
	switch( (tokenType=getToken(displayInfo,token)) ) {
	case T_WORD:
	    if(!strcmp(token,"object")) {
		parseObject(displayInfo,&(dlBar->object));
	    } else if(!strcmp(token,"monitor")) {
		parseMonitor(displayInfo,&(dlBar->monitor));
	    } else if(!strcmp(token,"label")) {
		getToken(displayInfo,token);
		getToken(displayInfo,token);
		if(!strcmp(token,"none"))
		  dlBar->label = LABEL_NONE;
		else if(!strcmp(token,"no decorations"))
		  dlBar->label = NO_DECORATIONS;
		else if(!strcmp(token,"outline"))
		  dlBar->label = OUTLINE;
		else if(!strcmp(token,"limits"))
		  dlBar->label = LIMITS;
		else
		  if(!strcmp(token,"channel"))
		    dlBar->label = CHANNEL;
	    } else if(!strcmp(token,"clrmod")) {
		getToken(displayInfo,token);
		getToken(displayInfo,token);
		if(!strcmp(token,"static"))
		  dlBar->clrmod = STATIC;
		else if(!strcmp(token,"alarm"))
		  dlBar->clrmod = ALARM;
		else if(!strcmp(token,"discrete"))
		  dlBar->clrmod = DISCRETE;
	    } else if(!strcmp(token,"direction")) {
		getToken(displayInfo,token);
		getToken(displayInfo,token);
		if(!strcmp(token,"up"))
		  dlBar->direction = UP;
		else if(!strcmp(token,"right"))
		  dlBar->direction = RIGHT;
		else if(!strcmp(token,"down"))
		  dlBar->direction = DOWN;
		else if(!strcmp(token,"left"))
		  dlBar->direction = LEFT;
	    } else if(!strcmp(token,"fillmod")) {
		getToken(displayInfo,token);
		getToken(displayInfo,token);
		if(!strcmp(token,"from edge"))
		  dlBar->fillmod = FROM_EDGE;
		else if(!strcmp(token,"from center"))
		  dlBar->fillmod = FROM_CENTER;
	    } else if(!strcmp(token,"limits")) {
	      parseLimits(displayInfo,&(dlBar->limits));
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

void writeDlBar(FILE *stream, DlElement *dlElement, int level)
{
    int i;
    char indent[16];
    DlBar *dlBar = dlElement->structure.bar;

    for(i = 0;  i < level; i++) indent[i] = '\t';
    indent[i] = '\0';

    fprintf(stream,"\n%sbar {",indent);
    writeDlObject(stream,&(dlBar->object),level+1);
    writeDlMonitor(stream,&(dlBar->monitor),level+1);
    if(dlBar->label != LABEL_NONE)
      fprintf(stream,"\n%s\tlabel=\"%s\"",indent,
        stringValueTable[dlBar->label]);
    if(dlBar->clrmod != STATIC)
      fprintf(stream,"\n%s\tclrmod=\"%s\"",indent,
        stringValueTable[dlBar->clrmod]);
#ifdef SUPPORT_0201XX_FILE_FORMAT
    if(dlBar->direction != RIGHT)
      fprintf(stream,"\n%s\tdirection=\"%s\"",indent,
        stringValueTable[dlBar->direction]);
#else
    if((dlBar->direction != RIGHT) || (!MedmUseNewFileFormat))
      fprintf(stream,"\n%s\tdirection=\"%s\"",indent,
        stringValueTable[dlBar->direction]);
#endif
    if(dlBar->fillmod != FROM_EDGE)
      fprintf(stream,"\n%s\tfillmod=\"%s\"",indent,
        stringValueTable[dlBar->fillmod]);
    writeDlLimits(stream,&(dlBar->limits),level+1);
    fprintf(stream,"\n%s}",indent);
}

static void barInheritValues(ResourceBundle *pRCB, DlElement *p)
{
    DlBar *dlBar = p->structure.bar;
    medmGetValues(pRCB,
      RDBK_RC,       &(dlBar->monitor.rdbk),
      CLR_RC,        &(dlBar->monitor.clr),
      BCLR_RC,       &(dlBar->monitor.bclr),
      LABEL_RC,      &(dlBar->label),
      DIRECTION_RC,  &(dlBar->direction),
      CLRMOD_RC,     &(dlBar->clrmod),
      FILLMOD_RC,    &(dlBar->fillmod),
      LIMITS_RC,     &(dlBar->limits),
      -1);
}

static void barGetLimits(DlElement *pE, DlLimits **ppL, char **pN)
{
    DlBar *dlBar = pE->structure.bar;
    *(ppL) = &(dlBar->limits);
    *(pN) = dlBar->monitor.rdbk;
}

static void barGetValues(ResourceBundle *pRCB, DlElement *p)
{
    DlBar *dlBar = p->structure.bar;
    medmGetValues(pRCB,
      X_RC,          &(dlBar->object.x),
      Y_RC,          &(dlBar->object.y),
      WIDTH_RC,      &(dlBar->object.width),
      HEIGHT_RC,     &(dlBar->object.height),
      RDBK_RC,       &(dlBar->monitor.rdbk),
      CLR_RC,        &(dlBar->monitor.clr),
      BCLR_RC,       &(dlBar->monitor.bclr),
      LABEL_RC,      &(dlBar->label),
      DIRECTION_RC,  &(dlBar->direction),
      CLRMOD_RC,     &(dlBar->clrmod),
      FILLMOD_RC,    &(dlBar->fillmod),
      LIMITS_RC,     &(dlBar->limits),
      -1);
}

static void barSetBackgroundColor(ResourceBundle *pRCB, DlElement *p)
{
    DlBar *dlBar = p->structure.bar;
    medmGetValues(pRCB, BCLR_RC, &(dlBar->monitor.bclr), -1);
}

static void barSetForegroundColor(ResourceBundle *pRCB, DlElement *p)
{
    DlBar *dlBar = p->structure.bar;
    medmGetValues(pRCB, CLR_RC, &(dlBar->monitor.clr), -1);
}

