/*************************************************************************\
* Copyright (c) 2002 The University of Chicago, as Operator of Argonne
* National Laboratory.
* Copyright (c) 2002 The Regents of the University of California, as
* Operator of Los Alamos National Laboratory.
* This file is distributed subject to a Software License Agreement found
* in the file LICENSE that is included with this distribution.
\*************************************************************************/
/*
 * GTK4/Cairo Related Display controller (original medmRelatedDisplay.c filename).
 */

#include "medm.h"
#include "cvtFast.h"
#include <gio/gio.h>
#include <ctype.h>

/* ================================================================== */
/* Related Display                                                    */
/* ================================================================== */
static void relatedDisplayGetValues(ResourceBundle *pRCB, DlElement *p);
static void relatedDisplayInheritValues(ResourceBundle *pRCB, DlElement *p);
static void relatedDisplaySetBackgroundColor(ResourceBundle *pRCB, DlElement *p);
static void relatedDisplaySetForegroundColor(ResourceBundle *pRCB, DlElement *p);
static void relatedDisplayDrawElement(DisplayInfo *displayInfo,
                                      DlElement *dlElement, cairo_t *cr);
void relatedDisplayPress(DisplayInfo *di, DlElement *el,
                                double x, double y, GdkModifierType state);
void relatedDisplayRelease(DisplayInfo *di, DlElement *el,
                                  double x, double y, GdkModifierType state);

static DlDispatchTable relatedDisplayDlDispatchTable = {
    createDlRelatedDisplay,
    controllerDestroy,
    executeDlRelatedDisplay,
    hideDlRelatedDisplay,
    writeDlRelatedDisplay,
    NULL,
    relatedDisplayGetValues,
    relatedDisplayInheritValues,
    relatedDisplaySetBackgroundColor,
    relatedDisplaySetForegroundColor,
    genericMove,
    genericScale,
    genericOrient,
    NULL,
    controllerCleanup,
    relatedDisplayDrawElement
};

static int relatedDisplayLabelCount(DlRelatedDisplay *rd)
{
    int i, n = 0;
    for(i = 0; i < MAX_RELATED_DISPLAYS; i++) {
        if(rd->display[i].label[0]) n++;
    }
    return n;
}

static int relatedDisplayCollectEntries(DlRelatedDisplay *rd,
                                        Boolean byLabel, int *indices)
{
    int i, n = 0;
    for(i = 0; i < MAX_RELATED_DISPLAYS; i++) {
        if(byLabel) {
            if(rd->display[i].label[0]) indices[n++] = i;
        } else {
            /* Original menu creation requires strlen(name) > 1. */
            if(strlen(rd->display[i].name) > 1) indices[n++] = i;
        }
    }
    return n;
}

static void drawRelatedDisplayIcon(cairo_t *cr, double x, double y,
                                   double size, Pixel fg, Pixel bg)
{
    static const double segX[5] = {16.0/25.0, 22.0/25.0, 22.0/25.0,
                                   10.0/25.0, 10.0/25.0};
    static const double segY[5] = { 9.0/25.0,  9.0/25.0, 22.0/25.0,
                                   22.0/25.0, 18.0/25.0};
    double rx = x + (4.0/25.0) * size;
    double ry = y + (4.0/25.0) * size;
    double rw = (13.0/25.0) * size;
    double rh = (14.0/25.0) * size;
    int i;

    if(size < 4.0) return;
    medmSetSourcePixel(cr, fg);
    cairo_set_line_width(cr, 1.0);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_BUTT);
    cairo_set_line_join(cr, CAIRO_LINE_JOIN_MITER);
    cairo_move_to(cr, x + segX[0] * size, y + segY[0] * size);
    for(i = 1; i < 5; i++) {
        cairo_line_to(cr, x + segX[i] * size, y + segY[i] * size);
    }
    cairo_stroke(cr);
    medmSetSourcePixel(cr, bg);
    cairo_rectangle(cr, rx, ry, rw, rh);
    cairo_fill(cr);
    medmSetSourcePixel(cr, fg);
    cairo_rectangle(cr, rx + 0.5, ry + 0.5, rw, rh);
    cairo_stroke(cr);
}

static void drawRelatedDisplayButton(cairo_t *cr, DlObject *obj,
                                     const char *label, Pixel fg, Pixel bg,
                                     Boolean pressed, Boolean showArrow,
                                     Boolean leftAlign)
{
    Boolean icon = True;
    const char *text = NULL;
    const char *lbl = label ? label : "";
    char textBuf[MAX_TOKEN_LENGTH];
    int fontIdx;
    double fontH, arrowW, innerH, iconSize, tw, total, startX, centerY;

    medmDrawBevel(cr, obj->x, obj->y, obj->width, obj->height,
                  !pressed, bg);
    if(lbl[0] == '\0') {
        icon = True;
        text = NULL;
    } else if(lbl[0] == '-') {
        icon = False;
        text = lbl + 1;
    } else {
        icon = True;
        text = lbl;
    }
    if(text && (int)strlen(text) >= MAX_TOKEN_LENGTH) {
        strncpy(textBuf, text, MAX_TOKEN_LENGTH - 1);
        textBuf[MAX_TOKEN_LENGTH - 1] = '\0';
        text = textBuf;
    }
    fontIdx = controllerFontIndex(obj->height, 0.90);
    fontH = medmFontAscent(fontIdx) + medmFontDescent(fontIdx);
    arrowW = showArrow ? 10.0 : 0.0;
    innerH = MIN(obj->width - 8.0, obj->height - 8.0);
    if(innerH < 4.0) innerH = MAX(2.0, MIN(obj->width, obj->height) - 4.0);
    iconSize = icon ? innerH : 0.0;
    tw = (text && *text) ? medmTextWidth(fontIdx, text) : 0.0;
    total = iconSize + (((text && *text) && icon) ? 3.0 : 0.0) + tw;
    centerY = obj->y + obj->height / 2.0;
    if(leftAlign) {
        startX = obj->x + 3.0;
    } else {
        startX = obj->x + (obj->width - arrowW - total) / 2.0;
    }
    if(startX < obj->x + 2.0) startX = obj->x + 2.0;

    if(icon && iconSize >= 4.0) {
        drawRelatedDisplayIcon(cr, startX, centerY - iconSize / 2.0,
                               iconSize, fg, bg);
        startX += iconSize;
        if(text && *text) startX += 3.0;
    }
    if(text && *text) {
        double baseline = centerY + (medmFontAscent(fontIdx) -
                                     medmFontDescent(fontIdx)) / 2.0;
        medmDrawTextClipped(cr, fontIdx, startX, baseline, text, fg,
                            obj->x + 2.0, obj->y + 2.0,
                            obj->width - 4.0, obj->height - 4.0);
    }
    if(showArrow) {
        double ax = obj->x + obj->width - 8.0;
        double ay = centerY;
        medmSetSourcePixel(cr, fg);
        cairo_move_to(cr, ax, ay - 2.0);
        cairo_line_to(cr, ax + 5.0, ay - 2.0);
        cairo_line_to(cr, ax + 2.5, ay + 2.0);
        cairo_close_path(cr);
        cairo_fill(cr);
    }
    UNREFERENCED(fontH);
}

static void drawRelatedStipple(cairo_t *cr, DlObject *obj, Pixel fg)
{
    static const unsigned char stipple[4] = {0x03, 0x03, 0x0c, 0x0c};
    int x, y;

    medmSetSourcePixel(cr, fg);
    for(y = 0; y < (int)obj->height; y++) {
        int row = y & 3;
        for(x = 0; x < (int)obj->width; x++) {
            int bit = (stipple[row] >> (x & 7)) & 1;
            if(bit) {
                cairo_rectangle(cr, obj->x + x, obj->y + y, 1, 1);
            }
        }
    }
    cairo_fill(cr);
}

static void relatedDisplayDrawElement(DisplayInfo *displayInfo,
                                      DlElement *dlElement, cairo_t *cr)
{
    DlRelatedDisplay *rd = dlElement->structure.relatedDisplay;
    MedmController *pc = controllerGet(dlElement);
    DlObject *obj = &rd->object;
    Pixel fg = displayInfo->colormap ? displayInfo->colormap[rd->clr] :
        MEDM_RGB(0,0,0);
    Pixel bg = displayInfo->colormap ? displayInfo->colormap[rd->bclr] :
        MEDM_RGB(187,187,187);
    int labelCount, n, i, idx[MAX_RELATED_DISPLAYS];
    Boolean pressed = pc ? pc->pressed : False;

    if(!displayInfo || !dlElement || !cr || dlElement->hidden) return;

    labelCount = relatedDisplayLabelCount(rd);

    if(labelCount <= 1 && rd->visual != RD_HIDDEN_BTN) {
        /* Single button: icon + display label, centered */
        drawRelatedDisplayButton(cr, obj, rd->label, fg, bg, pressed,
                                 False, False);
        return;
    }
    if(rd->visual == RD_HIDDEN_BTN) {
        drawRelatedStipple(cr, obj, fg);
        return;
    }
    if(rd->visual == RD_MENU) {
        /* Cascade button with dropdown menu: icon/label left aligned */
        drawRelatedDisplayButton(cr, obj, rd->label, fg, bg, pressed,
                                 True, True);
        return;
    }
    if(rd->visual == RD_ROW_OF_BTN || rd->visual == RD_COL_OF_BTN) {
        int fontIdx;
        n = relatedDisplayCollectEntries(rd, True, idx);
        if(n < 1) {
            drawRelatedDisplayButton(cr, obj, rd->label, fg, bg, pressed,
                                     False, True);
            return;
        }
        fontIdx = controllerFontIndex(obj->height, 0.90);
        if(rd->visual == RD_COL_OF_BTN)
            fontIdx = controllerFontIndex(obj->height / (double)n, 0.90);
        for(i = 0; i < n; i++) {
            DlObject cell;
            Boolean cellPressed = (pressed && pc &&
                                   pc->pressIndex == i);
            if(rd->visual == RD_COL_OF_BTN) {
                cell.x = obj->x;
                cell.y = obj->y + obj->height * i / n;
                cell.width = obj->width;
                cell.height = obj->height / n;
            } else {
                cell.x = obj->x + obj->width * i / n;
                cell.y = obj->y;
                cell.width = obj->width / n;
                cell.height = obj->height;
            }
            medmDrawBevel(cr, cell.x, cell.y, cell.width, cell.height,
                          !cellPressed, bg);
            medmDrawBoxText(cr, cell.x, cell.y, cell.width, cell.height,
                            rd->display[idx[i]].label, fontIdx, fg, True);
        }
        return;
    }
    /* Fallback */
    drawRelatedDisplayButton(cr, obj, rd->label, fg, bg, pressed,
                             False, (labelCount > 1));
}

typedef struct {
    DisplayInfo *parent;
    char *name;
    char *args;
} MedmDeferredRelatedOpen;

static Boolean relatedDisplayParentOpen(DisplayInfo *di)
{
    DisplayInfo *p;

    if(!di || !displayInfoListHead) return False;
    for(p = displayInfoListHead->next; p; p = p->next) {
        if(p == di) return True;
    }
    return False;
}

static gboolean relatedDisplayDeferredOpen(gpointer data)
{
    MedmDeferredRelatedOpen *req = (MedmDeferredRelatedOpen *)data;

    if(req) {
        if(relatedDisplayParentOpen(req->parent)) {
            medmOpenRelatedDisplay(req->parent, req->name, req->args,
                                   NULL, True);
        }
        free(req->name);
        free(req->args);
        free(req);
    }
    return G_SOURCE_REMOVE;
}

static void relatedDisplayOpenEntry(DisplayInfo *di, DlElement *el,
                                    int index, Boolean replace)
{
    DlRelatedDisplay *rd = el->structure.relatedDisplay;

    if(index < 0 || index >= MAX_RELATED_DISPLAYS) return;
    if(!rd->display[index].name[0]) return;
    if(rd->display[index].mode == REPLACE_DISPLAY) replace = True;
    if(replace) {
        /* Replacing a display destroys/reuses the parent display and its
           canvas.  Defer until the GTK button/menu callback has returned so
           the callback's state and popover menu are no longer in use. */
        MedmDeferredRelatedOpen *req = (MedmDeferredRelatedOpen *)
            calloc(1, sizeof(*req));
        if(!req) return;
        req->parent = di;
        req->name = strdup(rd->display[index].name);
        req->args = strdup(rd->display[index].args ? rd->display[index].args : "");
        if(!req->name || !req->args) {
            free(req->name);
            free(req->args);
            free(req);
            return;
        }
        g_idle_add(relatedDisplayDeferredOpen, req);
    } else {
        medmOpenRelatedDisplay(di, rd->display[index].name,
                               rd->display[index].args, NULL, False);
    }
}

static void relatedDisplayOpenFirst(DisplayInfo *di, DlElement *el,
                                    Boolean replace)
{
    DlRelatedDisplay *rd = el->structure.relatedDisplay;
    int i;
    for(i = 0; i < MAX_RELATED_DISPLAYS; i++) {
        if(rd->display[i].name[0]) {
            relatedDisplayOpenEntry(di, el, i, replace);
            return;
        }
    }
}

static Boolean relatedMenuCtrlPressed(DisplayInfo *di)
{
    GdkDisplay *display = NULL;
    GdkSeat *seat;
    GdkDevice *keyboard;

    if(di && di->drawingArea) {
        display = gtk_widget_get_display(di->drawingArea);
    }
    if(!display) display = gdk_display_get_default();
    if(!display) return False;
    seat = gdk_display_get_default_seat(display);
    if(!seat) return False;
    keyboard = gdk_seat_get_keyboard(seat);
    if(!keyboard) return False;
    return (gdk_device_get_modifier_state(keyboard) & GDK_CONTROL_MASK) ?
        True : False;
}

static void relatedMenuActionActivated(GSimpleAction *action,
                                       GVariant *parameter,
                                       gpointer user_data)
{
    DlElement *el = (DlElement *)user_data;
    MedmController *pc = controllerGet(el);
    int index = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(action),
                                                  "medm-index"));

    UNREFERENCED(parameter);
    if(pc && pc->displayInfo) {
        Boolean replace = relatedMenuCtrlPressed(pc->displayInfo);
        relatedDisplayOpenEntry(pc->displayInfo, el, index, replace);
    }
}

static void relatedDisplayShowMenu(DisplayInfo *di, DlElement *el)
{
    DlRelatedDisplay *rd = el->structure.relatedDisplay;
    const char *labels[MAX_RELATED_DISPLAYS];
    int idx[MAX_RELATED_DISPLAYS], n, i;

    if(!di || !el || !di->drawingArea) return;
    n = relatedDisplayCollectEntries(rd, False, idx);
    for(i = 0; i < n; i++) {
        labels[i] = rd->display[idx[i]].label;
    }
    createNativeMenuPopover(di, el, labels, idx, n,
                            rd->object.x, rd->object.y,
                            rd->object.width, rd->object.height,
                            G_CALLBACK(relatedMenuActionActivated));
}

void executeDlRelatedDisplay(DisplayInfo *displayInfo, DlElement *dlElement)
{
    DlRelatedDisplay *rd;

    if(!displayInfo || !dlElement) return;
    if(dlElement->hidden) return;
    rd = dlElement->structure.relatedDisplay;
    if(displayInfo->traversalMode == DL_EXECUTE) {
        if(rd && rd->visual == RD_HIDDEN_BTN) {
            /* Original: hidden button has no widget/callbacks; stipple
               is drawn as a static graphic in creation order. */
            dlElement->updateType = STATIC_GRAPHIC;
        } else {
            controllerCreate(displayInfo, dlElement, "", False);
            dlElement->updateType = WIDGET;
        }
    } else {
        dlElement->updateType = STATIC_GRAPHIC;
    }
    medmRequestRedraw(displayInfo);
}

void hideDlRelatedDisplay(DisplayInfo *displayInfo, DlElement *dlElement)
{
    hideWidgetElement(displayInfo, dlElement);
}

void relatedDisplayPress(DisplayInfo *di, DlElement *el,
                                double x, double y, GdkModifierType state)
{
    DlRelatedDisplay *rd = el->structure.relatedDisplay;
    MedmController *pc = controllerGet(el);
    DlObject *obj = &rd->object;
    int labelCount;
    Boolean replace;

    if(!di || !el) return;
    if(!pc) pc = controllerCreate(di, el, "", False);
    replace = (state & GDK_CONTROL_MASK) ? True : False;

    labelCount = relatedDisplayLabelCount(rd);
    if(labelCount <= 1 && rd->visual != RD_HIDDEN_BTN) {
        if(pc) {
            pc->pressed = True;
            pc->pressIndex = -1;
        }
        medmRequestRedraw(di);
        return;
    }
    if(rd->visual == RD_HIDDEN_BTN) {
        relatedDisplayOpenFirst(di, el, replace);
        return;
    }
    if(rd->visual == RD_MENU) {
        relatedDisplayShowMenu(di, el);
        return;
    }
    if(rd->visual == RD_ROW_OF_BTN || rd->visual == RD_COL_OF_BTN) {
        int idx[MAX_RELATED_DISPLAYS], n, slot = -1;
        n = relatedDisplayCollectEntries(rd, True, idx);
        if(n < 1) {
            if(pc) { pc->pressed = True; pc->pressIndex = -1; }
            medmRequestRedraw(di);
            return;
        }
        if(x >= obj->x && x < obj->x + (double)obj->width &&
           y >= obj->y && y < obj->y + (double)obj->height) {
            if(rd->visual == RD_COL_OF_BTN) {
                slot = (int)((y - obj->y) / ((double)obj->height / n));
            } else {
                slot = (int)((x - obj->x) / ((double)obj->width / n));
            }
            if(slot < 0) slot = 0;
            if(slot >= n) slot = n - 1;
        }
        if(pc) {
            pc->pressed = (slot >= 0);
            pc->pressIndex = slot;
        }
        medmRequestRedraw(di);
        return;
    }
    if(pc) {
        pc->pressed = True;
        pc->pressIndex = -1;
    }
    medmRequestRedraw(di);
}

void relatedDisplayRelease(DisplayInfo *di, DlElement *el,
                                  double x, double y, GdkModifierType state)
{
    DlRelatedDisplay *rd = el->structure.relatedDisplay;
    MedmController *pc = controllerGet(el);
    DlObject *obj = &rd->object;
    int labelCount;
    Boolean replace;

    if(!di || !el) return;
    replace = (state & GDK_CONTROL_MASK) ? True : False;
    labelCount = relatedDisplayLabelCount(rd);
    if(!pc) return;

    if(labelCount <= 1 && rd->visual != RD_HIDDEN_BTN) {
        Boolean wasPressed = pc->pressed;
        Boolean inside = (x >= obj->x &&
                          x < obj->x + (double)obj->width &&
                          y >= obj->y &&
                          y < obj->y + (double)obj->height) ? True : False;
        pc->pressed = False;
        pc->pressIndex = -1;
        medmRequestRedraw(di);
        if(wasPressed && inside) relatedDisplayOpenFirst(di, el, replace);
        return;
    }
    if(rd->visual == RD_ROW_OF_BTN || rd->visual == RD_COL_OF_BTN) {
        int idx[MAX_RELATED_DISPLAYS], n, slot = -1;
        Boolean wasPressed = pc->pressed;
        n = relatedDisplayCollectEntries(rd, True, idx);
        if(n > 0 && x >= obj->x && x < obj->x + (double)obj->width &&
           y >= obj->y && y < obj->y + (double)obj->height) {
            if(rd->visual == RD_COL_OF_BTN) {
                slot = (int)((y - obj->y) / ((double)obj->height / n));
            } else {
                slot = (int)((x - obj->x) / ((double)obj->width / n));
            }
            if(slot < 0) slot = 0;
            if(slot >= n) slot = n - 1;
        }
        if(wasPressed && slot == pc->pressIndex && slot >= 0 && slot < n) {
            pc->pressed = False;
            pc->pressIndex = -1;
            medmRequestRedraw(di);
            relatedDisplayOpenEntry(di, el, idx[slot], replace);
            return;
        }
        pc->pressed = False;
        pc->pressIndex = -1;
        medmRequestRedraw(di);
        return;
    }
    pc->pressed = False;
    pc->pressIndex = -1;
}

static void relatedDisplayGetValues(ResourceBundle *pRCB, DlElement *p)
{
    DlRelatedDisplay *dlRD = p->structure.relatedDisplay;
    medmGetValues(pRCB,
      X_RC,          &(dlRD->object.x),
      Y_RC,          &(dlRD->object.y),
      WIDTH_RC,      &(dlRD->object.width),
      HEIGHT_RC,     &(dlRD->object.height),
      CLR_RC,        &(dlRD->clr),
      BCLR_RC,       &(dlRD->bclr),
      RD_LABEL_RC,   &(dlRD->label),
      RD_VISUAL_RC,  &(dlRD->visual),
      RDDATA_RC,     dlRD->display,
      -1);
}

static void relatedDisplayInheritValues(ResourceBundle *pRCB, DlElement *p)
{
    DlRelatedDisplay *dlRD = p->structure.relatedDisplay;
    medmGetValues(pRCB,
      CLR_RC,        &(dlRD->clr),
      BCLR_RC,       &(dlRD->bclr),
      RD_LABEL_RC,   &(dlRD->label),
      RD_VISUAL_RC,  &(dlRD->visual),
      RDDATA_RC,     dlRD->display,
      -1);
}

static void relatedDisplaySetBackgroundColor(ResourceBundle *pRCB, DlElement *p)
{
    DlRelatedDisplay *dlRD = p->structure.relatedDisplay;
    medmGetValues(pRCB, BCLR_RC, &(dlRD->bclr), -1);
}

static void relatedDisplaySetForegroundColor(ResourceBundle *pRCB, DlElement *p)
{
    DlRelatedDisplay *dlRD = p->structure.relatedDisplay;
    medmGetValues(pRCB, CLR_RC, &(dlRD->clr), -1);
}

DlElement *createDlRelatedDisplay(DlElement *p)
{
    DlRelatedDisplay *dlRD;
    DlElement *dlElement;

    dlRD = (DlRelatedDisplay *)malloc(sizeof(DlRelatedDisplay));
    if(!dlRD) return 0;
    if(p) {
	*dlRD = *(p->structure.relatedDisplay);
    } else {
	int i;
	objectAttributeInit(&(dlRD->object));
	dlRD->clr = 14;
	dlRD->bclr = 3;
	dlRD->label[0] = '\0';
	dlRD->visual = RD_MENU;
	for(i = 0; i < MAX_RELATED_DISPLAYS; i++) {
	    dlRD->display[i].label[0] = '\0';
	    dlRD->display[i].name[0] = '\0';
	    dlRD->display[i].args[0] = '\0';
	    dlRD->display[i].mode = ADD_NEW_DISPLAY;
	}
    }
    if(!(dlElement = createDlElement(DL_RelatedDisplay,
      (XtPointer)dlRD, &relatedDisplayDlDispatchTable))) {
	free(dlRD);
    }
    return(dlElement);
}

void writeDlRelatedDisplayEntry(FILE *stream, DlRelatedDisplayEntry *entry,
                                int index, int level)
{
    int i;
    char indent[16];
    for(i = 0; i < level; i++) indent[i] = '\t';
    indent[i] = '\0';
    fprintf(stream,"\n%sdisplay[%d] {",indent,index);
    if(entry->label[0])
      fprintf(stream,"\n%s\tlabel=\"%s\"",indent,entry->label);
    if(entry->name[0])
      fprintf(stream,"\n%s\tname=\"%s\"",indent,entry->name);
    if(entry->args[0])
      fprintf(stream,"\n%s\targs=\"%s\"",indent,entry->args);
    if(entry->mode != ADD_NEW_DISPLAY)
      fprintf(stream,"\n%s\tpolicy=\"%s\"",indent,stringValueTable[entry->mode]);
    fprintf(stream,"\n%s}",indent);
}

void writeDlRelatedDisplay(FILE *stream, DlElement *dlElement, int level)
{
    int i;
    char indent[16];
    DlRelatedDisplay *dlRD = dlElement->structure.relatedDisplay;
    for(i = 0; i < level; i++) indent[i] = '\t';
    indent[i] = '\0';
    fprintf(stream,"\n%s\"related display\" {",indent);
    writeDlObject(stream,&(dlRD->object),level+1);
    for(i = 0; i < MAX_RELATED_DISPLAYS; i++) {
        if(dlRD->display[i].label[0] || dlRD->display[i].name[0] ||
           dlRD->display[i].args[0]) {
            writeDlRelatedDisplayEntry(stream,&(dlRD->display[i]),i,level+1);
        }
    }
    fprintf(stream,"\n%s\tclr=%d",indent,dlRD->clr);
    fprintf(stream,"\n%s\tbclr=%d",indent,dlRD->bclr);
    if(dlRD->label[0])
      fprintf(stream,"\n%s\tlabel=\"%s\"",indent,dlRD->label);
    if(dlRD->visual != RD_MENU)
      fprintf(stream,"\n%s\tvisual=\"%s\"",indent,
              stringValueTable[dlRD->visual]);
    fprintf(stream,"\n%s}",indent);
}

DlElement *parseRelatedDisplay(DisplayInfo *displayInfo)
{
    char token[MAX_TOKEN_LENGTH];
    TOKEN tokenType;
    int nestingLevel = 0;
    DlRelatedDisplay *dlRD;
    DlElement *dlElement = createDlRelatedDisplay(NULL);

    if(!dlElement) return 0;
    dlRD = dlElement->structure.relatedDisplay;
    do {
	switch( (tokenType=getToken(displayInfo,token)) ) {
	case T_WORD:
	    if(!strcmp(token,"object"))
	      parseObject(displayInfo,&(dlRD->object));
	    else if(!strcmp(token,"clr")) {
		getToken(displayInfo,token); getToken(displayInfo,token);
		dlRD->clr = atoi(token) % DL_MAX_COLORS;
	    } else if(!strcmp(token,"bclr")) {
		getToken(displayInfo,token); getToken(displayInfo,token);
		dlRD->bclr = atoi(token) % DL_MAX_COLORS;
	    } else if(!strcmp(token,"label")) {
		getToken(displayInfo,token); getToken(displayInfo,token);
		strcpy(dlRD->label, token);
	    } else if(!strcmp(token,"visual")) {
		getToken(displayInfo,token); getToken(displayInfo,token);
		if(!strcmp(token,"menu")) dlRD->visual = RD_MENU;
		else if(!strcmp(token,"a row of buttons")) dlRD->visual = RD_ROW_OF_BTN;
		else if(!strcmp(token,"a column of buttons")) dlRD->visual = RD_COL_OF_BTN;
		else if(!strcmp(token,"invisible")) dlRD->visual = RD_HIDDEN_BTN;
	    } else {
		/* display[i] blocks */
		int idx = -1;
		if(sscanf(token, "display[%d]", &idx) == 1 &&
		   idx >= 0 && idx < MAX_RELATED_DISPLAYS) {
		    int nlevel = 0;
		    do {
			tokenType = getToken(displayInfo, token);
			if(tokenType == T_WORD) {
			    if(!strcmp(token,"label")) {
				getToken(displayInfo,token);
				getToken(displayInfo,token);
				strcpy(dlRD->display[idx].label, token);
			    } else if(!strcmp(token,"name")) {
				getToken(displayInfo,token);
				getToken(displayInfo,token);
				strcpy(dlRD->display[idx].name, token);
			    } else if(!strcmp(token,"args")) {
				getToken(displayInfo,token);
				getToken(displayInfo,token);
				strcpy(dlRD->display[idx].args, token);
			    } else if(!strcmp(token,"policy") ||
                                      !strcmp(token,"mode")) {
				getToken(displayInfo,token);
				getToken(displayInfo,token);
				if(!strcmp(token,stringValueTable[REPLACE_DISPLAY]))
				    dlRD->display[idx].mode = REPLACE_DISPLAY;
				else
				    dlRD->display[idx].mode = ADD_NEW_DISPLAY;
			    }
			} else if(tokenType == T_LEFT_BRACE) {
			    nlevel++;
			} else if(tokenType == T_RIGHT_BRACE) {
			    nlevel--;
			}
		    } while(nlevel > 0 && tokenType != T_EOF);
                    if(tokenType == T_RIGHT_BRACE) tokenType = T_WORD;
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



/* ==== Related Display Data dialog (from medmDataDialogsGtk.c) ==== */
#include "medm.h"

static const char *rdPolicyLabels[] = {
    "create new display",
    "replace display",
    NULL
};

typedef struct {
    DisplayInfo *di;
    DlElement *el;
    GtkWidget *win;
    GtkWidget *entries[MAX_RELATED_DISPLAYS][3];
    GtkWidget *policy[MAX_RELATED_DISPLAYS];
} MedmRelatedDataDialog;

static void medmDataDialogDestroy(GtkButton *button, gpointer user_data)
{
    UNREFERENCED(button);
    if(user_data) gtk_window_destroy(GTK_WINDOW(user_data));
}

static gboolean medmDataDialogCloseRequest(GtkWindow *window, gpointer data)
{
    UNREFERENCED(data);
    gtk_window_destroy(window);
    return TRUE;
}

static GtkWidget *medmDataDialogMakeWindow(const char *title,
                                           DisplayInfo *di,
                                           GtkWidget **scrolled_out,
                                           GtkWidget **footer_out,
                                           int defaultW, int defaultH)
{
    GtkWidget *win, *outer, *scroll, *footer;

    win = medmGtkCreateUtilityWindow(title);
    gtk_window_set_transient_for(GTK_WINDOW(win),
        (di && di->shell && GTK_IS_WINDOW(di->shell)) ?
            GTK_WINDOW(di->shell) : NULL);
    gtk_window_set_modal(GTK_WINDOW(win), TRUE);
    gtk_window_set_default_size(GTK_WINDOW(win), defaultW, defaultH);
    gtk_window_set_resizable(GTK_WINDOW(win), TRUE);
    outer = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_margin_start(outer, 8);
    gtk_widget_set_margin_end(outer, 8);
    gtk_widget_set_margin_top(outer, 8);
    gtk_widget_set_margin_bottom(outer, 8);
    scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll),
        GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_vexpand(scroll, TRUE);
    gtk_box_append(GTK_BOX(outer), scroll);
    footer = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_halign(footer, GTK_ALIGN_END);
    gtk_box_append(GTK_BOX(outer), footer);
    gtk_window_set_child(GTK_WINDOW(win), outer);
    *scrolled_out = scroll;
    *footer_out = footer;
    return win;
}

static void dataDialogUndoRefresh(DisplayInfo *di, void *userData)
{
    medmUndoRefreshElement(di, userData);
}

/* ------------------------------------------------------------------ */
/* Related Display Data                                               */
/* ------------------------------------------------------------------ */
static void medmRelatedDataApply(GtkButton *button, gpointer user_data)
{
    MedmRelatedDataDialog *ctx = (MedmRelatedDataDialog *)user_data;
    DlRelatedDisplayEntry updated[MAX_RELATED_DISPLAYS];
    DlRelatedDisplayEntry oldMain[MAX_RELATED_DISPLAYS];
    DlRelatedDisplayEntry oldBundle[MAX_RELATED_DISPLAYS];
    DlRelatedDisplay *rd;
    MedmUndoPatchBuilder *undo = NULL;
    int i;
    Boolean changed = False;

    UNREFERENCED(button);
    if(!ctx || !ctx->di || !ctx->el) return;
    rd = ctx->el->structure.relatedDisplay;
    memcpy(updated, rd->display, sizeof(updated));
    for(i = 0; i < MAX_RELATED_DISPLAYS; i++) {
        const char *text;
        guint sel;
        text = gtk_editable_get_text(GTK_EDITABLE(ctx->entries[i][0]));
        g_strlcpy(updated[i].label, text ? text : "",
                  sizeof(updated[i].label));
        text = gtk_editable_get_text(GTK_EDITABLE(ctx->entries[i][1]));
        g_strlcpy(updated[i].name, text ? text : "",
                  sizeof(updated[i].name));
        text = gtk_editable_get_text(GTK_EDITABLE(ctx->entries[i][2]));
        g_strlcpy(updated[i].args, text ? text : "",
                  sizeof(updated[i].args));
        sel = gtk_drop_down_get_selected(GTK_DROP_DOWN(ctx->policy[i]));
        updated[i].mode = (sel == 1) ? REPLACE_DISPLAY : ADD_NEW_DISPLAY;
    }
    for(i = 0; i < MAX_RELATED_DISPLAYS; i++) {
        if(strcmp(updated[i].label, rd->display[i].label) ||
           strcmp(updated[i].name, rd->display[i].name) ||
           strcmp(updated[i].args, rd->display[i].args) ||
           updated[i].mode != rd->display[i].mode) {
            changed = True;
            break;
        }
    }
    if(!changed) {
        gtk_window_destroy(GTK_WINDOW(ctx->win));
        return;
    }
    memcpy(oldMain, rd->display, sizeof(oldMain));
    memcpy(oldBundle, globalResourceBundle.rdData, sizeof(oldBundle));
    undo = medmUndoPatchBuilderNew(ctx->di, dataDialogUndoRefresh, ctx->el);
    if(undo) {
        guint nSel = medmGtkGetSelectionCount(ctx->di);
        guint j;
        medmUndoPatchBuilderAdd(undo, rd->display, oldMain, updated,
                                sizeof(updated));
        medmUndoPatchBuilderAdd(undo, globalResourceBundle.rdData,
                                oldBundle, updated, sizeof(updated));
        for(j = 0; j < nSel; j++) {
            DlElement *sel = medmGtkGetSelectionElement(ctx->di, j);
            if(sel && sel != ctx->el && sel->type == DL_RelatedDisplay) {
                DlRelatedDisplay *rd2 = sel->structure.relatedDisplay;
                DlRelatedDisplayEntry oldSel[MAX_RELATED_DISPLAYS];
                memcpy(oldSel, rd2->display, sizeof(oldSel));
                medmUndoPatchBuilderAdd(undo, rd2->display, oldSel, updated,
                                        sizeof(updated));
            }
        }
    }
    memcpy(rd->display, updated, sizeof(updated));
    for(i = 0; i < MAX_RELATED_DISPLAYS; i++) {
        globalResourceBundle.rdData[i] = updated[i];
    }
    {
        guint nSel = medmGtkGetSelectionCount(ctx->di);
        guint j;
        for(j = 0; j < nSel; j++) {
            DlElement *sel = medmGtkGetSelectionElement(ctx->di, j);
            if(sel && sel != ctx->el && sel->type == DL_RelatedDisplay) {
                DlRelatedDisplay *rd2 = sel->structure.relatedDisplay;
                memcpy(rd2->display, updated, sizeof(updated));
                if(sel->run && sel->run->execute) {
                    sel->run->execute(ctx->di, sel);
                }
            }
        }
    }
    if(undo) medmUndoPatchBuilderCommit(undo);
    medmMarkDisplayBeingEdited(ctx->di);
    if(ctx->el->run && ctx->el->run->execute) {
        ctx->el->run->execute(ctx->di, ctx->el);
    }
    medmRequestRedraw(ctx->di);
    medmResourcePaletteRefresh();
    gtk_window_destroy(GTK_WINDOW(ctx->win));
}

void medmShowRelatedDisplayDataDialog(DisplayInfo *di, DlElement *el)
{
    MedmRelatedDataDialog *ctx;
    GtkWidget *win, *scroll, *footer, *grid, *cancel, *apply;
    static const char *headers[4] = {
        "Display Label", "Display File", "Arguments", "Policy"
    };
    DlRelatedDisplay *rd;
    int i, c;

    if(!di || !el || el->type != DL_RelatedDisplay) return;
    rd = el->structure.relatedDisplay;
    ctx = (MedmRelatedDataDialog *)calloc(1, sizeof(MedmRelatedDataDialog));
    if(!ctx) return;
    ctx->di = di;
    ctx->el = el;
    win = medmDataDialogMakeWindow("Related Display Data", di,
                                   &scroll, &footer, 615, 560);
    ctx->win = win;
    g_object_set_data_full(G_OBJECT(win), "medm-rd-data", ctx, free);

    grid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(grid), 2);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 4);
    gtk_widget_set_hexpand(grid, TRUE);

    for(c = 0; c < 4; c++) {
        GtkWidget *label = gtk_label_new(headers[c]);
        gtk_label_set_xalign(GTK_LABEL(label), 0.0);
        gtk_grid_attach(GTK_GRID(grid), label, c + 1, 0, 1, 1);
    }
    for(i = 0; i < MAX_RELATED_DISPLAYS; i++) {
        char rowLabel[16];
        GtkWidget *row;
        GtkWidget *entry;

        snprintf(rowLabel, sizeof(rowLabel), "%d", i + 1);
        row = gtk_label_new(rowLabel);
        gtk_widget_set_halign(row, GTK_ALIGN_END);
        gtk_grid_attach(GTK_GRID(grid), row, 0, i + 1, 1, 1);

        for(c = 0; c < 3; c++) {
            entry = gtk_entry_new();
            gtk_widget_set_hexpand(entry, TRUE);
            gtk_editable_set_width_chars(GTK_EDITABLE(entry), 10);
            gtk_widget_set_size_request(entry, 140, -1);
            if(c == 0) gtk_editable_set_text(GTK_EDITABLE(entry),
                                             rd->display[i].label);
            else if(c == 1) gtk_editable_set_text(GTK_EDITABLE(entry),
                                                  rd->display[i].name);
            else gtk_editable_set_text(GTK_EDITABLE(entry),
                                       rd->display[i].args);
            gtk_grid_attach(GTK_GRID(grid), entry, c + 1, i + 1, 1, 1);
            ctx->entries[i][c] = entry;
        }
        ctx->policy[i] = gtk_drop_down_new_from_strings(rdPolicyLabels);
        gtk_drop_down_set_selected(GTK_DROP_DOWN(ctx->policy[i]),
            rd->display[i].mode == REPLACE_DISPLAY ? 1 : 0);
        gtk_grid_attach(GTK_GRID(grid), ctx->policy[i], 4, i + 1, 1, 1);
    }
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), grid);

    cancel = gtk_button_new_with_label("Cancel");
    apply = gtk_button_new_with_label("Apply");
    gtk_box_append(GTK_BOX(footer), cancel);
    gtk_box_append(GTK_BOX(footer), apply);

    g_signal_connect(cancel, "clicked",
                     G_CALLBACK(medmDataDialogDestroy), win);
    g_signal_connect(apply, "clicked",
                     G_CALLBACK(medmRelatedDataApply), ctx);
    g_signal_connect(win, "close-request",
                     G_CALLBACK(medmDataDialogCloseRequest), NULL);
    gtk_window_present(GTK_WINDOW(win));
}

/* ==== merged from medmHiddenMarkersGtk.c ==== */
/*************************************************************************\
* Copyright (c) 2002 The University of Chicago, as Operator of Argonne
* National Laboratory.
* Copyright (c) 2002 The Regents of the University of California, as
* Operator of Los Alamos National Laboratory.
* This file is distributed subject to a Software License Agreement found
* in the file LICENSE that is included with this distribution.
\*************************************************************************/
/*
 * GTK4 hidden-button markers for Related Display objects with the
 * "hidden button" visual (RD_HIDDEN_BTN).
 *
 * Mirrors the original medmRelatedDisplay.c/markHiddenButtons and
 * xc/Marquee.c behavior: count hidden Related Display objects
 * depth-first, show a warning if there are none, otherwise blink a
 * 1-pixel white/black border around each hidden button every 500 ms.
 */

#include "medm.h"

typedef struct {
    guint   source;
    Boolean phase;   /* True = white, False = black (initial white) */
    int     count;
} MedmMarkerState;

static GHashTable *markerStates = NULL;

static void freeMarkerState(gpointer data)
{
    MedmMarkerState *state = (MedmMarkerState *)data;
    if(state) {
        if(state->source) medmRemoveSource(state->source);
        g_free(state);
    }
}

static void ensureMarkerTable(void)
{
    if(!markerStates) {
        markerStates = g_hash_table_new_full(g_direct_hash, g_direct_equal,
                                             NULL, freeMarkerState);
    }
}

static int countHiddenButtonsList(DlList *list)
{
    DlElement *pE;
    int count = 0;

    if(!list) return 0;
    pE = list->head ? list->head->next : NULL;
    while(pE) {
        if(pE->type == DL_Composite && pE->structure.composite &&
           pE->structure.composite->dlElementList) {
            count += countHiddenButtonsList(
                pE->structure.composite->dlElementList);
        } else if(pE->type == DL_RelatedDisplay &&
                  pE->structure.relatedDisplay->visual == RD_HIDDEN_BTN) {
            count++;
        }
        pE = pE->next;
    }
    return count;
}

static void drawHiddenMarkersList(DlList *list, cairo_t *cr,
                                  Boolean white)
{
    DlElement *pE;

    if(!list) return;
    pE = list->head ? list->head->next : NULL;
    while(pE) {
        if(pE->type == DL_Composite && pE->structure.composite &&
           pE->structure.composite->dlElementList) {
            drawHiddenMarkersList(pE->structure.composite->dlElementList,
                                  cr, white);
        } else if(pE->type == DL_RelatedDisplay &&
                  pE->structure.relatedDisplay->visual == RD_HIDDEN_BTN) {
            DlObject *obj = &pE->structure.relatedDisplay->object;
            double x = obj->x - 1.0;
            double y = obj->y - 1.0;
            double w = obj->width + 2.0;
            double h = obj->height + 2.0;

            /* A transparent Marquee widget with a 1-pixel border around
               the hidden button: x-1, y-1, width+2, height+2. */
            cairo_save(cr);
            if(white) {
                cairo_set_source_rgb(cr, 1.0, 1.0, 1.0);
            } else {
                cairo_set_source_rgb(cr, 0.0, 0.0, 0.0);
            }
            cairo_rectangle(cr, x, y, w, 1.0);
            cairo_rectangle(cr, x, y + h - 1.0, w, 1.0);
            cairo_rectangle(cr, x, y, 1.0, h);
            cairo_rectangle(cr, x + w - 1.0, y, 1.0, h);
            cairo_fill(cr);
            cairo_restore(cr);
        }
        pE = pE->next;
    }
}

static gboolean markerBlinkCb(gpointer data)
{
    DisplayInfo *di = (DisplayInfo *)data;
    MedmMarkerState *state;

    if(!markerStates || !di) return G_SOURCE_REMOVE;
    state = (MedmMarkerState *)g_hash_table_lookup(markerStates, di);
    if(!state) return G_SOURCE_REMOVE;
    state->phase = state->phase ? False : True;
    medmRequestRedraw(di);
    return G_SOURCE_CONTINUE;
}

void medmHiddenMarkersCleanup(DisplayInfo *di)
{
    if(!di) return;
    if(markerStates) {
        g_hash_table_remove(markerStates, di);
    }
    di->hiddenMarkersOn = False;
    di->nMarkerWidgets = 0;
}

void markHiddenButtons(DisplayInfo *di)
{
    MedmMarkerState *state;
    int count;

    if(!di) return;
    ensureMarkerTable();
    state = (MedmMarkerState *)g_hash_table_lookup(markerStates, di);
    if(state || di->hiddenMarkersOn || di->nMarkerWidgets > 0) {
        medmHiddenMarkersCleanup(di);
        medmRequestRedraw(di);
        return;
    }

    count = countHiddenButtonsList(di->dlElementList);
    if(count == 0) {
        medmShowMessageDialog(di, "Warning",
            "There are no hidden buttons in this display.");
        return;
    }

    state = (MedmMarkerState *)g_new0(MedmMarkerState, 1);
    if(!state) return;
    state->phase = True;
    state->count = count;
    state->source = g_timeout_add(500, markerBlinkCb, di);
    g_hash_table_insert(markerStates, di, state);
    di->hiddenMarkersOn = True;
    di->nMarkerWidgets = count;
    medmRequestRedraw(di);
}

void medmHiddenMarkersDraw(DisplayInfo *di, cairo_t *cr)
{
    MedmMarkerState *state;

    if(!di || !cr || !di->hiddenMarkersOn || !markerStates) return;
    state = (MedmMarkerState *)g_hash_table_lookup(markerStates, di);
    if(!state) return;
    drawHiddenMarkersList(di->dlElementList, cr, state->phase);
}
