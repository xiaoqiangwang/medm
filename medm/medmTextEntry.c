/*************************************************************************\
* Copyright (c) 2002 The University of Chicago, as Operator of Argonne
* National Laboratory.
* Copyright (c) 2002 The Regents of the University of California, as
* Operator of Los Alamos National Laboratory.
* This file is distributed subject to a Software License Agreement found
* in the file LICENSE that is included with this distribution.
\*************************************************************************/
/*
 * GTK4/Cairo Text Entry controller (original medmTextEntry.c filename).
 */

#include "medm.h"
#include "cvtFast.h"
#include <gio/gio.h>
#include <ctype.h>

/* ================================================================== */
/* Text Entry                                                         */
/* ================================================================== */
static void textEntryGetLimits(DlElement *pE, DlLimits **ppL, char **pN);
static void textEntryInheritValues(ResourceBundle *pRCB, DlElement *p);
static void textEntrySetBackgroundColor(ResourceBundle *pRCB, DlElement *p);
static void textEntrySetForegroundColor(ResourceBundle *pRCB, DlElement *p);
static void textEntryGetValues(ResourceBundle *pRCB, DlElement *p);
static void textEntryDrawElement(DisplayInfo *displayInfo, DlElement *dlElement,
                                 cairo_t *cr);

static DlDispatchTable textEntryDlDispatchTable = {
    createDlTextEntry,
    controllerDestroy,
    executeDlTextEntry,
    hideDlTextEntry,
    writeDlTextEntry,
    textEntryGetLimits,
    textEntryGetValues,
    textEntryInheritValues,
    textEntrySetBackgroundColor,
    textEntrySetForegroundColor,
    genericMove,
    genericScale,
    genericOrient,
    NULL,
    controllerCleanup,
    textEntryDrawElement
};

static void textEntryFormat(Record *pr, DlTextEntry *te, char *buf, int size)
{
    double value = 0.0;
    short precision = 0;
    int status = 0;
    char *array;

    buf[0] = '\0';
    if(!pr) return;
    switch(pr->dataType) {
    case DBF_STRING:
        array = (char *)pr->array;
        if(array) {
            strncpy(buf, array, MIN(size - 1, MAX_TEXT_UPDATE_WIDTH - 1));
            buf[MIN(size - 1, MAX_TEXT_UPDATE_WIDTH - 1)] = '\0';
        }
        return;
    case DBF_ENUM:
        if(pr->precision >= 0 && pr->hopr + 1 > 0) {
            int i = (int)pr->value;
            if(i >= 0 && i < (int)pr->hopr + 1 && pr->stateStrings[i]) {
                strncpy(buf, pr->stateStrings[i], size - 1);
                buf[size - 1] = '\0';
                return;
            }
            snprintf(buf, size, " ");
            return;
        }
        value = pr->value;
        break;
    case DBF_CHAR:
        if(te->format == STRING) {
            array = (char *)pr->array;
            if(array) {
                int n = MIN(pr->elementCount, (int)size - 1);
                strncpy(buf, array, n);
                buf[n] = '\0';
            }
            return;
        }
        /* fall through */
    case DBF_INT:
    case DBF_LONG:
    case DBF_FLOAT:
    case DBF_DOUBLE:
        value = pr->value;
        precision = te->limits.prec;
        break;
    default:
        return;
    }
    if(precision < 0) precision = 0;
    if(precision > 17) precision = 17;
    switch(te->format) {
    case STRING:
    case MEDM_DECIMAL:
        cvtDoubleToString(value, buf, precision);
        break;
    case EXPONENTIAL:
        cvtDoubleToExpString(value, buf, precision);
        break;
    case ENGR_NOTATION:
        localCvtDoubleToExpNotationString(value, buf, precision);
        break;
    case COMPACT:
        cvtDoubleToCompactString(value, buf, precision);
        break;
    case TRUNCATED:
        cvtLongToString((long)value, buf);
        break;
    case HEXADECIMAL:
        localCvtLongToHexString((long)value, buf);
        break;
    case SEXAGESIMAL:
        medmLocalCvtDoubleToSexaStr(value, buf, precision, 0.0, 0.0, &status);
        break;
    case SEXAGESIMAL_HMS:
        medmLocalCvtDoubleToSexaStr(value * 12.0 / M_PI, buf, precision,
                                    0.0, 0.0, &status);
        break;
    case SEXAGESIMAL_DMS:
        medmLocalCvtDoubleToSexaStr(value * 180.0 / M_PI, buf, precision,
                                    0.0, 0.0, &status);
        break;
    case OCTAL:
        cvtLongToOctalString((long)value, buf);
        break;
    default:
        cvtDoubleToString(value, buf, precision);
        break;
    }
}

static void textEntryDrawElement(DisplayInfo *displayInfo, DlElement *dlElement,
                                 cairo_t *cr)
{
    DlTextEntry *te = dlElement->structure.textEntry;
    MedmController *pc = controllerGet(dlElement);
    DlObject *obj = &te->object;
    Pixel fg, bg;
    char buf[MAX_TOKEN_LENGTH];
    int fontIdx;

    if(!displayInfo || !dlElement || !cr || dlElement->hidden) return;
    if(!controllerStateCheck(displayInfo, dlElement, pc, cr, &fg, &bg,
                             alarmColor(0), NULL))
        return;

    medmDrawBevel(cr, obj->x, obj->y, obj->width, obj->height, False, bg);
    medmSetSourcePixel(cr, bg);
    cairo_rectangle(cr, obj->x + 2, obj->y + 2, obj->width - 4,
                    obj->height - 4);
    cairo_fill(cr);

    buf[0] = '\0';
    if(displayInfo->traversalMode == DL_EXECUTE && pc && pc->record &&
       pc->record->connected) {
        textEntryFormat(pc->record, te, buf, sizeof(buf));
    }
    fontIdx = controllerFontIndex(obj->height, 0.90);
    medmDrawBoxText(cr, obj->x + 3, obj->y + 2, obj->width - 6,
                    obj->height - 4, buf, fontIdx, fg, False);
}

void executeDlTextEntry(DisplayInfo *displayInfo, DlElement *dlElement)
{
    DlTextEntry *te;

    if(!displayInfo || !dlElement) return;
    te = dlElement->structure.textEntry;
    if(dlElement->hidden) return;
    updatePvLimits(&te->limits);
    if(displayInfo->traversalMode == DL_EXECUTE) {
        controllerCreate(displayInfo, dlElement, te->control.ctrl, True);
        dlElement->updateType = DYNAMIC_GRAPHIC;
    } else {
        dlElement->updateType = STATIC_GRAPHIC;
    }
    medmRequestRedraw(displayInfo);
}

void hideDlTextEntry(DisplayInfo *displayInfo, DlElement *dlElement)
{
    hideWidgetElement(displayInfo, dlElement);
}

void medmTextEntryGetText(DlElement *el, char *buf, int size)
{
    DlTextEntry *te;
    MedmController *pc;

    if(!el || !buf || size < 1) return;
    buf[0] = '\0';
    te = el->structure.textEntry;
    pc = controllerGet(el);
    if(pc && pc->record && pc->record->connected) {
        textEntryFormat(pc->record, te, buf, size);
    }
}

static void textEntryInvalidValue(DlElement *el, Record *pr,
                                  const char *text, Boolean withInfo)
{
    MedmController *pc = controllerGet(el);
    char msg[BUFSIZ];

    if(withInfo) {
        snprintf(msg, sizeof(msg),
            "textEntryValueChanged: Invalid value:\n"
            "  Name: %s\n  Value: \"%s\"\n"
            " [Use PV Info to determine valid values]\n",
            pr->name ? pr->name : "NULL", text);
    } else {
        snprintf(msg, sizeof(msg),
            "textEntryValueChanged: Invalid value:\n"
            "  Name: %s\n  Value: \"%s\"\n",
            pr->name ? pr->name : "NULL", text);
    }
    medmPostMsg(1, "%s", msg);
    medmShowMessageDialog(pc ? pc->displayInfo : currentDisplayInfo,
                          "Text Entry", msg);
}

void medmTextEntryCommit(DlElement *el, const char *text)
{
    DlTextEntry *te;
    MedmController *pc;
    Record *pr;
    char *end = NULL;
    char *copy;
    double value;
    long longValue;
    int status;
    Boolean matched;

    if(!el || !text) return;
    te = el->structure.textEntry;
    pc = controllerGet(el);
    if(!pc || !pc->record || !pc->record->connected ||
       !pc->record->writeAccess) return;
    pr = pc->record;

    copy = g_strdup(text);
    if(!copy) return;

    switch(pr->dataType) {
    case DBF_STRING:
        if(strlen(copy) >= MAX_STRING_SIZE)
            copy[MAX_STRING_SIZE - 1] = '\0';
        medmSendString(pr, copy);
        break;
    case DBF_ENUM:
        if(strlen(copy) >= MAX_STRING_SIZE)
            copy[MAX_STRING_SIZE - 1] = '\0';
        matched = False;
        for(int i = 0; i <= (int)pr->hopr && i < 16; i++) {
            if(pr->stateStrings[i] && !strcmp(copy, pr->stateStrings[i])) {
                medmSendString(pr, copy);
                matched = True;
                break;
            }
        }
        if(!matched) {
            if(te->format == OCTAL) {
                longValue = (long)strtoul(copy, &end, 8);
            } else if(te->format == HEXADECIMAL) {
                longValue = (long)strtoul(copy, &end, 16);
            } else if(strlen(copy) > 2 && copy[0] == '0' &&
                      (copy[1] == 'x' || copy[1] == 'X')) {
                longValue = (long)strtoul(copy, &end, 16);
            } else {
                longValue = strtol(copy, &end, 10);
            }
            if(end != copy && *end == '\0' &&
               longValue >= 0 && longValue <= (long)pr->hopr) {
                medmSendLong(pr, longValue);
            } else {
                textEntryInvalidValue(el, pr, text, True);
            }
        }
        break;
    case DBF_INT:
    case DBF_LONG:
        if(te->format == OCTAL) {
            longValue = (long)strtoul(copy, &end, 8);
        } else if(te->format == HEXADECIMAL) {
            longValue = (long)strtoul(copy, &end, 16);
        } else if(strlen(copy) > 2 && copy[0] == '0' &&
                  (copy[1] == 'x' || copy[1] == 'X')) {
            longValue = (long)strtoul(copy, &end, 16);
        } else {
            longValue = (long)strtoul(copy, &end, 10);
        }
        if(end != copy && *end == '\0') {
            medmSendLong(pr, longValue);
        } else {
            textEntryInvalidValue(el, pr, text, False);
        }
        break;
    case DBF_CHAR:
        if(te->format == STRING) {
            unsigned long len = MIN((unsigned long)pr->elementCount,
                                    (unsigned long)(strlen(copy) + 1));
            if(len == 0) len = 1;
            copy[len - 1] = '\0';
            medmSendCharacterArray(pr, copy, len);
            break;
        }
        /* fall through */
    default:
        if(te->format == OCTAL) {
            value = (double)strtoul(copy, &end, 8);
        } else if(te->format == HEXADECIMAL) {
            value = (double)strtoul(copy, &end, 16);
        } else if(te->format == SEXAGESIMAL) {
            value = strtos(copy, pr->hopr, pr->lopr, &end, &status);
        } else if(te->format == SEXAGESIMAL_HMS) {
            value = strtos(copy, pr->hopr, pr->lopr, &end, &status);
            value *= M_PI / 12.0;
        } else if(te->format == SEXAGESIMAL_DMS) {
            value = strtos(copy, pr->hopr, pr->lopr, &end, &status);
            value *= M_PI / 180.0;
        } else if(strlen(copy) > 2 && copy[0] == '0' &&
                  (copy[1] == 'x' || copy[1] == 'X')) {
            value = (double)strtoul(copy, &end, 16);
        } else {
            value = (double)strtod(copy, &end);
        }
        if(end != copy && *end == '\0') {
            medmSendDouble(pr, value);
        } else {
            textEntryInvalidValue(el, pr, text, False);
        }
        break;
    }
    g_free(copy);
}

static void textEntryGetLimits(DlElement *pE, DlLimits **ppL, char **pN)
{
    DlTextEntry *dlTextEntry = pE->structure.textEntry;
    *(ppL) = &(dlTextEntry->limits);
    *(pN) = dlTextEntry->control.ctrl;
}

static void textEntryInheritValues(ResourceBundle *pRCB, DlElement *p)
{
    DlTextEntry *dlTextEntry = p->structure.textEntry;
    medmGetValues(pRCB,
      CTRL_RC,       &(dlTextEntry->control.ctrl),
      CLR_RC,        &(dlTextEntry->control.clr),
      BCLR_RC,       &(dlTextEntry->control.bclr),
      CLRMOD_RC,     &(dlTextEntry->clrmod),
      FORMAT_RC,     &(dlTextEntry->format),
      LIMITS_RC,     &(dlTextEntry->limits),
      -1);
}

static void textEntryGetValues(ResourceBundle *pRCB, DlElement *p)
{
    DlTextEntry *dlTextEntry = p->structure.textEntry;
    medmGetValues(pRCB,
      X_RC,          &(dlTextEntry->object.x),
      Y_RC,          &(dlTextEntry->object.y),
      WIDTH_RC,      &(dlTextEntry->object.width),
      HEIGHT_RC,     &(dlTextEntry->object.height),
      CTRL_RC,       &(dlTextEntry->control.ctrl),
      CLR_RC,        &(dlTextEntry->control.clr),
      BCLR_RC,       &(dlTextEntry->control.bclr),
      CLRMOD_RC,     &(dlTextEntry->clrmod),
      FORMAT_RC,     &(dlTextEntry->format),
      LIMITS_RC,     &(dlTextEntry->limits),
      -1);
}

static void textEntrySetBackgroundColor(ResourceBundle *pRCB, DlElement *p)
{
    DlTextEntry *dlTextEntry = p->structure.textEntry;
    medmGetValues(pRCB, BCLR_RC, &(dlTextEntry->control.bclr), -1);
}

static void textEntrySetForegroundColor(ResourceBundle *pRCB, DlElement *p)
{
    DlTextEntry *dlTextEntry = p->structure.textEntry;
    medmGetValues(pRCB, CLR_RC, &(dlTextEntry->control.clr), -1);
}

DlElement *createDlTextEntry(DlElement *p)
{
    DlTextEntry *dlTextEntry;
    DlElement *dlElement;

    dlTextEntry = (DlTextEntry *)malloc(sizeof(DlTextEntry));
    if(!dlTextEntry) return 0;
    if(p) {
	*dlTextEntry = *(p->structure.textEntry);
    } else {
	objectAttributeInit(&(dlTextEntry->object));
	controlAttributeInit(&(dlTextEntry->control));
	limitsAttributeInit(&(dlTextEntry->limits));
	dlTextEntry->limits.loprSrc0 = PV_LIMITS_UNUSED;
	dlTextEntry->limits.loprSrc = PV_LIMITS_UNUSED;
	dlTextEntry->limits.hoprSrc0 = PV_LIMITS_UNUSED;
	dlTextEntry->limits.hoprSrc = PV_LIMITS_UNUSED;
	dlTextEntry->clrmod = STATIC;
	dlTextEntry->format = MEDM_DECIMAL;
    }

    if(!(dlElement = createDlElement(DL_TextEntry,
      (XtPointer)      dlTextEntry,
      &textEntryDlDispatchTable))) {
	free(dlTextEntry);
    }
    return dlElement;
}

DlElement *parseTextEntry(DisplayInfo *displayInfo)
{
    char token[MAX_TOKEN_LENGTH];
    TOKEN tokenType;
    int nestingLevel = 0;
    DlTextEntry *dlTextEntry;
    DlElement *dlElement = createDlTextEntry(NULL);
    int i = 0;

    if(!dlElement) return 0;
    dlTextEntry = dlElement->structure.textEntry;
    do {
	switch( (tokenType=getToken(displayInfo,token)) ) {
	case T_WORD:
	    if(!strcmp(token,"object"))
	      parseObject(displayInfo,&(dlTextEntry->object));
	    else if(!strcmp(token,"control"))
	      parseControl(displayInfo,&(dlTextEntry->control));
	    else if(!strcmp(token,"clrmod")) {
		getToken(displayInfo,token);
		getToken(displayInfo,token);
		for(i=FIRST_COLOR_MODE;i<FIRST_COLOR_MODE+NUM_COLOR_MODES;i++) {
		    if(!strcmp(token,stringValueTable[i])) {
			dlTextEntry->clrmod = i;
			break;
		    }
		}
	    } else if(!strcmp(token,"format")) {
		getToken(displayInfo,token);
		getToken(displayInfo,token);
		for(i=FIRST_TEXT_FORMAT;i<FIRST_TEXT_FORMAT+NUM_TEXT_FORMATS; i++) {
		    if(!strcmp(token,stringValueTable[i])) {
			dlTextEntry->format = i;
			break;
		    }
		}
	    } else if(!strcmp(token,"limits")) {
		parseLimits(displayInfo,&(dlTextEntry->limits));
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

void writeDlTextEntry(FILE *stream, DlElement *dlElement, int level)
{
    char indent[16];
    DlTextEntry *dlTextEntry = dlElement->structure.textEntry;

    memset(indent,'\t',level);
    indent[level] = '\0';

#ifdef SUPPORT_0201XX_FILE_FORMAT
    if(MedmUseNewFileFormat) {
#endif
	fprintf(stream,"\n%s\"text entry\" {",indent);
	writeDlObject(stream,&(dlTextEntry->object),level+1);
	writeDlControl(stream,&(dlTextEntry->control),level+1);
	if(dlTextEntry->clrmod != STATIC)
	  fprintf(stream,"\n%s\tclrmod=\"%s\"",indent,
	    stringValueTable[dlTextEntry->clrmod]);
	if(dlTextEntry->format != MEDM_DECIMAL)
	  fprintf(stream,"\n%s\tformat=\"%s\"",indent,
	    stringValueTable[dlTextEntry->format]);
	writeDlLimits(stream,&(dlTextEntry->limits),level+1);
	fprintf(stream,"\n%s}",indent);
#ifdef SUPPORT_0201XX_FILE_FORMAT
    } else {
	fprintf(stream,"\n%s\"text entry\" {",indent);
	writeDlObject(stream,&(dlTextEntry->object),level+1);
	writeDlControl(stream,&(dlTextEntry->control),level+1);
	fprintf(stream,"\n%s\tclrmod=\"%s\"",indent,
	  stringValueTable[dlTextEntry->clrmod]);
	fprintf(stream,"\n%s\tformat=\"%s\"",indent,
	  stringValueTable[dlTextEntry->format]);
	writeDlLimits(stream,&(dlTextEntry->limits),level+1);
	fprintf(stream,"\n%s}",indent);
    }
#endif
}

