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

typedef struct _MedmArc {
    DlElement        *dlElement;
    Record           **records;
    DisplayInfo      *displayInfo;
} MedmArc;

static void arcUpdateValueCb(XtPointer cd);
static void arcDestroy(DisplayInfo *displayInfo, DlElement *dlElement);
static void arcCleanup(DlElement *dlElement);
static void arcInheritValues(ResourceBundle *pRCB, DlElement *p);
static void arcSetForegroundColor(ResourceBundle *pRCB, DlElement *p);
static void arcGetValues(ResourceBundle *pRCB, DlElement *p);
static void arcOrient(DlElement *dlElement, int type, int xCenter,
  int yCenter);
static void arcDrawElement(DisplayInfo *displayInfo, DlElement *dlElement,
                           cairo_t *cr);

static DlDispatchTable arcDlDispatchTable = {
    createDlArc,
    arcDestroy,
    executeDlArc,
    hideDlArc,
    writeDlArc,
    NULL,
    arcGetValues,
    arcInheritValues,
    NULL,
    arcSetForegroundColor,
    genericMove,
    genericScale,
    arcOrient,
    NULL,
    arcCleanup,
    arcDrawElement
};

static void arcUpdateValueCb(XtPointer cd)
{
    Record *pR = (Record *)cd;
    MedmArc *pa = (MedmArc *)pR->clientData;
    if(pa && pa->displayInfo) medmRequestRedraw(pa->displayInfo);
}

static void drawArcShape(cairo_t *cr, DlArc *dlArc, Pixel color)
{
    double lineWidth;
    double cx, cy, rx, ry;
    double a0, a1;
    Boolean fullCircle;

    medmSetSourcePixel(cr, color);
    if(dlArc->attr.fill == F_SOLID) {
        cx = dlArc->object.x + dlArc->object.width / 2.0;
        cy = dlArc->object.y + dlArc->object.height / 2.0;
        rx = dlArc->object.width / 2.0;
        ry = dlArc->object.height / 2.0;
    } else if(dlArc->attr.fill == F_OUTLINE) {
        lineWidth = (dlArc->attr.width + 1) / 2;
        rx = (dlArc->object.width - 2 * lineWidth) / 2.0;
        ry = (dlArc->object.height - 2 * lineWidth) / 2.0;
        cx = dlArc->object.x + lineWidth + rx;
        cy = dlArc->object.y + lineWidth + ry;
    } else {
        return;
    }
    if(rx <= 0 || ry <= 0) return;

    a0 = -((double)dlArc->begin) * M_PI / (180.0 * 64.0);
    a1 = -((double)(dlArc->begin + dlArc->path)) * M_PI / (180.0 * 64.0);
    fullCircle = (abs(dlArc->path) >= 360 * 64) ? True : False;

    cairo_save(cr);
    cairo_translate(cr, cx, cy);
    cairo_scale(cr, rx, ry);
    cairo_new_path(cr);
    if(fullCircle) {
        cairo_arc(cr, 0, 0, 1.0, 0, 2 * M_PI);
    } else if(dlArc->attr.fill == F_SOLID) {
        cairo_move_to(cr, 0, 0);
        if(a1 < a0) {
            cairo_arc_negative(cr, 0, 0, 1.0, a0, a1);
        } else {
            cairo_arc(cr, 0, 0, 1.0, a0, a1);
        }
        cairo_close_path(cr);
    } else {
        if(a1 < a0) {
            cairo_arc_negative(cr, 0, 0, 1.0, a0, a1);
        } else {
            cairo_arc(cr, 0, 0, 1.0, a0, a1);
        }
    }
    cairo_restore(cr);

    if(dlArc->attr.fill == F_SOLID) {
        cairo_fill(cr);
    } else {
        cairo_set_line_width(cr,
            dlArc->attr.width > 0 ? dlArc->attr.width : 1);
        cairo_set_line_cap(cr, CAIRO_LINE_CAP_BUTT);
        cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
        if(dlArc->attr.style == DASH) {
            double dashes[2] = {4.0, 4.0};
            cairo_set_dash(cr, dashes, 2, 0);
        } else {
            cairo_set_dash(cr, NULL, 0, 0);
        }
        cairo_stroke(cr);
    }
}

void executeDlArc(DisplayInfo *displayInfo, DlElement *dlElement)
{
    DlArc *dlArc;

    if(!displayInfo || !dlElement) return;
    dlArc = dlElement->structure.arc;
    if(dlElement->hidden) return;

    if(displayInfo->traversalMode == DL_EXECUTE &&
      *dlArc->dynAttr.chan[0]) {
	MedmArc *pa;

	if(dlElement->data) {
	    pa = (MedmArc *)dlElement->data;
            pa->displayInfo = displayInfo;
	} else {
	    pa = (MedmArc *)calloc(1, sizeof(MedmArc));
	    if(pa == NULL) {
		medmPrintf(1,"\nexecuteDlArc: Memory allocation error\n");
		return;
	    }
	    dlElement->data = (void *)pa;
	    dlElement->updateType = DYNAMIC_GRAPHIC;
	    pa->displayInfo = displayInfo;
	    pa->dlElement = dlElement;
	    if(!isStaticDynamic(&dlArc->dynAttr, True)) {
		pa->records = medmAllocateDynamicRecords(&dlArc->dynAttr,
		  arcUpdateValueCb, NULL, (XtPointer) pa);
		calcPostfix(&dlArc->dynAttr);
		setDynamicAttrMonitorFlags(&dlArc->dynAttr, pa->records);
	    }
	}
    } else {
	dlElement->updateType = STATIC_GRAPHIC;
    }
    medmRequestRedraw(displayInfo);
}

void hideDlArc(DisplayInfo *displayInfo, DlElement *dlElement)
{
    hideDrawnElement(displayInfo, dlElement);
}

static void arcDrawElement(DisplayInfo *displayInfo, DlElement *dlElement,
                           cairo_t *cr)
{
    DlArc *dlArc;
    MedmArc *pa;
    Record *pRec;
    Pixel color;

    if(!displayInfo || !dlElement || !cr || dlElement->hidden) return;
    dlArc = dlElement->structure.arc;
    pa = (MedmArc *)dlElement->data;

    if(pa && pa->records) {
        pRec = pa->records[0];
        if(isConnected(pa->records)) {
            switch(dlArc->dynAttr.clr) {
            case ALARM:
                color = pRec ? alarmColor(pRec->severity) : MEDM_RGB(255,0,0);
                break;
            case STATIC:
            case DISCRETE:
            default:
                color = displayInfo->colormap ?
                    displayInfo->colormap[dlArc->attr.clr] : MEDM_RGB(0,0,0);
                break;
            }
            if(calcVisibility(&dlArc->dynAttr, pa->records)) {
                drawArcShape(cr, dlArc, color);
            }
            if(pRec && !pRec->readAccess) {
                cairo_set_source_rgb(cr, 0, 0, 0);
                cairo_rectangle(cr,
                    dlArc->object.x, dlArc->object.y,
                    dlArc->object.width, dlArc->object.height);
                cairo_fill(cr);
            }
        } else if(isStaticDynamic(&dlArc->dynAttr, True)) {
            color = displayInfo->colormap ?
                displayInfo->colormap[dlArc->attr.clr] : MEDM_RGB(0,0,0);
            drawArcShape(cr, dlArc, color);
        } else {
            drawArcShape(cr, dlArc, MEDM_RGB(255,255,255));
        }
        return;
    }
    color = displayInfo->colormap ?
        displayInfo->colormap[dlArc->attr.clr] : MEDM_RGB(0,0,0);
    drawArcShape(cr, dlArc, color);
}

static void arcCleanup(DlElement *dlElement)
{
    MedmArc *pa;

    if(!dlElement) return;
    pa = (MedmArc *)dlElement->data;
    if(pa) {
	if(pa->records) {
	    int i;
	    for(i = 0; i < MAX_CALC_RECORDS; i++) {
		if(pa->records[i]) medmDestroyRecord(pa->records[i]);
	    }
	    free((char *)pa->records);
	}
	dlElement->data = NULL;
	free((char *)pa);
    }
    dlElement->widget = NULL;
}

static void arcDestroy(DisplayInfo *displayInfo, DlElement *dlElement)
{
    DlArc *dlArc;

    if(!dlElement) return;
    dlArc = dlElement->structure.arc;
    arcCleanup(dlElement);
    free((char *)dlArc);
    destroyDlElement(displayInfo, dlElement);
}

DlElement *createDlArc(DlElement *p)
{
    DlArc *dlArc;
    DlElement *dlElement;

    dlArc = (DlArc*)malloc(sizeof(DlArc));
    if (!dlArc) return 0;
    if (p) {
	*dlArc = *p->structure.arc;
    } else {
	objectAttributeInit(&(dlArc->object));
	basicAttributeInit(&(dlArc->attr));
	dynamicAttributeInit(&(dlArc->dynAttr));
	dlArc->begin = 0;
	dlArc->path = 90*64;
    }

    if (!(dlElement = createDlElement(DL_Arc,
      (XtPointer)      dlArc,
      &arcDlDispatchTable))) {
	free(dlArc);
    }

    return(dlElement);
}

DlElement *parseArc(DisplayInfo *displayInfo)
{
    char token[MAX_TOKEN_LENGTH];
    TOKEN tokenType;
    int nestingLevel = 0;
    DlArc *dlArc;
    DlElement *dlElement = createDlArc(NULL);
    if (!dlElement) return 0;
    dlArc = dlElement->structure.arc;

    do {
	switch( (tokenType=getToken(displayInfo,token)) ) {
	case T_WORD:
	    if (!strcmp(token,"object"))
	      parseObject(displayInfo,&(dlArc->object));
	    if (!strcmp(token,"basic attribute"))
	      parseBasicAttribute(displayInfo,&(dlArc->attr));
	    else
	      if (!strcmp(token,"dynamic attribute"))
		parseDynamicAttribute(displayInfo,&(dlArc->dynAttr));
	      else
		if (!strcmp(token,"begin")) {
		    getToken(displayInfo,token);
		    getToken(displayInfo,token);
		    dlArc->begin = atoi(token);
		} else
		  if (!strcmp(token,"path")) {
		      getToken(displayInfo,token);
		      getToken(displayInfo,token);
		      dlArc->path = atoi(token);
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

void writeDlArc(FILE *stream, DlElement *dlElement, int level)
{
    char indent[16];
    DlArc *dlArc = dlElement->structure.arc;

    memset(indent,'\t',level);
    indent[level] = '\0';

#ifdef SUPPORT_0201XX_FILE_FORMAT
    if (MedmUseNewFileFormat) {
#endif
  	fprintf(stream,"\n%sarc {",indent);
  	writeDlObject(stream,&(dlArc->object),level+1);
  	writeDlBasicAttribute(stream,&(dlArc->attr),level+1);
  	writeDlDynamicAttribute(stream,&(dlArc->dynAttr),level+1);
  	fprintf(stream,"\n%s\tbegin=%d",indent,dlArc->begin);
  	fprintf(stream,"\n%s\tpath=%d",indent,dlArc->path);
  	fprintf(stream,"\n%s}",indent);
#ifdef SUPPORT_0201XX_FILE_FORMAT
    } else {
  	writeDlObject(stream,&(dlArc->object),level);
  	writeDlBasicAttribute(stream,&(dlArc->attr),level);
  	fprintf(stream,"\n%sarc {",indent);
  	writeDlDynamicAttribute(stream,&(dlArc->dynAttr),level+1);
  	fprintf(stream,"\n%s\tbegin=%d",indent,dlArc->begin);
  	fprintf(stream,"\n%s\tpath=%d",indent,dlArc->path);
  	fprintf(stream,"\n%s}",indent);
    }
#endif
}

static void arcOrient(DlElement *dlElement, int type, int xCenter, int yCenter)
{
    DlArc *dlArc = dlElement->structure.arc;

   /* Units are 1/64 degrees */
    switch(type) {
    case ORIENT_HORIZ:
	dlArc->begin = 11520 - dlArc->begin;
	dlArc->begin -= dlArc->path;
	break;
    case ORIENT_VERT:
	dlArc->begin = -dlArc->begin;
	dlArc->begin -= dlArc->path;
	break;
    case ORIENT_CW:
	dlArc->begin -= 5760;
	break;
    case ORIENT_CCW:
	dlArc->begin += 5760;
	break;
    }
    while(dlArc->begin >= 23040) dlArc->begin -= 23040;
    while(dlArc->begin < 0) dlArc->begin += 23040;
    genericOrient(dlElement, type, xCenter, yCenter);
}

static void arcGetValues(ResourceBundle *pRCB, DlElement *p)
{
    DlArc *dlArc = p->structure.arc;
    medmGetValues(pRCB,
      X_RC,          &(dlArc->object.x),
      Y_RC,          &(dlArc->object.y),
      WIDTH_RC,      &(dlArc->object.width),
      HEIGHT_RC,     &(dlArc->object.height),
      CLR_RC,        &(dlArc->attr.clr),
      STYLE_RC,      &(dlArc->attr.style),
      FILL_RC,       &(dlArc->attr.fill),
      LINEWIDTH_RC,  &(dlArc->attr.width),
      CLRMOD_RC,     &(dlArc->dynAttr.clr),
      VIS_RC,        &(dlArc->dynAttr.vis),
      VIS_CALC_RC,   &(dlArc->dynAttr.calc),
      CHAN_A_RC,     &(dlArc->dynAttr.chan[0]),
      CHAN_B_RC,     &(dlArc->dynAttr.chan[1]),
      CHAN_C_RC,     &(dlArc->dynAttr.chan[2]),
      CHAN_D_RC,     &(dlArc->dynAttr.chan[3]),
      BEGIN_RC,      &(dlArc->begin),
      PATH_RC,       &(dlArc->path),
      -1);
}

static void arcInheritValues(ResourceBundle *pRCB, DlElement *p)
{
    DlArc *dlArc = p->structure.arc;
    medmGetValues(pRCB,
      CLR_RC,        &(dlArc->attr.clr),
      STYLE_RC,      &(dlArc->attr.style),
      FILL_RC,       &(dlArc->attr.fill),
      LINEWIDTH_RC,  &(dlArc->attr.width),
      CLRMOD_RC,     &(dlArc->dynAttr.clr),
      VIS_RC,        &(dlArc->dynAttr.vis),
      VIS_CALC_RC,   &(dlArc->dynAttr.calc),
      CHAN_A_RC,     &(dlArc->dynAttr.chan[0]),
      CHAN_B_RC,     &(dlArc->dynAttr.chan[1]),
      CHAN_C_RC,     &(dlArc->dynAttr.chan[2]),
      CHAN_D_RC,     &(dlArc->dynAttr.chan[3]),
      BEGIN_RC,      &(dlArc->begin),
      PATH_RC,       &(dlArc->path),
      -1);
}

static void arcSetForegroundColor(ResourceBundle *pRCB, DlElement *p)
{
    DlArc *dlArc = p->structure.arc;
    medmGetValues(pRCB,
      CLR_RC,        &(dlArc->attr.clr),
      -1);
}
