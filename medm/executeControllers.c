/*************************************************************************\
* Copyright (c) 2002 The University of Chicago, as Operator of Argonne
* National Laboratory.
* Copyright (c) 2002 The Regents of the University of California, as
* Operator of Los Alamos National Laboratory.
* This file is distributed subject to a Software License Agreement found
* in the file LICENSE that is included with this distribution.
\*************************************************************************/
/*
 * GTK4/Cairo shared controller runtime and event dispatch (original executeControllers.c filename).
 */

#include "medm.h"
#include "cvtFast.h"
#include <gio/gio.h>
#include <ctype.h>

/* ------------------------------------------------------------------ */
/* Shared helpers                                                     */
/* ------------------------------------------------------------------ */
void controllerUpdateValueCb(XtPointer cd)
{
    Record *pR = (Record *)cd;
    MedmController *pc = (MedmController *)pR->clientData;
    if(!pc || !pc->displayInfo) return;
    /* Original valuator suppresses monitor-driven redraw while dragging;
       local forced values stay until a monitor update is allowed. */
    if(!pc->updatesDisabled) {
        pc->localValueValid = False;
        medmRequestRedraw(pc->displayInfo);
    }
}

void controllerUpdateGraphicalInfoCb(XtPointer cd)
{
    Record *pr = (Record *)cd;
    MedmController *pc = (MedmController *)pr->clientData;
    DlLimits *limits = NULL;
    double hopr, lopr;
    short precision;

    if(!pc || !pc->dlElement) return;
    switch(pc->dlElement->type) {
    case DL_Valuator: limits = &pc->dlElement->structure.valuator->limits; break;
    case DL_TextEntry: limits = &pc->dlElement->structure.textEntry->limits; break;
    default: break;
    }
    if(limits) {
        switch(pr->dataType) {
        case DBF_STRING:
            /* String controllers (text entry/message button) do not use
               numeric limits. */
            if(pc->displayInfo) medmRequestRedraw(pc->displayInfo);
            return;
        case DBF_ENUM:
        case DBF_CHAR:
        case DBF_INT:
        case DBF_LONG:
        case DBF_FLOAT:
        case DBF_DOUBLE:
            hopr = pr->hopr;
            lopr = pr->lopr;
            precision = pr->precision;
            break;
        default:
            return;
        }
        if((hopr == 0.0) && (lopr == 0.0)) hopr += 1.0;
        if(precision < 0) precision = 0;
        if(precision > 17) precision = 17;
        limits->loprChannel = lopr;
        limits->hoprChannel = hopr;
        if(limits->loprSrc != PV_LIMITS_USER &&
           limits->loprUser == LOPR_DEFAULT) limits->loprUser = lopr;
        if(limits->hoprSrc != PV_LIMITS_USER &&
           limits->hoprUser == HOPR_DEFAULT) limits->hoprUser = hopr;
        limits->precChannel = precision;
        if(limits->precSrc != PV_LIMITS_USER &&
           limits->precUser == PREC_DEFAULT) limits->precUser = precision;
        if(limits->loprSrc == PV_LIMITS_CHANNEL) limits->lopr = lopr;
        if(limits->hoprSrc == PV_LIMITS_CHANNEL) limits->hopr = hopr;
        if(limits->precSrc == PV_LIMITS_CHANNEL) limits->prec = precision;
    }
    if(pc->displayInfo) medmRequestRedraw(pc->displayInfo);
}

MedmController *controllerGet(DlElement *el)
{
    if(!el) return NULL;
    return (MedmController *)el->data;
}

/* Match original widget management: channel-backed controllers are only
   active when connected and readable. Related Display and Shell Command
   have no channel and are always active. */
Boolean medmControllerCanInteract(DlElement *el)
{
    MedmController *pc;

    if(!el) return False;
    switch(el->type) {
    case DL_Valuator:
    case DL_TextEntry:
    case DL_MessageButton:
    case DL_ChoiceButton:
    case DL_Menu:
        pc = controllerGet(el);
        return (pc && pc->record && pc->record->connected &&
                pc->record->readAccess) ? True : False;
    case DL_WheelSwitch:
        return medmWheelSwitchCanInteract(el);
    case DL_RelatedDisplay:
    case DL_ShellCommand:
    default:
        return True;
    }
}

Boolean medmControllerCanWrite(DlElement *el)
{
    MedmController *pc;

    if(!el) return False;
    if(el->type == DL_WheelSwitch) {
        return medmWheelSwitchCanWrite(el);
    }
    pc = controllerGet(el);
    return (pc && pc->record && pc->record->connected &&
            pc->record->readAccess && pc->record->writeAccess) ? True : False;
}

MedmController *controllerCreate(DisplayInfo *displayInfo,
                                        DlElement *dlElement,
                                        const char *chan,
                                        Boolean withRecord)
{
    MedmController *pc;

    if(dlElement->data) {
        pc = (MedmController *)dlElement->data;
        pc->displayInfo = displayInfo;
        return pc;
    }
    pc = (MedmController *)calloc(1, sizeof(MedmController));
    if(!pc) return NULL;
    pc->dlElement = dlElement;
    pc->displayInfo = displayInfo;
    pc->pressIndex = -1;
    dlElement->data = (void *)pc;
    if(withRecord) {
        pc->record = medmAllocateRecord((char *)chan,
            controllerUpdateValueCb,
            controllerUpdateGraphicalInfoCb,
            (XtPointer)pc);
    }
    return pc;
}

void controllerCleanup(DlElement *dlElement)
{
    MedmController *pc;

    if(!dlElement) return;
    pc = (MedmController *)dlElement->data;
    if(pc) {
        if(pc->record) medmDestroyRecord(pc->record);
        dlElement->data = NULL;
        free((char *)pc);
    }
    dlElement->widget = NULL;
}

void controllerDestroy(DisplayInfo *displayInfo, DlElement *dlElement)
{
    if(!dlElement) return;
    controllerCleanup(dlElement);
    if(dlElement->structure.composite) {
        free((char *)dlElement->structure.composite);
    }
    destroyDlElement(displayInfo, dlElement);
}

void controllerFillRect(cairo_t *cr, DlObject *obj, Pixel color)
{
    medmSetSourcePixel(cr, color);
    cairo_rectangle(cr, obj->x, obj->y, obj->width, obj->height);
    cairo_fill(cr);
}

/* Native GTK4 popup menu (GtkPopoverMenu) used by Menu and Related
 * Display objects.  GtkPopoverMenu takes a GMenuModel and renders the
 * standard themed menu, instead of a custom GtkPopover with buttons. */
gboolean nativeMenuPopoverUnparentIdle(gpointer data)
{
    GtkWidget *popover = GTK_WIDGET(data);
    if(gtk_widget_get_parent(popover)) {
        gtk_widget_unparent(popover);
    }
    return G_SOURCE_REMOVE;
}

void nativeMenuPopoverClosed(GtkWidget *popover, gpointer user_data)
{
    UNREFERENCED(user_data);
    /* The item action is activated after the closed signal; defer
       destruction so the action can still run. */
    g_idle_add_full(G_PRIORITY_DEFAULT_IDLE,
                    nativeMenuPopoverUnparentIdle,
                    g_object_ref(popover), (GDestroyNotify)g_object_unref);
}

GtkWidget *createNativeMenuPopover(DisplayInfo *di, DlElement *el,
                                          const char *const *labels,
                                          const int *indices, int n,
                                          double x, double y,
                                          double width, double height,
                                          GCallback activateCb)
{
    GMenu *menu;
    GSimpleActionGroup *group;
    GtkWidget *popover;
    GdkRectangle rect;
    int i;

    if(!di || !di->drawingArea || n < 1) return NULL;
    menu = g_menu_new();
    group = g_simple_action_group_new();
    for(i = 0; i < n; i++) {
        char actionName[32];
        char detailedName[48];
        GSimpleAction *act;
        GMenuItem *item;

        snprintf(actionName, sizeof(actionName), "item%d", i);
        snprintf(detailedName, sizeof(detailedName), "medm.%s", actionName);
        act = g_simple_action_new(actionName, NULL);
        g_object_set_data(G_OBJECT(act), "medm-index",
            GINT_TO_POINTER(indices ? indices[i] : i));
        g_signal_connect(act, "activate", activateCb, el);
        g_action_map_add_action(G_ACTION_MAP(group), G_ACTION(act));
        g_object_unref(act);
        item = g_menu_item_new(labels[i], detailedName);
        g_menu_append_item(menu, item);
        g_object_unref(item);
    }
    popover = gtk_popover_menu_new_from_model(G_MENU_MODEL(menu));
    g_object_unref(menu);
    g_object_set_data_full(G_OBJECT(popover), "medm-action-group", group,
                           (GDestroyNotify)g_object_unref);
    gtk_widget_insert_action_group(popover, "medm", G_ACTION_GROUP(group));
    gtk_popover_set_has_arrow(GTK_POPOVER(popover), FALSE);
    gtk_widget_set_parent(popover, di->drawingArea);
    medmGtkRegisterTransientPopover(popover);
    g_signal_connect(popover, "closed",
                     G_CALLBACK(nativeMenuPopoverClosed), NULL);
    rect.x = (int)x;
    rect.y = (int)y;
    rect.width = MAX(1, (int)width);
    rect.height = MAX(1, (int)height);
    gtk_popover_set_pointing_to(GTK_POPOVER(popover), &rect);
    gtk_popover_set_position(GTK_POPOVER(popover), GTK_POS_BOTTOM);
    gtk_popover_popup(GTK_POPOVER(popover));
    return popover;
}

int controllerFontIndex(double height, double factor)
{
    int usedH = 0, usedW = 0;
    int h = (int)(height * factor) - 4;
    if(h < 4) h = 4;
    return dmGetBestFontWithInfo(fontTable, MAX_FONTS, NULL, h, 0,
                                 &usedH, &usedW, FALSE);
}

Boolean controllerStateCheck(DisplayInfo *displayInfo, DlElement *el,
                                    MedmController *pc, cairo_t *cr,
                                    Pixel *fg, Pixel *bg, Pixel alarmFg,
                                    Boolean *isAlarm)
{
    DlObject *obj = &el->structure.composite->object;
    DlControl *ctl = NULL;
    ColorMode clrmod = STATIC;

    switch(el->type) {
    case DL_Valuator:
        ctl = &el->structure.valuator->control;
        clrmod = el->structure.valuator->clrmod;
        break;
    case DL_TextEntry:
        ctl = &el->structure.textEntry->control;
        clrmod = el->structure.textEntry->clrmod;
        break;
    default:
        return False;
    }
    UNREFERENCED(alarmFg);
    UNREFERENCED(isAlarm);
    if(!ctl) return False;
    *fg = displayInfo->colormap ? displayInfo->colormap[ctl->clr] : MEDM_RGB(0,0,0);
    *bg = displayInfo->colormap ? displayInfo->colormap[ctl->bclr] : MEDM_RGB(187,187,187);

    if(displayInfo->traversalMode == DL_EXECUTE) {
        Record *pr = pc ? pc->record : NULL;
        if(!pr || !pr->connected) {
            controllerFillRect(cr, obj, MEDM_RGB(255,255,255));
            return False;
        }
        if(!pr->readAccess) {
            controllerFillRect(cr, obj, MEDM_RGB(0,0,0));
            return False;
        }
        if(clrmod == ALARM) {
            pr->monitorSeverityChanged = True;
            *fg = alarmColor(pr->severity);
            if(isAlarm) *isAlarm = True;
        }
    }
    return True;
}

/* ================================================================== */
/* Event dispatch                                                     */
/* ================================================================== */
void medmControllerButtonPress(DisplayInfo *di, DlElement *el,
                              double x, double y, int button,
                              GdkModifierType state)
{
    UNREFERENCED(button);
    if(!di || !el) return;
    switch(el->type) {
    case DL_Valuator:      valuatorPress(di, el, x, y, state); break;
    case DL_MessageButton: messageButtonPress(di, el); break;
    case DL_ChoiceButton:  choiceButtonPress(di, el, x, y); break;
    case DL_Menu:          menuPress(di, el); break;
    case DL_RelatedDisplay: relatedDisplayPress(di, el, x, y, state); break;
    case DL_ShellCommand:  shellCommandPress(di, el); break;
    case DL_WheelSwitch:   medmWheelSwitchButtonPress(di, el, x, y); break;
    default: break;
    }
}

void medmControllerMotion(DisplayInfo *di, DlElement *el,
                          double x, double y, GdkModifierType state)
{
    UNREFERENCED(state);
    if(!di || !el) return;
    if(el->type == DL_Valuator) valuatorMotion(di, el, x, y);
    else if(el->type == DL_WheelSwitch) medmWheelSwitchMotion(di, el, x, y);
}

void medmControllerButtonRelease(DisplayInfo *di, DlElement *el,
                                 double x, double y, int button,
                                 GdkModifierType state)
{
    UNREFERENCED(button);
    if(!di || !el) return;
    switch(el->type) {
    case DL_Valuator:      valuatorRelease(di, el); break;
    case DL_MessageButton: messageButtonRelease(di, el); break;
    case DL_ChoiceButton:  choiceButtonRelease(di, el, x, y); break;
    case DL_RelatedDisplay: relatedDisplayRelease(di, el, x, y, state); break;
    case DL_ShellCommand:  shellCommandRelease(di, el, x, y); break;
    case DL_WheelSwitch:   medmWheelSwitchButtonRelease(di, el); break;
    default: break;
    }
}
