/* ==== merged from medmLimitsGtk.c ==== */
/*************************************************************************\
* Copyright (c) 2002 The University of Chicago, as Operator of Argonne
* National Laboratory.
* Copyright (c) 2002 The Regents of the University of California, as
* Operator of Los Alamos National Laboratory.
* This file is distributed subject to a Software License Agreement found
* in the file LICENSE that is included with this distribution.
\*************************************************************************/
/*
 * GTK4 PV Limits dialog, modeled after the legacy Motif PV Limits dialog.
 */

#include "medm.h"
#include "cvtFast.h"

typedef struct _PvLimitsDialog PvLimitsDialog;

typedef struct {
    PvLimitsDialog *dialog;
    int which; /* 0 = LOPR, 1 = HOPR, 2 = PREC */
    GtkWidget *srcDrop;
    GtkWidget *valueEntry;
    Boolean updating;
} PvLimitRow;

struct _PvLimitsDialog {
    DisplayInfo *di;
    DlElement *el;
    DlLimits *limits;
    GtkWidget *win;
    PvLimitRow rows[3];
    DlLimits undoOldLimits;
    DlLimits **undoElemTargets;
    DlLimits *undoElemOld;
    int undoElemCount;
    Boolean undoPending;
};

static GtkWidget *pvLimitsWindow = NULL;

static const char *limitSourceLabels[] = {
    "Channel",
    "Default",
    "User Specified",
    NULL
};

DlLimits *medmGetElementLimits(DlElement *el)
{
    if(!el) return NULL;
    switch(el->type) {
    case DL_TextUpdate: return &el->structure.textUpdate->limits;
    case DL_Indicator:  return &el->structure.indicator->limits;
    case DL_Meter:      return &el->structure.meter->limits;
    case DL_Bar:        return &el->structure.bar->limits;
    case DL_Valuator:   return &el->structure.valuator->limits;
    case DL_TextEntry:  return &el->structure.textEntry->limits;
    case DL_WheelSwitch:return &el->structure.wheelSwitch->limits;
    default:            return NULL;
    }
}

static char *medmGetElementPrefix(DlElement *el)
{
    if(!el) return NULL;
    switch(el->type) {
    case DL_TextUpdate: return el->structure.textUpdate->monitor.rdbk;
    case DL_Indicator:  return el->structure.indicator->monitor.rdbk;
    case DL_Meter:      return el->structure.meter->monitor.rdbk;
    case DL_Bar:        return el->structure.bar->monitor.rdbk;
    case DL_Valuator:   return el->structure.valuator->control.ctrl;
    case DL_TextEntry:  return el->structure.textEntry->control.ctrl;
    case DL_WheelSwitch:return el->structure.wheelSwitch->control.ctrl;
    default:            return NULL;
    }
}

static int limitSourceForRow(DlLimits *limits, int which)
{
    int src;

    if(!limits) return PV_LIMITS_CHANNEL;
    if(globalDisplayListTraversalMode == DL_EDIT) {
        src = (which == 0) ? limits->loprSrc0 :
              (which == 1) ? limits->hoprSrc0 : limits->precSrc0;
    } else {
        src = (which == 0) ? limits->loprSrc :
              (which == 1) ? limits->hoprSrc : limits->precSrc;
    }
    if(src == PV_LIMITS_DEFAULT) return PV_LIMITS_DEFAULT;
    if(src == PV_LIMITS_CHANNEL) return PV_LIMITS_CHANNEL;
    if(src == PV_LIMITS_USER) return PV_LIMITS_USER;
    return PV_LIMITS_UNUSED;
}

static double limitDefaultValue(DlLimits *limits, int which)
{
    if(which == 0) return limits->loprDefault;
    if(which == 1) return limits->hoprDefault;
    return (double)limits->precDefault;
}

static double limitUserValue(DlLimits *limits, int which)
{
    if(which == 0) return limits->loprUser;
    if(which == 1) return limits->hoprUser;
    return (double)limits->precUser;
}

static double limitChannelValue(DlLimits *limits, int which)
{
    if(which == 0) return limits->loprChannel;
    if(which == 1) return limits->hoprChannel;
    return (double)limits->precChannel;
}

/* Format values like original dialogs.c: PREC uses cvtLongToString,
   LOPR/HOPR use cvtDoubleToString with the resolved limits->prec. */
static void limitFormatNumber(DlLimits *limits, int which, double v,
                              char *buf)
{
    if(which == 2) {
        cvtLongToString((long)v, buf);
    } else {
        unsigned short prec = 0;
        if(limits) {
            long p = limits->prec;
            if(p < 0) p = 0;
            if(p > 17) p = 17;
            prec = (unsigned short)p;
        }
        cvtDoubleToString(v, buf, prec);
    }
}

/* Match original PV Limits dialog enable/edit rules:
   - Edit mode: Channel value is read-only; Default value is editable;
     User Specified is not selectable (beeps and reverts to Channel).
   - Execute mode: Channel and Default values are read-only; only User
     Specified is editable; all three sources are selectable.
   - UNUSED: source menu and value field disabled, showing channel value. */
static void limitUpdateRowDisplay(PvLimitRow *row)
{
    PvLimitsDialog *dlg;
    DlLimits *limits;
    Boolean editMode;
    int src;
    char buf[128];

    if(!row || !(dlg = row->dialog) || !(limits = dlg->limits)) return;
    row->updating = True;
    editMode = (globalDisplayListTraversalMode == DL_EDIT) ? True : False;
    src = limitSourceForRow(limits, row->which);
    if(src == PV_LIMITS_UNUSED) {
        gtk_widget_set_sensitive(row->srcDrop, FALSE);
        gtk_widget_set_sensitive(row->valueEntry, FALSE);
        gtk_editable_set_editable(GTK_EDITABLE(row->valueEntry), FALSE);
        gtk_drop_down_set_selected(GTK_DROP_DOWN(row->srcDrop), 0);
        limitFormatNumber(limits, row->which,
                          limitChannelValue(limits, row->which), buf);
    } else {
        int dropIndex = 0;
        Boolean editable = False;
        double value;

        if(editMode) {
            /* Legacy edit dialog displays User Specified as Default and
               only Default is editable. */
            if(src == PV_LIMITS_USER) src = PV_LIMITS_DEFAULT;
            if(src == PV_LIMITS_DEFAULT) {
                dropIndex = 1;
                editable = True;
                value = limitDefaultValue(limits, row->which);
            } else {
                dropIndex = 0;
                editable = False;
                value = limitChannelValue(limits, row->which);
            }
        } else {
            if(src == PV_LIMITS_DEFAULT) {
                dropIndex = 1;
                editable = False;
                value = limitDefaultValue(limits, row->which);
            } else if(src == PV_LIMITS_USER) {
                dropIndex = 2;
                editable = True;
                value = limitUserValue(limits, row->which);
            } else {
                dropIndex = 0;
                editable = False;
                value = limitChannelValue(limits, row->which);
            }
        }
        gtk_widget_set_sensitive(row->srcDrop, TRUE);
        gtk_drop_down_set_selected(GTK_DROP_DOWN(row->srcDrop),
                                   (guint)dropIndex);
        /* The original text field remains sensitive for all active rows;
           XmNeditable controls whether its contents can be changed. */
        gtk_widget_set_sensitive(row->valueEntry, TRUE);
        gtk_editable_set_editable(GTK_EDITABLE(row->valueEntry), editable);
        limitFormatNumber(limits, row->which, value, buf);
    }
    gtk_editable_set_text(GTK_EDITABLE(row->valueEntry), buf);
    row->updating = False;
}

static void limitUpdateAllRows(PvLimitsDialog *dlg)
{
    int i;

    if(!dlg) return;
    for(i = 0; i < 3; i++) {
        limitUpdateRowDisplay(&dlg->rows[i]);
    }
}

static void limitUndoFreeState(PvLimitsDialog *dlg)
{
    if(!dlg) return;
    free(dlg->undoElemTargets);
    free(dlg->undoElemOld);
    dlg->undoElemTargets = NULL;
    dlg->undoElemOld = NULL;
    dlg->undoElemCount = 0;
    dlg->undoPending = False;
}

static void limitUndoBegin(PvLimitsDialog *dlg)
{
    int i, count = 0, k = 0;

    if(!dlg || !dlg->di || !dlg->limits) return;
    limitUndoFreeState(dlg);
    dlg->undoOldLimits = *(dlg->limits);
    if(globalDisplayListTraversalMode == DL_EDIT) {
        count = (int)medmGtkGetSelectionCount(dlg->di);
        if(count > 0) {
            dlg->undoElemTargets = (DlLimits **)calloc((size_t)count,
                                                       sizeof(DlLimits *));
            dlg->undoElemOld = (DlLimits *)calloc((size_t)count,
                                                  sizeof(DlLimits));
            if(dlg->undoElemTargets && dlg->undoElemOld) {
                for(i = 0; i < count; i++) {
                    DlElement *el = medmGtkGetSelectionElement(dlg->di,
                                                               (guint)i);
                    DlLimits *l = medmGetElementLimits(el);
                    if(l) {
                        dlg->undoElemTargets[k] = l;
                        dlg->undoElemOld[k] = *l;
                        k++;
                    }
                }
            } else {
                free(dlg->undoElemTargets);
                free(dlg->undoElemOld);
                dlg->undoElemTargets = NULL;
                dlg->undoElemOld = NULL;
            }
            dlg->undoElemCount = k;
        }
    }
    dlg->undoPending = True;
}

static void limitUndoCommit(PvLimitsDialog *dlg)
{
    MedmUndoPatchBuilder *b;
    int i;

    if(!dlg || !dlg->undoPending) return;
    b = dlg->di ? medmUndoPatchBuilderNew(dlg->di, medmUndoRefreshDisplay,
                                          NULL) : NULL;
    if(b) {
        if(dlg->limits &&
           memcmp(&dlg->undoOldLimits, dlg->limits,
                  sizeof(DlLimits)) != 0) {
            medmUndoPatchBuilderAdd(b, dlg->limits, &dlg->undoOldLimits,
                                    dlg->limits, sizeof(DlLimits));
        }
        for(i = 0; i < dlg->undoElemCount; i++) {
            DlLimits *l = dlg->undoElemTargets[i];
            if(l && memcmp(&dlg->undoElemOld[i], l,
                           sizeof(DlLimits)) != 0) {
                medmUndoPatchBuilderAdd(b, l, &dlg->undoElemOld[i], l,
                                        sizeof(DlLimits));
            }
        }
        medmUndoPatchBuilderCommit(b);
    }
    limitUndoFreeState(dlg);
}

static void limitApplyDialogChange(PvLimitsDialog *dlg)
{
    if(!dlg || !dlg->di || !dlg->limits) return;
    if(globalDisplayListTraversalMode == DL_EDIT) {
        /* Original Edit-mode PV Limits edits globalResourceBundle.limits,
           then applies the bundle properties to every selected element. */
        int i, count = medmGtkGetSelectionCount(dlg->di);
        Boolean applied = False;
        updatePvLimits(&globalResourceBundle.limits);
        for(i = 0; i < count; i++) {
            DlElement *el = medmGtkGetSelectionElement(dlg->di, (guint)i);
            DlLimits *l;
            if(!el) continue;
            if(el->run && el->run->getValues) {
                el->run->getValues(&globalResourceBundle, el);
                applied = True;
            }
            l = medmGetElementLimits(el);
            if(l) updatePvLimits(l);
        }
        if(applied) medmMarkDisplayBeingEdited(dlg->di);
        medmRequestRedraw(dlg->di);
        medmResourcePaletteRefresh();
        return;
    }
    if(!dlg->el) return;
    updatePvLimits(dlg->limits);
    medmMarkDisplayBeingEdited(dlg->di);
    if(dlg->el->run && dlg->el->run->execute) {
        dlg->el->run->execute(dlg->di, dlg->el);
    }
    medmRequestRedraw(dlg->di);
    medmResourcePaletteRefresh();
}

static void limitEntryApply(PvLimitRow *row)
{
    PvLimitsDialog *dlg;
    DlLimits *limits;
    const char *text;
    char *endptr = NULL;
    Boolean editMode;
    int src;

    if(!row || row->updating || !(dlg = row->dialog) ||
       !(limits = dlg->limits)) return;
    if(!gtk_editable_get_editable(GTK_EDITABLE(row->valueEntry))) return;
    editMode = (globalDisplayListTraversalMode == DL_EDIT) ? True : False;
    src = limitSourceForRow(limits, row->which);
    if(src == PV_LIMITS_UNUSED) return;
    if(editMode) {
        if(src == PV_LIMITS_USER) src = PV_LIMITS_DEFAULT;
        if(src != PV_LIMITS_DEFAULT) return;
    } else {
        if(src != PV_LIMITS_USER) return;
    }
    text = gtk_editable_get_text(GTK_EDITABLE(row->valueEntry));
    if(!text || !text[0]) {
        limitUpdateRowDisplay(row);
        return;
    }
    if(row->which == 2) {
        long val = g_ascii_strtoll(text, &endptr, 10);
        if(!endptr || endptr == text || *endptr) {
            limitUpdateRowDisplay(row);
            return;
        }
        if(val < 0) val = 0;
        if(val > 17) val = 17;
        if(editMode) {
            if(limits->precDefault == (short)val) {
                limitUpdateRowDisplay(row);
                return;
            }
            limitUndoBegin(dlg);
            limits->precDefault = (short)val;
            limits->precSrc0 = PV_LIMITS_DEFAULT;
            limits->precSrc = PV_LIMITS_DEFAULT;
        } else {
            if(limits->precUser == (short)val) {
                limitUpdateRowDisplay(row);
                return;
            }
            limitUndoBegin(dlg);
            limits->precUser = (short)val;
        }
        limitApplyDialogChange(dlg);
        limitUndoCommit(dlg);
    } else {
        double val = g_ascii_strtod(text, &endptr);
        if(!endptr || endptr == text || *endptr) {
            limitUpdateRowDisplay(row);
            return;
        }
        if(row->which == 0) {
            if(editMode) {
                if(limits->loprDefault == val) {
                    limitUpdateRowDisplay(row);
                    return;
                }
                limitUndoBegin(dlg);
                limits->loprDefault = val;
                limits->loprSrc0 = PV_LIMITS_DEFAULT;
                limits->loprSrc = PV_LIMITS_DEFAULT;
            } else {
                if(limits->loprUser == val) {
                    limitUpdateRowDisplay(row);
                    return;
                }
                limitUndoBegin(dlg);
                limits->loprUser = val;
            }
        } else {
            if(editMode) {
                if(limits->hoprDefault == val) {
                    limitUpdateRowDisplay(row);
                    return;
                }
                limitUndoBegin(dlg);
                limits->hoprDefault = val;
                limits->hoprSrc0 = PV_LIMITS_DEFAULT;
                limits->hoprSrc = PV_LIMITS_DEFAULT;
            } else {
                if(limits->hoprUser == val) {
                    limitUpdateRowDisplay(row);
                    return;
                }
                limitUndoBegin(dlg);
                limits->hoprUser = val;
            }
        }
        limitApplyDialogChange(dlg);
        limitUndoCommit(dlg);
    }
    limitUpdateAllRows(dlg);
}

static void limitEntryActivate(GtkEntry *entry, gpointer user_data)
{
    PvLimitRow *row = (PvLimitRow *)user_data;
    UNREFERENCED(entry);
    limitEntryApply(row);
}

static void limitEntryFocusLeave(GtkEventControllerFocus *controller,
                                 gpointer user_data)
{
    PvLimitRow *row = (PvLimitRow *)user_data;
    UNREFERENCED(controller);
    /* Original pvLimitsLosingFocusCallback discards uncommitted text and
       restores the displayed value from current limits. */
    limitUpdateRowDisplay(row);
}

static void limitSourceChanged(GObject *object, GParamSpec *pspec,
                               gpointer user_data)
{
    PvLimitRow *row = (PvLimitRow *)user_data;
    PvLimitsDialog *dlg;
    DlLimits *limits;
    Boolean editMode;
    guint sel;
    int src;
    int currentSrc;

    UNREFERENCED(pspec);
    if(!row || row->updating || !(dlg = row->dialog) ||
       !(limits = dlg->limits)) return;
    sel = gtk_drop_down_get_selected(GTK_DROP_DOWN(object));
    if(sel == GTK_INVALID_LIST_POSITION || sel > 2) return;
    editMode = (globalDisplayListTraversalMode == DL_EDIT) ? True : False;
    if(sel == 2 && editMode) {
        /* Legacy edit dialog does not allow User Specified; beep and
           revert the source to Channel. */
        gdk_display_beep(gtk_widget_get_display(GTK_WIDGET(object)));
        row->updating = True;
        gtk_drop_down_set_selected(GTK_DROP_DOWN(object), 0);
        row->updating = False;
        src = PV_LIMITS_CHANNEL;
    } else {
        src = (sel == 0) ? PV_LIMITS_CHANNEL :
              (sel == 1) ? PV_LIMITS_DEFAULT : PV_LIMITS_USER;
    }
    currentSrc = limitSourceForRow(limits, row->which);
    if(currentSrc == src) {
        limitUpdateRowDisplay(row);
        return;
    }
    limitUndoBegin(dlg);
    if(editMode) {
        if(row->which == 0) {
            limits->loprSrc0 = limits->loprSrc = src;
        } else if(row->which == 1) {
            limits->hoprSrc0 = limits->hoprSrc = src;
        } else {
            limits->precSrc0 = limits->precSrc = src;
        }
    } else {
        /* Execute mode changes the runtime source only; the saved ADL
           source (src0) is left unchanged for return to Edit mode. */
        if(row->which == 0) {
            limits->loprSrc = src;
        } else if(row->which == 1) {
            limits->hoprSrc = src;
        } else {
            limits->precSrc = src;
        }
    }
    limitApplyDialogChange(dlg);
    limitUndoCommit(dlg);
    limitUpdateAllRows(dlg);
}

static gboolean medmPvLimitsCloseRequest(GtkWindow *window, gpointer data)
{
    UNREFERENCED(data);
    gtk_window_destroy(window);
    return TRUE;
}

void medmShowPvLimitsDialog(DisplayInfo *di, DlElement *el)
{
    PvLimitsDialog *dlg;
    DlLimits *limits;
    GtkWidget *win, *box, *header, *section, *label, *close;
    char headerText[512];
    static const char *sectionTitles[3] = {
        "Low Limit (LOPR)", "High Limit (HOPR)", "Precision (PREC)"
    };
    int i;

    if(!di) return;
    if(globalDisplayListTraversalMode == DL_EDIT) {
        /* Original Edit-mode dialog always targets globalResourceBundle. */
        limits = &globalResourceBundle.limits;
        el = NULL;
    } else {
        if(!el) return;
        limits = medmGetElementLimits(el);
        if(!limits) return;
    }
    if(pvLimitsWindow && GTK_IS_WINDOW(pvLimitsWindow)) {
        gtk_window_destroy(GTK_WINDOW(pvLimitsWindow));
        pvLimitsWindow = NULL;
    }
    dlg = (PvLimitsDialog *)calloc(1, sizeof(PvLimitsDialog));
    if(!dlg) return;
    dlg->di = di;
    dlg->el = el;
    dlg->limits = limits;

    win = medmGtkCreateUtilityWindow("PV Limits");
    gtk_window_set_default_size(GTK_WINDOW(win), 247, 360);
    pvLimitsWindow = win;
    g_object_add_weak_pointer(G_OBJECT(win), (gpointer *)&pvLimitsWindow);
    dlg->win = win;
    g_object_set_data_full(G_OBJECT(win), "medm-pv-limits", dlg, free);
    gtk_window_set_transient_for(GTK_WINDOW(win),
        (di->shell && GTK_IS_WINDOW(di->shell)) ?
            GTK_WINDOW(di->shell) : NULL);
    gtk_window_set_modal(GTK_WINDOW(win), TRUE);

    box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_margin_start(box, 8);
    gtk_widget_set_margin_end(box, 8);
    gtk_widget_set_margin_top(box, 6);
    gtk_widget_set_margin_bottom(box, 6);

    if(globalDisplayListTraversalMode == DL_EDIT) {
        snprintf(headerText, sizeof(headerText), "EDIT Mode Limits");
    } else {
        snprintf(headerText, sizeof(headerText), "%s   —   %s",
                 elementType(el ? el->type : DL_Display),
                 (el && medmGetElementPrefix(el)) ?
                    medmGetElementPrefix(el) : "Unknown");
    }
    header = gtk_label_new(headerText);
    gtk_label_set_xalign(GTK_LABEL(header), 0.5);
    gtk_widget_set_halign(header, GTK_ALIGN_FILL);
    gtk_box_append(GTK_BOX(box), header);

    for(i = 0; i < 3; i++) {
        PvLimitRow *row = &dlg->rows[i];
        GtkEventController *focus;
        GtkWidget *grid;

        row->dialog = dlg;
        row->which = i;
        section = gtk_box_new(GTK_ORIENTATION_VERTICAL, 3);
        label = gtk_label_new(sectionTitles[i]);
        gtk_label_set_xalign(GTK_LABEL(label), 0.0);
        gtk_box_append(GTK_BOX(section), label);

        grid = gtk_grid_new();
        gtk_grid_set_row_spacing(GTK_GRID(grid), 3);
        gtk_grid_set_column_spacing(GTK_GRID(grid), 6);
        gtk_widget_set_hexpand(grid, TRUE);

        label = gtk_label_new("Source:");
        gtk_widget_set_halign(label, GTK_ALIGN_END);
        gtk_grid_attach(GTK_GRID(grid), label, 0, 0, 1, 1);
        row->srcDrop = gtk_drop_down_new_from_strings(limitSourceLabels);
        gtk_widget_set_hexpand(row->srcDrop, TRUE);
        gtk_grid_attach(GTK_GRID(grid), row->srcDrop, 1, 0, 1, 1);

        label = gtk_label_new("Value:");
        gtk_widget_set_halign(label, GTK_ALIGN_END);
        gtk_grid_attach(GTK_GRID(grid), label, 0, 1, 1, 1);
        row->valueEntry = gtk_entry_new();
        gtk_widget_set_hexpand(row->valueEntry, TRUE);
        gtk_editable_set_width_chars(GTK_EDITABLE(row->valueEntry), 12);
        gtk_grid_attach(GTK_GRID(grid), row->valueEntry, 1, 1, 1, 1);
        gtk_box_append(GTK_BOX(section), grid);
        gtk_box_append(GTK_BOX(box), section);

        limitUpdateRowDisplay(row);
        g_signal_connect(row->valueEntry, "activate",
                         G_CALLBACK(limitEntryActivate), row);
        focus = gtk_event_controller_focus_new();
        g_signal_connect(focus, "leave",
                         G_CALLBACK(limitEntryFocusLeave), row);
        gtk_widget_add_controller(row->valueEntry, focus);
        g_signal_connect(row->srcDrop, "notify::selected",
                         G_CALLBACK(limitSourceChanged), row);
    }

    {
        GtkWidget *btnBox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 60);
        GtkWidget *help = gtk_button_new_with_label("Help");
        close = gtk_button_new_with_label("Close");
        g_signal_connect_swapped(close, "clicked",
                                 G_CALLBACK(gtk_window_destroy), win);
        gtk_widget_set_halign(btnBox, GTK_ALIGN_CENTER);
        gtk_box_append(GTK_BOX(btnBox), close);
        gtk_box_append(GTK_BOX(btnBox), help);
        gtk_box_append(GTK_BOX(box), btnBox);
        g_signal_connect_swapped(help, "clicked",
            G_CALLBACK(medmOpenHelpBookmark), (gpointer)"#PVLimitsDialogBox");
    }

    g_signal_connect_swapped(win, "close-request",
                             G_CALLBACK(medmPvLimitsCloseRequest), win);
    gtk_window_set_child(GTK_WINDOW(win), box);
    gtk_window_present(GTK_WINDOW(win));
}

void popupPvLimits(DisplayInfo *displayInfo)
{
    DlElement *el;
    if(!displayInfo) return;
    if(globalDisplayListTraversalMode == DL_EDIT) {
        medmShowPvLimitsDialog(displayInfo, NULL);
        return;
    }
    el = medmGtkGetSelectedElement(displayInfo);
    if(el) medmShowPvLimitsDialog(displayInfo, el);
}


/* ==== merged from medmDisplayListDialogGtk.c ==== */
/*************************************************************************\
* Copyright (c) 2002 The University of Chicago, as Operator of Argonne
* National Laboratory.
* Copyright (c) 2002 The Regents of the University of California, as
* Operator of Los Alamos National Laboratory.
* This file is distributed subject to a Software License Agreement found
* in the file LICENSE that is included with this distribution.
\*************************************************************************/
/*
 * GTK4 Display List dialog: lists open displays and allows raising or
 * closing selected display windows.
 */

#include "medm.h"

static GtkWidget *displayListWindow = NULL;
static GtkWidget *displayListBox = NULL;

static void displayListRaiseClicked(GtkButton *button, gpointer user_data)
{
    GList *rows, *item;
    UNREFERENCED(button);
    UNREFERENCED(user_data);
    if(!displayListBox) return;
    rows = gtk_list_box_get_selected_rows(GTK_LIST_BOX(displayListBox));
    for(item = rows; item; item = item->next) {
        GtkListBoxRow *row = GTK_LIST_BOX_ROW(item->data);
        DisplayInfo *di = (DisplayInfo *)g_object_get_data(G_OBJECT(row),
                                                           "medm-display");
        if(di && di->shell) {
            currentDisplayInfo = di;
            medmGtkPresentWindow(di);
        }
    }
    g_list_free(rows);
}

static void displayListCloseClicked(GtkButton *button, gpointer user_data)
{
    GList *rows, *item;
    GPtrArray *displays;
    guint i;

    UNREFERENCED(button);
    UNREFERENCED(user_data);
    if(!displayListBox) return;
    rows = gtk_list_box_get_selected_rows(GTK_LIST_BOX(displayListBox));
    displays = g_ptr_array_new();
    for(item = rows; item; item = item->next) {
        GtkListBoxRow *row = GTK_LIST_BOX_ROW(item->data);
        DisplayInfo *di = (DisplayInfo *)g_object_get_data(G_OBJECT(row),
                                                           "medm-display");
        if(di) g_ptr_array_add(displays, di);
    }
    g_list_free(rows);
    for(i = 0; i < displays->len; i++) {
        DisplayInfo *di = (DisplayInfo *)g_ptr_array_index(displays, i);
        if(di->drawingArea) closeDisplay(di->drawingArea);
    }
    g_ptr_array_free(displays, TRUE);
    refreshDisplayListDlg();
}

static void displayListRefreshClicked(GtkButton *button, gpointer user_data)
{
    UNREFERENCED(button);
    UNREFERENCED(user_data);
    refreshDisplayListDlg();
}

static void displayListCloseWindowClicked(GtkButton *button,
                                          gpointer user_data)
{
    UNREFERENCED(button);
    if(user_data) gtk_window_destroy(GTK_WINDOW(user_data));
}

static gboolean displayListCloseRequest(GtkWindow *window, gpointer user_data)
{
    UNREFERENCED(user_data);
    if(GTK_WIDGET(window) == displayListWindow) {
        displayListWindow = NULL;
        displayListBox = NULL;
    }
    gtk_window_destroy(window);
    return TRUE;
}

void refreshDisplayListDlg(void)
{
    DisplayInfo *di;
    GtkWidget *child;

    if(!displayListBox) return;
    child = gtk_widget_get_first_child(displayListBox);
    while(child) {
        GtkWidget *next = gtk_widget_get_next_sibling(child);
        gtk_list_box_remove(GTK_LIST_BOX(displayListBox), child);
        child = next;
    }
    if(!displayInfoListHead) return;
    for(di = displayInfoListHead->next; di; di = di->next) {
        char text[MAX_TOKEN_LENGTH * 2];
        GtkWidget *row, *label;
        int i;

        if(di->dlFile && di->dlFile->name[0]) {
            g_strlcpy(text, di->dlFile->name, sizeof(text));
        } else {
            g_strlcpy(text, "(unnamed display)", sizeof(text));
        }
        for(i = 0; i < di->numNameValues; i++) {
            if(!di->nameValueTable) break;
            if(strlen(text) + strlen(di->nameValueTable[i].name) +
               strlen(di->nameValueTable[i].value) + 4 >= sizeof(text)) break;
            strcat(text, " ");
            strcat(text, di->nameValueTable[i].name);
            strcat(text, "=");
            strcat(text, di->nameValueTable[i].value);
        }
        row = gtk_list_box_row_new();
        label = gtk_label_new(text);
        gtk_label_set_xalign(GTK_LABEL(label), 0.0);
        gtk_widget_set_margin_start(label, 4);
        gtk_widget_set_margin_end(label, 4);
        gtk_widget_set_margin_top(label, 2);
        gtk_widget_set_margin_bottom(label, 2);
        gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), label);
        g_object_set_data(G_OBJECT(row), "medm-display", di);
        gtk_list_box_append(GTK_LIST_BOX(displayListBox), row);
    }
}

void popupDisplayListDlg(void)
{
    GtkWidget *win, *box, *topLabel, *scroll, *buttons, *raiseBtn;
    GtkWidget *closeDispBtn, *refreshBtn, *closeBtn;
    char title[128];
    GList *only;

    if(displayListWindow) {
        gtk_window_present(GTK_WINDOW(displayListWindow));
        refreshDisplayListDlg();
        return;
    }
    win = medmGtkCreateUtilityWindow("Display List");
    displayListWindow = win;
    g_object_add_weak_pointer(G_OBJECT(win), (gpointer *)&displayListWindow);
    gtk_window_set_default_size(GTK_WINDOW(win), 446, 156);

    box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_margin_start(box, 8);
    gtk_widget_set_margin_end(box, 8);
    gtk_widget_set_margin_top(box, 8);
    gtk_widget_set_margin_bottom(box, 8);

    snprintf(title, sizeof(title), "DISPLAYS (MEDM PID: %d)",
             (int)getpid());
    topLabel = gtk_label_new(title);
    gtk_label_set_xalign(GTK_LABEL(topLabel), 0.0);
    gtk_box_append(GTK_BOX(box), topLabel);

    scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll),
        GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_vexpand(scroll, TRUE);
    displayListBox = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(displayListBox),
                                    GTK_SELECTION_MULTIPLE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll),
                                  displayListBox);
    gtk_box_append(GTK_BOX(box), scroll);

    buttons = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    raiseBtn = gtk_button_new_with_label("Raise Display");
    closeDispBtn = gtk_button_new_with_label("Close Display");
    refreshBtn = gtk_button_new_with_label("Refresh");
    closeBtn = gtk_button_new_with_label("Close");
    gtk_box_append(GTK_BOX(buttons), raiseBtn);
    gtk_box_append(GTK_BOX(buttons), closeDispBtn);
    {
        GtkWidget *spacer = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
        gtk_widget_set_hexpand(spacer, TRUE);
        gtk_box_append(GTK_BOX(buttons), spacer);
    }
    gtk_box_append(GTK_BOX(buttons), refreshBtn);
    gtk_box_append(GTK_BOX(buttons), closeBtn);
    gtk_box_append(GTK_BOX(box), buttons);

    g_signal_connect(raiseBtn, "clicked",
                     G_CALLBACK(displayListRaiseClicked), NULL);
    g_signal_connect(closeDispBtn, "clicked",
                     G_CALLBACK(displayListCloseClicked), NULL);
    g_signal_connect(refreshBtn, "clicked",
                     G_CALLBACK(displayListRefreshClicked), NULL);
    g_signal_connect(closeBtn, "clicked",
                     G_CALLBACK(displayListCloseWindowClicked), win);
    g_signal_connect(win, "close-request",
                     G_CALLBACK(displayListCloseRequest), NULL);
    gtk_window_set_child(GTK_WINDOW(win), box);
    refreshDisplayListDlg();
    only = NULL;
    UNREFERENCED(only);
    gtk_window_present(GTK_WINDOW(win));
}


/* ==== merged from medmPrintGtk.c ==== */
/*************************************************************************\
* Copyright (c) 2002 The University of Chicago, as Operator of Argonne
* National Laboratory.
* Copyright (c) 2002 The Regents of the University of California, as
* Operator of Los Alamos National Laboratory.
* This file is distributed subject to a Software License Agreement found
* in the file LICENSE that is included with this distribution.
\*************************************************************************/
/*
 * GTK4/Cairo printing and image export for MEDM.
 *
 * Printing uses GtkPrintOperation with the normal GTK print dialog and
 * platform print backends (CUPS on Unix, Win32 on Windows).  Pages are
 * rendered directly with Cairo through the "draw-page" signal.  The same
 * rendering helper also supports exporting PostScript, PDF, or PNG files;
 * the legacy print options (printOrientation, printSize, printTitle,
 * printWidth, printHeight, printDate, printTime) control the layout.
 */

#include "medm.h"

#include <time.h>
#include <cairo-ps.h>
#include <cairo-pdf.h>

/* ------------------------------------------------------------------ */
/* Helpers                                                            */
/* ------------------------------------------------------------------ */
static void medmPrintFormatError(DisplayInfo *di, const char *fmt, ...)
{
    va_list ap;
    char *msg;

    va_start(ap, fmt);
    msg = g_strdup_vprintf(fmt, ap);
    va_end(ap);
    if(!msg) return;
    medmPrintf(1, "\nmedmPrint: %s\n", msg);
    medmShowMessageDialog(di, "Print", msg);
    g_free(msg);
}

static void medmPrintDisplaySize(DisplayInfo *di, double *width,
                                 double *height)
{
    DlElement *pD = NULL;
    double w = 0.0, h = 0.0;

    if(di && di->dlElementList) {
        pD = FirstDlElement(di->dlElementList);
    }
    if(pD && pD->type == DL_Display) {
        w = pD->structure.display->object.width;
        h = pD->structure.display->object.height;
    }
    if((w <= 0.0 || h <= 0.0) && di && di->drawingArea) {
        int ww = gtk_widget_get_width(di->drawingArea);
        int wh = gtk_widget_get_height(di->drawingArea);
        if(ww > 0 && wh > 0) {
            w = ww;
            h = wh;
        }
    }
    if(w <= 0.0) w = 640.0;
    if(h <= 0.0) h = 480.0;
    *width = w;
    *height = h;
}

static void medmPrintGetTitle(DisplayInfo *di, char *out, size_t outSize)
{
    const char *name = (di && di->dlFile) ? di->dlFile->name : "";
    char *base = NULL;

    if(!out || outSize == 0) return;
    out[0] = '\0';
    switch(printTitle) {
    case PRINT_TITLE_NONE:
        break;
    case PRINT_TITLE_SHORT_NAME:
        base = shortName((char *)name);
        if(base && *base) g_strlcpy(out, base, outSize);
        break;
    case PRINT_TITLE_LONG_NAME:
        if(name && *name) g_strlcpy(out, name, outSize);
        break;
    case PRINT_TITLE_SPECIFIED:
        if(*printTitleString) {
            g_strlcpy(out, printTitleString, outSize);
        }
        break;
    default:
        break;
    }
}

static void medmPrintDateTime(char *dateBuf, size_t dateSize,
                              char *timeBuf, size_t timeSize)
{
    time_t now = time(NULL);
    struct tm *t = localtime(&now);

    if(!t) {
        if(dateBuf && dateSize) dateBuf[0] = '\0';
        if(timeBuf && timeSize) timeBuf[0] = '\0';
        return;
    }
    /* "Jan 31, 1989" and "12:01:03", matching xwd2ps output. */
    strftime(dateBuf, dateSize, "%b %e, %Y", t);
    strftime(timeBuf, timeSize, "%H:%M:%S", t);
}

static void medmPrintPageText(cairo_t *cr, const char *text, double x,
                              double y, double pointSize, int align)
{
    cairo_text_extents_t ext;

    if(!text || !*text) return;
    cairo_save(cr);
    cairo_select_font_face(cr, "Times", CAIRO_FONT_SLANT_NORMAL,
                           CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, pointSize);
    cairo_set_source_rgb(cr, 0.0, 0.0, 0.0);
    cairo_text_extents(cr, text, &ext);
    if(align == 1) {
        x -= ext.x_advance / 2.0;
    } else if(align == 2) {
        x -= ext.x_advance;
    }
    cairo_move_to(cr, x, y);
    cairo_show_text(cr, text);
    cairo_restore(cr);
}

/* Paper dimensions in points (1/72 inch), using the original MEDM tables. */
static void medmPrintPaperSize(double *pageW, double *pageH)
{
    double wIn = 8.5, hIn = 11.0;

    switch(printSize) {
    case PRINT_B:  wIn = 11.0; hIn = 17.0; break;
    case PRINT_A3: wIn = 11.7; hIn = 16.6; break;
    case PRINT_A4: wIn = 8.3;  hIn = 11.7; break;
    case PRINT_A:
    default:       wIn = 8.5;  hIn = 11.0; break;
    }
    if(printOrientation == PRINT_LANDSCAPE) {
        double tmp = wIn;
        wIn = hIn;
        hIn = tmp;
    }
    *pageW = wIn * 72.0;
    *pageH = hIn * 72.0;
}

/* ------------------------------------------------------------------ */
/* Rendering                                                          */
/* ------------------------------------------------------------------ */
static Boolean medmRenderDisplayPng(DisplayInfo *di, const char *filename)
{
    double dispW, dispH;
    int pw, ph;
    cairo_surface_t *surface;
    cairo_t *cr;
    cairo_status_t status;

    medmPrintDisplaySize(di, &dispW, &dispH);
    pw = MAX(1, (int)(dispW + 0.5));
    ph = MAX(1, (int)(dispH + 0.5));

    surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, pw, ph);
    if(cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy(surface);
        medmPrintFormatError(di, "Cannot create image surface");
        return False;
    }
    cr = cairo_create(surface);
    cairo_scale(cr, (double)pw / dispW, (double)ph / dispH);
    cairo_rectangle(cr, 0.0, 0.0, dispW, dispH);
    cairo_clip(cr);
    medmGtkDrawDisplayContent(di, cr);
    cairo_destroy(cr);

    status = cairo_surface_write_to_png(surface, filename);
    cairo_surface_destroy(surface);
    if(status != CAIRO_STATUS_SUCCESS) {
        medmPrintFormatError(di, "Cannot write PNG file \"%s\": %s",
                             filename, cairo_status_to_string(status));
        return False;
    }
    return True;
}

/* Render one printable page (display content + optional date/title/time
 * header) into cr.  The drawing area is pageW x pageH in points, origin at
 * top-left, with an optional internal margin in points. */
static void medmPrintDrawPageContent(DisplayInfo *di, cairo_t *cr,
                                     double pageW, double pageH,
                                     const char *title, double margin)
{
    double dispW, dispH;
    double headerH;
    double maxW, maxH, contentTop, contentH;
    double imgW, imgH, imgX, imgY;
    double scale = 1.0;
    Boolean haveHeader;

    if(!di || !cr) return;
    medmPrintDisplaySize(di, &dispW, &dispH);

    haveHeader = ((title && *title) || printDate || printTime) ? True : False;
    headerH = haveHeader ? 24.0 : 0.0;
    maxW = MAX(1.0, pageW - 2.0 * margin);
    maxH = MAX(1.0, pageH - 2.0 * margin - headerH);
    contentTop = margin + headerH;
    contentH = MAX(1.0, pageH - margin - contentTop);

    if(printWidth > 0.0 && printHeight > 0.0) {
        imgW = printWidth * 72.0;
        imgH = printHeight * 72.0;
    } else if(printWidth > 0.0) {
        imgW = printWidth * 72.0;
        imgH = imgW * dispH / dispW;
    } else if(printHeight > 0.0) {
        imgH = printHeight * 72.0;
        imgW = imgH * dispW / dispH;
    } else {
        scale = MIN(maxW / dispW, maxH / dispH);
        imgW = dispW * scale;
        imgH = dispH * scale;
    }
    /* Keep the image on the page while preserving aspect ratio. */
    if(imgW > maxW) {
        scale = maxW / imgW;
        imgW *= scale;
        imgH *= scale;
    }
    if(imgH > maxH) {
        scale = maxH / imgH;
        imgW *= scale;
        imgH *= scale;
    }
    if(imgW < 1.0) imgW = 1.0;
    if(imgH < 1.0) imgH = 1.0;
    imgX = (pageW - imgW) / 2.0;
    imgY = contentTop + (contentH - imgH) / 2.0;

    /* Render the display content scaled into the page image rectangle. */
    cairo_save(cr);
    cairo_translate(cr, imgX, imgY);
    cairo_scale(cr, imgW / dispW, imgH / dispH);
    cairo_rectangle(cr, 0.0, 0.0, dispW, dispH);
    cairo_clip(cr);
    medmGtkDrawDisplayContent(di, cr);
    cairo_restore(cr);

    /* Date, title and time immediately above the image. */
    if(haveHeader) {
        double baseline = imgY - 3.6; /* 0.05 inch above image */
        char dateBuf[64], timeBuf[64];
        medmPrintDateTime(dateBuf, sizeof(dateBuf), timeBuf, sizeof(timeBuf));
        if(printDate) {
            medmPrintPageText(cr, dateBuf, imgX, baseline, 10.0, 0);
        }
        if(title && *title) {
            medmPrintPageText(cr, title, imgX + imgW / 2.0, baseline,
                              10.0, 1);
        }
        if(printTime) {
            medmPrintPageText(cr, timeBuf, imgX + imgW, baseline, 10.0, 2);
        }
    }
}

static Boolean medmRenderDisplayDocument(DisplayInfo *di,
                                         const char *filename,
                                         Boolean pdf)
{
    char *lower = g_ascii_strdown(filename, -1);
    Boolean eps = (lower && g_str_has_suffix(lower, ".eps")) ? True : False;
    double pageW, pageH;
    char title[PRINT_BUF_SIZE];
    cairo_surface_t *surface;
    cairo_t *cr;
    cairo_status_t status;

    g_free(lower);
    medmPrintGetTitle(di, title, sizeof(title));
    medmPrintPaperSize(&pageW, &pageH);

    if(pdf) {
        surface = cairo_pdf_surface_create(filename, pageW, pageH);
    } else {
        surface = cairo_ps_surface_create(filename, pageW, pageH);
        if(eps) cairo_ps_surface_set_eps(surface, TRUE);
    }
    if(cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS) {
        medmPrintFormatError(di, "Cannot create output file \"%s\": %s",
            filename, cairo_status_to_string(cairo_surface_status(surface)));
        cairo_surface_destroy(surface);
        return False;
    }
    if(!pdf) {
        cairo_surface_set_fallback_resolution(surface, 300.0, 300.0);
    } else {
        cairo_pdf_surface_set_metadata(surface, CAIRO_PDF_METADATA_TITLE,
            title[0] ? title : filename);
        cairo_pdf_surface_set_metadata(surface, CAIRO_PDF_METADATA_CREATOR,
            "MEDM (GTK4)");
    }

    cr = cairo_create(surface);
    if(cairo_status(cr) != CAIRO_STATUS_SUCCESS) {
        medmPrintFormatError(di, "Cannot initialize Cairo context for \"%s\"",
                             filename);
        cairo_destroy(cr);
        cairo_surface_destroy(surface);
        return False;
    }

    medmPrintDrawPageContent(di, cr, pageW, pageH, title, 36.0);
    cairo_show_page(cr);
    cairo_destroy(cr);
    cairo_surface_finish(surface);
    status = cairo_surface_status(surface);
    cairo_surface_destroy(surface);
    if(status != CAIRO_STATUS_SUCCESS) {
        medmPrintFormatError(di, "Cannot write output file \"%s\": %s",
                             filename, cairo_status_to_string(status));
        return False;
    }
    return True;
}

Boolean medmExportDisplay(DisplayInfo *di, const char *filename)
{
    char *lower;
    Boolean ok;

    if(!di || !filename || !*filename) {
        medmPrintFormatError(di, "No output file name specified");
        return False;
    }
    lower = g_ascii_strdown(filename, -1);
    if(lower && g_str_has_suffix(lower, ".png")) {
        ok = medmRenderDisplayPng(di, filename);
    } else if(lower && g_str_has_suffix(lower, ".pdf")) {
        ok = medmRenderDisplayDocument(di, filename, True);
    } else if(lower && (g_str_has_suffix(lower, ".ps") ||
                        g_str_has_suffix(lower, ".eps"))) {
        ok = medmRenderDisplayDocument(di, filename, False);
    } else {
        /* PostScript remains the default print format. */
        ok = medmRenderDisplayDocument(di, filename, False);
    }
    g_free(lower);
    return ok;
}

/* ------------------------------------------------------------------ */
/* Printing (GtkPrintOperation)                                       */
/* ------------------------------------------------------------------ */
static GtkPrintSettings *medmPrintGtkSettings = NULL;
static GtkPageSetup *medmPrintGtkPageSetup = NULL;

static GtkWidget *medmPrintCreateOptionsWidget(GtkPrintOperation *operation,
                                               gpointer user_data);
static void medmPrintApplyOptionsWidget(GtkPrintOperation *operation,
                                        GtkWidget *widget,
                                        gpointer user_data);

static GtkPageSetup *medmPrintCreatePageSetup(void)
{
    GtkPageSetup *setup;
    GtkPaperSize *paper = NULL;
    const char *paperName = "na_letter";

    switch(printSize) {
    case PRINT_B:  paperName = "na_ledger"; break;
    case PRINT_A3: paperName = "iso_a3"; break;
    case PRINT_A4: paperName = "iso_a4"; break;
    case PRINT_A:
    default:       paperName = "na_letter"; break;
    }
    setup = gtk_page_setup_new();
    if(!setup) return NULL;
    paper = gtk_paper_size_new(paperName);
    if(!paper) paper = gtk_paper_size_new("na_letter");
    if(paper) {
        gtk_page_setup_set_paper_size_and_default_margins(setup, paper);
        gtk_paper_size_free(paper);
    }
    gtk_page_setup_set_orientation(setup,
        (printOrientation == PRINT_LANDSCAPE) ?
        GTK_PAGE_ORIENTATION_LANDSCAPE : GTK_PAGE_ORIENTATION_PORTRAIT);
    return setup;
}

static void medmPrintGtkDrawPage(GtkPrintOperation *operation,
                                 GtkPrintContext *context, int pageNr,
                                 gpointer user_data)
{
    DisplayInfo *di = (DisplayInfo *)user_data;
    cairo_t *cr;
    double pageW, pageH;
    char title[PRINT_BUF_SIZE];

    UNREFERENCED(operation);
    UNREFERENCED(pageNr);
    if(!di || !context) return;
    cr = gtk_print_context_get_cairo_context(context);
    if(!cr) return;
    {
        GtkPageSetup *setup = gtk_print_context_get_page_setup(context);
        if(setup) {
            if(medmPrintGtkPageSetup) g_object_unref(medmPrintGtkPageSetup);
            medmPrintGtkPageSetup = g_object_ref(setup);
        }
    }
    medmPrintGetTitle(di, title, sizeof(title));
    pageW = gtk_print_context_get_width(context);
    pageH = gtk_print_context_get_height(context);
    medmPrintDrawPageContent(di, cr, pageW, pageH, title, 0.0);
}

Boolean medmPrintDisplay(DisplayInfo *di)
{
    GtkPrintOperation *op;
    GtkPrintSettings *settings;
    GtkPageSetup *pageSetup;
    GtkWindow *parent = NULL;
    GtkPrintOperationResult res;
    GError *error = NULL;
    char title[PRINT_BUF_SIZE];
    char jobName[PRINT_BUF_SIZE];
    Boolean ok = False;

    if(!di) return False;
    medmPrintGetTitle(di, title, sizeof(title));
    if(title[0]) {
        g_strlcpy(jobName, title, sizeof(jobName));
    } else if(di->dlFile && di->dlFile->name[0]) {
        char *base = shortName(di->dlFile->name);
        g_strlcpy(jobName, (base && *base) ? base : "MEDM Display",
                  sizeof(jobName));
    } else {
        g_strlcpy(jobName, "MEDM Display", sizeof(jobName));
    }

    settings = medmPrintGtkSettings ?
        g_object_ref(medmPrintGtkSettings) : gtk_print_settings_new();
    pageSetup = medmPrintGtkPageSetup ?
        g_object_ref(medmPrintGtkPageSetup) : medmPrintCreatePageSetup();
    op = gtk_print_operation_new();
    if(!op) {
        if(settings) g_object_unref(settings);
        if(pageSetup) g_object_unref(pageSetup);
        return False;
    }
    gtk_print_operation_set_job_name(op, jobName);
    gtk_print_operation_set_n_pages(op, 1);
    gtk_print_operation_set_unit(op, GTK_UNIT_POINTS);
    gtk_print_operation_set_use_full_page(op, FALSE);
    gtk_print_operation_set_embed_page_setup(op, TRUE);
    gtk_print_operation_set_allow_async(op, FALSE);
    gtk_print_operation_set_custom_tab_label(op, "MEDM");
    g_signal_connect(op, "create-custom-widget",
                     G_CALLBACK(medmPrintCreateOptionsWidget), NULL);
    g_signal_connect(op, "custom-widget-apply",
                     G_CALLBACK(medmPrintApplyOptionsWidget), NULL);
    if(settings) gtk_print_operation_set_print_settings(op, settings);
    if(pageSetup) gtk_print_operation_set_default_page_setup(op, pageSetup);
    g_signal_connect(op, "draw-page", G_CALLBACK(medmPrintGtkDrawPage), di);
    if(di->shell && GTK_IS_WINDOW(di->shell)) {
        parent = GTK_WINDOW(di->shell);
    }

    res = gtk_print_operation_run(op,
        GTK_PRINT_OPERATION_ACTION_PRINT_DIALOG, parent, &error);
    if(res == GTK_PRINT_OPERATION_RESULT_ERROR) {
        medmPrintFormatError(di, "Printing failed: %s",
            error ? error->message : "unknown error");
        if(error) g_error_free(error);
    } else if(res == GTK_PRINT_OPERATION_RESULT_APPLY) {
        GtkPrintSettings *cur = gtk_print_operation_get_print_settings(op);
        if(cur) {
            if(medmPrintGtkSettings) g_object_unref(medmPrintGtkSettings);
            medmPrintGtkSettings = g_object_ref(cur);
        }
        ok = True;
    }
    g_object_unref(op);
    if(settings) g_object_unref(settings);
    if(pageSetup) g_object_unref(pageSetup);
    return ok;
}

void popupPrintSetup(void)
{
    medmPrintDisplay(currentDisplayInfo);
}

/* ------------------------------------------------------------------ */
/* MEDM print options tab inside the GTK print dialog                 */
/* ------------------------------------------------------------------ */
static const char *printTitleChoices[] = {
    "None", "Short Display Name", "Long Display Name", "Specified Title", NULL
};

typedef struct {
    GtkWidget *titleOptionDrop;
    GtkWidget *titleEntry;
    GtkWidget *widthEntry;
    GtkWidget *heightEntry;
    GtkWidget *dateCheck;
    GtkWidget *timeCheck;
} MedmPrintOptionsUi;

static GtkWidget *medmPrintAddRow(GtkWidget *grid, int row,
                                  const char *labelText)
{
    GtkWidget *label = gtk_label_new(labelText);
    gtk_label_set_xalign(GTK_LABEL(label), 0.0);
    gtk_widget_set_halign(label, GTK_ALIGN_START);
    gtk_grid_attach(GTK_GRID(grid), label, 0, row, 1, 1);
    return label;
}

static double medmPrintParseDimension(GtkWidget *entry)
{
    const char *text = gtk_editable_get_text(GTK_EDITABLE(entry));
    char *end = NULL;
    double val = g_ascii_strtod(text ? text : "", &end);

    if(!text || end == text || val < 0.0 || !isfinite(val)) val = 0.0;
    return val;
}

static void medmPrintTitleOptionChanged(GtkDropDown *drop,
                                        GParamSpec *pspec,
                                        gpointer user_data)
{
    GtkWidget *titleEntry = GTK_WIDGET(user_data);
    guint sel;

    UNREFERENCED(pspec);
    if(!titleEntry) return;
    sel = gtk_drop_down_get_selected(drop);
    gtk_widget_set_sensitive(titleEntry, sel == PRINT_TITLE_SPECIFIED);
}

static GtkWidget *medmPrintCreateOptionsWidget(GtkPrintOperation *operation,
                                               gpointer user_data)
{
    MedmPrintOptionsUi *ui;
    GtkWidget *box, *grid, *checkBox;
    char buf[64];
    guint sel;

    UNREFERENCED(operation);
    UNREFERENCED(user_data);
    ui = (MedmPrintOptionsUi *)g_new0(MedmPrintOptionsUi, 1);
    if(!ui) return gtk_grid_new();

    box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_margin_start(box, 10);
    gtk_widget_set_margin_end(box, 10);
    gtk_widget_set_margin_top(box, 10);
    gtk_widget_set_margin_bottom(box, 10);
    grid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(grid), 6);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 8);
    gtk_widget_set_hexpand(grid, TRUE);

    medmPrintAddRow(grid, 0, "Title Option:");
    ui->titleOptionDrop = gtk_drop_down_new_from_strings(printTitleChoices);
    sel = (printTitle >= 0 && printTitle < 4) ? (guint)printTitle : 0;
    gtk_drop_down_set_selected(GTK_DROP_DOWN(ui->titleOptionDrop), sel);
    gtk_grid_attach(GTK_GRID(grid), ui->titleOptionDrop, 1, 0, 1, 1);

    medmPrintAddRow(grid, 1, "Title:");
    ui->titleEntry = gtk_entry_new();
    gtk_widget_set_hexpand(ui->titleEntry, TRUE);
    gtk_editable_set_text(GTK_EDITABLE(ui->titleEntry), printTitleString);
    gtk_widget_set_sensitive(ui->titleEntry, sel == PRINT_TITLE_SPECIFIED);
    gtk_grid_attach(GTK_GRID(grid), ui->titleEntry, 1, 1, 1, 1);
    g_signal_connect(ui->titleOptionDrop, "notify::selected",
                     G_CALLBACK(medmPrintTitleOptionChanged), ui->titleEntry);

    medmPrintAddRow(grid, 2, "Width (in):");
    ui->widthEntry = gtk_entry_new();
    gtk_editable_set_width_chars(GTK_EDITABLE(ui->widthEntry), 12);
    snprintf(buf, sizeof(buf), "%.2f", printWidth);
    gtk_editable_set_text(GTK_EDITABLE(ui->widthEntry), buf);
    gtk_grid_attach(GTK_GRID(grid), ui->widthEntry, 1, 2, 1, 1);

    medmPrintAddRow(grid, 3, "Height (in):");
    ui->heightEntry = gtk_entry_new();
    gtk_editable_set_width_chars(GTK_EDITABLE(ui->heightEntry), 12);
    snprintf(buf, sizeof(buf), "%.2f", printHeight);
    gtk_editable_set_text(GTK_EDITABLE(ui->heightEntry), buf);
    gtk_grid_attach(GTK_GRID(grid), ui->heightEntry, 1, 3, 1, 1);

    checkBox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    ui->dateCheck = gtk_check_button_new_with_label("Print Date");
    ui->timeCheck = gtk_check_button_new_with_label("Print Time");
    gtk_check_button_set_active(GTK_CHECK_BUTTON(ui->dateCheck),
                                printDate ? TRUE : FALSE);
    gtk_check_button_set_active(GTK_CHECK_BUTTON(ui->timeCheck),
                                printTime ? TRUE : FALSE);
    gtk_box_append(GTK_BOX(checkBox), ui->dateCheck);
    gtk_box_append(GTK_BOX(checkBox), ui->timeCheck);
    gtk_grid_attach(GTK_GRID(grid), checkBox, 0, 4, 2, 1);

    gtk_box_append(GTK_BOX(box), grid);
    g_object_set_data_full(G_OBJECT(box), "medm-print-options", ui, g_free);
    return box;
}

static void medmPrintApplyOptionsWidget(GtkPrintOperation *operation,
                                        GtkWidget *widget,
                                        gpointer user_data)
{
    MedmPrintOptionsUi *ui;
    const char *text;
    guint sel;

    UNREFERENCED(operation);
    UNREFERENCED(user_data);
    if(!widget) return;
    ui = (MedmPrintOptionsUi *)g_object_get_data(G_OBJECT(widget),
                                                 "medm-print-options");
    if(!ui) return;
    sel = gtk_drop_down_get_selected(GTK_DROP_DOWN(ui->titleOptionDrop));
    printTitle = (sel < 4) ? (int)sel : PRINT_TITLE_SHORT_NAME;
    text = gtk_editable_get_text(GTK_EDITABLE(ui->titleEntry));
    g_strlcpy(printTitleString, text ? text : "", PRINT_BUF_SIZE);
    printWidth = medmPrintParseDimension(ui->widthEntry);
    printHeight = medmPrintParseDimension(ui->heightEntry);
    printDate = gtk_check_button_get_active(GTK_CHECK_BUTTON(ui->dateCheck));
    printTime = gtk_check_button_get_active(GTK_CHECK_BUTTON(ui->timeCheck));
}

/* ------------------------------------------------------------------ */
/* PNG export file chooser                                            */
/* ------------------------------------------------------------------ */
static void medmExportPngResponse(GObject *source, GAsyncResult *result,
                                  gpointer user_data)
{
    DisplayInfo *di = (DisplayInfo *)user_data;
    GFile *file;
    char *path = NULL;
    GError *error = NULL;

    file = gtk_file_dialog_save_finish(GTK_FILE_DIALOG(source), result, &error);
    if(file) {
        path = g_file_get_path(file);
        g_object_unref(file);
        if(path) {
            char *lower = g_ascii_strdown(path, -1);
            if(!lower || !g_str_has_suffix(lower, ".png")) {
                char *withExt = g_strconcat(path, ".png", NULL);
                g_free(path);
                path = withExt;
            }
            g_free(lower);
            if(medmExportDisplay(di, path)) {
                medmPrintf(0, "\nmedmExportDisplayPngDialog: Output sent to: %s\n",
                           path);
            }
            g_free(path);
        }
    } else if(error) {
        if(!g_error_matches(error, GTK_DIALOG_ERROR,
                            GTK_DIALOG_ERROR_CANCELLED)) {
            medmPostMsg(1, "medmExportDisplayPngDialog: %s\n", error->message);
        }
        g_error_free(error);
    }
}

void medmExportDisplayPngDialog(DisplayInfo *di)
{
    GtkFileDialog *dialog;
    GtkWindow *parent = NULL;
    char *initialName = NULL;

    if(!di) return;
    dialog = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dialog, "Export MEDM Display as PNG");
    if(di->dlFile && di->dlFile->name[0]) {
        const char *base = strrchr(di->dlFile->name, MEDM_DIR_DELIMITER_CHAR);
        base = base ? base + 1 : di->dlFile->name;
        initialName = g_strdup(base);
        {
            char *dot = strrchr(initialName, '.');
            if(dot) *dot = '\0';
        }
        {
            char *pngName = g_strconcat(initialName, ".png", NULL);
            g_free(initialName);
            initialName = pngName;
        }
        gtk_file_dialog_set_initial_name(dialog, initialName);
        g_free(initialName);
    }
    if(di->shell && GTK_IS_WINDOW(di->shell)) {
        parent = GTK_WINDOW(di->shell);
    }
    gtk_file_dialog_save(dialog, parent, NULL, medmExportPngResponse, di);
    g_object_unref(dialog);
}
