/*************************************************************************\
* Copyright (c) 2002 The University of Chicago, as Operator of Argonne
* National Laboratory.
* Copyright (c) 2002 The Regents of the University of California, as
* Operator of Los Alamos National Laboratory.
* This file is distributed subject to a Software License Agreement found
* in the file LICENSE that is included with this distribution.
\*************************************************************************/
/*
 * GTK4/Cairo implementations of MEDM Polyline and Polygon objects.
 */

#include "medm.h"
#define INITIAL_NUM_POINTS 16

typedef struct _MedmPoly {
    DlElement        *dlElement;
    Record           **records;
    DisplayInfo      *displayInfo;
} MedmPoly;

/* ------------------------------------------------------------------ */
/* Shared dynamic-shape helpers                                       */
/* ------------------------------------------------------------------ */
static Boolean shapeGetColor(DisplayInfo *displayInfo, DlElement *dlElement,
                             DlBasicAttribute *attr, DlDynamicAttribute *dynAttr,
                             MedmPoly *mp, cairo_t *cr, Pixel *color)
{
    Record *pRec;
    DlObject *obj = &dlElement->structure.composite->object;

    if(!mp || !mp->records) {
        *color = displayInfo->colormap ?
            displayInfo->colormap[attr->clr] : MEDM_RGB(0,0,0);
        return True;
    }
    pRec = mp->records[0];
    if(isConnected(mp->records)) {
        switch(dynAttr->clr) {
        case ALARM:
            *color = pRec ? alarmColor(pRec->severity) : MEDM_RGB(255,0,0);
            break;
        case STATIC:
        case DISCRETE:
        default:
            *color = displayInfo->colormap ?
                displayInfo->colormap[attr->clr] : MEDM_RGB(0,0,0);
            break;
        }
        if(!calcVisibility(dynAttr, mp->records)) {
            if(pRec && !pRec->readAccess) {
                cairo_set_source_rgb(cr, 0, 0, 0);
                cairo_rectangle(cr, obj->x, obj->y, obj->width, obj->height);
                cairo_fill(cr);
            }
            return False;
        }
        if(pRec && !pRec->readAccess) {
            cairo_set_source_rgb(cr, 0, 0, 0);
            cairo_rectangle(cr, obj->x, obj->y, obj->width, obj->height);
            cairo_fill(cr);
            return False;
        }
        return True;
    }
    if(isStaticDynamic(dynAttr, True)) {
        *color = displayInfo->colormap ?
            displayInfo->colormap[attr->clr] : MEDM_RGB(0,0,0);
        return True;
    }
    *color = MEDM_RGB(255,255,255);
    return True;
}

static void shapeSetStroke(cairo_t *cr, DlBasicAttribute *attr, Pixel color)
{
    medmSetSourcePixel(cr, color);
    cairo_set_line_width(cr, attr->width > 0 ? attr->width : 1);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_BUTT);
    cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
    if(attr->style == DASH) {
        double dashes[2] = {4.0, 4.0};
        cairo_set_dash(cr, dashes, 2, 0);
    } else {
        cairo_set_dash(cr, NULL, 0, 0);
    }
}

static void shapeDestroyRecords(MedmPoly *mp)
{
    if(mp && mp->records) {
        int i;
        for(i = 0; i < MAX_CALC_RECORDS; i++) {
            if(mp->records[i]) medmDestroyRecord(mp->records[i]);
        }
        free((char *)mp->records);
        mp->records = NULL;
    }
}

/* Original dispatch editVertex callback: find a vertex within 6 pixels of
   the press and start the interactive drag through medmEditGtk.c. */
static int shapeEditVertex(DlElement *el, int x0, int y0)
{
    XPoint *pts;
    int n, i;

    if(!el) return 0;
    if(el->type == DL_Polyline) {
        pts = el->structure.polyline->points;
        n = el->structure.polyline->nPoints;
    } else if(el->type == DL_Polygon) {
        pts = el->structure.polygon->points;
        n = el->structure.polygon->nPoints;
    } else {
        return 0;
    }
    if(!pts) return 0;
    for(i = 0; i < n; i++) {
        if(pts[i].x + 6 > x0 && pts[i].x - 6 < x0 &&
           pts[i].y + 6 > y0 && pts[i].y - 6 < y0) {
            return medmEditStartVertexDrag(el, i, x0, y0) ? 1 : 0;
        }
    }
    return 0;
}

/* ================================================================== */
/* Polyline                                                           */
/* ================================================================== */
static void polylineUpdateValueCb(XtPointer cd);
static void polylineDestroy(DisplayInfo *displayInfo, DlElement *dlElement);
static void polylineCleanup(DlElement *dlElement);
static void polylineGetValues(ResourceBundle *pRCB, DlElement *p);
static void polylineInheritValues(ResourceBundle *pRCB, DlElement *p);
static void polylineSetForegroundColor(ResourceBundle *pRCB, DlElement *p);
static void polylineMove(DlElement *dlElement, int xOffset, int yOffset);
static void polylineScale(DlElement *dlElement, int xOffset, int yOffset);
static void polylineOrient(DlElement *dlElement, int type, int xCenter,
                           int yCenter);
static void polylineDrawElement(DisplayInfo *displayInfo,
                                DlElement *dlElement, cairo_t *cr);

static DlDispatchTable polylineDlDispatchTable = {
    createDlPolyline,
    polylineDestroy,
    executeDlPolyline,
    hideDlPolyline,
    writeDlPolyline,
    NULL,
    polylineGetValues,
    polylineInheritValues,
    NULL,
    polylineSetForegroundColor,
    polylineMove,
    polylineScale,
    polylineOrient,
    shapeEditVertex,
    polylineCleanup,
    polylineDrawElement
};

static void calculateTheBoundingBox(DlPolyline *dlPolyline)
{
    int minX = INT_MAX, maxX = INT_MIN, minY = INT_MAX, maxY = INT_MIN;
    int i;

    if(dlPolyline->nPoints < 1) return;
    for(i = 0; i < dlPolyline->nPoints; i++) {
	minX = MIN(minX, dlPolyline->points[i].x);
	maxX = MAX(maxX, dlPolyline->points[i].x);
	minY = MIN(minY, dlPolyline->points[i].y);
	maxY = MAX(maxY, dlPolyline->points[i].y);
    }
    dlPolyline->object.x = minX - dlPolyline->attr.width/2;
    dlPolyline->object.y = minY - dlPolyline->attr.width/2;
    dlPolyline->object.width = maxX - minX + dlPolyline->attr.width;
    dlPolyline->object.height = maxY - minY + dlPolyline->attr.width;
}

static void polylineUpdateValueCb(XtPointer cd)
{
    Record *pR = (Record *)cd;
    MedmPoly *mp = (MedmPoly *)pR->clientData;
    if(mp && mp->displayInfo) medmRequestRedraw(mp->displayInfo);
}

void executeDlPolyline(DisplayInfo *displayInfo, DlElement *dlElement)
{
    DlPolyline *dlPolyline;

    if(!displayInfo || !dlElement) return;
    dlPolyline = dlElement->structure.polyline;
    if(dlElement->hidden) return;

    if(dlPolyline->isFallingOrRisingLine) {
	if(dlPolyline->attr.width > 0) {
	    int width = dlPolyline->attr.width;
	    int halfWidth = width/2;
	    if(dlPolyline->points[1].y > dlPolyline->points[0].y) {
		dlPolyline->points[0].x += halfWidth;
		dlPolyline->points[0].y += halfWidth;
		dlPolyline->points[1].x -= halfWidth;
		dlPolyline->points[1].y -= halfWidth;
	    } else if(dlPolyline->points[1].y < dlPolyline->points[0].y) {
		dlPolyline->points[0].x += halfWidth;
		dlPolyline->points[0].y -= width;
		dlPolyline->points[1].x -= width;
		dlPolyline->points[1].y -= halfWidth;
	    }
	}
	dlPolyline->isFallingOrRisingLine = False;
    }
    if(displayInfo->traversalMode == DL_EXECUTE &&
      *dlPolyline->dynAttr.chan[0]) {
	MedmPoly *mp;
	if(dlElement->data) {
	    mp = (MedmPoly *)dlElement->data;
	    mp->displayInfo = displayInfo;
	} else {
	    mp = (MedmPoly *)calloc(1, sizeof(MedmPoly));
	    if(!mp) {
		medmPrintf(1,"\nexecuteDlPolyline: Memory allocation error\n");
		return;
	    }
	    dlElement->updateType = DYNAMIC_GRAPHIC;
	    dlElement->data = (void *)mp;
	    mp->dlElement = dlElement;
	    mp->displayInfo = displayInfo;
	    if(!isStaticDynamic(&dlPolyline->dynAttr, True)) {
		mp->records = medmAllocateDynamicRecords(&dlPolyline->dynAttr,
		  polylineUpdateValueCb, NULL, (XtPointer)mp);
		calcPostfix(&dlPolyline->dynAttr);
		setDynamicAttrMonitorFlags(&dlPolyline->dynAttr, mp->records);
	    }
	}
    } else {
	dlElement->updateType = STATIC_GRAPHIC;
    }
    medmRequestRedraw(displayInfo);
}

void hideDlPolyline(DisplayInfo *displayInfo, DlElement *dlElement)
{
    hideDrawnElement(displayInfo, dlElement);
}

static void polylineDrawElement(DisplayInfo *displayInfo,
                                DlElement *dlElement, cairo_t *cr)
{
    DlPolyline *dlPolyline;
    MedmPoly *mp;
    Pixel color;
    int i;

    if(!displayInfo || !dlElement || !cr || dlElement->hidden) return;
    dlPolyline = dlElement->structure.polyline;
    mp = (MedmPoly *)dlElement->data;
    if(dlPolyline->nPoints < 2) return;

    if(!shapeGetColor(displayInfo, dlElement, &dlPolyline->attr,
                      &dlPolyline->dynAttr, mp, cr, &color))
        return;
    shapeSetStroke(cr, &dlPolyline->attr, color);
    cairo_move_to(cr, dlPolyline->points[0].x, dlPolyline->points[0].y);
    for(i = 1; i < dlPolyline->nPoints; i++) {
        cairo_line_to(cr, dlPolyline->points[i].x, dlPolyline->points[i].y);
    }
    cairo_stroke(cr);
}

DlElement *createDlPolyline(DlElement *p)
{
    DlPolyline *dlPolyline;
    DlElement *dlElement;

    dlPolyline = (DlPolyline *)malloc(sizeof(DlPolyline));
    if(!dlPolyline) return 0;
    if(p) {
	int i;
	*dlPolyline = *p->structure.polyline;
	dlPolyline->points = (XPoint *)malloc(dlPolyline->nPoints*sizeof(XPoint));
	for(i = 0; i < dlPolyline->nPoints; i++) {
	    dlPolyline->points[i] = p->structure.polyline->points[i];
	}
    } else {
	objectAttributeInit(&(dlPolyline->object));
	basicAttributeInit(&(dlPolyline->attr));
	dynamicAttributeInit(&(dlPolyline->dynAttr));
	dlPolyline->points = NULL;
	dlPolyline->nPoints = 0;
	dlPolyline->isFallingOrRisingLine = False;
    }

    if(!(dlElement = createDlElement(DL_Polyline,
      (XtPointer)      dlPolyline,
      &polylineDlDispatchTable))) {
	free(dlPolyline);
    }
    return(dlElement);
}

void parsePolylinePoints(DisplayInfo *displayInfo, DlPolyline *dlPolyline)
{
    char token[MAX_TOKEN_LENGTH];
    TOKEN tokenType;
    int nestingLevel;
    int pointsArraySize = INITIAL_NUM_POINTS;

    dlPolyline->nPoints = 0;
    dlPolyline->points = (XPoint *)malloc(pointsArraySize*sizeof(XPoint));

    nestingLevel = 0;
    do {
	switch( (tokenType=getToken(displayInfo,token)) ) {
	case T_WORD:
	    if(!strcmp(token,"(")) {
		if(dlPolyline->nPoints >= pointsArraySize) {
		    pointsArraySize *= 4;
		    dlPolyline->points = (XPoint *)realloc(
		      dlPolyline->points,
		      (pointsArraySize+1)*sizeof(XPoint));
		}
		getToken(displayInfo,token);
		dlPolyline->points[dlPolyline->nPoints].x = atoi(token);
		getToken(displayInfo,token);
		getToken(displayInfo,token);
		dlPolyline->points[dlPolyline->nPoints].y = atoi(token);
		getToken(displayInfo,token);
		dlPolyline->nPoints++;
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
}

DlElement *parsePolyline(DisplayInfo *displayInfo)
{
    char token[MAX_TOKEN_LENGTH];
    TOKEN tokenType;
    int nestingLevel = 0;
    DlPolyline *dlPolyline;
    DlElement *dlElement = createDlPolyline(NULL);

    if(!dlElement) return 0;
    dlPolyline = dlElement->structure.polyline;

    do {
	switch( (tokenType=getToken(displayInfo,token)) ) {
	case T_WORD:
	    if(!strcmp(token,"object"))
	      parseObject(displayInfo,&(dlPolyline->object));
	    else if(!strcmp(token,"basic attribute"))
	      parseBasicAttribute(displayInfo,&(dlPolyline->attr));
	    else if(!strcmp(token,"dynamic attribute"))
	      parseDynamicAttribute(displayInfo,&(dlPolyline->dynAttr));
	    else if(!strcmp(token,"points"))
	      parsePolylinePoints(displayInfo,dlPolyline);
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

void writeDlPolylinePoints(FILE *stream, DlPolyline *dlPolyline, int level)
{
    int i;
    char indent[16];

    memset(indent,'\t',level);
    indent[level] = '\0';
    fprintf(stream,"\n%spoints {",indent);
    for(i = 0; i < dlPolyline->nPoints; i++) {
	fprintf(stream,"\n%s\t(%d,%d)",indent,
	  dlPolyline->points[i].x,dlPolyline->points[i].y);
    }
    fprintf(stream,"\n%s}",indent);
}

void writeDlPolyline(FILE *stream, DlElement *dlElement, int level)
{
    char indent[16];
    DlPolyline *dlPolyline = dlElement->structure.polyline;

    memset(indent,'\t',level);
    indent[level] = '\0';

#ifdef SUPPORT_0201XX_FILE_FORMAT
    if(MedmUseNewFileFormat) {
#endif
  	fprintf(stream,"\n%spolyline {",indent);
  	writeDlObject(stream,&(dlPolyline->object),level+1);
  	writeDlBasicAttribute(stream,&(dlPolyline->attr),level+1);
  	writeDlDynamicAttribute(stream,&(dlPolyline->dynAttr),level+1);
  	writeDlPolylinePoints(stream,dlPolyline,level+1);
  	fprintf(stream,"\n%s}",indent);
#ifdef SUPPORT_0201XX_FILE_FORMAT
    } else {
  	writeDlBasicAttribute(stream,&(dlPolyline->attr),level);
  	writeDlDynamicAttribute(stream,&(dlPolyline->dynAttr),level);
  	fprintf(stream,"\n%spolyline {",indent);
  	writeDlObject(stream,&(dlPolyline->object),level+1);
  	writeDlPolylinePoints(stream,dlPolyline,level+1);
  	fprintf(stream,"\n%s}",indent);
    }
#endif
}

static void polylineMove(DlElement *dlElement, int xOffset, int yOffset)
{
    int i;
    XPoint *pts;

    if(dlElement->type != DL_Polyline) return;
    dlElement->structure.polyline->object.x += xOffset;
    dlElement->structure.polyline->object.y += yOffset;
    pts = dlElement->structure.polyline->points;
    for(i = 0; i < dlElement->structure.polyline->nPoints; i++) {
	pts[i].x += xOffset;
	pts[i].y += yOffset;
    }
}

static void polylineScale(DlElement *dlElement, int xOffset, int yOffset)
{
    float sX, sY;
    int i;
    DlPolyline *dlPolyline;
    int width, height;

    if(dlElement->type != DL_Polyline) return;
    dlPolyline = dlElement->structure.polyline;
    width = MAX(1, (int)dlPolyline->object.width + xOffset);
    height = MAX(1, (int)dlPolyline->object.height + yOffset);
    if(dlPolyline->object.width) {
	sX = (float)((float)width/(float)dlPolyline->object.width);
    } else {
	sX = (float)width;
    }
    if(dlPolyline->object.height) {
	sY = (float)((float)height/(float)dlPolyline->object.height);
    } else {
	sY = (float)height;
    }
    for(i = 0; i < dlPolyline->nPoints; i++) {
	dlPolyline->points[i].x = (short) (dlPolyline->object.x +
	  sX*(dlPolyline->points[i].x - dlPolyline->object.x));
	dlPolyline->points[i].y = (short) (dlPolyline->object.y +
	  sY*(dlPolyline->points[i].y - dlPolyline->object.y));
    }
    calculateTheBoundingBox(dlPolyline);
}

static void polylineOrient(DlElement *dlElement, int type, int xCenter,
  int yCenter)
{
    int i;
    DlPolyline *dlPolyline =  dlElement->structure.polyline;
    XPoint *pts = dlPolyline->points;
    int nPoints = dlPolyline->nPoints;
    int x, y;

    for(i = 0; i < nPoints; i++) {
	switch(type) {
	case ORIENT_HORIZ:
	    x = 2*xCenter - pts[i].x;
	    pts[i].x = MAX(0,x);
	    break;
	case ORIENT_VERT:
	    y = 2*yCenter - pts[i].y;
	    pts[i].y = MAX(0,y);
	    break;
	case ORIENT_CW:
	    x = xCenter - pts[i].y + yCenter;
	    y = yCenter + pts[i].x - xCenter;
	    pts[i].x = MAX(0,x);
	    pts[i].y = MAX(0,y);
	    break;
	case ORIENT_CCW:
	    x = xCenter +pts[i].y - yCenter;
	    y = yCenter -pts[i].x + xCenter;
	    pts[i].x = MAX(0,x);
	    pts[i].y = MAX(0,y);
	    break;
	}
    }
    calculateTheBoundingBox(dlPolyline);
}

static void polylineInheritValues(ResourceBundle *pRCB, DlElement *p)
{
    DlPolyline *dlPolyline = p->structure.polyline;
    medmGetValues(pRCB,
      CLR_RC,        &(dlPolyline->attr.clr),
      STYLE_RC,      &(dlPolyline->attr.style),
      FILL_RC,       &(dlPolyline->attr.fill),
      LINEWIDTH_RC,  &(dlPolyline->attr.width),
      CLRMOD_RC,     &(dlPolyline->dynAttr.clr),
      VIS_RC,        &(dlPolyline->dynAttr.vis),
      VIS_CALC_RC,   &(dlPolyline->dynAttr.calc),
      CHAN_A_RC,     &(dlPolyline->dynAttr.chan[0]),
      CHAN_B_RC,     &(dlPolyline->dynAttr.chan[1]),
      CHAN_C_RC,     &(dlPolyline->dynAttr.chan[2]),
      CHAN_D_RC,     &(dlPolyline->dynAttr.chan[3]),
      -1);
}

static void polylineCleanup(DlElement *pE)
{
    MedmPoly *mp;

    if(!pE) return;
    mp = (MedmPoly *)pE->data;
    if(mp) {
        shapeDestroyRecords(mp);
        pE->data = NULL;
        free((char *)mp);
    }
    pE->widget = NULL;
}

static void destroyDlPolyline(DisplayInfo *displayInfo, DlElement *pE)
{
    DlPolyline *dlPolyline;

    if(!pE) return;
    dlPolyline = pE->structure.polyline;
    polylineCleanup(pE);
    free((char *)dlPolyline->points);
    free((char *)dlPolyline);
    destroyDlElement(displayInfo, pE);
}

static void polylineDestroy(DisplayInfo *displayInfo, DlElement *dlElement)
{
    destroyDlPolyline(displayInfo, dlElement);
}

static void polylineGetValues(ResourceBundle *pRCB, DlElement *p)
{
    DlPolyline *dlPolyline = p->structure.polyline;
    int x, y;
    unsigned int width, height;
    int xOffset, yOffset;

    medmGetValues(pRCB,
      X_RC,          &x,
      Y_RC,          &y,
      WIDTH_RC,      &width,
      HEIGHT_RC,     &height,
      CLR_RC,        &(dlPolyline->attr.clr),
      STYLE_RC,      &(dlPolyline->attr.style),
      FILL_RC,       &(dlPolyline->attr.fill),
      LINEWIDTH_RC,  &(dlPolyline->attr.width),
      CLRMOD_RC,     &(dlPolyline->dynAttr.clr),
      VIS_RC,        &(dlPolyline->dynAttr.vis),
      VIS_CALC_RC,   &(dlPolyline->dynAttr.calc),
      CHAN_A_RC,     &(dlPolyline->dynAttr.chan[0]),
      CHAN_B_RC,     &(dlPolyline->dynAttr.chan[1]),
      CHAN_C_RC,     &(dlPolyline->dynAttr.chan[2]),
      CHAN_D_RC,     &(dlPolyline->dynAttr.chan[3]),
      -1);
    xOffset = (int)width - (int)dlPolyline->object.width;
    yOffset = (int)height - (int)dlPolyline->object.height;
    if(xOffset || yOffset) polylineScale(p, xOffset, yOffset);
    xOffset = x - dlPolyline->object.x;
    yOffset = y - dlPolyline->object.y;
    if(xOffset || yOffset) polylineMove(p, xOffset, yOffset);
    calculateTheBoundingBox(dlPolyline);
}

static void polylineSetForegroundColor(ResourceBundle *pRCB, DlElement *p)
{
    DlPolyline *dlPolyline = p->structure.polyline;
    medmGetValues(pRCB, CLR_RC, &(dlPolyline->attr.clr), -1);
}

