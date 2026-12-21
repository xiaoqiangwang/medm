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
 * GTK4/Cairo Byte monitor (original medmByte.c filename).
 */

#include "medm.h"
#include <float.h>

static DlDispatchTable byteDlDispatchTableGtk;

/* ================================================================== */
/* Byte monitor                                                       */
/* ================================================================== */
typedef struct _MedmByte {
    DlElement        *dlElement;
    Record           *record;
    DisplayInfo      *displayInfo;
} MedmByte;

static void byteUpdateValueCb(XtPointer cd)
{
    Record *pR = (Record *)cd;
    MedmByte *pb = (MedmByte *)pR->clientData;
    if(pb && pb->displayInfo) medmRequestRedraw(pb->displayInfo);
}

static void byteCleanup(DlElement *dlElement)
{
    MedmByte *pb;

    if(!dlElement) return;
    pb = (MedmByte *)dlElement->data;
    if(pb) {
        if(pb->record) medmDestroyRecord(pb->record);
        dlElement->data = NULL;
        free((char *)pb);
    }
    dlElement->widget = NULL;
}

static void byteDestroy(DisplayInfo *displayInfo, DlElement *dlElement)
{
    DlByte *dlByte;

    if(!dlElement) return;
    dlByte = dlElement->structure.byte;
    byteCleanup(dlElement);
    free((char *)dlByte);
    destroyDlElement(displayInfo, dlElement);
}

static void byteFillRect(cairo_t *cr, int x, int y, int w, int h, Pixel color)
{
    if(w <= 0 || h <= 0) return;
    cairo_save(cr);
    cairo_set_antialias(cr, CAIRO_ANTIALIAS_NONE);
    medmSetSourcePixel(cr, color);
    cairo_rectangle(cr, x, y, w, h);
    cairo_fill(cr);
    cairo_restore(cr);
}

static void byteDrawElement(DisplayInfo *displayInfo, DlElement *dlElement,
                            cairo_t *cr)
{
    DlByte *dlByte;
    MedmByte *pb;
    DlObject *obj;
    Record *pr;
    Pixel fg, bg;
    int nSeg, iBit, i, isSet;
    Boolean reverse;
    unsigned long iVal = 0;
    double delta;
    int x1, y1, x2, y2, i1, i2, iDelta;
    int width, height;
    Boolean vertical;
    const Pixel black = MEDM_RGB(0, 0, 0);

    if(!displayInfo || !dlElement || !cr || dlElement->hidden) return;
    dlByte = dlElement->structure.byte;
    pb = (MedmByte *)dlElement->data;
    obj = &dlByte->object;
    pr = pb ? pb->record : NULL;

    fg = displayInfo->colormap ? displayInfo->colormap[dlByte->monitor.clr] :
        MEDM_RGB(0,0,0);
    bg = displayInfo->colormap ? displayInfo->colormap[dlByte->monitor.bclr] :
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
        if(dlByte->clrmod == ALARM) {
            pr->monitorSeverityChanged = True;
            fg = alarmColor(pr->severity);
        }
        iVal = (unsigned long)(long)(unsigned long)pr->value;
    }

    vertical = (dlByte->direction == DOWN || dlByte->direction == UP);
    if(dlByte->ebit > dlByte->sbit) {
        reverse = True;
        nSeg = dlByte->ebit - dlByte->sbit + 1;
    } else {
        reverse = False;
        nSeg = dlByte->sbit - dlByte->ebit + 1;
    }
    if(nSeg < 1) nSeg = 1;

    width = (int)obj->width;
    height = (int)obj->height;

    /* Xc Byte is a child widget; draw with exact Xc local coordinates. */
    cairo_save(cr);
    cairo_translate(cr, obj->x, obj->y);
    cairo_rectangle(cr, 0, 0, width, height);
    cairo_clip(cr);

    if((!vertical && (width <= nSeg + 1 || height <= 3)) ||
       (vertical && (height <= nSeg + 1 || width <= 3))) {
        byteFillRect(cr, 1, 1, width, height, black);
        cairo_restore(cr);
        return;
    }

    /* Xc Byte Resize sets face to (0,0,width,height). */
    x1 = 1;
    y1 = 1;
    x2 = width - 1;
    y2 = height - 1;

    /* Fill the background exactly like XFillRectangle(x1,y1,width,height),
       clipped to the widget window. */
    byteFillRect(cr, x1, y1, width, height, bg);

    if(vertical) {
        i1 = 0;
        delta = (double)(height - 1) / (double)nSeg;
        for(i = 0; i < nSeg; i++) {
            i2 = (int)((i + 1) * delta + 0.5);
            if(i2 > height) i2 = height;
            iBit = reverse ? dlByte->sbit + i : dlByte->sbit - i;
            isSet = (iBit >= 0 && iBit < 32) ?
                (int)((iVal >> iBit) & 1UL) : 0;
            iDelta = i2 - i1 - 1;
            if(isSet && iDelta > 0) {
                byteFillRect(cr, x1, i1 + 1, width - 2, iDelta, fg);
            }
            if(i < nSeg - 1) {
                byteFillRect(cr, x1, i2, x2 - x1 + 1, 1, black);
            }
            i1 = i2;
        }
    } else {
        i1 = 0;
        delta = (double)(width - 1) / (double)nSeg;
        for(i = 0; i < nSeg; i++) {
            i2 = (int)((i + 1) * delta + 0.5);
            if(i2 > width) i2 = width;
            iBit = reverse ? dlByte->sbit + i : dlByte->sbit - i;
            isSet = (iBit >= 0 && iBit < 32) ?
                (int)((iVal >> iBit) & 1UL) : 0;
            iDelta = i2 - i1 - 1;
            if(isSet && iDelta > 0) {
                byteFillRect(cr, i1 + 1, y1, iDelta, height - 2, fg);
            }
            if(i < nSeg - 1) {
                byteFillRect(cr, i2, y1, 1, y2 - y1 + 1, black);
            }
            i1 = i2;
        }
    }

    /* Border: XDrawRectangle(0, 0, x2, y2) where x2=width-1,y2=height-1. */
    byteFillRect(cr, 0, 0, x2 + 1, 1, black);
    byteFillRect(cr, 0, y2, x2 + 1, 1, black);
    byteFillRect(cr, 0, 0, 1, y2 + 1, black);
    byteFillRect(cr, x2, 0, 1, y2 + 1, black);

    cairo_restore(cr);
}

void executeDlByte(DisplayInfo *displayInfo, DlElement *dlElement)
{
    DlByte *dlByte;
    MedmByte *pb;

    if(!displayInfo || !dlElement) return;
    dlByte = dlElement->structure.byte;
    if(dlElement->hidden) return;

    if(displayInfo->traversalMode == DL_EXECUTE) {
        if(dlElement->data) {
            pb = (MedmByte *)dlElement->data;
            pb->displayInfo = displayInfo;
        } else {
            pb = (MedmByte *)calloc(1, sizeof(MedmByte));
            if(!pb) return;
            dlElement->data = (void *)pb;
            pb->dlElement = dlElement;
            pb->displayInfo = displayInfo;
            pb->record = medmAllocateRecord(dlByte->monitor.rdbk,
                byteUpdateValueCb, NULL, (XtPointer)pb);
        }
        dlElement->updateType = DYNAMIC_GRAPHIC;
    } else {
        dlElement->updateType = STATIC_GRAPHIC;
    }
    medmRequestRedraw(displayInfo);
}

void hideDlByte(DisplayInfo *displayInfo, DlElement *dlElement)
{
    hideWidgetElement(displayInfo, dlElement);
}

DlElement *createDlByte(DlElement *p)
{
    DlByte *dlByte;
    DlElement *dlElement;

    dlByte = (DlByte *)malloc(sizeof(DlByte));
    if(!dlByte) return 0;
    if(p) {
	*dlByte = *p->structure.byte;
    } else {
	objectAttributeInit(&(dlByte->object));
	monitorAttributeInit(&(dlByte->monitor));
	dlByte->clrmod = STATIC;
	dlByte->direction = RIGHT;
	dlByte->sbit = 15;
	dlByte->ebit = 0;
    }
    if(!(dlElement = createDlElement(DL_Byte, (XtPointer)dlByte,
      &byteDlDispatchTableGtk))) {
	free(dlByte);
    }
    return(dlElement);
}

DlElement *parseByte(DisplayInfo *displayInfo)
{
    char token[MAX_TOKEN_LENGTH];
    TOKEN tokenType;
    int nestingLevel = 0;
    DlByte *dlByte;
    DlElement *dlElement = createDlByte(NULL);

    if(!dlElement) return 0;
    dlByte = dlElement->structure.byte;

    do {
	switch( (tokenType=getToken(displayInfo,token)) ) {
	case T_WORD:
	    if(!strcmp(token,"object"))
	      parseObject(displayInfo,&(dlByte->object));
	    else if(!strcmp(token,"monitor"))
	      parseMonitor(displayInfo,&(dlByte->monitor));
	    else if(!strcmp(token,"clrmod")) {
		getToken(displayInfo,token); getToken(displayInfo,token);
		if(!strcmp(token,"static"))       dlByte->clrmod = STATIC;
		else if(!strcmp(token,"alarm"))   dlByte->clrmod = ALARM;
		else if(!strcmp(token,"discrete"))dlByte->clrmod = DISCRETE;
	    } else if(!strcmp(token,"direction")) {
		getToken(displayInfo,token); getToken(displayInfo,token);
		if(!strcmp(token,"up")) dlByte->direction = UP;
		else if(!strcmp(token,"right")) dlByte->direction = RIGHT;
		else if(!strcmp(token,"down")) dlByte->direction = DOWN;
		else if(!strcmp(token,"left")) dlByte->direction = LEFT;
	    } else if(!strcmp(token,"sbit")) {
		getToken(displayInfo,token); getToken(displayInfo,token);
		dlByte->sbit = atoi(token);
	    } else if(!strcmp(token,"ebit")) {
		getToken(displayInfo,token); getToken(displayInfo,token);
		dlByte->ebit = atoi(token);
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

void writeDlByte(FILE *stream, DlElement *dlElement, int level)
{
    int i;
    char indent[16];
    DlByte *dlByte = dlElement->structure.byte;

    for(i = 0;  i < level; i++) indent[i] = '\t';
    indent[i] = '\0';
    fprintf(stream,"\n%sbyte {",indent);
    writeDlObject(stream,&(dlByte->object),level+1);
    writeDlMonitor(stream,&(dlByte->monitor),level+1);
    if(dlByte->clrmod != STATIC)
      fprintf(stream,"\n%s\tclrmod=\"%s\"",indent,
        stringValueTable[dlByte->clrmod]);
    if(dlByte->direction != RIGHT)
      fprintf(stream,"\n%s\tdirection=\"%s\"",indent,
        stringValueTable[dlByte->direction]);
    if(dlByte->sbit != 15)
      fprintf(stream,"\n%s\tsbit=%d",indent,dlByte->sbit);
    if(dlByte->ebit != 0)
      fprintf(stream,"\n%s\tebit=%d",indent,dlByte->ebit);
    fprintf(stream,"\n%s}",indent);
}

static void byteInheritValues(ResourceBundle *pRCB, DlElement *p)
{
    DlByte *dlByte = p->structure.byte;
    medmGetValues(pRCB,
      RDBK_RC,       &(dlByte->monitor.rdbk),
      CLR_RC,        &(dlByte->monitor.clr),
      BCLR_RC,       &(dlByte->monitor.bclr),
      DIRECTION_RC,  &(dlByte->direction),
      CLRMOD_RC,     &(dlByte->clrmod),
      SBIT_RC,       &(dlByte->sbit),
      EBIT_RC,       &(dlByte->ebit),
      -1);
}

static void byteGetValues(ResourceBundle *pRCB, DlElement *p)
{
    DlByte *dlByte = p->structure.byte;
    medmGetValues(pRCB,
      X_RC,          &(dlByte->object.x),
      Y_RC,          &(dlByte->object.y),
      WIDTH_RC,      &(dlByte->object.width),
      HEIGHT_RC,     &(dlByte->object.height),
      RDBK_RC,       &(dlByte->monitor.rdbk),
      CLR_RC,        &(dlByte->monitor.clr),
      BCLR_RC,       &(dlByte->monitor.bclr),
      DIRECTION_RC,  &(dlByte->direction),
      CLRMOD_RC,     &(dlByte->clrmod),
      SBIT_RC,       &(dlByte->sbit),
      EBIT_RC,       &(dlByte->ebit),
      -1);
}

static void byteSetBackgroundColor(ResourceBundle *pRCB, DlElement *p)
{
    DlByte *dlByte = p->structure.byte;
    medmGetValues(pRCB, BCLR_RC, &(dlByte->monitor.bclr), -1);
}

static void byteSetForegroundColor(ResourceBundle *pRCB, DlElement *p)
{
    DlByte *dlByte = p->structure.byte;
    medmGetValues(pRCB, CLR_RC, &(dlByte->monitor.clr), -1);
}

static DlDispatchTable byteDlDispatchTableGtk = {
    createDlByte,
    byteDestroy,
    executeDlByte,
    hideDlByte,
    writeDlByte,
    NULL,
    byteGetValues,
    byteInheritValues,
    byteSetBackgroundColor,
    byteSetForegroundColor,
    genericMove,
    genericScale,
    genericOrient,
    NULL,
    byteCleanup,
    byteDrawElement
};

