/*************************************************************************\
* Copyright (c) 2002 The University of Chicago, as Operator of Argonne
* National Laboratory.
* Copyright (c) 2002 The Regents of the University of California, as
* Operator of Los Alamos National Laboratory.
* This file is distributed subject to a Software License Agreement found
* in the file LICENSE that is included with this distribution.
\*************************************************************************/
/*
 * GTK4 Resource Palette: context-sensitive property editor for the
 * currently selected object in edit mode.
 */

#include "medm.h"
#include "medmPlotGtk.h"
#include <limits.h>
#include <stddef.h>

typedef enum {
    PROP_INT,
    PROP_UINT,
    PROP_DIM,
    PROP_COLOR,
    PROP_DOUBLE,
    PROP_STRING,
    PROP_ENUM,
    PROP_BOOL,
    PROP_GLOBAL_COLOR,
    PROP_BUTTON_RDDATA,
    PROP_BUTTON_SHELLDATA,
    PROP_BUTTON_LIMITS,
    PROP_BUTTON_SCDATA,
    PROP_BUTTON_CPDATA,
    PROP_BUTTON_CPAXIS
} MedmPropType;

typedef struct {
    const char *label;
    size_t offset;
    MedmPropType type;
    size_t size;
    const int *enumVals;
    int enumCount;
} MedmPropField;

#define PF_INT(lbl, type, field) \
    { lbl, offsetof(type, field), PROP_INT, sizeof(((type *)0)->field), NULL, 0 }
#define PF_UINT(lbl, type, field) \
    { lbl, offsetof(type, field), PROP_UINT, sizeof(((type *)0)->field), NULL, 0 }
#define PF_DIM(lbl, type, field) \
    { lbl, offsetof(type, field), PROP_DIM, sizeof(((type *)0)->field), NULL, 0 }
#define PF_COLOR(lbl, type, field) \
    { lbl, offsetof(type, field), PROP_COLOR, sizeof(((type *)0)->field), NULL, 0 }
#define PF_DOUBLE(lbl, type, field) \
    { lbl, offsetof(type, field), PROP_DOUBLE, sizeof(((type *)0)->field), NULL, 0 }
#define PF_STR(lbl, type, field) \
    { lbl, offsetof(type, field), PROP_STRING, sizeof(((type *)0)->field), NULL, 0 }
#define PF_ENUM(lbl, type, field, vals, n) \
    { lbl, offsetof(type, field), PROP_ENUM, sizeof(((type *)0)->field), vals, n }
#define PF_BOOL(lbl, type, field) \
    { lbl, offsetof(type, field), PROP_BOOL, sizeof(((type *)0)->field), NULL, 0 }
#define PF_BUTTON(lbl, kind) \
    { lbl, 0, kind, 0, NULL, 0 }

static const int clrmodVals[] = { STATIC, ALARM, DISCRETE };
static const int visVals[] = { V_STATIC, IF_NOT_ZERO, IF_ZERO, V_CALC };
static const int directionVals[] = { UP, RIGHT, DOWN, LEFT };
static const int styleVals[] = { SOLID, DASH };
static const int fillVals[] = { F_SOLID, F_OUTLINE };
static const int formatVals[] = {
    MEDM_DECIMAL, EXPONENTIAL, ENGR_NOTATION, COMPACT, TRUNCATED,
    HEXADECIMAL, OCTAL, STRING, SEXAGESIMAL, SEXAGESIMAL_HMS,
    SEXAGESIMAL_DMS
};
static const int alignVals[] = { HORIZ_LEFT, HORIZ_CENTER, HORIZ_RIGHT };
static const int stackingVals[] = { COLUMN, ROW, ROW_COLUMN };
static const int fillmodVals[] = { FROM_EDGE, FROM_CENTER };
static const int labelVals[] = { LABEL_NONE, NO_DECORATIONS, OUTLINE, LIMITS,
                                 CHANNEL };
static const int imageTypeVals[] = { NO_IMAGE, GIF_IMAGE, TIFF_IMAGE };
static const int rdVisualVals[] = { RD_MENU, RD_ROW_OF_BTN, RD_COL_OF_BTN,
                                    RD_HIDDEN_BTN };
static const int timeUnitVals[] = { MILLISECONDS, SECONDS, MINUTES };
static const int cStyleVals[] = { POINT_PLOT, LINE_PLOT, STEP_PLOT,
                                  FILL_UNDER_PLOT };
static const int eraseOldestVals[] = { ERASE_OLDEST_OFF, ERASE_OLDEST_ON };
static const int eraseModeVals[] = { ERASE_IF_NOT_ZERO, ERASE_IF_ZERO };

#define ARRAY_LEN(a) ((int)((sizeof(a)) / sizeof((a)[0])))

/* All element structures start with DlObject, so offsets into DlObject
 * are valid relative to the start of any element structure pointer. */
static const MedmPropField objectFields[] = {
    PF_INT("X Position", DlObject, x),
    PF_INT("Y Position", DlObject, y),
    PF_DIM("Width", DlObject, width),
    PF_DIM("Height", DlObject, height)
};

static const MedmPropField shapeFields[] = {
    PF_COLOR("Foreground", DlRectangle, attr.clr),
    PF_ENUM("Style", DlRectangle, attr.style, styleVals, 2),
    PF_ENUM("Fill", DlRectangle, attr.fill, fillVals, 2),
    PF_UINT("Line Width", DlRectangle, attr.width),
    PF_ENUM("Color Mode", DlRectangle, dynAttr.clr, clrmodVals, 3),
    PF_ENUM("Visibility", DlRectangle, dynAttr.vis, visVals, 4),
    PF_STR("Visibility Calc", DlRectangle, dynAttr.calc),
    {"Channel A", offsetof(DlRectangle, dynAttr.chan), PROP_STRING,
     MAX_TOKEN_LENGTH, NULL, 0},
    {"Channel B", offsetof(DlRectangle, dynAttr.chan) + MAX_TOKEN_LENGTH,
     PROP_STRING, MAX_TOKEN_LENGTH, NULL, 0},
    {"Channel C", offsetof(DlRectangle, dynAttr.chan) + 2 * MAX_TOKEN_LENGTH,
     PROP_STRING, MAX_TOKEN_LENGTH, NULL, 0},
    {"Channel D", offsetof(DlRectangle, dynAttr.chan) + 3 * MAX_TOKEN_LENGTH,
     PROP_STRING, MAX_TOKEN_LENGTH, NULL, 0}
};

static const MedmPropField polylineFields[] = {
    PF_COLOR("Foreground", DlPolyline, attr.clr),
    PF_ENUM("Style", DlPolyline, attr.style, styleVals, 2),
    PF_UINT("Line Width", DlPolyline, attr.width),
    PF_ENUM("Color Mode", DlPolyline, dynAttr.clr, clrmodVals, 3),
    PF_ENUM("Visibility", DlPolyline, dynAttr.vis, visVals, 4),
    PF_STR("Visibility Calc", DlPolyline, dynAttr.calc),
    {"Channel A", offsetof(DlPolyline, dynAttr.chan), PROP_STRING,
     MAX_TOKEN_LENGTH, NULL, 0},
    {"Channel B", offsetof(DlPolyline, dynAttr.chan) + MAX_TOKEN_LENGTH,
     PROP_STRING, MAX_TOKEN_LENGTH, NULL, 0},
    {"Channel C", offsetof(DlPolyline, dynAttr.chan) + 2 * MAX_TOKEN_LENGTH,
     PROP_STRING, MAX_TOKEN_LENGTH, NULL, 0},
    {"Channel D", offsetof(DlPolyline, dynAttr.chan) + 3 * MAX_TOKEN_LENGTH,
     PROP_STRING, MAX_TOKEN_LENGTH, NULL, 0}
};

static const MedmPropField arcFields[] = {
    PF_INT("Begin Angle", DlArc, begin),
    PF_INT("Path Angle", DlArc, path),
    PF_COLOR("Foreground", DlArc, attr.clr),
    PF_ENUM("Style", DlArc, attr.style, styleVals, 2),
    PF_ENUM("Fill", DlArc, attr.fill, fillVals, 2),
    PF_UINT("Line Width", DlArc, attr.width),
    PF_ENUM("Color Mode", DlArc, dynAttr.clr, clrmodVals, 3),
    PF_ENUM("Visibility", DlArc, dynAttr.vis, visVals, 4),
    PF_STR("Visibility Calc", DlArc, dynAttr.calc),
    {"Channel A", offsetof(DlArc, dynAttr.chan), PROP_STRING,
     MAX_TOKEN_LENGTH, NULL, 0},
    {"Channel B", offsetof(DlArc, dynAttr.chan) + MAX_TOKEN_LENGTH,
     PROP_STRING, MAX_TOKEN_LENGTH, NULL, 0},
    {"Channel C", offsetof(DlArc, dynAttr.chan) + 2 * MAX_TOKEN_LENGTH,
     PROP_STRING, MAX_TOKEN_LENGTH, NULL, 0},
    {"Channel D", offsetof(DlArc, dynAttr.chan) + 3 * MAX_TOKEN_LENGTH,
     PROP_STRING, MAX_TOKEN_LENGTH, NULL, 0}
};

static const MedmPropField textFields[] = {
    PF_STR("Text", DlText, textix),
    PF_ENUM("Alignment", DlText, align, alignVals, 3),
    PF_COLOR("Foreground", DlText, attr.clr),
    PF_ENUM("Color Mode", DlText, dynAttr.clr, clrmodVals, 3),
    PF_ENUM("Visibility", DlText, dynAttr.vis, visVals, 4),
    PF_STR("Visibility Calc", DlText, dynAttr.calc),
    {"Channel A", offsetof(DlText, dynAttr.chan), PROP_STRING,
     MAX_TOKEN_LENGTH, NULL, 0},
    {"Channel B", offsetof(DlText, dynAttr.chan) + MAX_TOKEN_LENGTH,
     PROP_STRING, MAX_TOKEN_LENGTH, NULL, 0},
    {"Channel C", offsetof(DlText, dynAttr.chan) + 2 * MAX_TOKEN_LENGTH,
     PROP_STRING, MAX_TOKEN_LENGTH, NULL, 0},
    {"Channel D", offsetof(DlText, dynAttr.chan) + 3 * MAX_TOKEN_LENGTH,
     PROP_STRING, MAX_TOKEN_LENGTH, NULL, 0}
};

static const MedmPropField imageFields[] = {
    PF_ENUM("Image Type", DlImage, imageType, imageTypeVals, 3),
    PF_STR("Image Name", DlImage, imageName),
    PF_STR("Image Calc", DlImage, calc),
    PF_ENUM("Visibility", DlImage, dynAttr.vis, visVals, 4),
    PF_STR("Visibility Calc", DlImage, dynAttr.calc),
    {"Channel A", offsetof(DlImage, dynAttr.chan), PROP_STRING,
     MAX_TOKEN_LENGTH, NULL, 0},
    {"Channel B", offsetof(DlImage, dynAttr.chan) + MAX_TOKEN_LENGTH,
     PROP_STRING, MAX_TOKEN_LENGTH, NULL, 0},
    {"Channel C", offsetof(DlImage, dynAttr.chan) + 2 * MAX_TOKEN_LENGTH,
     PROP_STRING, MAX_TOKEN_LENGTH, NULL, 0},
    {"Channel D", offsetof(DlImage, dynAttr.chan) + 3 * MAX_TOKEN_LENGTH,
     PROP_STRING, MAX_TOKEN_LENGTH, NULL, 0}
};

static const MedmPropField compositeFields[] = {
    { "Foreground", offsetof(ResourceBundle, clr), PROP_GLOBAL_COLOR,
      0, NULL, 0 },
    { "Background", offsetof(ResourceBundle, bclr), PROP_GLOBAL_COLOR,
      0, NULL, 0 },
    PF_STR("Composite File", DlComposite, compositeFile),
    PF_ENUM("Visibility", DlComposite, dynAttr.vis, visVals, 4),
    PF_STR("Visibility Calc", DlComposite, dynAttr.calc),
    {"Channel A", offsetof(DlComposite, dynAttr.chan), PROP_STRING,
     MAX_TOKEN_LENGTH, NULL, 0},
    {"Channel B", offsetof(DlComposite, dynAttr.chan) + MAX_TOKEN_LENGTH,
     PROP_STRING, MAX_TOKEN_LENGTH, NULL, 0},
    {"Channel C", offsetof(DlComposite, dynAttr.chan) + 2 * MAX_TOKEN_LENGTH,
     PROP_STRING, MAX_TOKEN_LENGTH, NULL, 0},
    {"Channel D", offsetof(DlComposite, dynAttr.chan) + 3 * MAX_TOKEN_LENGTH,
     PROP_STRING, MAX_TOKEN_LENGTH, NULL, 0}
};

static const MedmPropField choiceButtonFields[] = {
    PF_STR("Control Channel", DlChoiceButton, control.ctrl),
    PF_COLOR("Foreground", DlChoiceButton, control.clr),
    PF_COLOR("Background", DlChoiceButton, control.bclr),
    PF_ENUM("Color Mode", DlChoiceButton, clrmod, clrmodVals, 3),
    PF_ENUM("Stacking", DlChoiceButton, stacking, stackingVals, 3)
};

static const MedmPropField menuFields[] = {
    PF_STR("Control Channel", DlMenu, control.ctrl),
    PF_COLOR("Foreground", DlMenu, control.clr),
    PF_COLOR("Background", DlMenu, control.bclr),
    PF_ENUM("Color Mode", DlMenu, clrmod, clrmodVals, 3)
};

static const MedmPropField messageButtonFields[] = {
    PF_STR("Control Channel", DlMessageButton, control.ctrl),
    PF_COLOR("Foreground", DlMessageButton, control.clr),
    PF_COLOR("Background", DlMessageButton, control.bclr),
    PF_STR("Message Label", DlMessageButton, label),
    PF_STR("Press Message", DlMessageButton, press_msg),
    PF_STR("Release Message", DlMessageButton, release_msg),
    PF_ENUM("Color Mode", DlMessageButton, clrmod, clrmodVals, 3)
};

static const MedmPropField valuatorFields[] = {
    PF_STR("Control Channel", DlValuator, control.ctrl),
    PF_BUTTON("PV Limits", PROP_BUTTON_LIMITS),
    PF_COLOR("Foreground", DlValuator, control.clr),
    PF_COLOR("Background", DlValuator, control.bclr),
    PF_ENUM("Label", DlValuator, label, labelVals, 5),
    PF_ENUM("Color Mode", DlValuator, clrmod, clrmodVals, 3),
    PF_ENUM("Direction", DlValuator, direction, directionVals, 4),
    PF_DOUBLE("Increment", DlValuator, dPrecision)
};

static const MedmPropField wheelSwitchFields[] = {
    PF_STR("Control Channel", DlWheelSwitch, control.ctrl),
    PF_BUTTON("PV Limits", PROP_BUTTON_LIMITS),
    PF_COLOR("Foreground", DlWheelSwitch, control.clr),
    PF_COLOR("Background", DlWheelSwitch, control.bclr),
    PF_ENUM("Color Mode", DlWheelSwitch, clrmod, clrmodVals, 3),
    PF_STR("Format", DlWheelSwitch, format)
};

static const MedmPropField textEntryFields[] = {
    PF_STR("Control Channel", DlTextEntry, control.ctrl),
    PF_BUTTON("PV Limits", PROP_BUTTON_LIMITS),
    PF_COLOR("Foreground", DlTextEntry, control.clr),
    PF_COLOR("Background", DlTextEntry, control.bclr),
    PF_ENUM("Color Mode", DlTextEntry, clrmod, clrmodVals, 3),
    PF_ENUM("Format", DlTextEntry, format, formatVals, 11)
};

static const MedmPropField meterFields[] = {
    PF_STR("Readback Channel", DlMeter, monitor.rdbk),
    PF_BUTTON("PV Limits", PROP_BUTTON_LIMITS),
    PF_COLOR("Foreground", DlMeter, monitor.clr),
    PF_COLOR("Background", DlMeter, monitor.bclr),
    PF_ENUM("Label", DlMeter, label, labelVals, 5),
    PF_ENUM("Color Mode", DlMeter, clrmod, clrmodVals, 3)
};

static const MedmPropField textUpdateFields[] = {
    PF_STR("Readback Channel", DlTextUpdate, monitor.rdbk),
    PF_BUTTON("PV Limits", PROP_BUTTON_LIMITS),
    PF_COLOR("Foreground", DlTextUpdate, monitor.clr),
    PF_COLOR("Background", DlTextUpdate, monitor.bclr),
    PF_ENUM("Color Mode", DlTextUpdate, clrmod, clrmodVals, 3),
    PF_ENUM("Alignment", DlTextUpdate, align, alignVals, 3),
    PF_ENUM("Format", DlTextUpdate, format, formatVals, 11)
};

static const MedmPropField barFields[] = {
    PF_STR("Readback Channel", DlBar, monitor.rdbk),
    PF_BUTTON("PV Limits", PROP_BUTTON_LIMITS),
    PF_COLOR("Foreground", DlBar, monitor.clr),
    PF_COLOR("Background", DlBar, monitor.bclr),
    PF_ENUM("Label", DlBar, label, labelVals, 5),
    PF_ENUM("Color Mode", DlBar, clrmod, clrmodVals, 3),
    PF_ENUM("Direction", DlBar, direction, directionVals, 4),
    PF_ENUM("Fill Mode", DlBar, fillmod, fillmodVals, 2)
};

static const MedmPropField byteFields[] = {
    PF_STR("Readback Channel", DlByte, monitor.rdbk),
    PF_COLOR("Foreground", DlByte, monitor.clr),
    PF_COLOR("Background", DlByte, monitor.bclr),
    PF_INT("Start Bit", DlByte, sbit),
    PF_INT("End Bit", DlByte, ebit),
    PF_ENUM("Color Mode", DlByte, clrmod, clrmodVals, 3),
    PF_ENUM("Direction", DlByte, direction, directionVals, 4)
};

static const MedmPropField indicatorFields[] = {
    PF_STR("Readback Channel", DlIndicator, monitor.rdbk),
    PF_BUTTON("PV Limits", PROP_BUTTON_LIMITS),
    PF_COLOR("Foreground", DlIndicator, monitor.clr),
    PF_COLOR("Background", DlIndicator, monitor.bclr),
    PF_ENUM("Label", DlIndicator, label, labelVals, 5),
    PF_ENUM("Color Mode", DlIndicator, clrmod, clrmodVals, 3),
    PF_ENUM("Direction", DlIndicator, direction, directionVals, 4)
};

static const MedmPropField relatedDisplayFields[] = {
    PF_COLOR("Foreground", DlRelatedDisplay, clr),
    PF_COLOR("Background", DlRelatedDisplay, bclr),
    PF_STR("Label", DlRelatedDisplay, label),
    PF_ENUM("Visual", DlRelatedDisplay, visual, rdVisualVals, 4),
    PF_BUTTON("Label/Name/Args", PROP_BUTTON_RDDATA)
};

static const MedmPropField shellCommandFields[] = {
    PF_COLOR("Foreground", DlShellCommand, clr),
    PF_COLOR("Background", DlShellCommand, bclr),
    PF_STR("Label", DlShellCommand, label),
    PF_BUTTON("Label/Cmd/Args", PROP_BUTTON_SHELLDATA)
};

static const MedmPropField stripChartFields[] = {
    PF_STR("Title", DlStripChart, plotcom.title),
    PF_STR("X Label", DlStripChart, plotcom.xlabel),
    PF_STR("Y Label", DlStripChart, plotcom.ylabel),
    PF_COLOR("Foreground", DlStripChart, plotcom.clr),
    PF_COLOR("Background", DlStripChart, plotcom.bclr),
    PF_DOUBLE("Period", DlStripChart, period),
    PF_ENUM("Units", DlStripChart, units, timeUnitVals, 3),
    PF_BUTTON("Channel/Color", PROP_BUTTON_SCDATA)
};

static const MedmPropField cartesianPlotFields[] = {
    PF_STR("Title", DlCartesianPlot, plotcom.title),
    PF_STR("X Label", DlCartesianPlot, plotcom.xlabel),
    PF_STR("Y Label", DlCartesianPlot, plotcom.ylabel),
    PF_STR("Y2 Label", DlCartesianPlot, plotcom.y2label),
    PF_STR("Y3 Label", DlCartesianPlot, plotcom.y3label),
    PF_STR("Y4 Label", DlCartesianPlot, plotcom.y4label),
    PF_COLOR("Foreground", DlCartesianPlot, plotcom.clr),
    PF_COLOR("Background", DlCartesianPlot, plotcom.bclr),
    PF_ENUM("Plot Style", DlCartesianPlot, style, cStyleVals, 4),
    PF_ENUM("Plot Mode", DlCartesianPlot, erase_oldest, eraseOldestVals, 2),
    PF_STR("Count Num or Channel", DlCartesianPlot, countPvName),
    PF_BUTTON("X/Y/Trace Data", PROP_BUTTON_CPDATA),
    PF_BUTTON("Axis Data", PROP_BUTTON_CPAXIS),
    PF_STR("Trigger Channel", DlCartesianPlot, trigger),
    PF_STR("Erase Channel", DlCartesianPlot, erase),
    PF_ENUM("Erase Mode", DlCartesianPlot, eraseMode, eraseModeVals, 2)
};

static const MedmPropField displayFields[] = {
    PF_INT("X Position", DlDisplay, object.x),
    PF_INT("Y Position", DlDisplay, object.y),
    PF_DIM("Width", DlDisplay, object.width),
    PF_DIM("Height", DlDisplay, object.height),
    PF_COLOR("Foreground", DlDisplay, clr),
    PF_COLOR("Background", DlDisplay, bclr),
    PF_STR("Colormap", DlDisplay, cmap),
    PF_DIM("Grid Spacing", DlDisplay, grid.gridSpacing),
    PF_BOOL("Grid On", DlDisplay, grid.gridOn),
    PF_BOOL("Snap To Grid", DlDisplay, grid.snapToGrid)
};

/* Copy the selected element's editable attributes into
   globalResourceBundle, matching original updateGlobalResourceBundle...
   so newly created elements inherit the last selected/edited object. */
static void syncObjectAttrs(const DlObject *po)
{
    if(!po) return;
    globalResourceBundle.x = po->x;
    globalResourceBundle.y = po->y;
    globalResourceBundle.width = po->width;
    globalResourceBundle.height = po->height;
}

static void syncBasicAttrs(const DlBasicAttribute *a)
{
    if(!a) return;
    globalResourceBundle.clr = a->clr;
    globalResourceBundle.style = a->style;
    globalResourceBundle.fill = a->fill;
    globalResourceBundle.lineWidth = (int)a->width;
}

static void syncDynamicAttrs(const DlDynamicAttribute *d)
{
    int i;
    if(!d) return;
    globalResourceBundle.clrmod = d->clr;
    globalResourceBundle.vis = d->vis;
    for(i = 0; i < MAX_CALC_RECORDS; i++) {
        g_strlcpy(globalResourceBundle.chan[i], d->chan[i],
                  sizeof(globalResourceBundle.chan[i]));
    }
    g_strlcpy(globalResourceBundle.visCalc, d->calc,
              sizeof(globalResourceBundle.visCalc));
}

static void syncMonitorAttrs(const DlMonitor *m)
{
    if(!m) return;
    g_strlcpy(globalResourceBundle.chan[0], m->rdbk,
              sizeof(globalResourceBundle.chan[0]));
    globalResourceBundle.clr = m->clr;
    globalResourceBundle.bclr = m->bclr;
}

static void syncControlAttrs(const DlControl *c)
{
    if(!c) return;
    g_strlcpy(globalResourceBundle.chan[0], c->ctrl,
              sizeof(globalResourceBundle.chan[0]));
    globalResourceBundle.clr = c->clr;
    globalResourceBundle.bclr = c->bclr;
}

static void medmSyncGlobalBundleFromElement(DlElement *el)
{
    if(!el) return;
    switch(el->type) {
    case DL_Display: {
        DlDisplay *p = el->structure.display;
        syncObjectAttrs(&p->object);
        globalResourceBundle.clr = p->clr;
        globalResourceBundle.bclr = p->bclr;
        g_strlcpy(globalResourceBundle.cmap, p->cmap,
                  sizeof(globalResourceBundle.cmap));
        globalResourceBundle.gridSpacing = p->grid.gridSpacing;
        globalResourceBundle.gridOn = p->grid.gridOn;
        globalResourceBundle.snapToGrid = p->grid.snapToGrid;
        break;
    }
    case DL_Rectangle: {
        DlRectangle *p = el->structure.rectangle;
        syncObjectAttrs(&p->object); syncBasicAttrs(&p->attr);
        syncDynamicAttrs(&p->dynAttr); break;
    }
    case DL_Oval: {
        DlOval *p = el->structure.oval;
        syncObjectAttrs(&p->object); syncBasicAttrs(&p->attr);
        syncDynamicAttrs(&p->dynAttr); break;
    }
    case DL_Arc: {
        DlArc *p = el->structure.arc;
        syncObjectAttrs(&p->object); syncBasicAttrs(&p->attr);
        syncDynamicAttrs(&p->dynAttr);
        globalResourceBundle.begin = p->begin;
        globalResourceBundle.path = p->path;
        break;
    }
    case DL_Text: {
        DlText *p = el->structure.text;
        syncObjectAttrs(&p->object); syncBasicAttrs(&p->attr);
        syncDynamicAttrs(&p->dynAttr);
        g_strlcpy(globalResourceBundle.textix, p->textix,
                  sizeof(globalResourceBundle.textix));
        globalResourceBundle.align = p->align;
        break;
    }
    case DL_Polyline: {
        DlPolyline *p = el->structure.polyline;
        syncObjectAttrs(&p->object); syncBasicAttrs(&p->attr);
        syncDynamicAttrs(&p->dynAttr); break;
    }
    case DL_Polygon: {
        DlPolygon *p = el->structure.polygon;
        syncObjectAttrs(&p->object); syncBasicAttrs(&p->attr);
        syncDynamicAttrs(&p->dynAttr); break;
    }
    case DL_Image: {
        DlImage *p = el->structure.image;
        syncObjectAttrs(&p->object); syncDynamicAttrs(&p->dynAttr);
        globalResourceBundle.imageType = p->imageType;
        g_strlcpy(globalResourceBundle.imageCalc, p->calc,
                  sizeof(globalResourceBundle.imageCalc));
        g_strlcpy(globalResourceBundle.imageName, p->imageName,
                  sizeof(globalResourceBundle.imageName));
        break;
    }
    case DL_TextUpdate: {
        DlTextUpdate *p = el->structure.textUpdate;
        syncObjectAttrs(&p->object); syncMonitorAttrs(&p->monitor);
        globalResourceBundle.limits = p->limits;
        globalResourceBundle.clrmod = p->clrmod;
        globalResourceBundle.align = p->align;
        globalResourceBundle.format = p->format;
        break;
    }
    case DL_Indicator: {
        DlIndicator *p = el->structure.indicator;
        syncObjectAttrs(&p->object); syncMonitorAttrs(&p->monitor);
        globalResourceBundle.limits = p->limits;
        globalResourceBundle.label = p->label;
        globalResourceBundle.clrmod = p->clrmod;
        globalResourceBundle.direction = p->direction;
        break;
    }
    case DL_Meter: {
        DlMeter *p = el->structure.meter;
        syncObjectAttrs(&p->object); syncMonitorAttrs(&p->monitor);
        globalResourceBundle.limits = p->limits;
        globalResourceBundle.label = p->label;
        globalResourceBundle.clrmod = p->clrmod;
        break;
    }
    case DL_Bar: {
        DlBar *p = el->structure.bar;
        syncObjectAttrs(&p->object); syncMonitorAttrs(&p->monitor);
        globalResourceBundle.limits = p->limits;
        globalResourceBundle.label = p->label;
        globalResourceBundle.clrmod = p->clrmod;
        globalResourceBundle.direction = p->direction;
        globalResourceBundle.fillmod = p->fillmod;
        break;
    }
    case DL_Byte: {
        DlByte *p = el->structure.byte;
        syncObjectAttrs(&p->object); syncMonitorAttrs(&p->monitor);
        globalResourceBundle.clrmod = p->clrmod;
        globalResourceBundle.direction = p->direction;
        globalResourceBundle.sbit = p->sbit;
        globalResourceBundle.ebit = p->ebit;
        break;
    }
    case DL_RelatedDisplay: {
        DlRelatedDisplay *p = el->structure.relatedDisplay;
        int i;
        syncObjectAttrs(&p->object);
        globalResourceBundle.clr = p->clr;
        globalResourceBundle.bclr = p->bclr;
        g_strlcpy(globalResourceBundle.rdLabel, p->label,
                  sizeof(globalResourceBundle.rdLabel));
        globalResourceBundle.rdVisual = p->visual;
        for(i = 0; i < MAX_RELATED_DISPLAYS; i++) {
            globalResourceBundle.rdData[i] = p->display[i];
        }
        break;
    }
    case DL_ShellCommand: {
        DlShellCommand *p = el->structure.shellCommand;
        int i;
        syncObjectAttrs(&p->object);
        globalResourceBundle.clr = p->clr;
        globalResourceBundle.bclr = p->bclr;
        g_strlcpy(globalResourceBundle.rdLabel, p->label,
                  sizeof(globalResourceBundle.rdLabel));
        for(i = 0; i < MAX_SHELL_COMMANDS; i++) {
            globalResourceBundle.cmdData[i] = p->command[i];
        }
        break;
    }
    case DL_Valuator: {
        DlValuator *p = el->structure.valuator;
        syncObjectAttrs(&p->object); syncControlAttrs(&p->control);
        globalResourceBundle.limits = p->limits;
        globalResourceBundle.label = p->label;
        globalResourceBundle.clrmod = p->clrmod;
        globalResourceBundle.direction = p->direction;
        globalResourceBundle.dPrecision = p->dPrecision;
        break;
    }
    case DL_WheelSwitch: {
        DlWheelSwitch *p = el->structure.wheelSwitch;
        syncObjectAttrs(&p->object); syncControlAttrs(&p->control);
        globalResourceBundle.limits = p->limits;
        globalResourceBundle.clrmod = p->clrmod;
        globalResourceBundle.dPrecision = p->dPrecision;
        g_strlcpy(globalResourceBundle.wsFormat, p->format,
                  sizeof(globalResourceBundle.wsFormat));
        break;
    }
    case DL_ChoiceButton: {
        DlChoiceButton *p = el->structure.choiceButton;
        syncObjectAttrs(&p->object); syncControlAttrs(&p->control);
        globalResourceBundle.clrmod = p->clrmod;
        globalResourceBundle.stacking = p->stacking;
        break;
    }
    case DL_MessageButton: {
        DlMessageButton *p = el->structure.messageButton;
        syncObjectAttrs(&p->object); syncControlAttrs(&p->control);
        g_strlcpy(globalResourceBundle.messageLabel, p->label,
                  sizeof(globalResourceBundle.messageLabel));
        g_strlcpy(globalResourceBundle.press_msg, p->press_msg,
                  sizeof(globalResourceBundle.press_msg));
        g_strlcpy(globalResourceBundle.release_msg, p->release_msg,
                  sizeof(globalResourceBundle.release_msg));
        globalResourceBundle.clrmod = p->clrmod;
        break;
    }
    case DL_Menu: {
        DlMenu *p = el->structure.menu;
        syncObjectAttrs(&p->object); syncControlAttrs(&p->control);
        globalResourceBundle.clrmod = p->clrmod;
        break;
    }
    case DL_TextEntry: {
        DlTextEntry *p = el->structure.textEntry;
        syncObjectAttrs(&p->object); syncControlAttrs(&p->control);
        globalResourceBundle.limits = p->limits;
        globalResourceBundle.clrmod = p->clrmod;
        globalResourceBundle.format = p->format;
        break;
    }
    case DL_StripChart: {
        DlStripChart *p = el->structure.stripChart;
        int i;
        syncObjectAttrs(&p->object);
        g_strlcpy(globalResourceBundle.title, p->plotcom.title,
                  sizeof(globalResourceBundle.title));
        g_strlcpy(globalResourceBundle.xlabel, p->plotcom.xlabel,
                  sizeof(globalResourceBundle.xlabel));
        g_strlcpy(globalResourceBundle.ylabel, p->plotcom.ylabel,
                  sizeof(globalResourceBundle.ylabel));
        globalResourceBundle.clr = p->plotcom.clr;
        globalResourceBundle.bclr = p->plotcom.bclr;
        globalResourceBundle.period = p->period;
        globalResourceBundle.units = p->units;
        for(i = 0; i < MAX_PENS; i++)
            globalResourceBundle.scData[i] = p->pen[i];
        break;
    }
    case DL_CartesianPlot: {
        DlCartesianPlot *p = el->structure.cartesianPlot;
        int i;
        syncObjectAttrs(&p->object);
        g_strlcpy(globalResourceBundle.title, p->plotcom.title,
                  sizeof(globalResourceBundle.title));
        g_strlcpy(globalResourceBundle.xlabel, p->plotcom.xlabel,
                  sizeof(globalResourceBundle.xlabel));
        g_strlcpy(globalResourceBundle.ylabel, p->plotcom.ylabel,
                  sizeof(globalResourceBundle.ylabel));
        g_strlcpy(globalResourceBundle.y2label, p->plotcom.y2label,
                  sizeof(globalResourceBundle.y2label));
        g_strlcpy(globalResourceBundle.y3label, p->plotcom.y3label,
                  sizeof(globalResourceBundle.y3label));
        g_strlcpy(globalResourceBundle.y4label, p->plotcom.y4label,
                  sizeof(globalResourceBundle.y4label));
        globalResourceBundle.clr = p->plotcom.clr;
        globalResourceBundle.bclr = p->plotcom.bclr;
        globalResourceBundle.cStyle = p->style;
        globalResourceBundle.erase_oldest = p->erase_oldest;
        g_strlcpy(globalResourceBundle.countPvName, p->countPvName,
                  sizeof(globalResourceBundle.countPvName));
        for(i = 0; i < MAX_TRACES; i++)
            globalResourceBundle.cpData[i] = p->trace[i];
        for(i = X_AXIS_ELEMENT; i <= Y4_AXIS_ELEMENT; i++)
            globalResourceBundle.axis[i] = p->axis[i];
        g_strlcpy(globalResourceBundle.trigger, p->trigger,
                  sizeof(globalResourceBundle.trigger));
        g_strlcpy(globalResourceBundle.erase, p->erase,
                  sizeof(globalResourceBundle.erase));
        globalResourceBundle.eraseMode = p->eraseMode;
        break;
    }
    case DL_Composite: {
        DlComposite *p = el->structure.composite;
        syncObjectAttrs(&p->object); syncDynamicAttrs(&p->dynAttr);
        g_strlcpy(globalResourceBundle.compositeName, p->compositeName,
                  sizeof(globalResourceBundle.compositeName));
        g_strlcpy(globalResourceBundle.compositeFile, p->compositeFile,
                  sizeof(globalResourceBundle.compositeFile));
        break;
    }
    default:
        break;
    }
}

/* ------------------------------------------------------------------ */
/* Field-edit widgets and callbacks                                   */
/* ------------------------------------------------------------------ */
typedef enum {
    PROP_WIDGET_ENTRY = 0,
    PROP_WIDGET_DROPDOWN,
    PROP_WIDGET_COLOR,
    PROP_WIDGET_BUTTON
} MedmPropWidgetType;

typedef struct {
    DisplayInfo *di;
    DlElement *el;
    void *ptr;
    MedmPropType type;
    size_t size;
    const int *enumVals;
    int enumCount;
    GtkWidget *widget;
    MedmPropWidgetType widgetType;
    GtkWidget *swatchArea;
    GtkWidget *valueLabel;
    GtkWidget *colorPopover;
    Boolean updating;
    Boolean undoSaved;
    void *undoOldData;
    size_t undoOldSize;
    Boolean compositeFile;
    const char *label;
} MedmPropCtx;

static GtkWidget *resourceWindow = NULL;
static GtkWidget *resourceScroll = NULL;
static DisplayInfo *lastResourceDisplay = NULL;
static DlElement *lastResourceElement = NULL;
static int lastResourceCount = 0;
static GPtrArray *propContexts = NULL;
static GtkCssProvider *resourceCssProvider = NULL;
static guint resourcePollSource = 0;

static Boolean propTargetStillValid(MedmPropCtx *ctx)
{
    if(!ctx || !ctx->di || !ctx->el) return False;
    if(medmGtkGetSelectedElement(ctx->di) != ctx->el) return False;
    return True;
}

/* Property contexts are owned by their GtkEntry/GtkMenuButton and freed when
   the widget is finalized.  This prevents focus-leave/activate signals emitted
   during widget teardown from dereferencing an already-freed context. */
static void propCtxFree(gpointer data)
{
    MedmPropCtx *ctx = (MedmPropCtx *)data;
    if(!ctx) return;
    if(ctx->undoOldData) {
        free(ctx->undoOldData);
        ctx->undoOldData = NULL;
        ctx->undoOldSize = 0;
    }
    if(propContexts) g_ptr_array_remove_fast(propContexts, ctx);
    free(ctx);
}

static Boolean propPrepareChange(MedmPropCtx *ctx)
{
    size_t size = 0;

    if(!ctx || !propTargetStillValid(ctx)) return False;
    medmEditResetKeyboardResize(ctx->di);
    if(ctx->undoOldData) {
        free(ctx->undoOldData);
        ctx->undoOldData = NULL;
        ctx->undoOldSize = 0;
    }
    switch(ctx->type) {
    case PROP_INT:
    case PROP_COLOR:
    case PROP_ENUM:
        size = sizeof(int);
        break;
    case PROP_UINT:
    case PROP_DIM:
        size = sizeof(unsigned int);
        break;
    case PROP_DOUBLE:
        size = sizeof(double);
        break;
    case PROP_BOOL:
        size = sizeof(Boolean);
        break;
    case PROP_STRING:
        size = ctx->size;
        break;
    default:
        size = 0;
        break;
    }
    if(size > 0 && ctx->ptr) {
        ctx->undoOldData = malloc(size);
        if(ctx->undoOldData) {
            memcpy(ctx->undoOldData, ctx->ptr, size);
            ctx->undoOldSize = size;
        }
    }
    return True;
}

static void propUndoRefresh(DisplayInfo *di, void *userData)
{
    DlElement *el = (DlElement *)userData;

    medmUndoRefreshElement(di, el);
    if(el) medmSyncGlobalBundleFromElement(el);
}

static void propCommitChange(MedmPropCtx *ctx)
{
    if(!ctx) return;
    if(ctx->di && ctx->el && ctx->el->type == DL_Display) {
        medmGtkSyncDisplayPosition(ctx->di);
    }
    if(ctx->di && ctx->el && ctx->ptr && ctx->undoOldData &&
       ctx->undoOldSize > 0) {
        if(memcmp(ctx->undoOldData, ctx->ptr, ctx->undoOldSize) != 0) {
            MedmUndoPatchBuilder *b = medmUndoPatchBuilderNew(ctx->di,
                propUndoRefresh, ctx->el);
            if(b) {
                char mergeKey[128];
                snprintf(mergeKey, sizeof(mergeKey), "prop:%p:%p",
                         (void *)ctx->el, ctx->ptr);
                medmUndoPatchBuilderSetMergeKey(b, mergeKey);
                medmUndoPatchBuilderAdd(b, ctx->ptr, ctx->undoOldData,
                                        ctx->ptr, ctx->undoOldSize);
                medmUndoPatchBuilderCommit(b);
            }
        }
    }
    if(ctx->undoOldData) {
        free(ctx->undoOldData);
        ctx->undoOldData = NULL;
        ctx->undoOldSize = 0;
    }
    medmMarkDisplayBeingEdited(ctx->di);
    if(ctx->el->run && ctx->el->run->execute) {
        ctx->el->run->execute(ctx->di, ctx->el);
    }
    medmSyncGlobalBundleFromElement(ctx->el);
    medmRequestRedraw(ctx->di);
}

static void propCommitChange(MedmPropCtx *ctx);
static void propRefreshWidget(MedmPropCtx *ctx);

/* Composite File changes are recorded as just the old/new filename.
   Undo/redo sets the filename and reloads the composite children from the
   ADL file, matching the property-edit semantics of the Resource Palette. */
typedef struct {
    MedmUndoCommand base;
    DisplayInfo *di;
    DlElement *el;
    char *oldFile;
    char *newFile;
} PropCompositeFileUndoCommand;

static void propCompositeFileApplyFile(PropCompositeFileUndoCommand *cmd,
                                       const char *file)
{
    DlComposite *dc;

    if(!cmd || !cmd->el || cmd->el->type != DL_Composite) return;
    dc = cmd->el->structure.composite;
    if(!dc) return;
    g_strlcpy(dc->compositeFile, file ? file : "",
              sizeof(dc->compositeFile));
    if(cmd->di) medmCompositeReloadFile(cmd->di, cmd->el);
    if(cmd->di) {
        medmMarkDisplayBeingEdited(cmd->di);
        medmRequestRedraw(cmd->di);
        medmResourcePaletteRefresh();
    }
}

static void propCompositeFileUndo(MedmUndoCommand *base)
{
    PropCompositeFileUndoCommand *cmd =
        (PropCompositeFileUndoCommand *)base;

    if(cmd) propCompositeFileApplyFile(cmd, cmd->oldFile);
}

static void propCompositeFileRedo(MedmUndoCommand *base)
{
    PropCompositeFileUndoCommand *cmd =
        (PropCompositeFileUndoCommand *)base;

    if(cmd) propCompositeFileApplyFile(cmd, cmd->newFile);
}

static void propCompositeFileFree(MedmUndoCommand *base)
{
    PropCompositeFileUndoCommand *cmd =
        (PropCompositeFileUndoCommand *)base;

    if(!cmd) return;
    free(cmd->oldFile);
    free(cmd->newFile);
    free(cmd);
}

/* Composite File is committed on Enter or focus loss (original
   textFieldActivateCallback/losingFocus), not on every intermediate
   keystroke, and reloads the composite children from the ADL file. */
static void propCompositeFileCommit(MedmPropCtx *ctx)
{
    const char *text;
    char old[MAX_TOKEN_LENGTH];

    if(!ctx || !ctx->widget || !ctx->compositeFile) return;
    if(!propTargetStillValid(ctx)) return;
    text = gtk_editable_get_text(GTK_EDITABLE(ctx->widget));
    if(!text || ctx->size == 0) return;
    g_strlcpy(old, (char *)ctx->ptr, sizeof(old));
    if(strcmp(old, text) == 0) return;
    if(ctx->undoOldData) {
        free(ctx->undoOldData);
        ctx->undoOldData = NULL;
        ctx->undoOldSize = 0;
    }
    medmEditResetKeyboardResize(ctx->di);
    if(ctx->di && ctx->el && ctx->el->type == DL_Composite &&
       ctx->el->structure.composite) {
        PropCompositeFileUndoCommand *cmd =
            (PropCompositeFileUndoCommand *)calloc(1, sizeof(*cmd));
        if(!cmd) return;
        cmd->base.undo = propCompositeFileUndo;
        cmd->base.redo = propCompositeFileRedo;
        cmd->base.freeCmd = propCompositeFileFree;
        cmd->di = ctx->di;
        cmd->el = ctx->el;
        cmd->oldFile = g_strdup(old);
        cmd->newFile = g_strdup(text);
        g_strlcpy((char *)ctx->ptr, text, ctx->size);
        medmCompositeReloadFile(ctx->di, ctx->el);
        medmUndoPush(ctx->di, (MedmUndoCommand *)cmd);
    } else {
        g_strlcpy((char *)ctx->ptr, text, ctx->size);
    }
    ctx->undoSaved = False;
    propCommitChange(ctx);
    medmResourcePaletteRefresh();
}

static void propCompositeFileActivate(GtkEditable *editable, gpointer user_data)
{
    MedmPropCtx *ctx = (MedmPropCtx *)user_data;
    UNREFERENCED(editable);
    propCompositeFileCommit(ctx);
}

static void propFocusLeave(GtkEventControllerFocus *controller,
                           gpointer user_data)
{
    MedmPropCtx *ctx = (MedmPropCtx *)user_data;
    UNREFERENCED(controller);
    if(!ctx) return;
    if(ctx->compositeFile) {
        propCompositeFileCommit(ctx);
    } else if(ctx->widgetType == PROP_WIDGET_ENTRY) {
        /* Original textFieldLosingFocusCallback restores the committed
           globalResourceBundle/element value, discarding uncommitted text. */
        propRefreshWidget(ctx);
    }
}

/* ------------------------------------------------------------------ */
/* Color swatch popover                                               */
/* ------------------------------------------------------------------ */
static void propUpdateColorWidget(MedmPropCtx *ctx);

static Pixel propColorPixel(DisplayInfo *di, int idx)
{
    if(idx < 0) idx = 0;
    if(idx >= DL_MAX_COLORS) idx = DL_MAX_COLORS - 1;
    if(di && di->colormap && idx < di->dlColormapSize) {
        return di->colormap[idx];
    }
    return defaultColormap[idx];
}

static void propColorSwatchDraw(GtkDrawingArea *area, cairo_t *cr,
                                int width, int height, gpointer user_data)
{
    MedmPropCtx *ctx = (MedmPropCtx *)user_data;
    Pixel p;
    double r, g, b;

    UNREFERENCED(area);
    if(!ctx || !ctx->ptr) return;
    p = propColorPixel(ctx->di, *(int *)ctx->ptr);
    r = ((p >> 16) & 0xff) / 255.0;
    g = ((p >> 8) & 0xff) / 255.0;
    b = (p & 0xff) / 255.0;
    cairo_set_source_rgb(cr, r, g, b);
    cairo_rectangle(cr, 0, 0, width, height);
    cairo_fill(cr);
    cairo_set_source_rgb(cr, 0.2, 0.2, 0.2);
    cairo_set_line_width(cr, 1.0);
    cairo_rectangle(cr, 0.5, 0.5, width - 1.0, height - 1.0);
    cairo_stroke(cr);
}

static void propColorPaletteSelected(int idx, void *user_data)
{
    MedmPropCtx *ctx = (MedmPropCtx *)user_data;

    if(!ctx || !propTargetStillValid(ctx)) return;
    if(!propPrepareChange(ctx)) return;
    *(int *)ctx->ptr = idx;
    ctx->undoSaved = False;
    propCommitChange(ctx);
    propUpdateColorWidget(ctx);
}

static void propUpdateColorWidget(MedmPropCtx *ctx)
{
    char buf[64];
    int idx;
    Pixel p;

    if(!ctx || !ctx->valueLabel) return;
    idx = *(int *)ctx->ptr;
    p = propColorPixel(ctx->di, idx);
    snprintf(buf, sizeof(buf), "%d  #%06x", idx, (unsigned int)p);
    gtk_label_set_text(GTK_LABEL(ctx->valueLabel), buf);
    if(ctx->swatchArea) gtk_widget_queue_draw(ctx->swatchArea);
}

static void propEntryCommit(GtkEditable *editable, gpointer user_data)
{
    MedmPropCtx *ctx = (MedmPropCtx *)user_data;
    const char *text;
    char *endptr = NULL;
    int ival = 0;
    unsigned int uval = 0;
    double dval = 0.0;
    char sbuf[512];

    if(!ctx || ctx->updating || !propTargetStillValid(ctx)) return;
    if(ctx->compositeFile) return;
    text = gtk_editable_get_text(editable);
    if(!text) return;

    switch(ctx->type) {
    case PROP_INT: {
        long long val;
        if(!text[0]) { propRefreshWidget(ctx); return; }
        val = g_ascii_strtoll(text, &endptr, 10);
        if(!endptr || endptr == text || *endptr) {
            propRefreshWidget(ctx); return;
        }
        if(ctx->label && (!strcmp(ctx->label, "Start Bit") ||
                          !strcmp(ctx->label, "End Bit"))) {
            if(val < 0 || val > 31) { propRefreshWidget(ctx); return; }
        }
        if(val < INT_MIN) val = INT_MIN;
        if(val > INT_MAX) val = INT_MAX;
        ival = (int)val;
        break;
    }
    case PROP_UINT:
    case PROP_DIM: {
        unsigned long long val;
        unsigned int minVal = (ctx->type == PROP_DIM) ? 1 : 0;
        if(!text[0] || text[0] == '-') { propRefreshWidget(ctx); return; }
        val = g_ascii_strtoull(text, &endptr, 10);
        if(!endptr || endptr == text || *endptr) {
            propRefreshWidget(ctx); return;
        }
        if(ctx->label && !strcmp(ctx->label, "Grid Spacing")) minVal = 2;
        if(val > UINT_MAX) val = UINT_MAX;
        if(val < minVal) val = minVal;
        uval = (unsigned int)val;
        break;
    }
    case PROP_COLOR: {
        long long val;
        if(!text[0]) { propRefreshWidget(ctx); return; }
        val = g_ascii_strtoll(text, &endptr, 10);
        if(!endptr || endptr == text || *endptr) {
            propRefreshWidget(ctx); return;
        }
        if(val < 0) val = 0;
        if(val >= DL_MAX_COLORS) val = DL_MAX_COLORS - 1;
        ival = (int)val;
        break;
    }
    case PROP_DOUBLE: {
        if(!text[0]) { propRefreshWidget(ctx); return; }
        dval = g_ascii_strtod(text, &endptr);
        if(!endptr || endptr == text || *endptr) {
            propRefreshWidget(ctx); return;
        }
        break;
    }
    case PROP_STRING: {
        size_t len;
        if(ctx->size == 0) return;
        if(ctx->size > sizeof(sbuf)) ctx->size = sizeof(sbuf);
        g_strlcpy(sbuf, text, ctx->size);
        len = strlen(sbuf);
        if(!propPrepareChange(ctx)) return;
        memcpy(ctx->ptr, sbuf, len + 1);
        ctx->undoSaved = False;
        propCommitChange(ctx);
        return;
    }
    default:
        return;
    }
    if(!propPrepareChange(ctx)) return;
    switch(ctx->type) {
    case PROP_INT: case PROP_COLOR: *(int *)ctx->ptr = ival; break;
    case PROP_UINT: case PROP_DIM: *(unsigned int *)ctx->ptr = uval; break;
    case PROP_DOUBLE: *(double *)ctx->ptr = dval; break;
    default: break;
    }
    ctx->undoSaved = False;
    propCommitChange(ctx);
}

static void propDropDownChanged(GObject *object, GParamSpec *pspec,
                                gpointer user_data)
{
    MedmPropCtx *ctx = (MedmPropCtx *)user_data;
    guint sel;
    UNREFERENCED(pspec);

    if(!ctx || ctx->updating || !propTargetStillValid(ctx)) return;
    sel = gtk_drop_down_get_selected(GTK_DROP_DOWN(object));
    if(sel == GTK_INVALID_LIST_POSITION || (int)sel >= ctx->enumCount) return;
    if(!propPrepareChange(ctx)) return;
    *(int *)ctx->ptr = ctx->enumVals[sel];
    propCommitChange(ctx);
}

static void propBoolChanged(GObject *object, GParamSpec *pspec,
                            gpointer user_data)
{
    MedmPropCtx *ctx = (MedmPropCtx *)user_data;
    guint sel;
    UNREFERENCED(pspec);

    if(!ctx || ctx->updating || !propTargetStillValid(ctx)) return;
    sel = gtk_drop_down_get_selected(GTK_DROP_DOWN(object));
    if(sel == GTK_INVALID_LIST_POSITION || sel > 1) return;
    if(!propPrepareChange(ctx)) return;
    *(Boolean *)ctx->ptr = (sel == 1) ? True : False;
    propCommitChange(ctx);
}

static void propHostButtonClicked(GtkButton *button, gpointer user_data)
{
    MedmPropCtx *ctx = (MedmPropCtx *)user_data;
    UNREFERENCED(button);
    if(!ctx || !ctx->di || !ctx->el) return;
    if(medmGtkGetSelectedElement(ctx->di) != ctx->el) return;
    if(ctx->type == PROP_BUTTON_RDDATA) {
        medmShowRelatedDisplayDataDialog(ctx->di, ctx->el);
    } else if(ctx->type == PROP_BUTTON_SHELLDATA) {
        medmShowShellCommandDataDialog(ctx->di, ctx->el);
    } else if(ctx->type == PROP_BUTTON_LIMITS) {
        medmShowPvLimitsDialog(ctx->di, ctx->el);
    } else if(ctx->type == PROP_BUTTON_SCDATA) {
        popupStripChartDataDialog();
    } else if(ctx->type == PROP_BUTTON_CPDATA) {
        popupCartesianPlotDataDialog();
    } else if(ctx->type == PROP_BUTTON_CPAXIS) {
        popupCartesianPlotAxisDialog(False);
    }
}

static void propFocusEnter(GtkEventControllerFocus *controller,
                           gpointer user_data)
{
    MedmPropCtx *ctx = (MedmPropCtx *)user_data;
    UNREFERENCED(controller);
    if(ctx) {
        ctx->undoSaved = False;
        if(ctx->di) medmUndoBreakMerge(ctx->di);
    }
}

static Boolean propWidgetHasFocus(GtkWidget *widget)
{
    GtkRoot *root;
    GtkWidget *focus;

    if(!widget) return False;
    if(gtk_widget_has_focus(widget)) return True;
    root = gtk_widget_get_root(widget);
    focus = root ? gtk_root_get_focus(root) : NULL;
    if(focus && (focus == widget || gtk_widget_is_ancestor(focus, widget))) {
        return True;
    }
    return False;
}

static void propRefreshWidget(MedmPropCtx *ctx)
{
    char buf[128];
    int idx;

    if(!ctx || !ctx->widget) return;
    if(!propTargetStillValid(ctx)) return;
    if(propWidgetHasFocus(ctx->widget)) return;
    ctx->updating = True;
    switch(ctx->type) {
    case PROP_COLOR:
        if(ctx->widgetType == PROP_WIDGET_COLOR) {
            propUpdateColorWidget(ctx);
        } else {
            snprintf(buf, sizeof(buf), "%d", *(int *)ctx->ptr);
            gtk_editable_set_text(GTK_EDITABLE(ctx->widget), buf);
        }
        break;
    case PROP_INT:
        snprintf(buf, sizeof(buf), "%d", *(int *)ctx->ptr);
        gtk_editable_set_text(GTK_EDITABLE(ctx->widget), buf);
        break;
    case PROP_UINT:
    case PROP_DIM:
        snprintf(buf, sizeof(buf), "%u", *(unsigned int *)ctx->ptr);
        gtk_editable_set_text(GTK_EDITABLE(ctx->widget), buf);
        break;
    case PROP_DOUBLE:
        snprintf(buf, sizeof(buf), "%.6g", *(double *)ctx->ptr);
        gtk_editable_set_text(GTK_EDITABLE(ctx->widget), buf);
        break;
    case PROP_STRING:
        gtk_editable_set_text(GTK_EDITABLE(ctx->widget),
                             (const char *)ctx->ptr);
        break;
    case PROP_ENUM:
        idx = 0;
        {
            int val = *(int *)ctx->ptr;
            int i;
            for(i = 0; i < ctx->enumCount; i++) {
                if(ctx->enumVals[i] == val) { idx = i; break; }
            }
        }
        gtk_drop_down_set_selected(GTK_DROP_DOWN(ctx->widget), (guint)idx);
        break;
    case PROP_BOOL:
        gtk_drop_down_set_selected(GTK_DROP_DOWN(ctx->widget),
            *(Boolean *)ctx->ptr ? 1u : 0u);
        break;
    default:
        break;
    }
    ctx->updating = False;
}

static Boolean propFormatValue(MedmPropCtx *ctx, char *buf, size_t bufsize,
                               int *enumIndex)
{
    int i;
    if(ctx->type == PROP_ENUM) {
        int val = *(int *)ctx->ptr;
        if(enumIndex) *enumIndex = 0;
        for(i = 0; i < ctx->enumCount; i++) {
            if(ctx->enumVals[i] == val) {
                if(enumIndex) *enumIndex = i;
                return True;
            }
        }
        return False;
    }
    switch(ctx->type) {
    case PROP_INT:
    case PROP_COLOR:
        snprintf(buf, bufsize, "%d", *(int *)ctx->ptr);
        return True;
    case PROP_UINT:
    case PROP_DIM:
        snprintf(buf, bufsize, "%u", *(unsigned int *)ctx->ptr);
        return True;
    case PROP_DOUBLE:
        snprintf(buf, bufsize, "%.6g", *(double *)ctx->ptr);
        return True;
    case PROP_STRING:
        g_strlcpy(buf, (const char *)ctx->ptr, bufsize);
        return True;
    default:
        return False;
    }
}

static GtkWidget *propCreateColorWidget(MedmPropCtx *ctx)
{
    GtkWidget *mb, *box, *area, *label, *popover;

    mb = gtk_menu_button_new();
    gtk_widget_set_hexpand(mb, TRUE);
    box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_halign(box, GTK_ALIGN_START);
    gtk_widget_set_valign(box, GTK_ALIGN_CENTER);
    area = gtk_drawing_area_new();
    gtk_drawing_area_set_content_width(GTK_DRAWING_AREA(area), 24);
    gtk_drawing_area_set_content_height(GTK_DRAWING_AREA(area), 16);
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(area),
        propColorSwatchDraw, ctx, NULL);
    label = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(label), 0.0);
    gtk_box_append(GTK_BOX(box), area);
    gtk_box_append(GTK_BOX(box), label);
    gtk_menu_button_set_child(GTK_MENU_BUTTON(mb), box);
    ctx->widgetType = PROP_WIDGET_COLOR;
    ctx->swatchArea = area;
    ctx->valueLabel = label;

    popover = medmGtkCreateColorPalettePopover(ctx->di,
                                               propColorPaletteSelected, ctx);
    gtk_menu_button_set_popover(GTK_MENU_BUTTON(mb), popover);
    ctx->colorPopover = popover;
    propUpdateColorWidget(ctx);
    return mb;
}

static MedmPropCtx *propAddField(GtkWidget *grid, int *row,
                                 DisplayInfo *di, DlElement *el,
                                 const MedmPropField *field)
{
    MedmPropCtx *ctx;
    GtkWidget *label, *widget = NULL;
    GtkEventController *focus;
    char buf[128];
    int enumIdx = 0;

    if(!grid || !field) return NULL;
    ctx = (MedmPropCtx *)calloc(1, sizeof(MedmPropCtx));
    if(!ctx) return NULL;
    ctx->di = di;
    ctx->el = el;
    if(field->type == PROP_GLOBAL_COLOR) {
        ctx->ptr = (char *)&globalResourceBundle + field->offset;
        ctx->type = PROP_COLOR;
    } else {
        ctx->ptr = (char *)el->structure.rectangle + field->offset;
        ctx->type = field->type;
    }
    ctx->size = field->size;
    ctx->enumVals = field->enumVals;
    ctx->enumCount = field->enumCount;
    ctx->compositeFile =
        (el && el->type == DL_Composite &&
         field->offset == offsetof(DlComposite, compositeFile)) ?
            True : False;
    ctx->label = field->label;

    label = gtk_label_new(field->label);
    /* Original createEntryRC uses XmALIGNMENT_END for row labels. */
    gtk_widget_set_halign(label, GTK_ALIGN_END);
    gtk_widget_set_margin_end(label, 6);
    gtk_grid_attach(GTK_GRID(grid), label, 0, *row, 1, 1);

    if(field->type == PROP_BUTTON_RDDATA ||
       field->type == PROP_BUTTON_SHELLDATA ||
       field->type == PROP_BUTTON_LIMITS ||
       field->type == PROP_BUTTON_SCDATA ||
       field->type == PROP_BUTTON_CPDATA ||
       field->type == PROP_BUTTON_CPAXIS) {
        widget = gtk_button_new_with_label("...");
        gtk_widget_set_hexpand(widget, TRUE);
        ctx->widgetType = PROP_WIDGET_BUTTON;
        g_signal_connect(widget, "clicked",
                         G_CALLBACK(propHostButtonClicked), ctx);
    } else if(field->type == PROP_COLOR) {
        widget = propCreateColorWidget(ctx);
    } else if(field->type == PROP_BOOL) {
        GtkStringList *strings = gtk_string_list_new(NULL);
        gtk_string_list_append(strings, stringValueTable[BOOLEAN_FALSE]);
        gtk_string_list_append(strings, stringValueTable[BOOLEAN_TRUE]);
        widget = gtk_drop_down_new(G_LIST_MODEL(strings), NULL);
        gtk_widget_set_hexpand(widget, TRUE);
        ctx->widgetType = PROP_WIDGET_DROPDOWN;
        ctx->updating = True;
        gtk_drop_down_set_selected(GTK_DROP_DOWN(widget),
            *(Boolean *)ctx->ptr ? 1u : 0u);
        ctx->updating = False;
        g_signal_connect(widget, "notify::selected",
                         G_CALLBACK(propBoolChanged), ctx);
    } else if(field->type == PROP_ENUM) {
        GtkStringList *strings = gtk_string_list_new(NULL);
        int i;
        for(i = 0; i < field->enumCount; i++) {
            int val = field->enumVals[i];
            const char *s = stringValueTable[val];
            gtk_string_list_append(strings, s ? s : "");
        }
        /* gtk_drop_down_new() takes ownership of the model (transfer full). */
        widget = gtk_drop_down_new(G_LIST_MODEL(strings), NULL);
        gtk_widget_set_hexpand(widget, TRUE);
        ctx->widgetType = PROP_WIDGET_DROPDOWN;
        if(propFormatValue(ctx, buf, sizeof(buf), &enumIdx)) {
            ctx->updating = True;
            gtk_drop_down_set_selected(GTK_DROP_DOWN(widget),
                                       (guint)enumIdx);
            ctx->updating = False;
        }
        g_signal_connect(widget, "notify::selected",
                         G_CALLBACK(propDropDownChanged), ctx);
    } else {
        widget = gtk_entry_new();
        gtk_widget_set_hexpand(widget, TRUE);
        ctx->widgetType = PROP_WIDGET_ENTRY;
        if(propFormatValue(ctx, buf, sizeof(buf), NULL)) {
            gtk_editable_set_text(GTK_EDITABLE(widget), buf);
        }
        g_signal_connect(widget, "activate",
                         G_CALLBACK(propEntryCommit), ctx);
    }
    if(ctx->compositeFile) {
        g_signal_connect(widget, "activate",
                         G_CALLBACK(propCompositeFileActivate), ctx);
    }
    ctx->widget = widget;
    if(ctx->widgetType != PROP_WIDGET_BUTTON) {
        focus = gtk_event_controller_focus_new();
        g_signal_connect(focus, "enter", G_CALLBACK(propFocusEnter), ctx);
        g_signal_connect(focus, "leave", G_CALLBACK(propFocusLeave), ctx);
        gtk_widget_add_controller(widget, focus);
    }
    gtk_grid_attach(GTK_GRID(grid), widget, 1, *row, 1, 1);
    (*row)++;
    g_ptr_array_add(propContexts, ctx);
    g_object_set_data_full(G_OBJECT(widget), "medm-prop-ctx", ctx,
                           propCtxFree);
    return ctx;
}

static void propAppend(GArray *fields, const MedmPropField *arr, int count)
{
    if(count > 0) {
        g_array_append_vals(fields, arr, (guint)count);
    }
}

static void propBuildFields(DlElement *el, GArray *fields)
{
    if(el->type == DL_Display) {
        propAppend(fields, displayFields, ARRAY_LEN(displayFields));
        return;
    }
    propAppend(fields, objectFields, ARRAY_LEN(objectFields));
    switch(el->type) {
    case DL_Rectangle:
    case DL_Oval:
        propAppend(fields, shapeFields, ARRAY_LEN(shapeFields));
        break;
    case DL_Polyline:
    case DL_Line:
        propAppend(fields, polylineFields, ARRAY_LEN(polylineFields));
        break;
    case DL_Polygon:
        propAppend(fields, shapeFields, ARRAY_LEN(shapeFields));
        break;
    case DL_Arc:
        propAppend(fields, arcFields, ARRAY_LEN(arcFields));
        break;
    case DL_Text:
        propAppend(fields, textFields, ARRAY_LEN(textFields));
        break;
    case DL_Image:
        propAppend(fields, imageFields, ARRAY_LEN(imageFields));
        break;
    case DL_Composite:
        propAppend(fields, compositeFields, ARRAY_LEN(compositeFields));
        break;
    case DL_ChoiceButton:
        propAppend(fields, choiceButtonFields,
                   ARRAY_LEN(choiceButtonFields));
        break;
    case DL_Menu:
        propAppend(fields, menuFields, ARRAY_LEN(menuFields));
        break;
    case DL_MessageButton:
        propAppend(fields, messageButtonFields,
                   ARRAY_LEN(messageButtonFields));
        break;
    case DL_Valuator:
        propAppend(fields, valuatorFields, ARRAY_LEN(valuatorFields));
        break;
    case DL_WheelSwitch:
        propAppend(fields, wheelSwitchFields,
                   ARRAY_LEN(wheelSwitchFields));
        break;
    case DL_TextEntry:
        propAppend(fields, textEntryFields,
                   ARRAY_LEN(textEntryFields));
        break;
    case DL_Meter:
        propAppend(fields, meterFields, ARRAY_LEN(meterFields));
        break;
    case DL_TextUpdate:
        propAppend(fields, textUpdateFields, ARRAY_LEN(textUpdateFields));
        break;
    case DL_Bar:
        propAppend(fields, barFields, ARRAY_LEN(barFields));
        break;
    case DL_Byte:
        propAppend(fields, byteFields, ARRAY_LEN(byteFields));
        break;
    case DL_Indicator:
        propAppend(fields, indicatorFields, ARRAY_LEN(indicatorFields));
        break;
    case DL_RelatedDisplay:
        propAppend(fields, relatedDisplayFields,
                   ARRAY_LEN(relatedDisplayFields));
        break;
    case DL_ShellCommand:
        propAppend(fields, shellCommandFields,
                   ARRAY_LEN(shellCommandFields));
        break;
    case DL_StripChart:
        propAppend(fields, stripChartFields, ARRAY_LEN(stripChartFields));
        break;
    case DL_CartesianPlot:
        propAppend(fields, cartesianPlotFields,
                   ARRAY_LEN(cartesianPlotFields));
        break;
    default:
        break;
    }
}

static void resourceClearContent(void)
{
    if(resourceScroll) gtk_scrolled_window_set_child(
        GTK_SCROLLED_WINDOW(resourceScroll), NULL);
    /* Old property widgets may still be referenced during unparent/finalize;
       their contexts are freed by the widget data destroy notify. */
    if(propContexts) g_ptr_array_set_size(propContexts, 0);
}

static void resourceRebuild(DisplayInfo *di, DlElement *el)
{
    GtkWidget *box, *grid, *header;
    GArray *fields;
    char *markup;
    int row = 0, count, i;

    if(!resourceScroll) return;
    resourceClearContent();
    lastResourceDisplay = di;
    lastResourceElement = el;
    lastResourceCount = di ? medmGtkGetSelectionCount(di) : 0;

    box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_margin_start(box, 8);
    gtk_widget_set_margin_end(box, 8);
    gtk_widget_set_margin_top(box, 8);
    gtk_widget_set_margin_bottom(box, 8);

    if(!di) {
        header = gtk_label_new("No display selected");
        gtk_widget_set_halign(header, GTK_ALIGN_START);
        gtk_box_append(GTK_BOX(box), header);
        gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(resourceScroll), box);
        return;
    }
    count = medmGtkGetSelectionCount(di);
    if(count != 1 || !el) {
        char msg[64];
        if(count <= 0) strcpy(msg, "No object selected");
        else snprintf(msg, sizeof(msg), "%d objects selected", count);
        header = gtk_label_new(msg);
        gtk_widget_set_halign(header, GTK_ALIGN_START);
        gtk_box_append(GTK_BOX(box), header);
        gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(resourceScroll), box);
        return;
    }
    if(el->type == DL_Display &&
       medmGtkSyncDisplayPosition(di)) {
        medmMarkDisplayBeingEdited(di);
    }
    medmSyncGlobalBundleFromElement(el);

    markup = g_strdup_printf("<b>%s</b>", elementType(el->type));
    header = gtk_label_new(NULL);
    gtk_label_set_markup(GTK_LABEL(header), markup);
    g_free(markup);
    gtk_widget_set_halign(header, GTK_ALIGN_START);
    gtk_box_append(GTK_BOX(box), header);

    grid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(grid), 4);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 6);
    gtk_widget_set_hexpand(grid, TRUE);
    gtk_box_append(GTK_BOX(box), grid);

    fields = g_array_new(FALSE, FALSE, sizeof(MedmPropField));
    if(fields) {
        propBuildFields(el, fields);
        for(i = 0; i < (int)fields->len; i++) {
            MedmPropField *f = &g_array_index(fields, MedmPropField, i);
            propAddField(grid, &row, di, el, f);
        }
        g_array_free(fields, TRUE);
    }
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(resourceScroll), box);
}

static gboolean resourcePalettePoll(gpointer data)
{
    DisplayInfo *di = currentDisplayInfo;
    DlElement *el = di ? medmGtkGetSelectedElement(di) : NULL;
    int count = di ? medmGtkGetSelectionCount(di) : 0;
    Boolean changed;

    UNREFERENCED(data);
    if(globalDisplayListTraversalMode != DL_EDIT) {
        return G_SOURCE_CONTINUE;
    }
    if(di && el && el->type == DL_Display &&
       medmGtkSyncDisplayPosition(di)) {
        medmMarkDisplayBeingEdited(di);
        medmResourcePaletteRefresh();
    }
    changed = (di != lastResourceDisplay || el != lastResourceElement ||
               count != lastResourceCount);
    if(!changed) {
        return G_SOURCE_CONTINUE;
    }
    lastResourceDisplay = di;
    lastResourceElement = el;
    lastResourceCount = count;
    if(count > 0) {
        /* Resource Palette is created/shown when a widget is activated
           (selected), as original setResourcePaletteEntries() does. */
        if(!resourceWindow) {
            medmResourcePaletteCreateWindow();
        } else {
            resourceRebuild(di, el);
            if(!gtk_widget_get_visible(GTK_WIDGET(resourceWindow))) {
                gtk_window_present(GTK_WINDOW(resourceWindow));
            }
        }
    } else if(resourceWindow) {
        resourceRebuild(di, NULL);
    }
    /* Do not refresh field text while the user may be editing it.
     * Values are refreshed explicitly from canvas edits instead. */
    return G_SOURCE_CONTINUE;
}

void medmResourcePaletteStartPoll(void)
{
    if(!resourcePollSource) {
        resourcePollSource = g_timeout_add(120, resourcePalettePoll, NULL);
    }
}

static gboolean resourceWindowCloseRequest(GtkWindow *window, gpointer data)
{
    UNREFERENCED(window);
    UNREFERENCED(data);
    resourceClearContent();
    resourceScroll = NULL;
    return FALSE; /* allow window to close */
}

void medmResourcePaletteHideWindow(void)
{
    if(resourceWindow) {
        gtk_widget_set_visible(GTK_WIDGET(resourceWindow), FALSE);
    }
}

void medmResourcePaletteRefresh(void)
{
    guint i;

    if(!resourceWindow || !propContexts) return;
    for(i = 0; i < propContexts->len; i++) {
        propRefreshWidget((MedmPropCtx *)g_ptr_array_index(propContexts, i));
    }
}

void medmResourcePaletteCreateWindow(void)
{
    GtkWidget *win;

    if(globalDisplayListTraversalMode != DL_EDIT) return;
    if(resourceWindow) {
        gtk_window_present(GTK_WINDOW(resourceWindow));
        return;
    }
    win = medmGtkCreateUtilityWindow("Resource Palette");
    resourceWindow = win;
    g_object_add_weak_pointer(G_OBJECT(win), (gpointer *)&resourceWindow);
    if(!resourceCssProvider) {
        GdkDisplay *display = gtk_widget_get_display(win);
        resourceCssProvider = gtk_css_provider_new();
        medmCssProviderLoadFromString(resourceCssProvider,
            "button.medm-color-swatch {"
            " padding: 0; margin: 0;"
            " min-width: 0; min-height: 0;"
            " border-radius: 0;"
            "}"
            "button.medm-color-swatch > box { padding: 0; }");
        if(display) {
            gtk_style_context_add_provider_for_display(display,
                GTK_STYLE_PROVIDER(resourceCssProvider),
                GTK_STYLE_PROVIDER_PRIORITY_USER);
        }
    }
    gtk_window_set_default_size(GTK_WINDOW(win), 375, 515);
    gtk_window_set_resizable(GTK_WINDOW(win), TRUE);

    if(!propContexts) propContexts = g_ptr_array_new();
    resourceScroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(resourceScroll),
        GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_window_set_child(GTK_WINDOW(win), resourceScroll);
    g_signal_connect(win, "close-request",
                     G_CALLBACK(resourceWindowCloseRequest), NULL);
    resourceRebuild(currentDisplayInfo,
                    currentDisplayInfo ?
                        medmGtkGetSelectedElement(currentDisplayInfo) : NULL);
    if(!resourcePollSource) {
        resourcePollSource = g_timeout_add(120, resourcePalettePoll, NULL);
    }
    lastResourceDisplay = currentDisplayInfo;
    lastResourceElement = currentDisplayInfo ?
        medmGtkGetSelectedElement(currentDisplayInfo) : NULL;
    lastResourceCount = currentDisplayInfo ?
        medmGtkGetSelectionCount(currentDisplayInfo) : 0;
    gtk_window_present(GTK_WINDOW(win));
}

/* ------------------------------------------------------------------ */
/* Resource bundle defaults and value access                          */
/* ------------------------------------------------------------------ */

void initializeGlobalResourceBundle()
{
  DisplayInfo *cdi = currentDisplayInfo;
  int i;

  globalResourceBundle.x = 0;
  globalResourceBundle.y = 0;
  globalResourceBundle.width = 10;
  globalResourceBundle.height = 10;
  globalResourceBundle.sbit = 15;
  globalResourceBundle.ebit = 0;
  globalResourceBundle.rdLabel[0] = '\0';
  globalResourceBundle.rdVisual = RD_MENU;
  globalResourceBundle.title[0] = '\0';
  globalResourceBundle.xlabel[0] = '\0';
  globalResourceBundle.ylabel[0] = '\0';
  globalResourceBundle.y2label[0] = '\0';
  globalResourceBundle.y3label[0] = '\0';
  globalResourceBundle.y4label[0] = '\0';
  globalResourceBundle.wsFormat[0] = '\0';

  if (cdi)
    {
      globalResourceBundle.clr = cdi->drawingAreaForegroundColor;
      globalResourceBundle.bclr = cdi->drawingAreaBackgroundColor;
    }
  else
    {
      globalResourceBundle.clr = 14; /* black */
      globalResourceBundle.bclr = 4; /* grey  */
    }
  globalResourceBundle.begin = 0;
  globalResourceBundle.path = 64 * 90; /* arc in first quadrant */
  globalResourceBundle.align = HORIZ_LEFT;
  globalResourceBundle.format = MEDM_DECIMAL;
  globalResourceBundle.label = LABEL_NONE;
  globalResourceBundle.direction = RIGHT;
  globalResourceBundle.clrmod = STATIC;
  globalResourceBundle.fillmod = FROM_EDGE;
  globalResourceBundle.style = SOLID;
  globalResourceBundle.fill = F_SOLID;
  globalResourceBundle.lineWidth = 0;
  globalResourceBundle.dPrecision = 1.;
  globalResourceBundle.vis = V_STATIC;
  globalResourceBundle.visCalc[0] = '\0';
  globalResourceBundle.chan[0][0] = '\0';
  globalResourceBundle.chan[1][0] = '\0';
  globalResourceBundle.chan[2][0] = '\0';
  globalResourceBundle.chan[3][0] = '\0';
  globalResourceBundle.data_clr = 0;
  globalResourceBundle.dis = 10;
  globalResourceBundle.xyangle = 45;
  globalResourceBundle.zangle = 45;
  globalResourceBundle.period = 60.0;
  globalResourceBundle.units = SECONDS;
  globalResourceBundle.cStyle = POINT_PLOT;
  globalResourceBundle.erase_oldest = ERASE_OLDEST_OFF;
  globalResourceBundle.countPvName[0] = '\0';
  globalResourceBundle.stacking = ROW;
  globalResourceBundle.imageType = NO_IMAGE;
  globalResourceBundle.name[0] = '\0';
  globalResourceBundle.textix[0] = '\0';
  globalResourceBundle.messageLabel[0] = '\0';
  globalResourceBundle.press_msg[0] = '\0';
  globalResourceBundle.release_msg[0] = '\0';
  globalResourceBundle.imageName[0] = '\0';
  globalResourceBundle.imageCalc[0] = '\0';
  globalResourceBundle.compositeName[0] = '\0';
  globalResourceBundle.compositeFile[0] = '\0';
  globalResourceBundle.data[0] = '\0';
  globalResourceBundle.cmap[0] = '\0';
  for (i = 0; i < MAX_RELATED_DISPLAYS; i++)
    {
      globalResourceBundle.rdData[i].label[0] = '\0';
      globalResourceBundle.rdData[i].name[0] = '\0';
      globalResourceBundle.rdData[i].args[0] = '\0';
      globalResourceBundle.rdData[i].mode = ADD_NEW_DISPLAY;
    }
  for (i = 0; i < MAX_SHELL_COMMANDS; i++)
    {
      globalResourceBundle.cmdData[i].label[0] = '\0';
      globalResourceBundle.cmdData[i].command[0] = '\0';
      globalResourceBundle.cmdData[i].args[0] = '\0';
    }
  for (i = 0; i < MAX_TRACES; i++)
    {
      globalResourceBundle.cpData[i].xdata[0] = '\0';
      globalResourceBundle.cpData[i].ydata[0] = '\0';
      globalResourceBundle.cpData[i].data_clr = 0;
      if (i)
        {
          globalResourceBundle.cpData[i].yaxis = 1;
          globalResourceBundle.cpData[i].yside = 1;
        }
      else
        {
          globalResourceBundle.cpData[i].yaxis = 0;
          globalResourceBundle.cpData[i].yside = 0;
        }
    }
  for (i = 0; i < MAX_PENS; i++)
    {
      globalResourceBundle.scData[i].chan[0] = '\0';
      globalResourceBundle.scData[i].clr = 0;
      limitsAttributeInit(&globalResourceBundle.scData[i].limits);
    }
  plotAxisDefinitionInit(&(globalResourceBundle.axis[X_AXIS_ELEMENT]));
  globalResourceBundle.axis[Y1_AXIS_ELEMENT] = globalResourceBundle.axis[X_AXIS_ELEMENT];
  globalResourceBundle.axis[Y2_AXIS_ELEMENT] = globalResourceBundle.axis[X_AXIS_ELEMENT];
  globalResourceBundle.axis[Y3_AXIS_ELEMENT] = globalResourceBundle.axis[X_AXIS_ELEMENT];
  globalResourceBundle.axis[Y4_AXIS_ELEMENT] = globalResourceBundle.axis[X_AXIS_ELEMENT];
  globalResourceBundle.trigger[0] = '\0';
  globalResourceBundle.erase[0] = '\0';
  globalResourceBundle.eraseMode = ERASE_IF_NOT_ZERO;
  limitsAttributeInit(&globalResourceBundle.limits);
}

void medmGetValues(ResourceBundle *pRB, ...)
{
  va_list ap;
  int arg;
  va_start(ap, pRB);
  arg = va_arg(ap, int);
  while (arg >= 0)
    {
      switch (arg)
        {
        case X_RC:
          {
            int *pvalue = va_arg(ap, int *);
            *pvalue = pRB->x;
            break;
          }
        case Y_RC:
          {
            int *pvalue = va_arg(ap, int *);
            *pvalue = pRB->y;
            break;
          }
        case WIDTH_RC:
          {
            unsigned int *pvalue = va_arg(ap, unsigned int *);
            *pvalue = pRB->width;
            break;
          }
        case HEIGHT_RC:
          {
            unsigned int *pvalue = va_arg(ap, unsigned int *);
            *pvalue = pRB->height;
            break;
          }
        case RDBK_RC:
          {
            char *pvalue = va_arg(ap, char *);
            strcpy(pvalue, pRB->chan[0]);
            break;
          }
        case CTRL_RC:
          {
            char *pvalue = va_arg(ap, char *);
            strcpy(pvalue, pRB->chan[0]);
            break;
          }
        case LIMITS_RC:
          {
            DlLimits *plimits = va_arg(ap, DlLimits *);
            *plimits = pRB->limits;
            break;
          }
        case TITLE_RC:
          {
            char *pvalue = va_arg(ap, char *);
            strcpy(pvalue, pRB->title);
            break;
          }
        case XLABEL_RC:
          {
            char *pvalue = va_arg(ap, char *);
            strcpy(pvalue, pRB->xlabel);
            break;
          }
        case YLABEL_RC:
          {
            char *pvalue = va_arg(ap, char *);
            strcpy(pvalue, pRB->ylabel);
            break;
          }
        case Y2LABEL_RC:
          {
            char *pvalue = va_arg(ap, char *);
            strcpy(pvalue, pRB->y2label);
            break;
          }
        case Y3LABEL_RC:
          {
            char *pvalue = va_arg(ap, char *);
            strcpy(pvalue, pRB->y3label);
            break;
          }
        case Y4LABEL_RC:
          {
            char *pvalue = va_arg(ap, char *);
            strcpy(pvalue, pRB->y4label);
            break;
          }
        case CLR_RC:
          {
            int *pvalue = va_arg(ap, int *);
            *pvalue = pRB->clr;
            break;
          }
        case BCLR_RC:
          {
            int *pvalue = va_arg(ap, int *);
            *pvalue = pRB->bclr;
            break;
          }
        case BEGIN_RC:
          {
            int *pvalue = va_arg(ap, int *);
            *pvalue = pRB->begin;
            break;
          }
        case PATH_RC:
          {
            int *pvalue = va_arg(ap, int *);
            *pvalue = pRB->path;
            break;
          }
        case ALIGN_RC:
          {
            TextAlign *pvalue = va_arg(ap, TextAlign *);
            *pvalue = pRB->align;
            break;
          }
        case FORMAT_RC:
          {
            TextFormat *pvalue = va_arg(ap, TextFormat *);
            *pvalue = pRB->format;
            break;
          }
        case LABEL_RC:
          {
            LabelType *pvalue = va_arg(ap, LabelType *);
            *pvalue = pRB->label;
            break;
          }
        case DIRECTION_RC:
          {
            Direction *pvalue = va_arg(ap, Direction *);
            *pvalue = pRB->direction;
            break;
          }
        case FILLMOD_RC:
          {
            FillMode *pvalue = va_arg(ap, FillMode *);
            *pvalue = pRB->fillmod;
            break;
          }
        case STYLE_RC:
          {
            EdgeStyle *pvalue = va_arg(ap, EdgeStyle *);
            *pvalue = pRB->style;
            break;
          }
        case FILL_RC:
          {
            FillStyle *pvalue = va_arg(ap, FillStyle *);
            *pvalue = pRB->fill;
            break;
          }
        case CLRMOD_RC:
          {
            ColorMode *pvalue = va_arg(ap, ColorMode *);
            *pvalue = pRB->clrmod;
            break;
          }
        case VIS_RC:
          {
            VisibilityMode *pvalue = va_arg(ap, VisibilityMode *);
            *pvalue = pRB->vis;
            break;
          }
        case VIS_CALC_RC:
          {
            char *pvalue = va_arg(ap, char *);
            strcpy(pvalue, pRB->visCalc);
            break;
          }
        case CHAN_A_RC:
          {
            char *pvalue = va_arg(ap, char *);
            strcpy(pvalue, pRB->chan[0]);
            break;
          }
        case CHAN_B_RC:
          {
            char *pvalue = va_arg(ap, char *);
            strcpy(pvalue, pRB->chan[1]);
            break;
          }
        case CHAN_C_RC:
          {
            char *pvalue = va_arg(ap, char *);
            strcpy(pvalue, pRB->chan[2]);
            break;
          }
        case CHAN_D_RC:
          {
            char *pvalue = va_arg(ap, char *);
            strcpy(pvalue, pRB->chan[3]);
            break;
          }
        case DATA_CLR_RC:
          {
            int *pvalue = va_arg(ap, int *);
            *pvalue = pRB->data_clr;
            break;
          }
        case DIS_RC:
          {
            int *pvalue = va_arg(ap, int *);
            *pvalue = pRB->dis;
            break;
          }
        case XYANGLE_RC:
          {
            int *pvalue = va_arg(ap, int *);
            *pvalue = pRB->xyangle;
            break;
          }
        case ZANGLE_RC:
          {
            int *pvalue = va_arg(ap, int *);
            *pvalue = pRB->zangle;
            break;
          }
        case PERIOD_RC:
          {
            double *pvalue = va_arg(ap, double *);
            *pvalue = pRB->period;
            break;
          }
        case UNITS_RC:
          {
            TimeUnits *pvalue = va_arg(ap, TimeUnits *);
            *pvalue = pRB->units;
            break;
          }
        case CSTYLE_RC:
          {
            CartesianPlotStyle *pvalue = va_arg(ap, CartesianPlotStyle *);
            *pvalue = pRB->cStyle;
            break;
          }
        case ERASE_OLDEST_RC:
          {
            EraseOldest *pvalue = va_arg(ap, EraseOldest *);
            *pvalue = pRB->erase_oldest;
            break;
          }
        case COUNT_RC:
          {
            char *pvalue = va_arg(ap, char *);
            strcpy(pvalue, pRB->countPvName);
            break;
          }
        case STACKING_RC:
          {
            Stacking *pvalue = va_arg(ap, Stacking *);
            *pvalue = pRB->stacking;
            break;
          }
        case IMAGE_TYPE_RC:
          {
            ImageType *pvalue = va_arg(ap, ImageType *);
            *pvalue = pRB->imageType;
            break;
          }
        case TEXTIX_RC:
          {
            char *pvalue = va_arg(ap, char *);
            strcpy(pvalue, pRB->textix);
            break;
          }
        case MSG_LABEL_RC:
          {
            char *pvalue = va_arg(ap, char *);
            strcpy(pvalue, pRB->messageLabel);
            break;
          }
        case PRESS_MSG_RC:
          {
            char *pvalue = va_arg(ap, char *);
            strcpy(pvalue, pRB->press_msg);
            break;
          }
        case RELEASE_MSG_RC:
          {
            char *pvalue = va_arg(ap, char *);
            strcpy(pvalue, pRB->release_msg);
            break;
          }
        case IMAGE_NAME_RC:
          {
            char *pvalue = va_arg(ap, char *);
            strcpy(pvalue, pRB->imageName);
            break;
          }
        case IMAGE_CALC_RC:
          {
            char *pvalue = va_arg(ap, char *);
            strcpy(pvalue, pRB->imageCalc);
            break;
          }
        case DATA_RC:
          {
            char *pvalue = va_arg(ap, char *);
            strcpy(pvalue, pRB->data);
            break;
          }
        case CMAP_RC:
          {
            char *pvalue = va_arg(ap, char *);
            strcpy(pvalue, pRB->cmap);
            break;
          }
        case COMPOSITE_FILE_RC:
          {
            char *pvalue = va_arg(ap, char *);
            strcpy(pvalue, pRB->compositeFile);
            break;
          }
        case NAME_RC:
          {
            char *pvalue = va_arg(ap, char *);
            strcpy(pvalue, pRB->name);
            break;
          }
        case LINEWIDTH_RC:
          {
            int *pvalue = va_arg(ap, int *);
            *pvalue = pRB->lineWidth;
            break;
          }
        case PRECISION_RC:
          {
            double *pvalue = va_arg(ap, double *);
            *pvalue = pRB->dPrecision;
            break;
          }
        case SBIT_RC:
          {
            int *pvalue = va_arg(ap, int *);
            *pvalue = pRB->sbit;
            break;
          }
        case EBIT_RC:
          {
            int *pvalue = va_arg(ap, int *);
            *pvalue = pRB->ebit;
            break;
          }
        case RD_LABEL_RC:
          {
            char *pvalue = va_arg(ap, char *);
            strcpy(pvalue, pRB->rdLabel);
            break;
          }
        case RD_VISUAL_RC:
          {
            relatedDisplayVisual_t *pvalue = va_arg(ap, relatedDisplayVisual_t *);
            *pvalue = pRB->rdVisual;
            break;
          }
        case WS_FORMAT_RC:
          {
            char *pvalue = va_arg(ap, char *);
            strcpy(pvalue, pRB->wsFormat);
            break;
          }
        case RDDATA_RC:
          {
            DlRelatedDisplayEntry *pDisplay = va_arg(ap, DlRelatedDisplayEntry *);
            int i;
            for (i = 0; i < MAX_RELATED_DISPLAYS; i++)
              {
                strcpy(pDisplay[i].label, pRB->rdData[i].label);
                strcpy(pDisplay[i].name, pRB->rdData[i].name);
                strcpy(pDisplay[i].args, pRB->rdData[i].args);
                pDisplay[i].mode = pRB->rdData[i].mode;
              }
            break;
          }
        case CPDATA_RC:
          {
            DlTrace *ptrace = va_arg(ap, DlTrace *);
            int i;
            for (i = 0; i < MAX_TRACES; i++)
              {
                strcpy(ptrace[i].xdata, pRB->cpData[i].xdata);
                strcpy(ptrace[i].ydata, pRB->cpData[i].ydata);
                ptrace[i].data_clr = pRB->cpData[i].data_clr;
                ptrace[i].yaxis = pRB->cpData[i].yaxis;
                ptrace[i].yside = pRB->cpData[i].yside;
              }
            break;
          }
        case SCDATA_RC:
          {
            DlPen *pPen = va_arg(ap, DlPen *);
            int i;
            for (i = 0; i < MAX_PENS; i++)
              {
                strcpy(pPen[i].chan, pRB->scData[i].chan);
                pPen[i].clr = pRB->scData[i].clr;
                pPen[i].limits = pRB->scData[i].limits;
              }
            break;
          }
        case SHELLDATA_RC:
          {
            DlShellCommandEntry *pCommand = va_arg(ap, DlShellCommandEntry *);
            int i;
            for (i = 0; i < MAX_SHELL_COMMANDS; i++)
              {
                strcpy(pCommand[i].label, pRB->cmdData[i].label);
                strcpy(pCommand[i].command, pRB->cmdData[i].command);
                strcpy(pCommand[i].args, pRB->cmdData[i].args);
              }
            break;
          }
        case CPAXIS_RC:
          {
            DlPlotAxisDefinition *paxis = va_arg(ap, DlPlotAxisDefinition *);
            paxis[X_AXIS_ELEMENT] = pRB->axis[X_AXIS_ELEMENT];
            paxis[Y1_AXIS_ELEMENT] = pRB->axis[Y1_AXIS_ELEMENT];
            paxis[Y2_AXIS_ELEMENT] = pRB->axis[Y2_AXIS_ELEMENT];
            paxis[Y3_AXIS_ELEMENT] = pRB->axis[Y3_AXIS_ELEMENT];
            paxis[Y4_AXIS_ELEMENT] = pRB->axis[Y4_AXIS_ELEMENT];
            break;
          }
        case TRIGGER_RC:
          {
            char *pvalue = va_arg(ap, char *);
            strcpy(pvalue, pRB->trigger);
            break;
          }
        case ERASE_RC:
          {
            char *pvalue = va_arg(ap, char *);
            strcpy(pvalue, pRB->erase);
            break;
          }
        case ERASE_MODE_RC:
          {
            eraseMode_t *pvalue = va_arg(ap, eraseMode_t *);
            *pvalue = pRB->eraseMode;
            break;
          }
        case GRID_SPACING_RC:
          {
            int *pvalue = va_arg(ap, int *);
            *pvalue = pRB->gridSpacing;
            break;
          }
        case GRID_ON_RC:
          {
            Boolean *pvalue = va_arg(ap, Boolean *);
            *pvalue = pRB->gridOn;
            break;
          }
        case GRID_SNAP_RC:
          {
            Boolean *pvalue = va_arg(ap, Boolean *);
            *pvalue = pRB->snapToGrid;
            break;
          }
        default:
          break;
        }
      arg = va_arg(ap, int);
    }
  va_end(ap);
  return;
}
