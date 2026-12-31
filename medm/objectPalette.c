/*************************************************************************\
* Copyright (c) 2002 The University of Chicago, as Operator of Argonne
* National Laboratory.
* Copyright (c) 2002 The Regents of the University of California, as
* Operator of Los Alamos National Laboratory.
* This file is distributed subject to a Software License Agreement found
* in the file LICENSE that is included with this distribution.
\*************************************************************************/
/*
 * GTK4 Object Palette for edit mode.
 * Layout and 29x29 icon buttons mirror the original Motif palette.
 */

#include "medm.h"

typedef struct {
    GtkWidget *button;
    int elementType;
    Boolean isSelect;
} MedmPaletteButton;

typedef struct {
    const char *tooltip;
    const char *iconName;
    int elementType;
    Boolean isSelect;
    Boolean sensitive;
} MedmPaletteItem;

#define MAX_PALETTE_BUTTONS 64
static MedmPaletteButton paletteButtons[MAX_PALETTE_BUTTONS];
static int paletteButtonCount = 0;
static GtkWidget *paletteWindow = NULL;
static GtkCssProvider *paletteCssProvider = NULL;

static const MedmPaletteItem graphicsItems[] = {
    {"Rectangle",    "rectangle", DL_Rectangle,    False, True},
    {"Oval",         "oval",      DL_Oval,         False, True},
    {"Arc",          "arc",       DL_Arc,          False, True},
    {"Text",         "text",      DL_Text,         False, True},
    {"Polyline",     "polyline",  DL_Polyline,     False, True},
    {"Line",         "line",      DL_Line,         False, True},
    {"Polygon",      "polygon",   DL_Polygon,      False, True},
    {"Image",        "image",     DL_Image,        False, True}
};

static const MedmPaletteItem monitorItems[] = {
    {"Meter",         "meter",         DL_Meter,          False, True},
    {"Bar",           "bar",           DL_Bar,            False, True},
    {"Strip Chart",   "stripChart",    DL_StripChart,     False, True},
    {"Text Update",   "textUpdate",    DL_TextUpdate,     False, True},
    {"Scale",         "indicator",     DL_Indicator,      False, True},
    {"Cartesian Plot","cartesianPlot", DL_CartesianPlot,  False, True},
    {"Byte",          "byte",          DL_Byte,           False, True}
};

static const MedmPaletteItem controllerItems[] = {
    {"Choice Button",   "choiceButton",   DL_ChoiceButton,   False, True},
    {"Text Entry",      "textEntry",      DL_TextEntry,      False, True},
    {"Message Button",  "messageButton",  DL_MessageButton,  False, True},
    {"Menu",            "menu",           DL_Menu,           False, True},
    {"Slider",          "slider",         DL_Valuator,       False, True},
    {"Related Display", "relatedDisplay", DL_RelatedDisplay, False, True},
    {"Shell Command",   "shellCommand",   DL_ShellCommand,   False, True},
    {"Wheel Switch",    "wheelSwitch",    DL_WheelSwitch,    False, True}
};

static const MedmPaletteItem miscItems[] = {
    {"Select", "select", 0, True, True}
};

/* ------------------------------------------------------------------ */
/* Icon loading (medmPixmap.c)                                        */
/* ------------------------------------------------------------------ */
/* ------------------------------------------------------------------ */
/* Palette buttons                                                    */
/* ------------------------------------------------------------------ */
static void medmPaletteButtonClicked(GtkButton *button, gpointer user_data)
{
    MedmPaletteButton *entry = (MedmPaletteButton *)user_data;

    UNREFERENCED(button);
    if(!entry) return;
    if(entry->isSelect) {
        medmGtkSetEditMode(0, True);
    } else {
        medmGtkSetEditMode(entry->elementType, False);
    }
}

static GtkWidget *medmPaletteMakeButton(const MedmPaletteItem *item,
                                        MedmPaletteButton *entry)
{
    GtkWidget *btn, *img;
    GdkPixbuf *pb;
    GdkTexture *texture;

    btn = gtk_toggle_button_new();
    gtk_widget_add_css_class(btn, "medm-palette-button");
    gtk_widget_set_size_request(btn, 29, 29);
    gtk_widget_set_tooltip_text(btn, item->tooltip);
    if(!item->sensitive) gtk_widget_set_sensitive(btn, FALSE);

    pb = medmPalettePixbufNew(item->iconName);
    if(pb) {
        texture = medmTextureNewForPixbuf(pb);
        g_object_unref(pb);
        if(texture) {
            img = gtk_image_new_from_paintable(GDK_PAINTABLE(texture));
            g_object_unref(texture);
            gtk_widget_set_halign(img, GTK_ALIGN_CENTER);
            gtk_widget_set_valign(img, GTK_ALIGN_CENTER);
            gtk_widget_set_size_request(img, 25, 25);
            gtk_button_set_child(GTK_BUTTON(btn), img);
        }
    }
    if(!gtk_button_get_child(GTK_BUTTON(btn))) {
        gtk_button_set_label(GTK_BUTTON(btn), item->tooltip);
    }

    entry->button = btn;
    entry->elementType = item->elementType;
    entry->isSelect = item->isSelect;
    g_signal_connect(btn, "clicked",
                     G_CALLBACK(medmPaletteButtonClicked), entry);
    return btn;
}

/*
 * Motif RowColumn used PACK_COLUMN with ceil(n/2) columns and two rows,
 * filling columns top-to-bottom.  Reproduce that placement.
 */
static void medmPaletteAddPanel(GtkWidget *outer, const char *title,
                                const MedmPaletteItem *items, int count)
{
    GtkWidget *panel, *label, *grid;
    int i;

    panel = gtk_box_new(GTK_ORIENTATION_VERTICAL, 3);
    gtk_widget_set_margin_start(panel, 3);
    gtk_widget_set_margin_end(panel, 3);
    gtk_widget_set_margin_top(panel, 3);
    gtk_widget_set_margin_bottom(panel, 3);

    label = gtk_label_new(title);
    gtk_widget_set_hexpand(label, TRUE);
    gtk_label_set_xalign(GTK_LABEL(label), 0.5);
    gtk_box_append(GTK_BOX(panel), label);

    grid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(grid), 3);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 3);
    gtk_widget_set_margin_start(grid, 3);
    gtk_widget_set_margin_end(grid, 3);
    gtk_widget_set_margin_top(grid, 3);
    gtk_widget_set_margin_bottom(grid, 3);
    gtk_box_append(GTK_BOX(panel), grid);

    for(i = 0; i < count; i++) {
        GtkWidget *btn;
        MedmPaletteButton *entry;
        int row, col;

        if(paletteButtonCount >= MAX_PALETTE_BUTTONS) break;
        entry = &paletteButtons[paletteButtonCount++];
        btn = medmPaletteMakeButton(&items[i], entry);
        row = i % 2;
        col = i / 2;
        gtk_grid_attach(GTK_GRID(grid), btn, col, row, 1, 1);
    }
    gtk_box_append(GTK_BOX(outer), panel);
}

void medmPaletteHideWindow(void)
{
    if(paletteWindow) gtk_widget_set_visible(GTK_WIDGET(paletteWindow), FALSE);
}

void medmPaletteSync(void)
{
    int i;

    if(!paletteWindow) return;
    for(i = 0; i < paletteButtonCount; i++) {
        MedmPaletteButton *entry = &paletteButtons[i];
        Boolean active;
        if(entry->isSelect) {
            active = (currentActionType == SELECT_ACTION);
        } else {
            active = (currentActionType == CREATE_ACTION &&
                      (int)currentElementType == entry->elementType);
        }
        if(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(entry->button))
           != active) {
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(entry->button),
                                          active);
        }
    }
}

static void medmPaletteInstallCss(GtkWidget *win)
{
    GdkDisplay *display;

    if(paletteCssProvider) return;
    paletteCssProvider = gtk_css_provider_new();
    medmCssProviderLoadFromString(paletteCssProvider,
        "button.medm-palette-button {"
        "  padding: 0;"
        "  margin: 0;"
        "  min-width: 0;"
        "  min-height: 0;"
        "  border: none;"
        "  border-radius: 0;"
        "  background-color: #d9d9d9;"
        "  background-image: none;"
        "  box-shadow: inset 1px 1px 0 #ffffff,"
        "              inset -1px -1px 0 #8b8b8b;"
        "  outline: none;"
        "}"
        "button.medm-palette-button image {"
        "  -gtk-icon-size: 25px;"
        "}"
        "button.medm-palette-button:hover {"
        "  background-color: #e6e6e6;"
        "}"
        "button.medm-palette-button:active {"
        "  background-color: #c0c0c0;"
        "  box-shadow: inset 1px 1px 0 #8b8b8b,"
        "              inset -1px -1px 0 #ffffff;"
        "}"
        "button.medm-palette-button:checked {"
        "  background-color: #c4c4c4;"
        "  box-shadow: inset 1px 1px 0 #8b8b8b,"
        "              inset -1px -1px 0 #ffffff;"
        "}"
        "button.medm-palette-button:disabled {"
        "  opacity: 0.35;"
        "}");
    display = gtk_widget_get_display(win);
    if(display) {
        gtk_style_context_add_provider_for_display(display,
            GTK_STYLE_PROVIDER(paletteCssProvider),
            GTK_STYLE_PROVIDER_PRIORITY_USER);
    }
}

void medmPaletteCreateWindow(void)
{
    GtkWidget *win, *outer;

    if(globalDisplayListTraversalMode != DL_EDIT) return;
    if(paletteWindow) {
        gtk_window_present(GTK_WINDOW(paletteWindow));
        medmPaletteSync();
        return;
    }

    paletteButtonCount = 0;
    win = medmGtkCreateUtilityWindow("MEDM Object Palette");
    paletteWindow = win;
    g_object_add_weak_pointer(G_OBJECT(win), (gpointer *)&paletteWindow);
    gtk_window_set_default_size(GTK_WINDOW(win), 471, 137);
    gtk_window_set_resizable(GTK_WINDOW(win), FALSE);
    medmPaletteInstallCss(win);

    outer = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 3);
    gtk_widget_set_margin_start(outer, 3);
    gtk_widget_set_margin_end(outer, 3);
    gtk_widget_set_margin_top(outer, 3);
    gtk_widget_set_margin_bottom(outer, 3);

    medmPaletteAddPanel(outer, "Graphics", graphicsItems,
        (int)(sizeof(graphicsItems) / sizeof(graphicsItems[0])));
    medmPaletteAddPanel(outer, "Monitors", monitorItems,
        (int)(sizeof(monitorItems) / sizeof(monitorItems[0])));
    medmPaletteAddPanel(outer, "Controllers", controllerItems,
        (int)(sizeof(controllerItems) / sizeof(controllerItems[0])));
    medmPaletteAddPanel(outer, "Misc", miscItems,
        (int)(sizeof(miscItems) / sizeof(miscItems[0])));

    gtk_window_set_child(GTK_WINDOW(win), outer);
    medmPaletteSync();
    gtk_window_present(GTK_WINDOW(win));
}
