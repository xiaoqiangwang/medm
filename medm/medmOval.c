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

typedef struct _MedmOval {
    DlElement        *dlElement;
    Record           **records;
    DisplayInfo      *displayInfo;
} MedmOval;

static void ovalUpdateValueCb(XtPointer cd);
static void ovalDestroy(DisplayInfo *displayInfo, DlElement *dlElement);
static void ovalCleanup(DlElement *dlElement);
static void ovalGetValues(ResourceBundle *pRCB, DlElement *p);
static void ovalInheritValues(ResourceBundle *pRCB, DlElement *p);
static void ovalSetForegroundColor(ResourceBundle *pRCB, DlElement *p);
static void ovalDrawElement(DisplayInfo *displayInfo, DlElement *dlElement,
                            cairo_t *cr);

static DlDispatchTable ovalDlDispatchTable = {
    createDlOval,
    ovalDestroy,
    executeDlOval,
    hideDlOval,
    writeDlOval,
    NULL,
    ovalGetValues,
    ovalInheritValues,
    NULL,
    ovalSetForegroundColor,
    genericMove,
    genericScale,
    genericOrient,
    NULL,
    ovalCleanup,
    ovalDrawElement
};

static void ovalUpdateValueCb(XtPointer cd)
{
    Record *pR = (Record *)cd;
    MedmOval *po = (MedmOval *)pR->clientData;
    if(po && po->displayInfo) medmRequestRedraw(po->displayInfo);
}

static void drawOvalShape(cairo_t *cr, DlOval *dlOval, Pixel color)
{
    double lineWidth;
    double cx, cy, rx, ry;

    medmSetSourcePixel(cr, color);
    if(dlOval->attr.fill == F_SOLID) {
        cx = dlOval->object.x + dlOval->object.width / 2.0;
        cy = dlOval->object.y + dlOval->object.height / 2.0;
        rx = dlOval->object.width / 2.0;
        ry = dlOval->object.height / 2.0;
        if(rx <= 0 || ry <= 0) return;
        cairo_save(cr);
        cairo_translate(cr, cx, cy);
        cairo_scale(cr, rx, ry);
        cairo_arc(cr, 0, 0, 1.0, 0, 2 * M_PI);
        cairo_restore(cr);
        cairo_fill(cr);
    } else if(dlOval->attr.fill == F_OUTLINE) {
        lineWidth = (dlOval->attr.width + 1) / 2;
        rx = (dlOval->object.width - 2 * lineWidth) / 2.0;
        ry = (dlOval->object.height - 2 * lineWidth) / 2.0;
        if(rx <= 0 || ry <= 0) return;
        cx = dlOval->object.x + lineWidth + rx;
        cy = dlOval->object.y + lineWidth + ry;
        cairo_save(cr);
        cairo_translate(cr, cx, cy);
        cairo_scale(cr, rx, ry);
        cairo_arc(cr, 0, 0, 1.0, 0, 2 * M_PI);
        cairo_restore(cr);
        cairo_set_line_width(cr,
            dlOval->attr.width > 0 ? dlOval->attr.width : 1);
        cairo_set_line_cap(cr, CAIRO_LINE_CAP_BUTT);
        cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
        if(dlOval->attr.style == DASH) {
            double dashes[2] = {4.0, 4.0};
            cairo_set_dash(cr, dashes, 2, 0);
        } else {
            cairo_set_dash(cr, NULL, 0, 0);
        }
        cairo_stroke(cr);
    }
}

void executeDlOval(DisplayInfo *displayInfo, DlElement *dlElement)
{
    DlOval *dlOval;

    if(!displayInfo || !dlElement) return;
    dlOval = dlElement->structure.oval;
    if(dlElement->hidden) return;

    if(displayInfo->traversalMode == DL_EXECUTE &&
      *dlOval->dynAttr.chan[0]) {
	MedmOval *po;

	if(dlElement->data) {
	    po = (MedmOval *)dlElement->data;
            po->displayInfo = displayInfo;
	} else {
	    po = (MedmOval *)calloc(1, sizeof(MedmOval));
	    if(po == NULL) {
		medmPrintf(1,"\nexecuteDlOval: Memory allocation error\n");
		return;
	    }
	    dlElement->data = (void *)po;
	    dlElement->updateType = DYNAMIC_GRAPHIC;
	    po->displayInfo = displayInfo;
	    po->dlElement = dlElement;
	    if(!isStaticDynamic(&dlOval->dynAttr, True)) {
		po->records = medmAllocateDynamicRecords(&dlOval->dynAttr,
		  ovalUpdateValueCb, NULL, (XtPointer)po);
		calcPostfix(&dlOval->dynAttr);
		setDynamicAttrMonitorFlags(&dlOval->dynAttr, po->records);
	    }
	}
    } else {
	dlElement->updateType = STATIC_GRAPHIC;
    }
    medmRequestRedraw(displayInfo);
}

void hideDlOval(DisplayInfo *displayInfo, DlElement *dlElement)
{
    hideDrawnElement(displayInfo, dlElement);
}

static void ovalDrawElement(DisplayInfo *displayInfo, DlElement *dlElement,
                            cairo_t *cr)
{
    DlOval *dlOval;
    MedmOval *po;
    Record *pRec;
    Pixel color;

    if(!displayInfo || !dlElement || !cr || dlElement->hidden) return;
    dlOval = dlElement->structure.oval;
    po = (MedmOval *)dlElement->data;

    if(po && po->records) {
        pRec = po->records[0];
        if(isConnected(po->records)) {
            switch(dlOval->dynAttr.clr) {
            case ALARM:
                color = pRec ? alarmColor(pRec->severity) : MEDM_RGB(255,0,0);
                break;
            case STATIC:
            case DISCRETE:
            default:
                color = displayInfo->colormap ?
                    displayInfo->colormap[dlOval->attr.clr] : MEDM_RGB(0,0,0);
                break;
            }
            if(calcVisibility(&dlOval->dynAttr, po->records)) {
                drawOvalShape(cr, dlOval, color);
            }
            if(pRec && !pRec->readAccess) {
                cairo_set_source_rgb(cr, 0, 0, 0);
                cairo_rectangle(cr,
                    dlOval->object.x, dlOval->object.y,
                    dlOval->object.width, dlOval->object.height);
                cairo_fill(cr);
            }
        } else if(isStaticDynamic(&dlOval->dynAttr, True)) {
            color = displayInfo->colormap ?
                displayInfo->colormap[dlOval->attr.clr] : MEDM_RGB(0,0,0);
            drawOvalShape(cr, dlOval, color);
        } else {
            drawOvalShape(cr, dlOval, MEDM_RGB(255,255,255));
        }
        return;
    }

    color = displayInfo->colormap ?
        displayInfo->colormap[dlOval->attr.clr] : MEDM_RGB(0,0,0);
    drawOvalShape(cr, dlOval, color);
}

static void ovalCleanup(DlElement *dlElement)
{
    MedmOval *po;

    if(!dlElement) return;
    po = (MedmOval *)dlElement->data;
    if(po) {
	if(po->records) {
	    int i;
	    for(i = 0; i < MAX_CALC_RECORDS; i++) {
		if(po->records[i]) medmDestroyRecord(po->records[i]);
	    }
	    free((char *)po->records);
	}
	dlElement->data = NULL;
	free((char *)po);
    }
    dlElement->widget = NULL;
}

static void ovalDestroy(DisplayInfo *displayInfo, DlElement *dlElement)
{
    DlOval *dlOval;

    if(!dlElement) return;
    dlOval = dlElement->structure.oval;
    ovalCleanup(dlElement);
    free((char *)dlOval);
    destroyDlElement(displayInfo, dlElement);
}

DlElement *createDlOval(DlElement *p)
{
    DlOval *dlOval;
    DlElement *dlElement;

    dlOval = (DlOval *)malloc(sizeof(DlOval));
    if(!dlOval) return 0;
    if(p) {
	*dlOval = *p->structure.oval;
    } else {
	objectAttributeInit(&(dlOval->object));
	basicAttributeInit(&(dlOval->attr));
	dynamicAttributeInit(&(dlOval->dynAttr));
    }

    if(!(dlElement = createDlElement(DL_Oval, (XtPointer)dlOval,
      &ovalDlDispatchTable))) {
	free(dlOval);
    }

    return(dlElement);
}

DlElement *parseOval(DisplayInfo *displayInfo)
{
    char token[MAX_TOKEN_LENGTH];
    TOKEN tokenType;
    int nestingLevel = 0;
    DlOval *dlOval;
    DlElement *dlElement = createDlOval(NULL);

    if(!dlElement) return 0;
    dlOval = dlElement->structure.oval;

    do {
	switch( (tokenType=getToken(displayInfo,token)) ) {
	case T_WORD:
	    if(!strcmp(token,"object"))
	      parseObject(displayInfo,&(dlOval->object));
	    else if(!strcmp(token,"basic attribute"))
	      parseBasicAttribute(displayInfo,&(dlOval->attr));
	    else if(!strcmp(token,"dynamic attribute"))
	      parseDynamicAttribute(displayInfo,&(dlOval->dynAttr));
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

void writeDlOval(FILE *stream, DlElement *dlElement, int level)
{
    char indent[16];
    DlOval *dlOval = dlElement->structure.oval;

    memset(indent,'\t',level);
    indent[level] = '\0';

#ifdef SUPPORT_0201XX_FILE_FORMAT
    if(MedmUseNewFileFormat) {
#endif
  	fprintf(stream,"\n%soval {",indent);
  	writeDlObject(stream,&(dlOval->object),level+1);
  	writeDlBasicAttribute(stream,&(dlOval->attr),level+1);
  	writeDlDynamicAttribute(stream,&(dlOval->dynAttr),level+1);
  	fprintf(stream,"\n%s}",indent);
#ifdef SUPPORT_0201XX_FILE_FORMAT
    } else {
  	writeDlBasicAttribute(stream,&(dlOval->attr),level);
  	writeDlDynamicAttribute(stream,&(dlOval->dynAttr),level);
  	fprintf(stream,"\n%soval {",indent);
  	writeDlObject(stream,&(dlOval->object),level+1);
  	fprintf(stream,"\n%s}",indent);
    }
#endif
}

static void ovalInheritValues(ResourceBundle *pRCB, DlElement *p)
{
    DlOval *dlOval = p->structure.oval;
    medmGetValues(pRCB,
      CLR_RC,        &(dlOval->attr.clr),
      STYLE_RC,      &(dlOval->attr.style),
      FILL_RC,       &(dlOval->attr.fill),
      LINEWIDTH_RC,  &(dlOval->attr.width),
      CLRMOD_RC,     &(dlOval->dynAttr.clr),
      VIS_RC,        &(dlOval->dynAttr.vis),
      VIS_CALC_RC,   &(dlOval->dynAttr.calc),
      CHAN_A_RC,     &(dlOval->dynAttr.chan[0]),
      CHAN_B_RC,     &(dlOval->dynAttr.chan[1]),
      CHAN_C_RC,     &(dlOval->dynAttr.chan[2]),
      CHAN_D_RC,     &(dlOval->dynAttr.chan[3]),
      -1);
}

static void ovalGetValues(ResourceBundle *pRCB, DlElement *p)
{
    DlOval *dlOval = p->structure.oval;
    medmGetValues(pRCB,
      X_RC,          &(dlOval->object.x),
      Y_RC,          &(dlOval->object.y),
      WIDTH_RC,      &(dlOval->object.width),
      HEIGHT_RC,     &(dlOval->object.height),
      CLR_RC,        &(dlOval->attr.clr),
      STYLE_RC,      &(dlOval->attr.style),
      FILL_RC,       &(dlOval->attr.fill),
      LINEWIDTH_RC,  &(dlOval->attr.width),
      CLRMOD_RC,     &(dlOval->dynAttr.clr),
      VIS_RC,        &(dlOval->dynAttr.vis),
      VIS_CALC_RC,   &(dlOval->dynAttr.calc),
      CHAN_A_RC,     &(dlOval->dynAttr.chan[0]),
      CHAN_B_RC,     &(dlOval->dynAttr.chan[1]),
      CHAN_C_RC,     &(dlOval->dynAttr.chan[2]),
      CHAN_D_RC,     &(dlOval->dynAttr.chan[3]),
      -1);
}

static void ovalSetForegroundColor(ResourceBundle *pRCB, DlElement *p)
{
    DlOval *dlOval = p->structure.oval;
    medmGetValues(pRCB,
      CLR_RC,        &(dlOval->attr.clr),
      -1);
}
