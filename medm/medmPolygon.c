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
/* Polygon                                                            */
/* ================================================================== */
static void polygonUpdateValueCb(XtPointer cd);
static void polygonDestroy(DisplayInfo *displayInfo, DlElement *dlElement);
static void polygonCleanup(DlElement *dlElement);
static void polygonGetValues(ResourceBundle *pRCB, DlElement *p);
static void polygonInheritValues(ResourceBundle *pRCB, DlElement *p);
static void polygonSetForegroundColor(ResourceBundle *pRCB, DlElement *p);
static void polygonMove(DlElement *dlElement, int xOffset, int yOffset);
static void polygonScale(DlElement *dlElement, int xOffset, int yOffset);
static void polygonOrient(DlElement *dlElement, int type, int xCenter,
                          int yCenter);
static void polygonDrawElement(DisplayInfo *displayInfo,
                               DlElement *dlElement, cairo_t *cr);

static DlDispatchTable polygonDlDispatchTable = {
    createDlPolygon,
    polygonDestroy,
    executeDlPolygon,
    hideDlPolygon,
    writeDlPolygon,
    NULL,
    polygonGetValues,
    polygonInheritValues,
    NULL,
    polygonSetForegroundColor,
    polygonMove,
    polygonScale,
    polygonOrient,
    shapeEditVertex,
    polygonCleanup,
    polygonDrawElement
};

static void polygonUpdateValueCb(XtPointer cd)
{
    Record *pR = (Record *)cd;
    MedmPoly *mp = (MedmPoly *)pR->clientData;
    if(mp && mp->displayInfo) medmRequestRedraw(mp->displayInfo);
}

static void calculatePolygonBoundingBox(DlPolygon *dlPolygon)
{
    int minX = INT_MAX, maxX = INT_MIN, minY = INT_MAX, maxY = INT_MIN;
    int i;

    if(dlPolygon->nPoints < 1) return;
    for(i = 0; i < dlPolygon->nPoints; i++) {
	minX = MIN(minX, dlPolygon->points[i].x);
	maxX = MAX(maxX, dlPolygon->points[i].x);
	minY = MIN(minY, dlPolygon->points[i].y);
	maxY = MAX(maxY, dlPolygon->points[i].y);
    }
    if(dlPolygon->attr.fill == F_SOLID) {
	dlPolygon->object.x = minX;
	dlPolygon->object.y = minY;
	dlPolygon->object.width = maxX - minX;
	dlPolygon->object.height = maxY - minY;
    } else {
	dlPolygon->object.x = minX - dlPolygon->attr.width/2;
	dlPolygon->object.y = minY - dlPolygon->attr.width/2;
	dlPolygon->object.width = maxX - minX + dlPolygon->attr.width;
	dlPolygon->object.height = maxY - minY + dlPolygon->attr.width;
    }
}

void executeDlPolygon(DisplayInfo *displayInfo, DlElement *dlElement)
{
    DlPolygon *dlPolygon;

    if(!displayInfo || !dlElement) return;
    dlPolygon = dlElement->structure.polygon;
    if(dlElement->hidden) return;

    if(displayInfo->traversalMode == DL_EXECUTE &&
      *dlPolygon->dynAttr.chan[0]) {
	MedmPoly *mp;
	if(dlElement->data) {
	    mp = (MedmPoly *)dlElement->data;
	    mp->displayInfo = displayInfo;
	} else {
	    mp = (MedmPoly *)calloc(1, sizeof(MedmPoly));
	    if(!mp) {
		medmPrintf(1,"\nexecuteDlPolygon: Memory allocation error\n");
		return;
	    }
	    dlElement->updateType = DYNAMIC_GRAPHIC;
	    dlElement->data = (void *)mp;
	    mp->dlElement = dlElement;
	    mp->displayInfo = displayInfo;
	    if(!isStaticDynamic(&dlPolygon->dynAttr, True)) {
		mp->records = medmAllocateDynamicRecords(&dlPolygon->dynAttr,
		  polygonUpdateValueCb, NULL, (XtPointer)mp);
		calcPostfix(&dlPolygon->dynAttr);
		setDynamicAttrMonitorFlags(&dlPolygon->dynAttr, mp->records);
	    }
	}
    } else {
	dlElement->updateType = STATIC_GRAPHIC;
    }
    medmRequestRedraw(displayInfo);
}

void hideDlPolygon(DisplayInfo *displayInfo, DlElement *dlElement)
{
    hideDrawnElement(displayInfo, dlElement);
}

static void polygonDrawElement(DisplayInfo *displayInfo,
                               DlElement *dlElement, cairo_t *cr)
{
    DlPolygon *dlPolygon;
    MedmPoly *mp;
    Pixel color;
    int i;

    if(!displayInfo || !dlElement || !cr || dlElement->hidden) return;
    dlPolygon = dlElement->structure.polygon;
    mp = (MedmPoly *)dlElement->data;
    if(dlPolygon->nPoints < 2) return;

    if(!shapeGetColor(displayInfo, dlElement, &dlPolygon->attr,
                      &dlPolygon->dynAttr, mp, cr, &color))
        return;
    shapeSetStroke(cr, &dlPolygon->attr, color);
    cairo_move_to(cr, dlPolygon->points[0].x, dlPolygon->points[0].y);
    for(i = 1; i < dlPolygon->nPoints; i++) {
        cairo_line_to(cr, dlPolygon->points[i].x, dlPolygon->points[i].y);
    }
    if(dlPolygon->attr.fill == F_SOLID) {
        cairo_close_path(cr);
        cairo_set_fill_rule(cr, CAIRO_FILL_RULE_EVEN_ODD);
        cairo_fill(cr);
    } else if(dlPolygon->attr.fill == F_OUTLINE) {
        cairo_stroke(cr);
    }
}

DlElement *createDlPolygon(DlElement *p)
{
    DlPolygon *dlPolygon;
    DlElement *dlElement;

    dlPolygon = (DlPolygon *)malloc(sizeof(DlPolygon));
    if(!dlPolygon) return 0;
    if(p) {
	int i;
	*dlPolygon = *p->structure.polygon;
	dlPolygon->points = (XPoint *)malloc(dlPolygon->nPoints*sizeof(XPoint));
	for(i = 0; i < dlPolygon->nPoints; i++) {
	    dlPolygon->points[i] = p->structure.polygon->points[i];
	}
    } else {
	objectAttributeInit(&(dlPolygon->object));
	basicAttributeInit(&(dlPolygon->attr));
	dynamicAttributeInit(&(dlPolygon->dynAttr));
	dlPolygon->points = NULL;
	dlPolygon->nPoints = 0;
    }

    if(!(dlElement = createDlElement(DL_Polygon,
      (XtPointer)      dlPolygon,
      &polygonDlDispatchTable))) {
	free(dlPolygon);
    }
    return(dlElement);
}

void parsePolygonPoints(DisplayInfo *displayInfo, DlPolygon *dlPolygon)
{
    char token[MAX_TOKEN_LENGTH];
    TOKEN tokenType;
    int nestingLevel;
    int pointsArraySize = INITIAL_NUM_POINTS;

    dlPolygon->nPoints = 0;
    dlPolygon->points = (XPoint *)malloc(pointsArraySize*sizeof(XPoint));

    nestingLevel = 0;
    do {
	switch( (tokenType=getToken(displayInfo,token)) ) {
	case T_WORD:
	    if(!strcmp(token,"(")) {
		if(dlPolygon->nPoints >= pointsArraySize) {
		    pointsArraySize *= 4;
		    dlPolygon->points = (XPoint *)realloc(
		      dlPolygon->points,
		      (pointsArraySize+1)*sizeof(XPoint));
		}
		getToken(displayInfo,token);
		dlPolygon->points[dlPolygon->nPoints].x = atoi(token);
		getToken(displayInfo,token);
		getToken(displayInfo,token);
		dlPolygon->points[dlPolygon->nPoints].y = atoi(token);
		getToken(displayInfo,token);
		dlPolygon->nPoints++;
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

    if(dlPolygon->nPoints > 0 &&
      (dlPolygon->points[0].x != dlPolygon->points[dlPolygon->nPoints-1].x &&
       dlPolygon->points[0].y != dlPolygon->points[dlPolygon->nPoints-1].y)) {
	if(dlPolygon->nPoints >= pointsArraySize) {
	    dlPolygon->points = (XPoint *)realloc(dlPolygon->points,
	      (dlPolygon->nPoints+2)*sizeof(XPoint));
	}
	dlPolygon->points[dlPolygon->nPoints].x = dlPolygon->points[0].x;
	dlPolygon->points[dlPolygon->nPoints].y = dlPolygon->points[0].y;
	dlPolygon->nPoints++;
    }
}

DlElement *parsePolygon(DisplayInfo *displayInfo)
{
    char token[MAX_TOKEN_LENGTH];
    TOKEN tokenType;
    int nestingLevel = 0;
    DlPolygon *dlPolygon;
    DlElement *dlElement = createDlPolygon(NULL);

    if(!dlElement) return 0;
    dlPolygon = dlElement->structure.polygon;
    do {
	switch( (tokenType=getToken(displayInfo,token)) ) {
	case T_WORD:
	    if(!strcmp(token,"object"))
	      parseObject(displayInfo,&(dlPolygon->object));
	    else if(!strcmp(token,"basic attribute"))
	      parseBasicAttribute(displayInfo,&(dlPolygon->attr));
	    else if(!strcmp(token,"dynamic attribute"))
	      parseDynamicAttribute(displayInfo,&(dlPolygon->dynAttr));
	    else if(!strcmp(token,"points"))
	      parsePolygonPoints(displayInfo,dlPolygon);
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

void writeDlPolygonPoints(FILE *stream, DlPolygon *dlPolygon, int level)
{
    int i;
    char indent[16];

    memset(indent,'\t',level);
    indent[level] = '\0';
    fprintf(stream,"\n%spoints {",indent);
    for(i = 0; i < dlPolygon->nPoints; i++) {
	fprintf(stream,"\n%s\t(%d,%d)",indent,
	  dlPolygon->points[i].x,dlPolygon->points[i].y);
    }
    fprintf(stream,"\n%s}",indent);
}

void writeDlPolygon(FILE *stream, DlElement *dlElement, int level)
{
    char indent[16];
    DlPolygon *dlPolygon = dlElement->structure.polygon;

    memset(indent,'\t',level);
    indent[level] = '\0';

#ifdef SUPPORT_0201XX_FILE_FORMAT
    if(MedmUseNewFileFormat) {
#endif
  	fprintf(stream,"\n%spolygon {",indent);
  	writeDlObject(stream,&(dlPolygon->object),level+1);
  	writeDlBasicAttribute(stream,&(dlPolygon->attr),level+1);
  	writeDlDynamicAttribute(stream,&(dlPolygon->dynAttr),level+1);
  	writeDlPolygonPoints(stream,dlPolygon,level+1);
  	fprintf(stream,"\n%s}",indent);
#ifdef SUPPORT_0201XX_FILE_FORMAT
    } else {
  	writeDlBasicAttribute(stream,&(dlPolygon->attr),level);
  	writeDlDynamicAttribute(stream,&(dlPolygon->dynAttr),level);
  	fprintf(stream,"\n%spolygon {",indent);
  	writeDlObject(stream,&(dlPolygon->object),level+1);
  	writeDlPolygonPoints(stream,dlPolygon,level+1);
  	fprintf(stream,"\n%s}",indent);
    }
#endif
}

static void polygonMove(DlElement *dlElement, int xOffset, int yOffset)
{
    int i;
    XPoint *pts;

    if(dlElement->type != DL_Polygon) return;
    dlElement->structure.polygon->object.x += xOffset;
    dlElement->structure.polygon->object.y += yOffset;
    pts = dlElement->structure.polygon->points;
    for(i = 0; i < dlElement->structure.polygon->nPoints; i++) {
	pts[i].x += xOffset;
	pts[i].y += yOffset;
    }
}

static void polygonScale(DlElement *dlElement, int xOffset, int yOffset)
{
    float sX, sY;
    int i;
    DlPolygon *dlPolygon;
    int width, height;

    if(dlElement->type != DL_Polygon) return;
    dlPolygon = dlElement->structure.polygon;
    width = MAX(1,((int)dlPolygon->object.width + xOffset));
    height = MAX(1,((int)dlPolygon->object.height + yOffset));
    sX = (float)((float)width/(float)(dlPolygon->object.width ?
        dlPolygon->object.width : 1));
    sY = (float)((float)(height)/(float)(dlPolygon->object.height ?
        dlPolygon->object.height : 1));
    for(i = 0; i < dlPolygon->nPoints; i++) {
	dlPolygon->points[i].x = (short) (dlPolygon->object.x +
	  sX*(dlPolygon->points[i].x - dlPolygon->object.x));
	dlPolygon->points[i].y = (short) (dlPolygon->object.y +
	  sY*(dlPolygon->points[i].y - dlPolygon->object.y));
    }
    dlPolygon->object.width = width;
    dlPolygon->object.height = height;
    calculatePolygonBoundingBox(dlPolygon);
}

static void polygonOrient(DlElement *dlElement, int type, int xCenter,
  int yCenter)
{
    int i;
    DlPolygon *dlPolygon =  dlElement->structure.polygon;
    XPoint *pts = dlPolygon->points;
    int nPoints = dlPolygon->nPoints;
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
    calculatePolygonBoundingBox(dlPolygon);
}

static void polygonInheritValues(ResourceBundle *pRCB, DlElement *p)
{
    DlPolygon *dlPolygon = p->structure.polygon;
    medmGetValues(pRCB,
      CLR_RC,        &(dlPolygon->attr.clr),
      STYLE_RC,      &(dlPolygon->attr.style),
      FILL_RC,       &(dlPolygon->attr.fill),
      LINEWIDTH_RC,  &(dlPolygon->attr.width),
      CLRMOD_RC,     &(dlPolygon->dynAttr.clr),
      VIS_RC,        &(dlPolygon->dynAttr.vis),
      VIS_CALC_RC,   &(dlPolygon->dynAttr.calc),
      CHAN_A_RC,     &(dlPolygon->dynAttr.chan[0]),
      CHAN_B_RC,     &(dlPolygon->dynAttr.chan[1]),
      CHAN_C_RC,     &(dlPolygon->dynAttr.chan[2]),
      CHAN_D_RC,     &(dlPolygon->dynAttr.chan[3]),
      -1);
}

static void polygonCleanup(DlElement *pE)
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

static void destroyDlPolygon(DisplayInfo *displayInfo, DlElement *pE)
{
    DlPolygon *dlPolygon;

    if(!pE) return;
    dlPolygon = pE->structure.polygon;
    polygonCleanup(pE);
    free((char *)dlPolygon->points);
    free((char *)dlPolygon);
    destroyDlElement(displayInfo, pE);
}

static void polygonDestroy(DisplayInfo *displayInfo, DlElement *dlElement)
{
    destroyDlPolygon(displayInfo, dlElement);
}

static void polygonGetValues(ResourceBundle *pRCB, DlElement *p)
{
    DlPolygon *dlPolygon = p->structure.polygon;
    int x, y;
    unsigned int width, height;
    int xOffset, yOffset;

    medmGetValues(pRCB,
      X_RC,          &x,
      Y_RC,          &y,
      WIDTH_RC,      &width,
      HEIGHT_RC,     &height,
      CLR_RC,        &(dlPolygon->attr.clr),
      STYLE_RC,      &(dlPolygon->attr.style),
      FILL_RC,       &(dlPolygon->attr.fill),
      LINEWIDTH_RC,  &(dlPolygon->attr.width),
      CLRMOD_RC,     &(dlPolygon->dynAttr.clr),
      VIS_RC,        &(dlPolygon->dynAttr.vis),
      VIS_CALC_RC,   &(dlPolygon->dynAttr.calc),
      CHAN_A_RC,     &(dlPolygon->dynAttr.chan[0]),
      CHAN_B_RC,     &(dlPolygon->dynAttr.chan[1]),
      CHAN_C_RC,     &(dlPolygon->dynAttr.chan[2]),
      CHAN_D_RC,     &(dlPolygon->dynAttr.chan[3]),
      -1);
    xOffset = (int)width - (int)dlPolygon->object.width;
    yOffset = (int)height - (int)dlPolygon->object.height;
    if(xOffset || yOffset) polygonScale(p, xOffset, yOffset);
    xOffset = x - dlPolygon->object.x;
    yOffset = y - dlPolygon->object.y;
    if(xOffset || yOffset) polygonMove(p, xOffset, yOffset);
    calculatePolygonBoundingBox(dlPolygon);
}

static void polygonSetForegroundColor(ResourceBundle *pRCB, DlElement *p)
{
    DlPolygon *dlPolygon = p->structure.polygon;
    medmGetValues(pRCB, CLR_RC, &(dlPolygon->attr.clr), -1);
}
