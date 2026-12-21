/*************************************************************************\
* Copyright (c) 2002 The University of Chicago, as Operator of Argonne
* National Laboratory.
* Copyright (c) 2002 The Regents of the University of California, as
* Operator of Los Alamos National Laboratory.
* This file is distributed subject to a Software License Agreement found
* in the file LICENSE that is included with this distribution.
\*************************************************************************/
/*
 * GTK4/Cairo Message Button controller (original medmMessageButton.c filename).
 */

#include "medm.h"
#include "cvtFast.h"
#include <gio/gio.h>
#include <ctype.h>

/* ================================================================== */
/* Message Button                                                     */
/* ================================================================== */
static void messageButtonGetValues(ResourceBundle *pRCB, DlElement *p);
static void messageButtonInheritValues(ResourceBundle *pRCB, DlElement *p);
static void messageButtonSetBackgroundColor(ResourceBundle *pRCB, DlElement *p);
static void messageButtonSetForegroundColor(ResourceBundle *pRCB, DlElement *p);
static void messageButtonDrawElement(DisplayInfo *displayInfo,
                                     DlElement *dlElement, cairo_t *cr);

static DlDispatchTable messageButtonDlDispatchTable = {
    createDlMessageButton,
    controllerDestroy,
    executeDlMessageButton,
    hideDlMessageButton,
    writeDlMessageButton,
    NULL,
    messageButtonGetValues,
    messageButtonInheritValues,
    messageButtonSetBackgroundColor,
    messageButtonSetForegroundColor,
    genericMove,
    genericScale,
    genericOrient,
    NULL,
    controllerCleanup,
    messageButtonDrawElement
};

static void messageButtonDrawElement(DisplayInfo *displayInfo,
                                     DlElement *dlElement, cairo_t *cr)
{
    DlMessageButton *mb = dlElement->structure.messageButton;
    MedmController *pc = controllerGet(dlElement);
    DlObject *obj = &mb->object;
    Pixel fg = displayInfo->colormap ? displayInfo->colormap[mb->control.clr] :
        MEDM_RGB(0,0,0);
    Pixel bg = displayInfo->colormap ? displayInfo->colormap[mb->control.bclr] :
        MEDM_RGB(187,187,187);
    Boolean pressed = pc ? pc->pressed : False;
    int fontIdx;

    if(!displayInfo || !dlElement || !cr || dlElement->hidden) return;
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
        if(mb->clrmod == ALARM) {
            pr->monitorSeverityChanged = True;
            fg = alarmColor(pr->severity);
        }
    }
    medmDrawBevel(cr, obj->x, obj->y, obj->width, obj->height,
                  !pressed, bg);
    fontIdx = controllerFontIndex(obj->height, 0.90);
    medmDrawBoxText(cr, obj->x, obj->y, obj->width, obj->height,
                    mb->label, fontIdx, fg, True);
}

void executeDlMessageButton(DisplayInfo *displayInfo, DlElement *dlElement)
{
    DlMessageButton *mb;

    if(!displayInfo || !dlElement) return;
    mb = dlElement->structure.messageButton;
    if(dlElement->hidden) return;
    if(displayInfo->traversalMode == DL_EXECUTE) {
        controllerCreate(displayInfo, dlElement, mb->control.ctrl, True);
        dlElement->updateType = DYNAMIC_GRAPHIC;
    } else {
        dlElement->updateType = STATIC_GRAPHIC;
    }
    medmRequestRedraw(displayInfo);
}

void hideDlMessageButton(DisplayInfo *displayInfo, DlElement *dlElement)
{
    hideWidgetElement(displayInfo, dlElement);
}

static Boolean messageValueFromString(Record *pr, const char *msg, double *val)
{
    int i;
    char *end;

    if(!msg || !*msg) return False;
    if(pr->dataType == DBF_ENUM) {
        for(i = 0; i < pr->hopr + 1 && i < 16; i++) {
            if(pr->stateStrings[i] && !strcmp(msg, pr->stateStrings[i])) {
                *val = (double)i;
                return True;
            }
        }
    }
    *val = strtod(msg, &end);
    return (end != msg && *end == '\0') ? True : False;
}

void messageButtonPress(DisplayInfo *di, DlElement *el)
{
    DlMessageButton *mb = el->structure.messageButton;
    MedmController *pc = controllerGet(el);
    Record *pr;

    if(!pc) return;
    pr = pc->record;
    if(pr && pr->connected && pr->writeAccess &&
       mb->press_msg[0] != '\0') {
        if(pr->dataType == DBF_STRING) {
            medmSendString(pr, mb->press_msg);
        } else {
            double val = 0.0;
            if(messageValueFromString(pr, mb->press_msg, &val)) {
                medmSendDouble(pr, val);
            }
        }
    }
    pc->pressed = True;
    if(di) medmRequestRedraw(di);
}

void messageButtonRelease(DisplayInfo *di, DlElement *el)
{
    DlMessageButton *mb = el->structure.messageButton;
    MedmController *pc = controllerGet(el);
    Record *pr;

    if(!pc) return;
    pr = pc->record;
    if(pc->pressed && pr && pr->connected && pr->writeAccess &&
       mb->release_msg[0] != '\0') {
        if(pr->dataType == DBF_STRING) {
            medmSendString(pr, mb->release_msg);
        } else {
            double val = 0.0;
            if(messageValueFromString(pr, mb->release_msg, &val)) {
                medmSendDouble(pr, val);
            }
        }
    }
    pc->pressed = False;
    if(di) medmRequestRedraw(di);
}

static void messageButtonGetValues(ResourceBundle *pRCB, DlElement *p)
{
    DlMessageButton *dlMessageButton = p->structure.messageButton;
    medmGetValues(pRCB,
      X_RC,          &(dlMessageButton->object.x),
      Y_RC,          &(dlMessageButton->object.y),
      WIDTH_RC,      &(dlMessageButton->object.width),
      HEIGHT_RC,     &(dlMessageButton->object.height),
      CTRL_RC,       &(dlMessageButton->control.ctrl),
      CLR_RC,        &(dlMessageButton->control.clr),
      BCLR_RC,       &(dlMessageButton->control.bclr),
      MSG_LABEL_RC,  &(dlMessageButton->label),
      PRESS_MSG_RC,  &(dlMessageButton->press_msg),
      RELEASE_MSG_RC,&(dlMessageButton->release_msg),
      CLRMOD_RC,     &(dlMessageButton->clrmod),
      -1);
}

static void messageButtonInheritValues(ResourceBundle *pRCB, DlElement *p)
{
    DlMessageButton *dlMessageButton = p->structure.messageButton;
    medmGetValues(pRCB,
      CTRL_RC,       &(dlMessageButton->control.ctrl),
      CLR_RC,        &(dlMessageButton->control.clr),
      BCLR_RC,       &(dlMessageButton->control.bclr),
      CLRMOD_RC,     &(dlMessageButton->clrmod),
      -1);
}

static void messageButtonSetBackgroundColor(ResourceBundle *pRCB, DlElement *p)
{
    DlMessageButton *dlMessageButton = p->structure.messageButton;
    medmGetValues(pRCB, BCLR_RC, &(dlMessageButton->control.bclr), -1);
}

static void messageButtonSetForegroundColor(ResourceBundle *pRCB, DlElement *p)
{
    DlMessageButton *dlMessageButton = p->structure.messageButton;
    medmGetValues(pRCB, CLR_RC, &(dlMessageButton->control.clr), -1);
}

DlElement *createDlMessageButton(DlElement *p)
{
    DlMessageButton *dlMessageButton;
    DlElement *dlElement;

    dlMessageButton = (DlMessageButton *)malloc(sizeof(DlMessageButton));
    if(!dlMessageButton) return 0;
    if(p) {
	*dlMessageButton = *(p->structure.messageButton);
    } else {
	objectAttributeInit(&(dlMessageButton->object));
	controlAttributeInit(&(dlMessageButton->control));
	dlMessageButton->label[0] = '\0';
	dlMessageButton->press_msg[0] = '\0';
	dlMessageButton->release_msg[0] = '\0';
	dlMessageButton->clrmod = STATIC;
    }

    if(!(dlElement = createDlElement(DL_MessageButton,
      (XtPointer) dlMessageButton,
      &messageButtonDlDispatchTable))) {
	free(dlMessageButton);
    }
    return(dlElement);
}

DlElement *parseMessageButton(DisplayInfo *displayInfo)
{
    char token[MAX_TOKEN_LENGTH];
    TOKEN tokenType;
    int nestingLevel = 0;
    DlMessageButton *dlMessageButton;
    DlElement *dlElement = createDlMessageButton(NULL);

    if(!dlElement) return 0;
    dlMessageButton = dlElement->structure.messageButton;

    do {
	switch( (tokenType=getToken(displayInfo,token)) ) {
	case T_WORD:
	    if(!strcmp(token,"object"))
	      parseObject(displayInfo,&(dlMessageButton->object));
	    else if(!strcmp(token,"control"))
	      parseControl(displayInfo,&(dlMessageButton->control));
	    else if(!strcmp(token,"press_msg")) {
		getToken(displayInfo,token);
		getToken(displayInfo,token);
		strcpy(dlMessageButton->press_msg,token);
	    } else if(!strcmp(token,"release_msg")) {
		getToken(displayInfo,token);
		getToken(displayInfo,token);
		strcpy(dlMessageButton->release_msg,token);
	    } else if(!strcmp(token,"label")) {
		getToken(displayInfo,token);
		getToken(displayInfo,token);
		strcpy(dlMessageButton->label,token);
	    } else if(!strcmp(token,"clrmod")) {
		getToken(displayInfo,token);
		getToken(displayInfo,token);
		if(!strcmp(token,"static"))
		  dlMessageButton->clrmod = STATIC;
		else if(!strcmp(token,"alarm"))
		  dlMessageButton->clrmod = ALARM;
		else if(!strcmp(token,"discrete"))
		  dlMessageButton->clrmod = DISCRETE;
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

void writeDlMessageButton(FILE *stream, DlElement *dlElement, int level)
{
    char indent[16];
    DlMessageButton *dlMessageButton = dlElement->structure.messageButton;

    memset(indent,'\t',level);
    indent[level] = '\0';

#ifdef SUPPORT_0201XX_FILE_FORMAT
    if(MedmUseNewFileFormat) {
#endif
	fprintf(stream,"\n%s\"message button\" {",indent);
	writeDlObject(stream,&(dlMessageButton->object),level+1);
	writeDlControl(stream,&(dlMessageButton->control),level+1);
	if(dlMessageButton->label[0] != '\0')
	  fprintf(stream,"\n%s\tlabel=\"%s\"",indent,dlMessageButton->label);
	if(dlMessageButton->press_msg[0] != '\0')
	  fprintf(stream,"\n%s\tpress_msg=\"%s\"",indent,dlMessageButton->press_msg);
	if(dlMessageButton->release_msg[0] != '\0')
	  fprintf(stream,"\n%s\trelease_msg=\"%s\"",
	    indent,dlMessageButton->release_msg);
	if(dlMessageButton->clrmod != STATIC)
	  fprintf(stream,"\n%s\tclrmod=\"%s\"",indent,
	    stringValueTable[dlMessageButton->clrmod]);
	fprintf(stream,"\n%s}",indent);
#ifdef SUPPORT_0201XX_FILE_FORMAT
    } else {
	fprintf(stream,"\n%s\"message button\" {",indent);
	writeDlObject(stream,&(dlMessageButton->object),level+1);
	writeDlControl(stream,&(dlMessageButton->control),level+1);
	fprintf(stream,"\n%s\tlabel=\"%s\"",indent,dlMessageButton->label);
	fprintf(stream,"\n%s\tpress_msg=\"%s\"",indent,dlMessageButton->press_msg);
	fprintf(stream,"\n%s\trelease_msg=\"%s\"",
	  indent,dlMessageButton->release_msg);
	fprintf(stream,"\n%s\tclrmod=\"%s\"",indent,
	  stringValueTable[dlMessageButton->clrmod]);
	fprintf(stream,"\n%s}",indent);
    }
#endif
}

