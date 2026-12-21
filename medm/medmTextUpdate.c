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
#include "cvtFast.h"

typedef struct _MedmTextUpdate {
    DlElement        *dlElement;
    Record           *record;
    DisplayInfo      *displayInfo;
} MedmTextUpdate;

static void textUpdateUpdateValueCb(XtPointer cd);
static void textUpdateUpdateGraphicalInfoCb(XtPointer cd);
static void textUpdateDestroy(DisplayInfo *displayInfo, DlElement *dlElement);
static void textUpdateCleanup(DlElement *dlElement);
static void textUpdateGetLimits(DlElement *pE, DlLimits **ppL, char **pN);
static void textUpdateInheritValues(ResourceBundle *pRCB, DlElement *p);
static void textUpdateSetBackgroundColor(ResourceBundle *pRCB, DlElement *p);
static void textUpdateSetForegroundColor(ResourceBundle *pRCB, DlElement *p);
static void textUpdateGetValues(ResourceBundle *pRCB, DlElement *p);
static void textUpdateDrawElement(DisplayInfo *displayInfo,
                                  DlElement *dlElement, cairo_t *cr);

static DlDispatchTable textUpdateDlDispatchTable = {
    createDlTextUpdate,
    textUpdateDestroy,
    executeDlTextUpdate,
    hideDlTextUpdate,
    writeDlTextUpdate,
    textUpdateGetLimits,
    textUpdateGetValues,
    textUpdateInheritValues,
    textUpdateSetBackgroundColor,
    textUpdateSetForegroundColor,
    genericMove,
    genericScale,
    genericOrient,
    NULL,
    textUpdateCleanup,
    textUpdateDrawElement
};

void executeDlTextUpdate(DisplayInfo *displayInfo, DlElement *dlElement)
{
    DlTextUpdate *dlTextUpdate;

    if(!displayInfo || !dlElement) return;
    dlTextUpdate = dlElement->structure.textUpdate;
    if(dlElement->hidden) return;

    updatePvLimits(&dlTextUpdate->limits);

    if(displayInfo->traversalMode == DL_EXECUTE) {
	MedmTextUpdate *ptu;

	if(dlElement->data) {
	    ptu = (MedmTextUpdate *)dlElement->data;
	    ptu->displayInfo = displayInfo;
	} else {
	    ptu = (MedmTextUpdate *)calloc(1, sizeof(MedmTextUpdate));
	    if(ptu == NULL) {
		medmPrintf(1,"\nexecuteDlTextUpdate: Memory allocation error\n");
		return;
	    }
	    dlElement->updateType = DYNAMIC_GRAPHIC;
	    dlElement->data = (void *)ptu;
	    ptu->dlElement = dlElement;
	    ptu->displayInfo = displayInfo;
	    ptu->record = medmAllocateRecord(dlTextUpdate->monitor.rdbk,
	      textUpdateUpdateValueCb,
	      textUpdateUpdateGraphicalInfoCb,
	      (XtPointer) ptu);
	}
    } else {
	dlElement->updateType = STATIC_GRAPHIC;
    }
    medmRequestRedraw(displayInfo);
}

void hideDlTextUpdate(DisplayInfo *displayInfo, DlElement *dlElement)
{
    hideDrawnElement(displayInfo, dlElement);
}

static void textUpdateUpdateValueCb(XtPointer cd)
{
    Record *pR = (Record *)cd;
    MedmTextUpdate *ptu = (MedmTextUpdate *)pR->clientData;
    if(ptu && ptu->displayInfo) medmRequestRedraw(ptu->displayInfo);
}

static void textUpdateUpdateGraphicalInfoCb(XtPointer cd)
{
    Record *pR = (Record *)cd;
    MedmTextUpdate *ptu = (MedmTextUpdate *)pR->clientData;
    DlTextUpdate *dlTextUpdate;
    double hopr, lopr;
    short precision;

    if(!ptu || !ptu->dlElement) return;
    dlTextUpdate = ptu->dlElement->structure.textUpdate;

    hopr = pR->hopr;
    lopr = pR->lopr;
    if((hopr == 0.0) && (lopr == 0.0)) {
	hopr += 1.0;
    }
    precision = pR->precision;
    if(precision < 0) precision = 0;
    if(precision > 17) precision = 17;

    dlTextUpdate->limits.lopr = lopr;
    dlTextUpdate->limits.loprChannel = lopr;
    dlTextUpdate->limits.hopr = hopr;
    dlTextUpdate->limits.hoprChannel = hopr;

    dlTextUpdate->limits.precChannel = precision;
    if(dlTextUpdate->limits.precSrc != PV_LIMITS_USER &&
      dlTextUpdate->limits.precUser == PREC_DEFAULT) {
	dlTextUpdate->limits.precUser = precision;
    }
    if(dlTextUpdate->limits.precSrc == PV_LIMITS_CHANNEL) {
	dlTextUpdate->limits.prec = precision;
    }
    if(ptu->displayInfo) medmRequestRedraw(ptu->displayInfo);
}

static void textUpdateCleanup(DlElement *dlElement)
{
    MedmTextUpdate *ptu;

    if(!dlElement) return;
    ptu = (MedmTextUpdate *)dlElement->data;
    if(ptu) {
	if(ptu->record) medmDestroyRecord(ptu->record);
	dlElement->data = NULL;
	free((char *)ptu);
    }
    dlElement->widget = NULL;
}

static void textUpdateDestroy(DisplayInfo *displayInfo, DlElement *dlElement)
{
    DlTextUpdate *dlTextUpdate;

    if(!dlElement) return;
    dlTextUpdate = dlElement->structure.textUpdate;
    textUpdateCleanup(dlElement);
    free((char *)dlTextUpdate);
    destroyDlElement(displayInfo, dlElement);
}

static void textUpdateFormatValue(Record *pR, DlTextUpdate *dlTextUpdate,
                                  char *textField)
{
    int i;
    Boolean isNumber = False;
    double value = 0.0;
    short precision = 0;
    int status = 0;

    textField[0] = '\0';
    switch(pR->dataType) {
    case DBF_STRING:
	if(pR->array) {
	    strncpy(textField, (char *)pR->array, MAX_TEXT_UPDATE_WIDTH - 1);
	    textField[MAX_TEXT_UPDATE_WIDTH - 1] = '\0';
	}
	isNumber = False;
	break;
    case DBF_ENUM:
	if(pR->precision >= 0 && pR->hopr + 1 > 0) {
	    i = (int)pR->value;
	    if(i >= 0 && i < (int)pR->hopr + 1 && pR->stateStrings[i]) {
		strncpy(textField, pR->stateStrings[i],
		        MAX_TEXT_UPDATE_WIDTH - 1);
		textField[MAX_TEXT_UPDATE_WIDTH - 1] = '\0';
	    } else {
		textField[0] = ' ';
		textField[1] = '\0';
	    }
	    isNumber = False;
	} else {
	    value = pR->value;
	    isNumber = True;
	}
	break;
    case DBF_CHAR:
	if(dlTextUpdate->format == STRING) {
	    if(pR->array) {
		int n = pR->elementCount;
		if(n > MAX_TOKEN_LENGTH - 1) n = MAX_TOKEN_LENGTH - 1;
		strncpy(textField, (char *)pR->array, n);
		textField[n] = '\0';
	    }
	    isNumber = False;
	    break;
	}
	/* fall through */
    case DBF_INT:
    case DBF_LONG:
    case DBF_FLOAT:
    case DBF_DOUBLE:
	value = pR->value;
	precision = dlTextUpdate->limits.prec;
	isNumber = True;
	break;
    default:
	medmPostMsg(1, "textUpdateUpdateValueCb:\n"
	      "  Unknown channel type for %s\n"
	      "  Cannot attach TextUpdate\n",
	      dlTextUpdate->monitor.rdbk);
	break;
    }
    if(precision < 0) precision = 0;
    if(precision > 17) precision = 17;

    if(isNumber) {
	switch(dlTextUpdate->format) {
	case STRING:
	case MEDM_DECIMAL:
	    cvtDoubleToString(value, textField, precision);
	    break;
	case EXPONENTIAL:
	    sprintf(textField, "%.*e", precision, value);
	    break;
	case ENGR_NOTATION:
	    localCvtDoubleToExpNotationString(value, textField, precision);
	    break;
	case COMPACT:
	    cvtDoubleToCompactString(value, textField, precision);
	    break;
	case TRUNCATED:
	    cvtLongToString((long)value, textField);
	    break;
	case HEXADECIMAL:
	    localCvtLongToHexString((long)value, textField);
	    break;
	case SEXAGESIMAL:
	    medmLocalCvtDoubleToSexaStr(value, textField, precision,
	      0.0, 0.0, &status);
	    break;
	case SEXAGESIMAL_HMS:
	    medmLocalCvtDoubleToSexaStr(value * 12.0 / M_PI, textField,
	      precision, 0.0, 0.0, &status);
	    break;
	case SEXAGESIMAL_DMS:
	    medmLocalCvtDoubleToSexaStr(value * 180.0 / M_PI, textField,
	      precision, 0.0, 0.0, &status);
	    break;
	case OCTAL:
	    cvtLongToOctalString((long)value, textField);
	    break;
	default:
	    medmPostMsg(1, "textUpdateUpdateValueCb:\n"
		  "  Unknown channel type for %s\n"
		  "  Cannot attach TextUpdate\n",
		  dlTextUpdate->monitor.rdbk);
	    break;
	}
    }
}

static void textUpdateDrawField(DisplayInfo *displayInfo,
                                DlTextUpdate *dlTextUpdate,
                                const char *textField, Pixel color,
                                cairo_t *cr)
{
    int i, usedH, usedW, textWidth;
    double x, y;
    DlObject *obj = &dlTextUpdate->object;

    UNREFERENCED(displayInfo);
    i = dmGetBestFontWithInfo(fontTable, MAX_FONTS, DUMMY_TEXT_FIELD,
        obj->height, obj->width, &usedH, &usedW, FALSE);
    textWidth = medmTextWidth(i, textField);

  /* For compatibility: only HORIZ_CENTER and HORIZ_RIGHT recalculate the
     font size if the number does not fit. */
    if((int)obj->width < textWidth) {
        switch(dlTextUpdate->align) {
        case HORIZ_CENTER:
        case HORIZ_RIGHT:
            while(i > 0) {
                i--;
                textWidth = medmTextWidth(i, textField);
                if((int)obj->width > textWidth) break;
            }
            break;
        default:
            break;
        }
    }

    switch(dlTextUpdate->align) {
    case HORIZ_CENTER:
        x = obj->x + ((double)obj->width - textWidth) / 2.0;
        break;
    case HORIZ_RIGHT:
        x = obj->x + (double)obj->width - textWidth;
        break;
    case HORIZ_LEFT:
    default:
        x = obj->x;
        break;
    }
    y = obj->y + medmFontAscent(i);
    medmDrawTextClipped(cr, i, x, y, textField, color,
                        obj->x, obj->y, obj->width, obj->height);
}

static void textUpdateFillRect(cairo_t *cr, DlTextUpdate *dlTextUpdate,
                               Pixel color)
{
    medmSetSourcePixel(cr, color);
    cairo_rectangle(cr, dlTextUpdate->object.x, dlTextUpdate->object.y,
                    dlTextUpdate->object.width, dlTextUpdate->object.height);
    cairo_fill(cr);
}

static void textUpdateDrawElement(DisplayInfo *displayInfo,
                                  DlElement *dlElement, cairo_t *cr)
{
    DlTextUpdate *dlTextUpdate;
    MedmTextUpdate *ptu;
    Record *pR;
    char textField[MAX_TOKEN_LENGTH];
    Pixel fg, bg;

    if(!displayInfo || !dlElement || !cr || dlElement->hidden) return;
    dlTextUpdate = dlElement->structure.textUpdate;
    ptu = (MedmTextUpdate *)dlElement->data;
    pR = ptu ? ptu->record : NULL;

    if(displayInfo->traversalMode == DL_EXECUTE) {
        if(pR && pR->connected) {
            if(pR->readAccess) {
                textUpdateFormatValue(pR, dlTextUpdate, textField);
                bg = displayInfo->colormap ?
                    displayInfo->colormap[dlTextUpdate->monitor.bclr] :
                    MEDM_RGB(187,187,187);
                textUpdateFillRect(cr, dlTextUpdate, bg);
                if(dlTextUpdate->clrmod == ALARM) {
                    pR->monitorSeverityChanged = True;
                    fg = alarmColor(pR->severity);
                } else {
                    fg = displayInfo->colormap ?
                        displayInfo->colormap[dlTextUpdate->monitor.clr] :
                        MEDM_RGB(0,0,0);
                }
                textUpdateDrawField(displayInfo, dlTextUpdate, textField,
                                    fg, cr);
            } else {
                textUpdateFillRect(cr, dlTextUpdate, MEDM_RGB(0,0,0));
            }
        } else {
            textUpdateFillRect(cr, dlTextUpdate, MEDM_RGB(255,255,255));
        }
        return;
    }

    /* EDIT/static rendering */
    bg = displayInfo->colormap ?
        displayInfo->colormap[dlTextUpdate->monitor.bclr] : MEDM_RGB(187,187,187);
    fg = displayInfo->colormap ?
        displayInfo->colormap[dlTextUpdate->monitor.clr] : MEDM_RGB(0,0,0);
    textUpdateFillRect(cr, dlTextUpdate, bg);
    if(dlTextUpdate->monitor.rdbk[0]) {
        textUpdateDrawField(displayInfo, dlTextUpdate,
                            dlTextUpdate->monitor.rdbk, fg, cr);
    }
}

static void textUpdateGetLimits(DlElement *pE, DlLimits **ppL, char **pN)
{
    DlTextUpdate *dlTextUpdate = pE->structure.textUpdate;

    *(ppL) = &(dlTextUpdate->limits);
    *(pN) = dlTextUpdate->monitor.rdbk;
}

DlElement *createDlTextUpdate(DlElement *p)
{
    DlTextUpdate *dlTextUpdate;
    DlElement *dlElement;

    dlTextUpdate = (DlTextUpdate *)malloc(sizeof(DlTextUpdate));
    if(!dlTextUpdate) return 0;
    if(p) {
	*dlTextUpdate = *p->structure.textUpdate;
    } else {
	objectAttributeInit(&(dlTextUpdate->object));
	monitorAttributeInit(&(dlTextUpdate->monitor));
	limitsAttributeInit(&(dlTextUpdate->limits));
	dlTextUpdate->limits.loprSrc0 = PV_LIMITS_UNUSED;
	dlTextUpdate->limits.loprSrc = PV_LIMITS_UNUSED;
	dlTextUpdate->limits.hoprSrc0 = PV_LIMITS_UNUSED;
	dlTextUpdate->limits.hoprSrc = PV_LIMITS_UNUSED;
	dlTextUpdate->clrmod = STATIC;
	dlTextUpdate->align = HORIZ_LEFT;
	dlTextUpdate->format = MEDM_DECIMAL;
    }

    if(!(dlElement = createDlElement(DL_TextUpdate,
      (XtPointer)      dlTextUpdate,
      &textUpdateDlDispatchTable))) {
	free(dlTextUpdate);
    }

    return(dlElement);
}

DlElement *parseTextUpdate(DisplayInfo *displayInfo)
{
    char token[MAX_TOKEN_LENGTH];
    TOKEN tokenType;
    int nestingLevel = 0;
    DlTextUpdate *dlTextUpdate;
    DlElement *dlElement = createDlTextUpdate(NULL);
    int i= 0;

    if(!dlElement) return 0;
    dlTextUpdate = dlElement->structure.textUpdate;

    do {
	switch( (tokenType=getToken(displayInfo,token)) ) {
	case T_WORD:
	    if(!strcmp(token,"object")) {
		parseObject(displayInfo,&(dlTextUpdate->object));
	    } else if(!strcmp(token,"monitor")) {
		parseMonitor(displayInfo,&(dlTextUpdate->monitor));
	    } else if(!strcmp(token,"clrmod")) {
		getToken(displayInfo,token);
		getToken(displayInfo,token);
		for(i=FIRST_COLOR_MODE;i<FIRST_COLOR_MODE+NUM_COLOR_MODES;i++) {
		    if(!strcmp(token,stringValueTable[i])) {
			dlTextUpdate->clrmod = i;
			break;
		    }
		}
	    } else if(!strcmp(token,"format")) {
		int found = 0;

		getToken(displayInfo,token);
		getToken(displayInfo,token);
		for(i=FIRST_TEXT_FORMAT;i<FIRST_TEXT_FORMAT+NUM_TEXT_FORMATS; i++) {
		    if(!strcmp(token,stringValueTable[i])) {
			dlTextUpdate->format = i;
			found = 1;
			break;
		    }
		}
		if(!found) {
		    if(!strcmp(token,"decimal")) {
			dlTextUpdate->format = MEDM_DECIMAL;
		    } else if(!strcmp(token,
		      "decimal- exponential notation")) {
			dlTextUpdate->format = EXPONENTIAL;
		    } else if(!strcmp(token,"engr. notation")) {
			dlTextUpdate->format = ENGR_NOTATION;
		    } else if(!strcmp(token,"decimal- compact")) {
			dlTextUpdate->format = COMPACT;
		    } else if(!strcmp(token,"decimal- truncated")) {
			dlTextUpdate->format = TRUNCATED;
		    } else if(!strcmp(token,"decimal- truncated ")) {
			dlTextUpdate->format = TRUNCATED;
		    } else if(!strcmp(token,"hexidecimal")) {
			dlTextUpdate->format = HEXADECIMAL;
		    }
		}
	    } else if(!strcmp(token,"align")) {
		int found=0;

		getToken(displayInfo,token);
		getToken(displayInfo,token);
		for(i=FIRST_TEXT_ALIGN;i<FIRST_TEXT_ALIGN+NUM_TEXT_ALIGNS; i++) {
		    if(!strcmp(token,stringValueTable[i])) {
			dlTextUpdate->align = i;
			found=1;
			break;
		    }
		}
		if(!found) {
		    if(!strcmp(token,"vert. top")) {
			dlTextUpdate->align = HORIZ_LEFT;
		    } else if(!strcmp(token,"vert. centered")) {
			dlTextUpdate->align = HORIZ_CENTER;
		    } else if(!strcmp(token,"vert. bottom")) {
			dlTextUpdate->align = HORIZ_RIGHT;
		    }
		}
	    } else if(!strcmp(token,"limits")) {
		parseLimits(displayInfo,&(dlTextUpdate->limits));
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

void writeDlTextUpdate(FILE *stream, DlElement *dlElement, int level)
{
    char indent[16];
    DlTextUpdate *dlTextUpdate = dlElement->structure.textUpdate;

    memset(indent,'\t',level);
    indent[level] = '\0';

#ifdef SUPPORT_0201XX_FILE_FORMAT
    if(MedmUseNewFileFormat) {
#endif
	fprintf(stream,"\n%s\"text update\" {",indent);
	writeDlObject(stream,&(dlTextUpdate->object),level+1);
	writeDlMonitor(stream,&(dlTextUpdate->monitor),level+1);
	if(dlTextUpdate->clrmod != STATIC)
	  fprintf(stream,"\n%s\tclrmod=\"%s\"",indent,
	    stringValueTable[dlTextUpdate->clrmod]);
	if(dlTextUpdate->align != HORIZ_LEFT)
	  fprintf(stream,"\n%s\talign=\"%s\"",indent,
	    stringValueTable[dlTextUpdate->align]);
	if(dlTextUpdate->format != MEDM_DECIMAL)
	  fprintf(stream,"\n%s\tformat=\"%s\"",indent,
	    stringValueTable[dlTextUpdate->format]);
	writeDlLimits(stream,&(dlTextUpdate->limits),level+1);
	fprintf(stream,"\n%s}",indent);
#ifdef SUPPORT_0201XX_FILE_FORMAT
    } else {
	fprintf(stream,"\n%s\"text update\" {",indent);
	writeDlObject(stream,&(dlTextUpdate->object),level+1);
	writeDlMonitor(stream,&(dlTextUpdate->monitor),level+1);
	fprintf(stream,"\n%s\tclrmod=\"%s\"",indent,
	  stringValueTable[dlTextUpdate->clrmod]);
	fprintf(stream,"\n%s\talign=\"%s\"",indent,
	  stringValueTable[dlTextUpdate->align]);
	fprintf(stream,"\n%s\tformat=\"%s\"",indent,
	  stringValueTable[dlTextUpdate->format]);
	writeDlLimits(stream,&(dlTextUpdate->limits),level+1);
	fprintf(stream,"\n%s}",indent);
    }
#endif
}

static void textUpdateInheritValues(ResourceBundle *pRCB, DlElement *p)
{
    DlTextUpdate *dlTextUpdate = p->structure.textUpdate;
    medmGetValues(pRCB,
      CTRL_RC,       &(dlTextUpdate->monitor.rdbk),
      CLR_RC,        &(dlTextUpdate->monitor.clr),
      BCLR_RC,       &(dlTextUpdate->monitor.bclr),
      CLRMOD_RC,     &(dlTextUpdate->clrmod),
      ALIGN_RC,      &(dlTextUpdate->align),
      FORMAT_RC,     &(dlTextUpdate->format),
      LIMITS_RC,     &(dlTextUpdate->limits),
      -1);
}

static void textUpdateGetValues(ResourceBundle *pRCB, DlElement *p)
{
    DlTextUpdate *dlTextUpdate = p->structure.textUpdate;
    medmGetValues(pRCB,
      X_RC,          &(dlTextUpdate->object.x),
      Y_RC,          &(dlTextUpdate->object.y),
      WIDTH_RC,      &(dlTextUpdate->object.width),
      HEIGHT_RC,     &(dlTextUpdate->object.height),
      CTRL_RC,       &(dlTextUpdate->monitor.rdbk),
      CLR_RC,        &(dlTextUpdate->monitor.clr),
      BCLR_RC,       &(dlTextUpdate->monitor.bclr),
      CLRMOD_RC,     &(dlTextUpdate->clrmod),
      ALIGN_RC,      &(dlTextUpdate->align),
      FORMAT_RC,     &(dlTextUpdate->format),
      LIMITS_RC,     &(dlTextUpdate->limits),
      -1);
}

static void textUpdateSetBackgroundColor(ResourceBundle *pRCB, DlElement *p)
{
    DlTextUpdate *dlTextUpdate = p->structure.textUpdate;
    medmGetValues(pRCB,
      BCLR_RC,       &(dlTextUpdate->monitor.bclr),
      -1);
}

static void textUpdateSetForegroundColor(ResourceBundle *pRCB, DlElement *p)
{
    DlTextUpdate *dlTextUpdate = p->structure.textUpdate;
    medmGetValues(pRCB,
      CLR_RC,        &(dlTextUpdate->monitor.clr),
      -1);
}
