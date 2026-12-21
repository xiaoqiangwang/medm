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

typedef struct _MedmText {
    DlElement        *dlElement;
    Record           **records;
    DisplayInfo      *displayInfo;
} MedmText;

static void textUpdateValueCb(XtPointer cd);
static void textDestroy(DisplayInfo *displayInfo, DlElement *dlElement);
static void textCleanup(DlElement *dlElement);
static void textGetValues(ResourceBundle *pRCB, DlElement *p);
static void textInheritValues(ResourceBundle *pRCB, DlElement *p);
static void textSetForegroundColor(ResourceBundle *pRCB, DlElement *p);
static void textDrawElement(DisplayInfo *displayInfo, DlElement *dlElement,
                            cairo_t *cr);

static DlDispatchTable textDlDispatchTable = {
    createDlText,
    textDestroy,
    executeDlText,
    hideDlText,
    writeDlText,
    NULL,
    textGetValues,
    textInheritValues,
    NULL,
    textSetForegroundColor,
    genericMove,
    genericScale,
    genericOrient,
    NULL,
    textCleanup,
    textDrawElement
};

static void textUpdateValueCb(XtPointer cd)
{
    Record *pR = (Record *)cd;
    MedmText *pt = (MedmText *)pR->clientData;
    if(pt && pt->displayInfo) medmRequestRedraw(pt->displayInfo);
}

static void drawTextItem(cairo_t *cr, DlText *dlText, Pixel color)
{
    int i, usedHeight, usedWidth;
    double x, y;

    i = dmGetBestFontWithInfo(fontTable, MAX_FONTS, dlText->textix,
        dlText->object.height, dlText->object.width,
        &usedHeight, &usedWidth, FALSE);
    usedWidth = medmTextWidth(i, dlText->textix);

    y = dlText->object.y + medmFontAscent(i);
    switch(dlText->align) {
    case HORIZ_LEFT:
        x = dlText->object.x;
        break;
    case HORIZ_CENTER:
        x = dlText->object.x +
            ((double)dlText->object.width - usedWidth) / 2.0;
        break;
    case HORIZ_RIGHT:
        x = dlText->object.x + (double)dlText->object.width -
            usedWidth;
        break;
    default:
        x = dlText->object.x;
        break;
    }
    medmDrawText(cr, i, x, y, dlText->textix, color);
}

void executeDlText(DisplayInfo *displayInfo, DlElement *dlElement)
{
    DlText *dlText;

    if(!displayInfo || !dlElement) return;
    dlText = dlElement->structure.text;
    if(dlElement->hidden) return;

    if(displayInfo->traversalMode == DL_EXECUTE &&
      *dlText->dynAttr.chan[0]) {
	MedmText *pt;

	if(dlElement->data) {
	    pt = (MedmText *)dlElement->data;
            pt->displayInfo = displayInfo;
	} else {
	    pt = (MedmText *)calloc(1, sizeof(MedmText));
	    if(pt == NULL) {
		medmPrintf(1,"\nexecuteDlText: Memory allocation error\n");
		return;
	    }
	    dlElement->data = (void *)pt;
	    dlElement->updateType = DYNAMIC_GRAPHIC;
	    pt->displayInfo = displayInfo;
	    pt->dlElement = dlElement;
	    if(!isStaticDynamic(&dlText->dynAttr, True)) {
		pt->records = medmAllocateDynamicRecords(&dlText->dynAttr,
		  textUpdateValueCb, NULL, (XtPointer)pt);
		calcPostfix(&dlText->dynAttr);
		setDynamicAttrMonitorFlags(&dlText->dynAttr, pt->records);
	    }
	}
    } else {
	dlElement->updateType = STATIC_GRAPHIC;
    }
    medmRequestRedraw(displayInfo);
}

void hideDlText(DisplayInfo *displayInfo, DlElement *dlElement)
{
    hideDrawnElement(displayInfo, dlElement);
}

static void textDrawElement(DisplayInfo *displayInfo, DlElement *dlElement,
                            cairo_t *cr)
{
    DlText *dlText;
    MedmText *pt;
    Record *pR;
    Pixel color;

    if(!displayInfo || !dlElement || !cr || dlElement->hidden) return;
    dlText = dlElement->structure.text;
    pt = (MedmText *)dlElement->data;

    if(pt && pt->records) {
        pR = pt->records[0];
        if(isConnected(pt->records)) {
            switch(dlText->dynAttr.clr) {
            case ALARM:
                color = pR ? alarmColor(pR->severity) : MEDM_RGB(255,0,0);
                break;
            case STATIC:
            case DISCRETE:
            default:
                color = displayInfo->colormap ?
                    displayInfo->colormap[dlText->attr.clr] : MEDM_RGB(0,0,0);
                break;
            }
            if(calcVisibility(&dlText->dynAttr, pt->records)) {
                drawTextItem(cr, dlText, color);
            }
            if(pR && !pR->readAccess) {
                cairo_set_source_rgb(cr, 0, 0, 0);
                cairo_rectangle(cr,
                    dlText->object.x, dlText->object.y,
                    dlText->object.width, dlText->object.height);
                cairo_fill(cr);
            }
        } else if(isStaticDynamic(&dlText->dynAttr, True)) {
            color = displayInfo->colormap ?
                displayInfo->colormap[dlText->attr.clr] : MEDM_RGB(0,0,0);
            drawTextItem(cr, dlText, color);
        } else {
            /* Disconnected dynamic object: paint white background box */
            cairo_set_source_rgb(cr, 1, 1, 1);
            cairo_rectangle(cr,
                dlText->object.x, dlText->object.y,
                dlText->object.width, dlText->object.height);
            cairo_fill(cr);
        }
        return;
    }

    color = displayInfo->colormap ?
        displayInfo->colormap[dlText->attr.clr] : MEDM_RGB(0,0,0);
    drawTextItem(cr, dlText, color);
}

static void textCleanup(DlElement *dlElement)
{
    MedmText *pt;

    if(!dlElement) return;
    pt = (MedmText *)dlElement->data;
    if(pt) {
        if(pt->records) {
            int i;
            for(i = 0; i < MAX_CALC_RECORDS; i++) {
                if(pt->records[i]) medmDestroyRecord(pt->records[i]);
            }
            free((char *)pt->records);
        }
        dlElement->data = NULL;
        free((char *)pt);
    }
    dlElement->widget = NULL;
}

static void textDestroy(DisplayInfo *displayInfo, DlElement *dlElement)
{
    DlText *dlText;

    if(!dlElement) return;
    dlText = dlElement->structure.text;
    textCleanup(dlElement);
    free((char *)dlText);
    destroyDlElement(displayInfo, dlElement);
}

DlElement *createDlText(DlElement *p)
{
    DlText *dlText;
    DlElement *dlElement;

    dlText = (DlText *)malloc(sizeof(DlText));
    if(!dlText) return 0;
    if(p) {
	*dlText = *p->structure.text;
    } else {
	objectAttributeInit(&(dlText->object));
	basicAttributeInit(&(dlText->attr));
	dynamicAttributeInit(&(dlText->dynAttr));
	dlText->textix[0] = '\0';
	dlText->align = HORIZ_LEFT;
    }

    if(!(dlElement = createDlElement(DL_Text,
      (XtPointer)      dlText,
      &textDlDispatchTable))) {
	free(dlText);
    }

    return(dlElement);
}

DlElement *parseText(DisplayInfo *displayInfo)
{
    char token[MAX_TOKEN_LENGTH];
    TOKEN tokenType;
    int nestingLevel = 0;
    DlText *dlText;
    DlElement *dlElement = createDlText(NULL);
    int i = 0;

    if(!dlElement) return 0;
    dlText = dlElement->structure.text;

    do {
	switch( (tokenType=getToken(displayInfo,token)) ) {
	case T_WORD:
	    if(!strcmp(token,"object")) {
		parseObject(displayInfo,&(dlText->object));
	    } else if(!strcmp(token,"basic attribute"))
	      parseBasicAttribute(displayInfo,&(dlText->attr));
	    else if(!strcmp(token,"dynamic attribute"))
	      parseDynamicAttribute(displayInfo,&(dlText->dynAttr));
	    else if(!strcmp(token,"textix")) {
		getToken(displayInfo,token);
		getToken(displayInfo,token);
		strcpy(dlText->textix,token);
	    } else if(!strcmp(token,"align")) {
		int found=0;

		getToken(displayInfo,token);
		getToken(displayInfo,token);
		for(i=FIRST_TEXT_ALIGN;i<FIRST_TEXT_ALIGN+NUM_TEXT_ALIGNS; i++) {
		    if(!strcmp(token,stringValueTable[i])) {
			dlText->align = i;
			found=1;
			break;
		    }
		}
	      /* Backward compatibility */
		if(!found) {
		    if(!strcmp(token,"vert. top")) {
			dlText->align = HORIZ_LEFT;
		    } else if(!strcmp(token,"vert. centered")) {
			dlText->align = HORIZ_CENTER;
		    } else if(!strcmp(token,"vert. bottom")) {
			dlText->align = HORIZ_RIGHT;
		    }
		}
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

void writeDlText(FILE *stream, DlElement *dlElement, int level)
{
    char indent[16];
    DlText *dlText = dlElement->structure.text;

    memset(indent,'\t',level);
    indent[level] = '\0';

#ifdef SUPPORT_0201XX_FILE_FORMAT
    if(MedmUseNewFileFormat) {
#endif
  	fprintf(stream,"\n%stext {",indent);
  	writeDlObject(stream,&(dlText->object),level+1);
  	writeDlBasicAttribute(stream,&(dlText->attr),level+1);
  	writeDlDynamicAttribute(stream,&(dlText->dynAttr),level+1);
  	if(dlText->textix[0] != '\0')
	  fprintf(stream,"\n%s\ttextix=\"%s\"",indent,dlText->textix);
  	if(dlText->align != HORIZ_LEFT)
	  fprintf(stream,"\n%s\talign=\"%s\"",indent,stringValueTable[dlText->align]);
  	fprintf(stream,"\n%s}",indent);
#ifdef SUPPORT_0201XX_FILE_FORMAT
    } else {
  	writeDlBasicAttribute(stream,&(dlText->attr),level);
  	writeDlDynamicAttribute(stream,&(dlText->dynAttr),level);
  	fprintf(stream,"\n%stext {",indent);
  	writeDlObject(stream,&(dlText->object),level+1);
   	fprintf(stream,"\n%s\ttextix=\"%s\"",indent,dlText->textix);
   	fprintf(stream,"\n%s\talign=\"%s\"",indent,stringValueTable[dlText->align]);
  	fprintf(stream,"\n%s}",indent);
    }
#endif
}

static void textInheritValues(ResourceBundle *pRCB, DlElement *p)
{
    DlText *dlText = p->structure.text;

    medmGetValues(pRCB,
      HEIGHT_RC,     &(dlText->object.height),
      CLR_RC,        &(dlText->attr.clr),
      ALIGN_RC,      &(dlText->align),
      -1);
}

static void textGetValues(ResourceBundle *pRCB, DlElement *p)
{
    DlText *dlText = p->structure.text;
    medmGetValues(pRCB,
      X_RC,          &(dlText->object.x),
      Y_RC,          &(dlText->object.y),
      WIDTH_RC,      &(dlText->object.width),
      HEIGHT_RC,     &(dlText->object.height),
      CLR_RC,        &(dlText->attr.clr),
      CLRMOD_RC,     &(dlText->dynAttr.clr),
      VIS_RC,        &(dlText->dynAttr.vis),
      VIS_CALC_RC,   &(dlText->dynAttr.calc),
      CHAN_A_RC,     &(dlText->dynAttr.chan[0]),
      CHAN_B_RC,     &(dlText->dynAttr.chan[1]),
      CHAN_C_RC,     &(dlText->dynAttr.chan[2]),
      CHAN_D_RC,     &(dlText->dynAttr.chan[3]),
      ALIGN_RC,      &(dlText->align),
      TEXTIX_RC,     dlText->textix,
      -1);
}

static void textSetForegroundColor(ResourceBundle *pRCB, DlElement *p)
{
    DlText *dlText = p->structure.text;
    medmGetValues(pRCB,
      CLR_RC,        &(dlText->attr.clr),
      -1);
}
