/*************************************************************************\
* Copyright (c) 2002 The University of Chicago, as Operator of Argonne
* National Laboratory.
* Copyright (c) 2002 The Regents of the University of California, as
* Operator of Los Alamos National Laboratory.
* This file is distributed subject to a Software License Agreement found
* in the file LICENSE that is included with this distribution.
\*************************************************************************/
/*
 * GTK4/Cairo Menu controller (original medmMenu.c filename).
 */

#include "medm.h"
#include "cvtFast.h"
#include <gio/gio.h>
#include <ctype.h>

/* ================================================================== */
/* Menu                                                               */
/* ================================================================== */
static void menuGetValues(ResourceBundle *pRCB, DlElement *p);
static void menuInheritValues(ResourceBundle *pRCB, DlElement *p);
static void menuSetBackgroundColor(ResourceBundle *pRCB, DlElement *p);
static void menuSetForegroundColor(ResourceBundle *pRCB, DlElement *p);
static void menuDrawElement(DisplayInfo *displayInfo, DlElement *dlElement,
                            cairo_t *cr);
void menuPress(DisplayInfo *di, DlElement *el);

static DlDispatchTable menuDlDispatchTable = {
    createDlMenu,
    controllerDestroy,
    executeDlMenu,
    hideDlMenu,
    writeDlMenu,
    NULL,
    menuGetValues,
    menuInheritValues,
    menuSetBackgroundColor,
    menuSetForegroundColor,
    genericMove,
    genericScale,
    genericOrient,
    NULL,
    controllerCleanup,
    menuDrawElement
};

static void menuActionActivated(GSimpleAction *action, GVariant *parameter,
                                gpointer user_data)
{
    DlElement *el = (DlElement *)user_data;
    int idx = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(action),
                                                "medm-index"));
    MedmController *pc = controllerGet(el);

    UNREFERENCED(parameter);
    if(pc && pc->record && pc->record->connected &&
       pc->record->writeAccess &&
       pc->record->dataType == DBF_ENUM) {
        medmSendDouble(pc->record, (double)idx);
        if(pc->displayInfo) medmRequestRedraw(pc->displayInfo);
    }
}

void menuPress(DisplayInfo *di, DlElement *el)
{
    DlMenu *men = el->structure.menu;
    MedmController *pc = controllerGet(el);
    Record *pr = pc ? pc->record : NULL;
    const char *labels[16];
    int indices[16];
    int n, i;

    if(!di || !el || !di->drawingArea) return;
    if(!pr || !pr->connected || pr->dataType != DBF_ENUM || pr->hopr < 0.0)
        return;
    n = (int)(pr->hopr + 1.5);
    if(n < 1) return;
    if(n > 16) n = 16;
    for(i = 0; i < n; i++) {
        labels[i] = (pr && i < 16 && pr->stateStrings[i]) ?
            pr->stateStrings[i] : "Menu";
        indices[i] = i;
    }
    createNativeMenuPopover(di, el, labels, indices, n,
                            men->object.x, men->object.y,
                            men->object.width, men->object.height,
                            G_CALLBACK(menuActionActivated));
}

static void menuDrawElement(DisplayInfo *displayInfo, DlElement *dlElement,
                            cairo_t *cr)
{
    DlMenu *men = dlElement->structure.menu;
    MedmController *pc = controllerGet(dlElement);
    DlObject *obj = &men->object;
    Pixel fg = displayInfo->colormap ? displayInfo->colormap[men->control.clr] :
        MEDM_RGB(0,0,0);
    Pixel bg = displayInfo->colormap ? displayInfo->colormap[men->control.bclr] :
        MEDM_RGB(187,187,187);
    const char *label = "";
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
        if(men->clrmod == ALARM) {
            pr->monitorSeverityChanged = True;
            fg = alarmColor(pr->severity);
        }
        if(pr->dataType != DBF_ENUM) return;
        if(pr->dataType == DBF_ENUM) {
            int idx = (int)pr->value;
            if(idx >= 0 && idx < 16 && idx <= pr->hopr &&
               pr->stateStrings[idx])
                label = pr->stateStrings[idx];
        }
    }
    medmDrawBevel(cr, obj->x, obj->y, obj->width, obj->height, True, bg);
    fontIdx = controllerFontIndex(obj->height, 0.90);
    medmDrawBoxText(cr, obj->x, obj->y, obj->width, obj->height,
                    label, fontIdx, fg, True);
    /* Draw a small dropdown triangle */
    medmSetSourcePixel(cr, fg);
    cairo_move_to(cr, obj->x + obj->width - 12, obj->y + obj->height / 2.0 - 2);
    cairo_line_to(cr, obj->x + obj->width - 4, obj->y + obj->height / 2.0 - 2);
    cairo_line_to(cr, obj->x + obj->width - 8, obj->y + obj->height / 2.0 + 2);
    cairo_close_path(cr);
    cairo_fill(cr);
}

void executeDlMenu(DisplayInfo *displayInfo, DlElement *dlElement)
{
    DlMenu *men;

    if(!displayInfo || !dlElement) return;
    men = dlElement->structure.menu;
    if(dlElement->hidden) return;
    if(displayInfo->traversalMode == DL_EXECUTE) {
        controllerCreate(displayInfo, dlElement, men->control.ctrl, True);
        dlElement->updateType = DYNAMIC_GRAPHIC;
    } else {
        dlElement->updateType = STATIC_GRAPHIC;
    }
    medmRequestRedraw(displayInfo);
}

void hideDlMenu(DisplayInfo *displayInfo, DlElement *dlElement)
{
    hideWidgetElement(displayInfo, dlElement);
}

static void menuGetValues(ResourceBundle *pRCB, DlElement *p)
{
    DlMenu *dlMenu = p->structure.menu;
    medmGetValues(pRCB,
      X_RC,          &(dlMenu->object.x),
      Y_RC,          &(dlMenu->object.y),
      WIDTH_RC,      &(dlMenu->object.width),
      HEIGHT_RC,     &(dlMenu->object.height),
      CTRL_RC,       &(dlMenu->control.ctrl),
      CLR_RC,        &(dlMenu->control.clr),
      BCLR_RC,       &(dlMenu->control.bclr),
      CLRMOD_RC,     &(dlMenu->clrmod),
      -1);
}

static void menuInheritValues(ResourceBundle *pRCB, DlElement *p)
{
    DlMenu *dlMenu = p->structure.menu;
    medmGetValues(pRCB,
      CTRL_RC,       &(dlMenu->control.ctrl),
      CLR_RC,        &(dlMenu->control.clr),
      BCLR_RC,       &(dlMenu->control.bclr),
      CLRMOD_RC,     &(dlMenu->clrmod),
      -1);
}

static void menuSetBackgroundColor(ResourceBundle *pRCB, DlElement *p)
{
    DlMenu *dlMenu = p->structure.menu;
    medmGetValues(pRCB, BCLR_RC, &(dlMenu->control.bclr), -1);
}

static void menuSetForegroundColor(ResourceBundle *pRCB, DlElement *p)
{
    DlMenu *dlMenu = p->structure.menu;
    medmGetValues(pRCB, CLR_RC, &(dlMenu->control.clr), -1);
}

DlElement *createDlMenu(DlElement *p)
{
    DlMenu *dlMenu;
    DlElement *dlElement;

    dlMenu = (DlMenu *)malloc(sizeof(DlMenu));
    if(!dlMenu) return 0;
    if(p) {
	*dlMenu = *(p->structure.menu);
    } else {
	objectAttributeInit(&(dlMenu->object));
	controlAttributeInit(&(dlMenu->control));
	dlMenu->clrmod = STATIC;
    }
    if(!(dlElement = createDlElement(DL_Menu, (XtPointer)dlMenu,
      &menuDlDispatchTable))) {
	free(dlMenu);
    }
    return(dlElement);
}

DlElement *parseMenu(DisplayInfo *displayInfo)
{
    char token[MAX_TOKEN_LENGTH];
    TOKEN tokenType;
    int nestingLevel = 0;
    DlMenu *dlMenu;
    DlElement *dlElement = createDlMenu(NULL);

    if(!dlElement) return 0;
    dlMenu = dlElement->structure.menu;
    do {
	switch( (tokenType=getToken(displayInfo,token)) ) {
	case T_WORD:
	    if(!strcmp(token,"object"))
	      parseObject(displayInfo,&(dlMenu->object));
	    else if(!strcmp(token,"control"))
	      parseControl(displayInfo,&(dlMenu->control));
	    else if(!strcmp(token,"clrmod")) {
		getToken(displayInfo,token);
		getToken(displayInfo,token);
		if(!strcmp(token,"static"))
		  dlMenu->clrmod = STATIC;
		else if(!strcmp(token,"alarm"))
		  dlMenu->clrmod = ALARM;
		else if(!strcmp(token,"discrete"))
		  dlMenu->clrmod = DISCRETE;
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

void writeDlMenu(FILE *stream, DlElement *dlElement, int level)
{
    char indent[16];
    DlMenu *dlMenu = dlElement->structure.menu;

    memset(indent,'\t',level);
    indent[level] = '\0';

#ifdef SUPPORT_0201XX_FILE_FORMAT
    if(MedmUseNewFileFormat) {
#endif
	fprintf(stream,"\n%smenu {",indent);
	writeDlObject(stream,&(dlMenu->object),level+1);
	writeDlControl(stream,&(dlMenu->control),level+1);
	if(dlMenu->clrmod != STATIC)
	  fprintf(stream,"\n%s\tclrmod=\"%s\"",indent,
	    stringValueTable[dlMenu->clrmod]);
	fprintf(stream,"\n%s}",indent);
#ifdef SUPPORT_0201XX_FILE_FORMAT
    } else {
	fprintf(stream,"\n%smenu {",indent);
	writeDlObject(stream,&(dlMenu->object),level+1);
	writeDlControl(stream,&(dlMenu->control),level+1);
	fprintf(stream,"\n%s\tclrmod=\"%s\"",indent,
	  stringValueTable[dlMenu->clrmod]);
	fprintf(stream,"\n%s}",indent);
    }
#endif
}

