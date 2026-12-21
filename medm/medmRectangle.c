/*************************************************************************\
* Copyright (c) 2002 The University of Chicago, as Operator of Argonne
* National Laboratory.
* Copyright (c) 2002 The Regents of the University of California, as
* Operator of Los Alamos National Laboratory.
* This file is distributed subject to a Software License Agreement found
* in the file LICENSE that is included with this distribution.
\*************************************************************************/
/*****************************************************************************
 *
 *     Original Author : Mark Anderson
 *     Second Author   : Frederick Vong
 *     Third Author    : Kenneth Evans, Jr.
 *
 *****************************************************************************
*/

#include "medm.h"

typedef struct _MedmRectangle {
    DlElement        *dlElement;
    Record           **records;
    DisplayInfo      *displayInfo;
} MedmRectangle;

static void rectangleUpdateValueCb(XtPointer cd);
static void rectangleDestroy(DisplayInfo *displayInfo, DlElement *dlElement);
static void rectangleCleanup(DlElement *dlElement);
static void rectangleInheritValues(ResourceBundle *pRCB, DlElement *p);
static void rectangleSetForegroundColor(ResourceBundle *pRCB, DlElement *p);
static void rectangleGetValues(ResourceBundle *pRCB, DlElement *p);
static void rectangleDrawElement(DisplayInfo *displayInfo, DlElement *dlElement,
                                 cairo_t *cr);

static DlDispatchTable rectangleDlDispatchTable = {
    createDlRectangle,
    rectangleDestroy,
    executeDlRectangle,
    hideDlRectangle,
    writeDlRectangle,
    NULL,
    rectangleGetValues,
    rectangleInheritValues,
    NULL,
    rectangleSetForegroundColor,
    genericMove,
    genericScale,
    genericOrient,
    NULL,
    rectangleCleanup,
    rectangleDrawElement
};

static void rectangleUpdateValueCb(XtPointer cd)
{
    Record *pR = (Record *)cd;
    MedmRectangle *pr = (MedmRectangle *)pR->clientData;
    if(pr && pr->displayInfo) {
        medmRequestRedraw(pr->displayInfo);
    }
}

static void drawRectangleShape(cairo_t *cr, DlRectangle *dlRectangle,
                               Pixel color)
{
    double lineWidth;
    double lw;

    medmSetSourcePixel(cr, color);
    if(dlRectangle->attr.fill == F_SOLID) {
        cairo_rectangle(cr,
            dlRectangle->object.x, dlRectangle->object.y,
            (double)dlRectangle->object.width,
            (double)dlRectangle->object.height);
        cairo_fill(cr);
    } else if(dlRectangle->attr.fill == F_OUTLINE) {
        lineWidth = (dlRectangle->attr.width + 1) / 2;
        lw = dlRectangle->attr.width > 0 ? dlRectangle->attr.width : 1;
        cairo_set_line_width(cr, lw);
        cairo_set_line_cap(cr, CAIRO_LINE_CAP_BUTT);
        cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
        if(dlRectangle->attr.style == DASH) {
            double dashes[2] = {4.0, 4.0};
            cairo_set_dash(cr, dashes, 2, 0);
        } else {
            cairo_set_dash(cr, NULL, 0, 0);
        }
        cairo_rectangle(cr,
            dlRectangle->object.x + lineWidth,
            dlRectangle->object.y + lineWidth,
            (double)dlRectangle->object.width - 2 * lineWidth,
            (double)dlRectangle->object.height - 2 * lineWidth);
        cairo_stroke(cr);
    }
}

void executeDlRectangle(DisplayInfo *displayInfo, DlElement *dlElement)
{
    DlRectangle *dlRectangle;

    if(!displayInfo || !dlElement) return;
    dlRectangle = dlElement->structure.rectangle;

  /* Don't do anything if the element is hidden */
    if(dlElement->hidden) return;

    if(displayInfo->traversalMode == DL_EXECUTE &&
      *dlRectangle->dynAttr.chan[0]) {
	MedmRectangle *pr;

	if(dlElement->data) {
	    pr = (MedmRectangle *)dlElement->data;
            pr->displayInfo = displayInfo;
	} else {
	    pr = (MedmRectangle *)calloc(1, sizeof(MedmRectangle));
	    if(pr == NULL) {
		medmPrintf(1,"\nexecuteDlRectangle: Memory allocation error\n");
		return;
	    }
	    dlElement->data = (void *)pr;
	    dlElement->updateType = DYNAMIC_GRAPHIC;
	    pr->displayInfo = displayInfo;
	    pr->dlElement = dlElement;
	    if(!isStaticDynamic(&dlRectangle->dynAttr, True)) {
		pr->records = medmAllocateDynamicRecords(&dlRectangle->dynAttr,
		  rectangleUpdateValueCb, NULL, (XtPointer)pr);
		calcPostfix(&dlRectangle->dynAttr);
		setDynamicAttrMonitorFlags(&dlRectangle->dynAttr, pr->records);
	    }
	}
    } else {
	dlElement->updateType = STATIC_GRAPHIC;
    }
    medmRequestRedraw(displayInfo);
}

void hideDlRectangle(DisplayInfo *displayInfo, DlElement *dlElement)
{
    hideDrawnElement(displayInfo, dlElement);
}

static void rectangleDrawElement(DisplayInfo *displayInfo,
                                 DlElement *dlElement, cairo_t *cr)
{
    DlRectangle *dlRectangle;
    MedmRectangle *pr;
    Record *pRec;
    Pixel color;

    if(!displayInfo || !dlElement || !cr || dlElement->hidden) return;
    dlRectangle = dlElement->structure.rectangle;
    pr = (MedmRectangle *)dlElement->data;

    if(pr && pr->records) {
        pRec = pr->records[0];
        if(isConnected(pr->records)) {
            switch(dlRectangle->dynAttr.clr) {
            case ALARM:
                color = pRec ? alarmColor(pRec->severity) : MEDM_RGB(255,0,0);
                break;
            case STATIC:
            case DISCRETE:
            default:
                color = displayInfo->colormap ?
                    displayInfo->colormap[dlRectangle->attr.clr] :
                    MEDM_RGB(0,0,0);
                break;
            }
            if(calcVisibility(&dlRectangle->dynAttr, pr->records)) {
                drawRectangleShape(cr, dlRectangle, color);
            }
            if(pRec && !pRec->readAccess) {
                cairo_set_source_rgb(cr, 0, 0, 0);
                cairo_rectangle(cr,
                    dlRectangle->object.x, dlRectangle->object.y,
                    dlRectangle->object.width, dlRectangle->object.height);
                cairo_fill(cr);
            }
        } else if(isStaticDynamic(&dlRectangle->dynAttr, True)) {
            color = displayInfo->colormap ?
                displayInfo->colormap[dlRectangle->attr.clr] :
                MEDM_RGB(0,0,0);
            drawRectangleShape(cr, dlRectangle, color);
        } else {
            drawRectangleShape(cr, dlRectangle, MEDM_RGB(255,255,255));
        }
        return;
    }

    /* Static graphic */
    color = displayInfo->colormap ?
        displayInfo->colormap[dlRectangle->attr.clr] :
        MEDM_RGB(0,0,0);
    drawRectangleShape(cr, dlRectangle, color);
}

static void rectangleCleanup(DlElement *dlElement)
{
    MedmRectangle *pr;

    if(!dlElement) return;
    pr = (MedmRectangle *)dlElement->data;
    if(pr) {
	if(pr->records) {
	    int i;
	    for(i = 0; i < MAX_CALC_RECORDS; i++) {
		if(pr->records[i]) medmDestroyRecord(pr->records[i]);
	    }
	    free((char *)pr->records);
	}
	dlElement->data = NULL;
	free((char *)pr);
    }
    dlElement->widget = NULL;
}

static void rectangleDestroy(DisplayInfo *displayInfo, DlElement *dlElement)
{
    DlRectangle *dlRectangle;

    if(!dlElement) return;
    dlRectangle = dlElement->structure.rectangle;
    rectangleCleanup(dlElement);
    free((char *)dlRectangle);
    destroyDlElement(displayInfo, dlElement);
}

DlElement *createDlRectangle(DlElement *p)
{
    DlRectangle *dlRectangle;
    DlElement *dlElement;

    dlRectangle = (DlRectangle *)malloc(sizeof(DlRectangle));
    if(!dlRectangle) return 0;
    if(p) {
	*dlRectangle = *p->structure.rectangle;
    } else {
	objectAttributeInit(&(dlRectangle->object));
	basicAttributeInit(&(dlRectangle->attr));
	dynamicAttributeInit(&(dlRectangle->dynAttr));
    }

    if(!(dlElement = createDlElement(DL_Rectangle,
      (XtPointer)dlRectangle,
      &rectangleDlDispatchTable))) {
	free(dlRectangle);
    }

    return(dlElement);
}

DlElement *parseRectangle(DisplayInfo *displayInfo)
{
    char token[MAX_TOKEN_LENGTH];
    TOKEN tokenType;
    int nestingLevel = 0;
    DlRectangle *dlRectangle;
    DlElement *dlElement = createDlRectangle(NULL);

    if(!dlElement) return 0;
    dlRectangle = dlElement->structure.rectangle;
    do {
	switch( (tokenType=getToken(displayInfo,token)) ) {
	case T_WORD:
	    if(!strcmp(token,"object"))
	      parseObject(displayInfo,&(dlRectangle->object));
	    else if(!strcmp(token,"basic attribute"))
	      parseBasicAttribute(displayInfo,&(dlRectangle->attr));
	    else if(!strcmp(token,"dynamic attribute"))
	      parseDynamicAttribute(displayInfo,&(dlRectangle->dynAttr));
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

void writeDlRectangle(FILE *stream, DlElement *dlElement, int level)
{
    char indent[16];
    DlRectangle *dlRectangle = dlElement->structure.rectangle;

    memset(indent,'\t',level);
    indent[level] = '\0';

#ifdef SUPPORT_0201XX_FILE_FORMAT
    if(MedmUseNewFileFormat) {
#endif
  	fprintf(stream,"\n%srectangle {",indent);
  	writeDlObject(stream,&(dlRectangle->object),level+1);
  	writeDlBasicAttribute(stream,&(dlRectangle->attr),level+1);
  	writeDlDynamicAttribute(stream,&(dlRectangle->dynAttr),level+1);
  	fprintf(stream,"\n%s}",indent);
#ifdef SUPPORT_0201XX_FILE_FORMAT
    } else {
  	writeDlBasicAttribute(stream,&(dlRectangle->attr),level);
  	writeDlDynamicAttribute(stream,&(dlRectangle->dynAttr),level);
  	fprintf(stream,"\n%srectangle {",indent);
  	writeDlObject(stream,&(dlRectangle->object),level+1);
  	fprintf(stream,"\n%s}",indent);
    }
#endif
}

static void rectangleInheritValues(ResourceBundle *pRCB, DlElement *p)
{
    DlRectangle *dlRectangle = p->structure.rectangle;
    medmGetValues(pRCB,
      CLR_RC,        &(dlRectangle->attr.clr),
      STYLE_RC,      &(dlRectangle->attr.style),
      FILL_RC,       &(dlRectangle->attr.fill),
      LINEWIDTH_RC,  &(dlRectangle->attr.width),
      CLRMOD_RC,     &(dlRectangle->dynAttr.clr),
      VIS_RC,        &(dlRectangle->dynAttr.vis),
      VIS_CALC_RC,   &(dlRectangle->dynAttr.calc),
      CHAN_A_RC,     &(dlRectangle->dynAttr.chan[0]),
      CHAN_B_RC,     &(dlRectangle->dynAttr.chan[1]),
      CHAN_C_RC,     &(dlRectangle->dynAttr.chan[2]),
      CHAN_D_RC,     &(dlRectangle->dynAttr.chan[3]),
      -1);
}

static void rectangleGetValues(ResourceBundle *pRCB, DlElement *p)
{
    DlRectangle *dlRectangle = p->structure.rectangle;
    medmGetValues(pRCB,
      X_RC,          &(dlRectangle->object.x),
      Y_RC,          &(dlRectangle->object.y),
      WIDTH_RC,      &(dlRectangle->object.width),
      HEIGHT_RC,     &(dlRectangle->object.height),
      CLR_RC,        &(dlRectangle->attr.clr),
      STYLE_RC,      &(dlRectangle->attr.style),
      FILL_RC,       &(dlRectangle->attr.fill),
      LINEWIDTH_RC,  &(dlRectangle->attr.width),
      CLRMOD_RC,     &(dlRectangle->dynAttr.clr),
      VIS_RC,        &(dlRectangle->dynAttr.vis),
      VIS_CALC_RC,   &(dlRectangle->dynAttr.calc),
      CHAN_A_RC,     &(dlRectangle->dynAttr.chan[0]),
      CHAN_B_RC,     &(dlRectangle->dynAttr.chan[1]),
      CHAN_C_RC,     &(dlRectangle->dynAttr.chan[2]),
      CHAN_D_RC,     &(dlRectangle->dynAttr.chan[3]),
      -1);
}

static void rectangleSetForegroundColor(ResourceBundle *pRCB, DlElement *p)
{
    DlRectangle *dlRectangle = p->structure.rectangle;
    medmGetValues(pRCB,
      CLR_RC,        &(dlRectangle->attr.clr),
      -1);
}
