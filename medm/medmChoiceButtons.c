/*************************************************************************\
* Copyright (c) 2002 The University of Chicago, as Operator of Argonne
* National Laboratory.
* Copyright (c) 2002 The Regents of the University of California, as
* Operator of Los Alamos National Laboratory.
* This file is distributed subject to a Software License Agreement found
* in the file LICENSE that is included with this distribution.
\*************************************************************************/
/*
 * GTK4/Cairo Choice Button controller (original medmChoiceButtons.c filename).
 */

#include "medm.h"
#include "cvtFast.h"
#include <gio/gio.h>
#include <ctype.h>

/* ================================================================== */
/* Choice Button                                                      */
/* ================================================================== */
static void choiceButtonGetValues(ResourceBundle *pRCB, DlElement *p);
static void choiceButtonInheritValues(ResourceBundle *pRCB, DlElement *p);
static void choiceButtonSetBackgroundColor(ResourceBundle *pRCB, DlElement *p);
static void choiceButtonSetForegroundColor(ResourceBundle *pRCB, DlElement *p);
static void choiceButtonDrawElement(DisplayInfo *displayInfo,
                                    DlElement *dlElement, cairo_t *cr);
void choiceButtonPress(DisplayInfo *di, DlElement *el, double x, double y);
void choiceButtonRelease(DisplayInfo *di, DlElement *el,
                                double x, double y);

static DlDispatchTable choiceButtonDlDispatchTable = {
    createDlChoiceButton,
    controllerDestroy,
    executeDlChoiceButton,
    hideDlChoiceButton,
    writeDlChoiceButton,
    NULL,
    choiceButtonGetValues,
    choiceButtonInheritValues,
    choiceButtonSetBackgroundColor,
    choiceButtonSetForegroundColor,
    genericMove,
    genericScale,
    genericOrient,
    NULL,
    controllerCleanup,
    choiceButtonDrawElement
};

static int choiceButtonCount(DlElement *el)
{
    MedmController *pc = controllerGet(el);
    if(pc && pc->record && pc->record->connected) {
        if(pc->record->dataType == DBF_ENUM &&
           pc->record->hopr > 0.0) {
            int n = (int)(pc->record->hopr + 1);
            if(n > 16) n = 16;
            return n;
        }
        /* Original rejects non-ENUM and hopr <= 0. */
        return 0;
    }
    /* Edit-mode preview: original creates toggle buttons without a
       record using the resource-bundle/default labels. */
    return 2;
}

static void choiceButtonCell(DlElement *el, int index, int count,
                             int *cx, int *cy, int *cw, int *ch)
{
    DlChoiceButton *cb = el->structure.choiceButton;
    DlObject *obj = &cb->object;

    switch(cb->stacking) {
    case COLUMN:
        *cw = MAX(1, (int)obj->width / count);
        *ch = obj->height;
        *cx = obj->x + index * (*cw);
        *cy = obj->y;
        break;
    case ROW_COLUMN: {
        int entries = (int)(sqrt((double)count) + 0.999);
        int cols, row, col;
        if(entries < 2) entries = 2;
        cols = entries;
        /* Original XmRowColumn: vertical orientation with numColumns =
           sqrtEntries, cells sized object/sqrtEntries; fill column-major. */
        *cw = MAX(1, (int)obj->width / cols);
        *ch = MAX(1, (int)obj->height / cols);
        col = index / cols;
        row = index % cols;
        *cx = obj->x + col * (*cw);
        *cy = obj->y + row * (*ch);
        break;
    }
    case ROW:
    default:
        *cw = obj->width;
        *ch = MAX(1, (int)obj->height / count);
        *cx = obj->x;
        *cy = obj->y + index * (*ch);
        break;
    }
}

static void choiceButtonDrawElement(DisplayInfo *displayInfo,
                                    DlElement *dlElement, cairo_t *cr)
{
    DlChoiceButton *cb = dlElement->structure.choiceButton;
    MedmController *pc = controllerGet(dlElement);
    DlObject *obj = &cb->object;
    Pixel fg = displayInfo->colormap ? displayInfo->colormap[cb->control.clr] :
        MEDM_RGB(0,0,0);
    Pixel bg = displayInfo->colormap ? displayInfo->colormap[cb->control.bclr] :
        MEDM_RGB(187,187,187);
    int n, i, selected = 0;
    int fontIdx;
    char defaultLabels[2][16];

    if(!displayInfo || !dlElement || !cr || dlElement->hidden) return;
    strcpy(defaultLabels[0], "0...");
    strcpy(defaultLabels[1], "1...");

    if(displayInfo->traversalMode == DL_EXECUTE) {
        Record *pr = pc ? pc->record : NULL;
        if(!pr || !pr->connected) {
            controllerFillRect(cr, obj, MEDM_RGB(255,255,255));
            return;
        }
        if(!pr->readAccess) {
            controllerFillRect(cr, obj, MEDM_RGB(0,0,0));
            return;
        }
        if(cb->clrmod == ALARM) {
            pr->monitorSeverityChanged = True;
            fg = alarmColor(pr->severity);
        }
        if(pr->dataType != DBF_ENUM || pr->hopr <= 0.0) return;
        selected = (pc && pc->localValueValid) ?
            (int)(pc->localValue + 0.5) : (int)(pr->value + 0.5);
    }
    n = choiceButtonCount(dlElement);
    if(n <= 0) return;
    if(selected < 0) selected = 0;
    if(selected >= n) selected = n - 1;

    fontIdx = controllerFontIndex(obj->height, 0.90);
    if(n > 1 && cb->stacking == ROW)
        fontIdx = controllerFontIndex(obj->height / (double)n, 0.9);
    else if(n > 1 && cb->stacking == COLUMN)
        fontIdx = controllerFontIndex(obj->height, 0.9);

    for(i = 0; i < n; i++) {
        int cx, cy, cw, ch;
        const char *label;
        choiceButtonCell(dlElement, i, n, &cx, &cy, &cw, &ch);
        medmDrawBevel(cr, cx, cy, cw, ch, (i != selected), bg);
        if(pc && pc->record && pc->record->connected &&
           pc->record->stateStrings[i]) {
            label = pc->record->stateStrings[i];
        } else {
            label = defaultLabels[i % 2];
        }
        medmDrawBoxText(cr, cx, cy, cw, ch, label, fontIdx, fg, True);
    }
}

void executeDlChoiceButton(DisplayInfo *displayInfo, DlElement *dlElement)
{
    DlChoiceButton *cb;

    if(!displayInfo || !dlElement) return;
    cb = dlElement->structure.choiceButton;
    if(dlElement->hidden) return;
    if(displayInfo->traversalMode == DL_EXECUTE) {
        controllerCreate(displayInfo, dlElement, cb->control.ctrl, True);
        dlElement->updateType = DYNAMIC_GRAPHIC;
    } else {
        dlElement->updateType = STATIC_GRAPHIC;
    }
    medmRequestRedraw(displayInfo);
}

void hideDlChoiceButton(DisplayInfo *displayInfo, DlElement *dlElement)
{
    hideWidgetElement(displayInfo, dlElement);
}

void choiceButtonPress(DisplayInfo *di, DlElement *el, double x, double y)
{
    MedmController *pc = controllerGet(el);
    int n, i;

    if(!pc || !pc->record || !pc->record->connected ||
       !pc->record->writeAccess) return;
    n = choiceButtonCount(el);
    if(n <= 0) return;
    for(i = 0; i < n; i++) {
        int cx, cy, cw, ch;
        choiceButtonCell(el, i, n, &cx, &cy, &cw, &ch);
        if(x >= cx && x < cx + cw && y >= cy && y < cy + ch) {
            pc->pressed = True;
            pc->pressIndex = i;
            if(di) medmRequestRedraw(di);
            break;
        }
    }
}

void choiceButtonRelease(DisplayInfo *di, DlElement *el,
                                double x, double y)
{
    MedmController *pc = controllerGet(el);
    int n, i = -1;

    if(!pc) return;
    n = choiceButtonCount(el);
    if(n > 0 && x >= 0 && y >= 0) {
        for(int k = 0; k < n; k++) {
            int cx, cy, cw, ch;
            choiceButtonCell(el, k, n, &cx, &cy, &cw, &ch);
            if(x >= cx && x < cx + cw && y >= cy && y < cy + ch) {
                i = k;
                break;
            }
        }
    }
    if(pc->pressed && pc->pressIndex >= 0 && i == pc->pressIndex &&
       pc->record && pc->record->connected && pc->record->writeAccess) {
        medmSendDouble(pc->record, (double)i);
        pc->localValueValid = True;
        pc->localValue = (double)i;
    }
    pc->pressed = False;
    pc->pressIndex = -1;
    if(di) medmRequestRedraw(di);
}

static void choiceButtonGetValues(ResourceBundle *pRCB, DlElement *p)
{
    DlChoiceButton *dlChoiceButton = p->structure.choiceButton;
    medmGetValues(pRCB,
      X_RC,          &(dlChoiceButton->object.x),
      Y_RC,          &(dlChoiceButton->object.y),
      WIDTH_RC,      &(dlChoiceButton->object.width),
      HEIGHT_RC,     &(dlChoiceButton->object.height),
      CTRL_RC,       &(dlChoiceButton->control.ctrl),
      CLR_RC,        &(dlChoiceButton->control.clr),
      BCLR_RC,       &(dlChoiceButton->control.bclr),
      CLRMOD_RC,     &(dlChoiceButton->clrmod),
      STACKING_RC,   &(dlChoiceButton->stacking),
      -1);
}

static void choiceButtonInheritValues(ResourceBundle *pRCB, DlElement *p)
{
    DlChoiceButton *dlChoiceButton = p->structure.choiceButton;
    medmGetValues(pRCB,
      CTRL_RC,       &(dlChoiceButton->control.ctrl),
      CLR_RC,        &(dlChoiceButton->control.clr),
      BCLR_RC,       &(dlChoiceButton->control.bclr),
      CLRMOD_RC,     &(dlChoiceButton->clrmod),
      STACKING_RC,   &(dlChoiceButton->stacking),
      -1);
}

static void choiceButtonSetBackgroundColor(ResourceBundle *pRCB, DlElement *p)
{
    DlChoiceButton *dlChoiceButton = p->structure.choiceButton;
    medmGetValues(pRCB, BCLR_RC, &(dlChoiceButton->control.bclr), -1);
}

static void choiceButtonSetForegroundColor(ResourceBundle *pRCB, DlElement *p)
{
    DlChoiceButton *dlChoiceButton = p->structure.choiceButton;
    medmGetValues(pRCB, CLR_RC, &(dlChoiceButton->control.clr), -1);
}

DlElement *createDlChoiceButton(DlElement *p)
{
    DlChoiceButton *dlChoiceButton;
    DlElement *dlElement;

    dlChoiceButton = (DlChoiceButton *)malloc(sizeof(DlChoiceButton));
    if(!dlChoiceButton) return 0;
    if(p) {
	*dlChoiceButton = *(p->structure.choiceButton);
    } else {
	objectAttributeInit(&(dlChoiceButton->object));
	controlAttributeInit(&(dlChoiceButton->control));
	dlChoiceButton->clrmod = STATIC;
	dlChoiceButton->stacking = ROW;
    }

    if(!(dlElement = createDlElement(DL_ChoiceButton,
      (XtPointer)      dlChoiceButton,
      &choiceButtonDlDispatchTable))) {
	free(dlChoiceButton);
    }
    return(dlElement);
}

DlElement *parseChoiceButton(DisplayInfo *displayInfo)
{
    char token[MAX_TOKEN_LENGTH];
    TOKEN tokenType;
    int nestingLevel = 0;
    DlChoiceButton *dlChoiceButton;
    DlElement *dlElement = createDlChoiceButton(NULL);

    if(!dlElement) return 0;
    dlChoiceButton = dlElement->structure.choiceButton;

    do {
	switch( (tokenType=getToken(displayInfo,token)) ) {
	case T_WORD:
	    if(!strcmp(token,"object"))
	      parseObject(displayInfo,&(dlChoiceButton->object));
	    else if(!strcmp(token,"control"))
	      parseControl(displayInfo,&(dlChoiceButton->control));
	    else if(!strcmp(token,"clrmod")) {
		getToken(displayInfo,token);
		getToken(displayInfo,token);
		if(!strcmp(token,"static"))
		  dlChoiceButton->clrmod = STATIC;
		else if(!strcmp(token,"alarm"))
		  dlChoiceButton->clrmod = ALARM;
		else if(!strcmp(token,"discrete"))
		  dlChoiceButton->clrmod = DISCRETE;
	    } else if(!strcmp(token,"stacking")) {
		getToken(displayInfo,token);
		getToken(displayInfo,token);
		if(!strcmp(token,"row"))
		  dlChoiceButton->stacking = ROW;
		else if(!strcmp(token,"column"))
		  dlChoiceButton->stacking = COLUMN;
		else if(!strcmp(token,"row column"))
		  dlChoiceButton->stacking = ROW_COLUMN;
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

void writeDlChoiceButton(FILE *stream, DlElement *dlElement, int level)
{
    char indent[16];
    DlChoiceButton *dlChoiceButton = dlElement->structure.choiceButton;

    memset(indent,'\t',level);
    indent[level] = '\0';

#ifdef SUPPORT_0201XX_FILE_FORMAT
    if(MedmUseNewFileFormat) {
#endif
	fprintf(stream,"\n%s\"choice button\" {",indent);
	writeDlObject(stream,&(dlChoiceButton->object),level+1);
	writeDlControl(stream,&(dlChoiceButton->control),level+1);
	if(dlChoiceButton->clrmod != STATIC)
	  fprintf(stream,"\n%s\tclrmod=\"%s\"",indent,
	    stringValueTable[dlChoiceButton->clrmod]);
	if(dlChoiceButton->stacking != ROW)
	  fprintf(stream,"\n%s\tstacking=\"%s\"",indent,
	    stringValueTable[dlChoiceButton->stacking]);
	fprintf(stream,"\n%s}",indent);
#ifdef SUPPORT_0201XX_FILE_FORMAT
    } else {
	fprintf(stream,"\n%s\"choice button\" {",indent);
	writeDlObject(stream,&(dlChoiceButton->object),level+1);
	writeDlControl(stream,&(dlChoiceButton->control),level+1);
	fprintf(stream,"\n%s\tclrmod=\"%s\"",indent,
	  stringValueTable[dlChoiceButton->clrmod]);
	fprintf(stream,"\n%s\tstacking=\"%s\"",indent,
	  stringValueTable[dlChoiceButton->stacking]);
	fprintf(stream,"\n%s}",indent);
    }
#endif
}

