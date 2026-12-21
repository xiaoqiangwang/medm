/*************************************************************************\
 * GTK4/Cairo Cartesian Plot object (port of medmCartesianPlot.c).
 *
 * The ADL parser/writer, generic Cp* plot abstraction, CA data acquisition,
 * trace style handling and axis range logic follow the original MEDM code.
 * Drawing is performed on the shared Cairo canvas with the SciPlot-derived
 * Cairo backend in medmSciPlotGtk.c.
\*************************************************************************/

#include "medm.h"
#include <ctype.h>
#include <math.h>
#include <stdint.h>
#include "medmPlotGtk.h"

#define CP_DEFAULT_CLR 4     /* grey */
#define USECOUNTPV 1
#define NAN_SUBSTITUTE 0.0
#define SAFEFLOAT(x) (medmSafeFloat(x))

char *cpTimeFormatString[NUM_CP_TIME_FORMAT] = {
    "%H:%M:%S",
    "%H:%M",
    "%H:00",
    "%b %d, %Y",
    "%b %d",
    "%b %d %H:00",
    "%a %H:00"
};

static MedmCartesianPlot *executeTimeCartesianPlotPcp = NULL;

/* ------------------------------------------------------------------ */
/* Prototypes                                                         */
/* ------------------------------------------------------------------ */
static void cartesianPlotCreateRunTimeInstance(DisplayInfo *, DlElement *);
static void cartesianPlotUpdateGraphicalInfoCb(XtPointer cd);
static void cartesianPlotUpdateScreenFirstTime(XtPointer cd);
static void cartesianPlotUpdateValueCb(XtPointer cd);
static Boolean cartesianPlotResetPlot(MedmCartesianPlot *pcp);
static void cartesianPlotUpdateTrace(XtPointer cd, Boolean updateLastPoint);
static void cartesianPlotDrawElement(DisplayInfo *displayInfo,
                                     DlElement *dlElement, cairo_t *cr);
static void cartesianPlotCleanup(DlElement *dlElement);
static void cartesianPlotDestroy(DisplayInfo *displayInfo,
                                 DlElement *dlElement);
static gboolean cartesianPlotScanTimerCb(gpointer data);
static DlDispatchTable cartesianPlotDlDispatchTable;

static float medmSafeFloat(double x)
{
    static int nerrs = 0;
    static int ierrs = 0;
    static int print = 1;
    if(isnan(x)) {
        if(print) {
            if(nerrs < 25) {
                nerrs++;
                medmPostMsg(0, "CartesianPlot: Value is NaN, using %g\n",
                            NAN_SUBSTITUTE);
                if(nerrs >= 25) {
                    medmPrintf(0, "\nCartesianPlot: Suppressing further NaN "
                               "error messages\n");
                    print = 0;
                }
            }
        }
        return NAN_SUBSTITUTE;
    } else {
        if(x >= FLT_MAX || x < -FLT_MAX) {
            if(print) {
                if(ierrs < 25) {
                    ierrs++;
                    medmPostMsg(0, "CartesianPlot: Value is Inf, skipping "
                                "point.\n");
                    if(ierrs >= 25) {
                        medmPrintf(0, "\nCartesianPlot: Suppressing further "
                                   "Inf error messages\n");
                        print = 0;
                    }
                }
            }
            return -FLT_MAX;
        }
        return (float)x;
    }
}

/* ------------------------------------------------------------------ */
/* ADL create/parse/write and resource methods                        */
/* ------------------------------------------------------------------ */
DlElement *createDlCartesianPlot(DlElement *p)
{
    DlCartesianPlot *dlCartesianPlot;
    DlElement *dlElement;
    int traceNumber;

    dlCartesianPlot = (DlCartesianPlot *)malloc(sizeof(DlCartesianPlot));
    if(!dlCartesianPlot) return 0;
    if(p) {
        *dlCartesianPlot = *p->structure.cartesianPlot;
    } else {
        objectAttributeInit(&(dlCartesianPlot->object));
        plotcomAttributeInit(&(dlCartesianPlot->plotcom));
        dlCartesianPlot->count = 1;
        dlCartesianPlot->style = POINT_PLOT;
        dlCartesianPlot->erase_oldest = ERASE_OLDEST_OFF;
        for(traceNumber = 0; traceNumber < MAX_TRACES; traceNumber++) {
            traceAttributeInit(&(dlCartesianPlot->trace[traceNumber]));
            if(traceNumber == 0) {
                dlCartesianPlot->trace[traceNumber].yaxis = 0;
                dlCartesianPlot->trace[traceNumber].yside = 0;
            }
        }
        plotAxisDefinitionInit(&(dlCartesianPlot->axis[X_AXIS_ELEMENT]));
        plotAxisDefinitionInit(&(dlCartesianPlot->axis[Y1_AXIS_ELEMENT]));
        plotAxisDefinitionInit(&(dlCartesianPlot->axis[Y2_AXIS_ELEMENT]));
        plotAxisDefinitionInit(&(dlCartesianPlot->axis[Y3_AXIS_ELEMENT]));
        plotAxisDefinitionInit(&(dlCartesianPlot->axis[Y4_AXIS_ELEMENT]));
        dlCartesianPlot->trigger[0] = '\0';
        dlCartesianPlot->erase[0] = '\0';
        dlCartesianPlot->countPvName[0] = '\0';
        dlCartesianPlot->eraseMode = ERASE_IF_NOT_ZERO;
    }
    if(!(dlElement = createDlElement(DL_CartesianPlot,
                                     (XtPointer)dlCartesianPlot,
                                     &cartesianPlotDlDispatchTable))) {
        free(dlCartesianPlot);
    }
    return dlElement;
}

DlElement *parseCartesianPlot(DisplayInfo *displayInfo)
{
    char token[MAX_TOKEN_LENGTH];
    TOKEN tokenType;
    int nestingLevel = 0;
    DlCartesianPlot *dlCartesianPlot;
    DlElement *dlElement = createDlCartesianPlot(NULL);
    int traceNumber;

    if(!dlElement) return 0;
    dlCartesianPlot = dlElement->structure.cartesianPlot;
    do {
        switch((tokenType = getToken(displayInfo, token))) {
        case T_WORD:
            if(!strcmp(token, "object"))
                parseObject(displayInfo, &(dlCartesianPlot->object));
            else if(!strcmp(token, "plotcom"))
                parsePlotcom(displayInfo, &(dlCartesianPlot->plotcom));
            else if(!strcmp(token, "count")) {
                getToken(displayInfo, token);
                getToken(displayInfo, token);
                dlCartesianPlot->count = atoi(token);
                strcpy(dlCartesianPlot->countPvName, token);
            } else if(!strcmp(token, "style")) {
                getToken(displayInfo, token);
                getToken(displayInfo, token);
                if(!strcmp(token, "point plot") || !strcmp(token, "point"))
                    dlCartesianPlot->style = POINT_PLOT;
                else if(!strcmp(token, "line plot") || !strcmp(token, "line"))
                    dlCartesianPlot->style = LINE_PLOT;
                else if(!strcmp(token, "step"))
                    dlCartesianPlot->style = STEP_PLOT;
                else if(!strcmp(token, "fill under") ||
                        !strcmp(token, "fill-under"))
                    dlCartesianPlot->style = FILL_UNDER_PLOT;
            } else if(!strcmp(token, "erase_oldest")) {
                getToken(displayInfo, token);
                getToken(displayInfo, token);
                if(!strcmp(token, "on") || !strcmp(token, "plot last n pts"))
                    dlCartesianPlot->erase_oldest = ERASE_OLDEST_ON;
                else if(!strcmp(token, "off") ||
                        !strcmp(token, "plot n pts & stop"))
                    dlCartesianPlot->erase_oldest = ERASE_OLDEST_OFF;
            } else if(!strncmp(token, "trace", 5)) {
                traceNumber = MIN(token[6] - '0', MAX_TRACES - 1);
                if(traceNumber < 0) traceNumber = 0;
                if(traceNumber == 0) {
                    dlCartesianPlot->trace[traceNumber].yaxis = 0;
                    dlCartesianPlot->trace[traceNumber].yside = 0;
                }
                parseTrace(displayInfo,
                           &(dlCartesianPlot->trace[traceNumber]));
                {
                    int i;
                    for(i = 0; i < traceNumber; i++) {
                        if(dlCartesianPlot->trace[traceNumber].yaxis ==
                           dlCartesianPlot->trace[i].yaxis) {
                            dlCartesianPlot->trace[traceNumber].yside =
                                dlCartesianPlot->trace[i].yside;
                            break;
                        }
                    }
                }
            } else if(!strcmp(token, "x_axis")) {
                parsePlotAxisDefinition(displayInfo,
                                        &(dlCartesianPlot->axis[X_AXIS_ELEMENT]));
            } else if(!strcmp(token, "y1_axis")) {
                parsePlotAxisDefinition(displayInfo,
                                        &(dlCartesianPlot->axis[Y1_AXIS_ELEMENT]));
            } else if(!strcmp(token, "y2_axis")) {
                parsePlotAxisDefinition(displayInfo,
                                        &(dlCartesianPlot->axis[Y2_AXIS_ELEMENT]));
            } else if(!strcmp(token, "y3_axis")) {
                parsePlotAxisDefinition(displayInfo,
                                        &(dlCartesianPlot->axis[Y3_AXIS_ELEMENT]));
            } else if(!strcmp(token, "y4_axis")) {
                parsePlotAxisDefinition(displayInfo,
                                        &(dlCartesianPlot->axis[Y4_AXIS_ELEMENT]));
            } else if(!strcmp(token, "trigger")) {
                getToken(displayInfo, token);
                getToken(displayInfo, token);
                strcpy(dlCartesianPlot->trigger, token);
            } else if(!strcmp(token, "erase")) {
                getToken(displayInfo, token);
                getToken(displayInfo, token);
                strcpy(dlCartesianPlot->erase, token);
            } else if(!strcmp(token, "countPvName")) {
                getToken(displayInfo, token);
                getToken(displayInfo, token);
                dlCartesianPlot->count = atoi(token);
                strcpy(dlCartesianPlot->countPvName, token);
            } else if(!strcmp(token, "eraseMode")) {
                getToken(displayInfo, token);
                getToken(displayInfo, token);
                if(!strcmp(token, "if not zero"))
                    dlCartesianPlot->eraseMode = ERASE_IF_NOT_ZERO;
                else if(!strcmp(token, "if zero"))
                    dlCartesianPlot->eraseMode = ERASE_IF_ZERO;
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
    } while((tokenType != T_RIGHT_BRACE) && (nestingLevel > 0) &&
            (tokenType != T_EOF));
    return dlElement;
}

void writeDlCartesianPlot(FILE *stream, DlElement *dlElement, int level)
{
    int i;
    char indent[16];
    DlCartesianPlot *dlCartesianPlot = dlElement->structure.cartesianPlot;

    for(i = 0; i < level; i++) indent[i] = '\t';
    indent[i] = '\0';

    fprintf(stream, "\n%s\"cartesian plot\" {", indent);
    writeDlObject(stream, &(dlCartesianPlot->object), level + 1);
    writeDlPlotcom(stream, &(dlCartesianPlot->plotcom), level + 1);
    if(dlCartesianPlot->style != POINT_PLOT)
        fprintf(stream, "\n%s\tstyle=\"%s\"", indent,
                stringValueTable[dlCartesianPlot->style]);
    if(dlCartesianPlot->erase_oldest != ERASE_OLDEST_OFF)
        fprintf(stream, "\n%s\terase_oldest=\"%s\"", indent,
                stringValueTable[dlCartesianPlot->erase_oldest]);
    if(dlCartesianPlot->count != 1)
        fprintf(stream, "\n%s\tcount=\"%s\"", indent,
                dlCartesianPlot->countPvName);
    for(i = 0; i < MAX_TRACES; i++)
        writeDlTrace(stream, &(dlCartesianPlot->trace[i]), i, level + 1);
    writeDlPlotAxisDefinition(stream,
                              &(dlCartesianPlot->axis[X_AXIS_ELEMENT]),
                              X_AXIS_ELEMENT, level + 1);
    writeDlPlotAxisDefinition(stream,
                              &(dlCartesianPlot->axis[Y1_AXIS_ELEMENT]),
                              Y1_AXIS_ELEMENT, level + 1);
    writeDlPlotAxisDefinition(stream,
                              &(dlCartesianPlot->axis[Y2_AXIS_ELEMENT]),
                              Y2_AXIS_ELEMENT, level + 1);
    writeDlPlotAxisDefinition(stream,
                              &(dlCartesianPlot->axis[Y3_AXIS_ELEMENT]),
                              Y3_AXIS_ELEMENT, level + 1);
    writeDlPlotAxisDefinition(stream,
                              &(dlCartesianPlot->axis[Y4_AXIS_ELEMENT]),
                              Y4_AXIS_ELEMENT, level + 1);
    if(dlCartesianPlot->trigger[0] != '\0')
        fprintf(stream, "\n%s\ttrigger=\"%s\"", indent,
                dlCartesianPlot->trigger);
    if(dlCartesianPlot->erase[0] != '\0')
        fprintf(stream, "\n%s\terase=\"%s\"", indent, dlCartesianPlot->erase);
    if(dlCartesianPlot->countPvName[0] != '\0')
        fprintf(stream, "\n%s\tcountPvName=\"%s\"", indent,
                dlCartesianPlot->countPvName);
    if(dlCartesianPlot->eraseMode != ERASE_IF_NOT_ZERO)
        fprintf(stream, "\n%s\teraseMode=\"%s\"", indent,
                stringValueTable[dlCartesianPlot->eraseMode]);
    fprintf(stream, "\n%s}", indent);
}

static void cartesianPlotInheritValues(ResourceBundle *pRCB, DlElement *p)
{
    DlCartesianPlot *dlCartesianPlot = p->structure.cartesianPlot;
    medmGetValues(pRCB,
                  CLR_RC, &(dlCartesianPlot->plotcom.clr),
                  BCLR_RC, &(dlCartesianPlot->plotcom.bclr),
                  -1);
}

static void cartesianPlotGetValues(ResourceBundle *pRCB, DlElement *p)
{
    DlCartesianPlot *dlCartesianPlot = p->structure.cartesianPlot;
    medmGetValues(pRCB,
                  X_RC, &(dlCartesianPlot->object.x),
                  Y_RC, &(dlCartesianPlot->object.y),
                  WIDTH_RC, &(dlCartesianPlot->object.width),
                  HEIGHT_RC, &(dlCartesianPlot->object.height),
                  TITLE_RC, &(dlCartesianPlot->plotcom.title),
                  XLABEL_RC, &(dlCartesianPlot->plotcom.xlabel),
                  YLABEL_RC, &(dlCartesianPlot->plotcom.ylabel),
                  Y2LABEL_RC, &(dlCartesianPlot->plotcom.y2label),
                  Y3LABEL_RC, &(dlCartesianPlot->plotcom.y3label),
                  Y4LABEL_RC, &(dlCartesianPlot->plotcom.y4label),
                  CLR_RC, &(dlCartesianPlot->plotcom.clr),
                  BCLR_RC, &(dlCartesianPlot->plotcom.bclr),
                  COUNT_RC, &(dlCartesianPlot->countPvName),
                  CSTYLE_RC, &(dlCartesianPlot->style),
                  ERASE_OLDEST_RC, &(dlCartesianPlot->erase_oldest),
                  CPDATA_RC, &(dlCartesianPlot->trace),
                  CPAXIS_RC, &(dlCartesianPlot->axis),
                  TRIGGER_RC, &(dlCartesianPlot->trigger),
                  ERASE_RC, &(dlCartesianPlot->erase),
                  ERASE_MODE_RC, &(dlCartesianPlot->eraseMode),
                  -1);
}

static void cartesianPlotSetBackgroundColor(ResourceBundle *pRCB, DlElement *p)
{
    DlCartesianPlot *dlCartesianPlot = p->structure.cartesianPlot;
    medmGetValues(pRCB, BCLR_RC, &(dlCartesianPlot->plotcom.bclr), -1);
}

static void cartesianPlotSetForegroundColor(ResourceBundle *pRCB, DlElement *p)
{
    DlCartesianPlot *dlCartesianPlot = p->structure.cartesianPlot;
    medmGetValues(pRCB, CLR_RC, &(dlCartesianPlot->plotcom.clr), -1);
}

static DlDispatchTable cartesianPlotDlDispatchTable = {
    createDlCartesianPlot,
    cartesianPlotDestroy,
    executeDlCartesianPlot,
    hideDlCartesianPlot,
    writeDlCartesianPlot,
    NULL,
    cartesianPlotGetValues,
    cartesianPlotInheritValues,
    cartesianPlotSetBackgroundColor,
    cartesianPlotSetForegroundColor,
    genericMove,
    genericScale,
    genericOrient,
    NULL,
    cartesianPlotCleanup,
    cartesianPlotDrawElement
};

/* ------------------------------------------------------------------ */
/* Runtime instance and lifecycle                                     */
/* ------------------------------------------------------------------ */
static void cartesianPlotCreateRunTimeInstance(DisplayInfo *displayInfo,
                                               DlElement *dlElement)
{
    MedmCartesianPlot *pcp;
    int i, validTraces;
    int nTracesY1, nTracesY2, nTracesY3, nTracesY4;
    DlCartesianPlot *dlCartesianPlot = dlElement->structure.cartesianPlot;

    if(dlElement->data) {
        pcp = (MedmCartesianPlot *)dlElement->data;
    } else {
        pcp = (MedmCartesianPlot *)calloc(1, sizeof(MedmCartesianPlot));
        if(!pcp) {
            medmPrintf(1, "\ncartesianPlotCreateRunTimeInstance: "
                       "Memory allocation error\n");
            return;
        }
        dlElement->data = pcp;
        pcp->dlElement = dlElement;
        pcp->displayInfo = displayInfo;
        pcp->eraseMode = dlCartesianPlot->eraseMode;
        for(i = 0; i < MAX_TRACES; i++) {
            pcp->xyTrace[i].cartesianPlot = pcp;
            pcp->xyTrace[i].hcp = NULL;
        }

        validTraces = 0;
        nTracesY1 = nTracesY2 = nTracesY3 = nTracesY4 = 0;
        for(i = 0; i < MAX_TRACES; i++) {
            Boolean validTrace = False;
            XYTrace *pt = &pcp->xyTrace[validTraces];
            pt->cartesianPlot = pcp;
            pt->recordX = NULL;
            pt->recordY = NULL;
            pt->hcp = NULL;
            pt->trace = 0;
            if(dlCartesianPlot->trace[i].xdata[0] != '\0') {
                if(dlCartesianPlot->count == 0)
                    pt->recordX = medmAllocateRecordDynamicArrays(
                        dlCartesianPlot->trace[i].xdata,
                        cartesianPlotUpdateScreenFirstTime,
                        cartesianPlotUpdateGraphicalInfoCb,
                        (XtPointer)pt);
                else
                    pt->recordX = medmAllocateRecord(
                        dlCartesianPlot->trace[i].xdata,
                        cartesianPlotUpdateScreenFirstTime,
                        cartesianPlotUpdateGraphicalInfoCb,
                        (XtPointer)pt);
                validTrace = True;
            }
            if(dlCartesianPlot->trace[i].ydata[0] != '\0') {
                if(dlCartesianPlot->count == 0)
                    pt->recordY = medmAllocateRecordDynamicArrays(
                        dlCartesianPlot->trace[i].ydata,
                        cartesianPlotUpdateScreenFirstTime,
                        cartesianPlotUpdateGraphicalInfoCb,
                        (XtPointer)pt);
                else
                    pt->recordY = medmAllocateRecord(
                        dlCartesianPlot->trace[i].ydata,
                        cartesianPlotUpdateScreenFirstTime,
                        cartesianPlotUpdateGraphicalInfoCb,
                        (XtPointer)pt);
                validTrace = True;
            }
            if(validTrace) {
                if(dlCartesianPlot->trace[i].yaxis == 0) nTracesY1++;
                else if(dlCartesianPlot->trace[i].yaxis == 1) nTracesY2++;
                else if(dlCartesianPlot->trace[i].yaxis == 2) nTracesY3++;
                else if(dlCartesianPlot->trace[i].yaxis == 3) nTracesY4++;
                else {
                    fprintf(stderr, "Invalid yaxis\n");
                    exit(1);
                }
                validTraces++;
            }
        }
        if(validTraces == 0) {
            validTraces = 1;
            pcp->xyTrace[0].cartesianPlot = pcp;
            pcp->xyTrace[0].recordX = medmAllocateRecord(" ",
                cartesianPlotUpdateScreenFirstTime,
                cartesianPlotUpdateGraphicalInfoCb,
                (XtPointer)&(pcp->xyTrace[0]));
            pcp->xyTrace[0].recordY = NULL;
        }
        pcp->nTraces = validTraces;
        pcp->nTracesY1 = nTracesY1;
        pcp->nTracesY2 = nTracesY2;
        pcp->nTracesY3 = nTracesY3;
        pcp->nTracesY4 = nTracesY4;

        if((dlCartesianPlot->erase[0] != '\0') && (validTraces > 0)) {
            pcp->eraseCh.recordX = medmAllocateRecord(dlCartesianPlot->erase,
                cartesianPlotUpdateScreenFirstTime,
                cartesianPlotUpdateGraphicalInfoCb,
                (XtPointer)&(pcp->eraseCh));
            pcp->eraseCh.cartesianPlot = pcp;
        } else {
            pcp->eraseCh.recordX = NULL;
        }
        if((dlCartesianPlot->trigger[0] != '\0') && (validTraces > 0)) {
            pcp->triggerCh.recordX = medmAllocateRecord(
                dlCartesianPlot->trigger,
                cartesianPlotUpdateScreenFirstTime,
                cartesianPlotUpdateGraphicalInfoCb,
                (XtPointer)&(pcp->triggerCh));
            pcp->triggerCh.cartesianPlot = pcp;
        } else {
            pcp->triggerCh.recordX = NULL;
        }
        if((dlCartesianPlot->countPvName[0] != '\0') && (validTraces > 0)) {
            if(isdigit((unsigned char)dlCartesianPlot->countPvName[0])) {
                dlCartesianPlot->count = atoi(dlCartesianPlot->countPvName);
                pcp->countCh.recordX = NULL;
            } else {
                pcp->countCh.recordX = medmAllocateRecord(
                    dlCartesianPlot->countPvName,
                    cartesianPlotUpdateScreenFirstTime,
                    cartesianPlotUpdateGraphicalInfoCb,
                    (XtPointer)&(pcp->countCh));
                pcp->countCh.cartesianPlot = pcp;
            }
        } else {
            pcp->countCh.recordX = NULL;
        }
        if(pcp->eraseCh.recordX) pcp->eraseCh.cartesianPlot = pcp;
        if(pcp->triggerCh.recordX) pcp->triggerCh.cartesianPlot = pcp;
        if(pcp->countCh.recordX) pcp->countCh.cartesianPlot = pcp;

        pcp->plot = medmPlotCreate(displayInfo, dlCartesianPlot, pcp);
    }

    if(!pcp->plot) {
        pcp->plot = medmPlotCreate(displayInfo, dlCartesianPlot, pcp);
    }
    if(pcp->plot) medmPlotSetDisplayInfo(pcp->plot, displayInfo);
}

static void cartesianPlotCleanup(DlElement *dlElement)
{
    MedmCartesianPlot *pcp;
    int i;

    if(!dlElement) return;
    pcp = (MedmCartesianPlot *)dlElement->data;
    if(pcp) {
        if(pcp->scanTimerId) {
            medmRemoveSource(pcp->scanTimerId);
            pcp->scanTimerId = 0;
        }
        if(executeTimeCartesianPlotPcp == pcp)
            executeTimeCartesianPlotPcp = NULL;
        for(i = 0; i < pcp->nTraces; i++) {
            if(pcp->xyTrace[i].recordX)
                medmDestroyRecord(pcp->xyTrace[i].recordX);
            if(pcp->xyTrace[i].recordY)
                medmDestroyRecord(pcp->xyTrace[i].recordY);
        }
        if(pcp->eraseCh.recordX)
            medmDestroyRecord(pcp->eraseCh.recordX);
        if(pcp->triggerCh.recordX)
            medmDestroyRecord(pcp->triggerCh.recordX);
        if(pcp->countCh.recordX)
            medmDestroyRecord(pcp->countCh.recordX);
        if(pcp->hcp1) CpDataDestroy(pcp->hcp1);
        if(pcp->hcp2) CpDataDestroy(pcp->hcp2);
        if(pcp->hcp3) CpDataDestroy(pcp->hcp3);
        if(pcp->hcp4) CpDataDestroy(pcp->hcp4);
        if(pcp->plot) medmPlotDestroy(pcp->plot);
        pcp->dlElement = NULL;
        dlElement->data = NULL;
        free(pcp);
    }
    dlElement->widget = NULL;
}

static void cartesianPlotDestroy(DisplayInfo *displayInfo, DlElement *dlElement)
{
    if(!dlElement) return;
    cartesianPlotCleanup(dlElement);
    if(dlElement->structure.cartesianPlot) {
        free((char *)dlElement->structure.cartesianPlot);
    }
    destroyDlElement(displayInfo, dlElement);
}

void executeDlCartesianPlot(DisplayInfo *displayInfo, DlElement *dlElement)
{
    if(!displayInfo || !dlElement || dlElement->hidden) return;

    if(displayInfo->traversalMode == DL_EXECUTE) {
        if(dlElement->data) {
            MedmCartesianPlot *pcp = (MedmCartesianPlot *)dlElement->data;
            pcp->displayInfo = displayInfo;
            if(pcp->plot) medmPlotSetDisplayInfo(pcp->plot, displayInfo);
        } else {
            cartesianPlotCreateRunTimeInstance(displayInfo, dlElement);
        }
        dlElement->updateType = DYNAMIC_GRAPHIC;
    } else {
        cartesianPlotCleanup(dlElement);
        dlElement->updateType = STATIC_GRAPHIC;
    }
    medmRequestRedraw(displayInfo);
}

void hideDlCartesianPlot(DisplayInfo *displayInfo, DlElement *dlElement)
{
    hideWidgetElement(displayInfo, dlElement);
}

static void cartesianPlotUpdateTrace(XtPointer cd, Boolean updateLastPoint)
{
    Record *pr = (Record *)cd;
    XYTrace *pt = (XYTrace *)pr->clientData;
    MedmCartesianPlot *pcp = pt->cartesianPlot;
    MedmPlot *plot;
    DlCartesianPlot *dlCartesianPlot;
    int pointsUsed, j;
    int count;

    if(!pcp) return;
    plot = pcp->plot;
    dlCartesianPlot = pcp->dlElement->structure.cartesianPlot;
    switch(pt->type) {
    case CP_XYScalar:
        count = dlCartesianPlot->count;
#if USECOUNTPV
        if(pcp->countCh.recordX != NULL) {
            int chCount = (int)(pcp->countCh.recordX->value + .5);
            count = (chCount > 0) ? chCount : 0;
        }
#endif
        if(count <= 0 || !updateLastPoint) break;
        pointsUsed = CpDataGetPointsUsed(pt->hcp, pt->trace);
        if(pointsUsed < count) {
            CpDataSetXElement(pt->hcp, pt->trace, pointsUsed,
                              SAFEFLOAT(pt->recordX->value));
            CpDataSetYElement(pt->hcp, pt->trace, pointsUsed,
                              SAFEFLOAT(pt->recordY->value));
            CpDataSetPointsUsed(plot, pt->hcp, pt->trace, ++pointsUsed);
        } else if(dlCartesianPlot->erase_oldest == ERASE_OLDEST_ON) {
            for(j = 1; j < count; j++) {
                CpDataSetXElement(pt->hcp, pt->trace, j - 1,
                    CpDataGetXElement(pt->hcp, pt->trace, j));
                CpDataSetYElement(pt->hcp, pt->trace, j - 1,
                    CpDataGetYElement(pt->hcp, pt->trace, j));
            }
            CpDataSetXElement(pt->hcp, pt->trace, j - 1,
                              SAFEFLOAT(pt->recordX->value));
            CpDataSetYElement(pt->hcp, pt->trace, j - 1,
                              SAFEFLOAT(pt->recordY->value));
        }
        break;

    case CP_XScalar:
        count = dlCartesianPlot->count;
#if USECOUNTPV
        if(pcp->countCh.recordX != NULL) {
            int chCount = (int)(pcp->countCh.recordX->value + .5);
            count = (chCount > 0) ? chCount : 0;
        }
#endif
        if(count <= 0 || !updateLastPoint) break;
        pointsUsed = CpDataGetPointsUsed(pt->hcp, pt->trace);
        if(pointsUsed < count) {
            CpDataSetXElement(pt->hcp, pt->trace, pointsUsed,
                              SAFEFLOAT(pt->recordX->value));
            CpDataSetYElement(pt->hcp, pt->trace, pointsUsed, (float)pointsUsed);
            CpDataSetPointsUsed(plot, pt->hcp, pt->trace, ++pointsUsed);
        } else if(dlCartesianPlot->erase_oldest == ERASE_OLDEST_ON) {
            for(j = 1; j < count; j++) {
                CpDataSetXElement(pt->hcp, pt->trace, j - 1,
                    CpDataGetXElement(pt->hcp, pt->trace, j));
                CpDataSetYElement(pt->hcp, pt->trace, j - 1, (float)(j - 1));
            }
            CpDataSetXElement(pt->hcp, pt->trace, j - 1,
                              SAFEFLOAT(pt->recordX->value));
            CpDataSetYElement(pt->hcp, pt->trace, j - 1, (float)(j - 1));
        }
        break;

    case CP_XVector:
        count = pt->recordX->elementCount;
#if USECOUNTPV
        if(pcp->countCh.recordX != 0) {
            int chCount = (int)(pcp->countCh.recordX->value + .5);
            if(chCount > 0 && chCount < count) count = chCount;
        }
#endif
        if(dlCartesianPlot->count == 0)
            count = pt->recordX->currentCount;
        pointsUsed = MAX(count, 0);
        CpDataSetPointsUsed(plot, pt->hcp, pt->trace, pointsUsed);
        switch(pt->recordX->dataType) {
        case DBF_STRING:
            for(j = 0; j < count; j++) {
                CpDataSetXElement(pt->hcp, pt->trace, j, 0.0);
                CpDataSetYElement(pt->hcp, pt->trace, j, (float)j);
            }
            break;
        case DBF_INT: {
            short *a = (short *)pt->recordX->array;
            for(j = 0; j < count; j++) {
                CpDataSetXElement(pt->hcp, pt->trace, j, (float)a[j]);
                CpDataSetYElement(pt->hcp, pt->trace, j, (float)j);
            }
            break;
        }
        case DBF_FLOAT: {
            float *a = (float *)pt->recordX->array;
            for(j = 0; j < count; j++) {
                CpDataSetXElement(pt->hcp, pt->trace, j, SAFEFLOAT(a[j]));
                CpDataSetYElement(pt->hcp, pt->trace, j, (float)j);
            }
            break;
        }
        case DBF_ENUM: {
            unsigned short *a = (unsigned short *)pt->recordX->array;
            for(j = 0; j < count; j++) {
                CpDataSetXElement(pt->hcp, pt->trace, j, (float)a[j]);
                CpDataSetYElement(pt->hcp, pt->trace, j, (float)j);
            }
            break;
        }
        case DBF_CHAR: {
            unsigned char *a = (unsigned char *)pt->recordX->array;
            for(j = 0; j < count; j++) {
                CpDataSetXElement(pt->hcp, pt->trace, j, (float)a[j]);
                CpDataSetYElement(pt->hcp, pt->trace, j, (float)j);
            }
            break;
        }
        case DBF_LONG: {
            dbr_long_t *a = (dbr_long_t *)pt->recordX->array;
            for(j = 0; j < count; j++) {
                CpDataSetXElement(pt->hcp, pt->trace, j, (float)a[j]);
                CpDataSetYElement(pt->hcp, pt->trace, j, (float)j);
            }
            break;
        }
        case DBF_DOUBLE: {
            double *a = (double *)pt->recordX->array;
            for(j = 0; j < count; j++) {
                CpDataSetXElement(pt->hcp, pt->trace, j, SAFEFLOAT(a[j]));
                CpDataSetYElement(pt->hcp, pt->trace, j, (float)j);
            }
            break;
        }
        }
        break;

    case CP_YScalar:
        count = dlCartesianPlot->count;
#if USECOUNTPV
        if(pcp->countCh.recordX != 0) {
            int chCount = (int)(pcp->countCh.recordX->value + .5);
            count = (chCount > 0) ? chCount : 0;
        }
#endif
        if(count <= 0 || !updateLastPoint) break;
        pointsUsed = CpDataGetPointsUsed(pt->hcp, pt->trace);
        if(pointsUsed < count) {
            if(pointsUsed == 0 && pcp->timeScale) {
                CpSetTimeBase(plot,
                    timeOffset + (time_t)pt->recordY->time.secPastEpoch);
                pcp->startTime = pt->recordY->time;
            }
            if(pcp->timeScale)
                CpDataSetXElement(pt->hcp, pt->trace, pointsUsed,
                    (double)(pt->recordY->time.secPastEpoch +
                             1e-9 * pt->recordY->time.nsec));
            else
                CpDataSetXElement(pt->hcp, pt->trace, pointsUsed,
                                  (float)pointsUsed);
            CpDataSetYElement(pt->hcp, pt->trace, pointsUsed,
                              (float)pt->recordY->value);
            pointsUsed++;
            CpDataSetPointsUsed(plot, pt->hcp, pt->trace, pointsUsed);
        } else if(dlCartesianPlot->erase_oldest == ERASE_OLDEST_ON) {
            if(pcp->timeScale) {
                for(j = 1; j < count; j++) {
                    CpDataSetXElement(pt->hcp, pt->trace, j - 1,
                        CpDataGetXElement(pt->hcp, pt->trace, j));
                    CpDataSetYElement(pt->hcp, pt->trace, j - 1,
                        CpDataGetYElement(pt->hcp, pt->trace, j));
                }
                CpDataSetXElement(pt->hcp, pt->trace, j - 1,
                    (double)(pt->recordY->time.secPastEpoch +
                             1e-9 * pt->recordY->time.nsec));
                CpDataSetYElement(pt->hcp, pt->trace, j - 1,
                                  (float)pt->recordY->value);
            } else {
                for(j = 1; j < count; j++) {
                    CpDataSetYElement(pt->hcp, pt->trace, j - 1,
                        CpDataGetYElement(pt->hcp, pt->trace, j));
                }
                CpDataSetYElement(pt->hcp, pt->trace, j - 1,
                                  (float)pt->recordY->value);
            }
        }
        break;

    case CP_YVector:
        count = pt->recordY->elementCount;
#if USECOUNTPV
        if(pcp->countCh.recordX != 0) {
            int chCount = (int)(pcp->countCh.recordX->value + .5);
            if(chCount > 0 && chCount < count) count = chCount;
        }
#endif
        if(dlCartesianPlot->count == 0)
            count = pt->recordY->currentCount;
        if(pt->recordY->currentCount < 0) count = 0;
        pointsUsed = MAX(count, 0);
        CpDataSetPointsUsed(plot, pt->hcp, pt->trace, pointsUsed);
        switch(pt->recordY->dataType) {
        case DBF_STRING:
            for(j = 0; j < count; j++) {
                CpDataSetYElement(pt->hcp, pt->trace, j, 0.0);
                CpDataSetXElement(pt->hcp, pt->trace, j, (float)j);
            }
            break;
        case DBF_INT: {
            short *a = (short *)pt->recordY->array;
            for(j = 0; j < count; j++) {
                CpDataSetYElement(pt->hcp, pt->trace, j, (float)a[j]);
                CpDataSetXElement(pt->hcp, pt->trace, j, (float)j);
            }
            break;
        }
        case DBF_FLOAT: {
            float *a = (float *)pt->recordY->array;
            for(j = 0; j < count; j++) {
                CpDataSetYElement(pt->hcp, pt->trace, j, SAFEFLOAT(a[j]));
                CpDataSetXElement(pt->hcp, pt->trace, j, (float)j);
            }
            break;
        }
        case DBF_ENUM: {
            unsigned short *a = (unsigned short *)pt->recordY->array;
            for(j = 0; j < count; j++) {
                CpDataSetYElement(pt->hcp, pt->trace, j, (float)a[j]);
                CpDataSetXElement(pt->hcp, pt->trace, j, (float)j);
            }
            break;
        }
        case DBF_CHAR: {
            unsigned char *a = (unsigned char *)pt->recordY->array;
            for(j = 0; j < count; j++) {
                CpDataSetYElement(pt->hcp, pt->trace, j, (float)a[j]);
                CpDataSetXElement(pt->hcp, pt->trace, j, (float)j);
            }
            break;
        }
        case DBF_LONG: {
            dbr_long_t *a = (dbr_long_t *)pt->recordY->array;
            for(j = 0; j < count; j++) {
                CpDataSetYElement(pt->hcp, pt->trace, j, (float)a[j]);
                CpDataSetXElement(pt->hcp, pt->trace, j, (float)j);
            }
            break;
        }
        case DBF_DOUBLE: {
            double *a = (double *)pt->recordY->array;
            for(j = 0; j < count; j++) {
                CpDataSetYElement(pt->hcp, pt->trace, j, SAFEFLOAT(a[j]));
                CpDataSetXElement(pt->hcp, pt->trace, j, (float)j);
            }
            break;
        }
        }
        break;

    case CP_XVectorYScalar:
        count = pt->recordX->elementCount;
#if USECOUNTPV
        if(pcp->countCh.recordX != 0) {
            int chCount = (int)(pcp->countCh.recordX->value + .5);
            if(chCount > 0 && chCount < count) count = chCount;
        }
#endif
        if(dlCartesianPlot->count == 0)
            count = pt->recordX->currentCount;
        pointsUsed = MAX(count, 0);
        CpDataSetPointsUsed(plot, pt->hcp, pt->trace, pointsUsed);
        if(pr == pt->recordX) {
            switch(pt->recordX->dataType) {
            case DBF_STRING:
                for(j = 0; j < count; j++)
                    CpDataSetXElement(pt->hcp, pt->trace, j, 0.0);
                break;
            case DBF_INT: {
                short *a = (short *)pt->recordX->array;
                for(j = 0; j < count; j++)
                    CpDataSetXElement(pt->hcp, pt->trace, j, (float)a[j]);
                break;
            }
            case DBF_FLOAT: {
                float *a = (float *)pt->recordX->array;
                for(j = 0; j < count; j++)
                    CpDataSetXElement(pt->hcp, pt->trace, j, SAFEFLOAT(a[j]));
                break;
            }
            case DBF_ENUM: {
                unsigned short *a = (unsigned short *)pt->recordX->array;
                for(j = 0; j < count; j++)
                    CpDataSetXElement(pt->hcp, pt->trace, j, (float)a[j]);
                break;
            }
            case DBF_CHAR: {
                unsigned char *a = (unsigned char *)pt->recordX->array;
                for(j = 0; j < count; j++)
                    CpDataSetXElement(pt->hcp, pt->trace, j, (float)a[j]);
                break;
            }
            case DBF_LONG: {
                dbr_long_t *a = (dbr_long_t *)pt->recordX->array;
                for(j = 0; j < count; j++)
                    CpDataSetXElement(pt->hcp, pt->trace, j, (float)a[j]);
                break;
            }
            case DBF_DOUBLE: {
                double *a = (double *)pt->recordX->array;
                for(j = 0; j < count; j++)
                    CpDataSetXElement(pt->hcp, pt->trace, j, SAFEFLOAT(a[j]));
                break;
            }
            }
        } else if(pr == pt->recordY) {
            for(j = 0; j < count; j++)
                CpDataSetYElement(pt->hcp, pt->trace, j,
                                  SAFEFLOAT(pt->recordY->value));
        }
        break;

    case CP_YVectorXScalar:
        count = pt->recordY->elementCount;
#if USECOUNTPV
        if(pcp->countCh.recordX != 0) {
            int chCount = (int)(pcp->countCh.recordX->value + .5);
            if(chCount > 0 && chCount < count) count = chCount;
        }
#endif
        if(dlCartesianPlot->count == 0)
            count = pt->recordY->currentCount;
        pointsUsed = MAX(count, 0);
        CpDataSetPointsUsed(plot, pt->hcp, pt->trace, pointsUsed);
        if(pr == pt->recordY) {
            switch(pt->recordY->dataType) {
            case DBF_STRING:
                for(j = 0; j < count; j++)
                    CpDataSetYElement(pt->hcp, pt->trace, j, 0.0);
                break;
            case DBF_INT: {
                short *a = (short *)pt->recordY->array;
                for(j = 0; j < count; j++)
                    CpDataSetYElement(pt->hcp, pt->trace, j, (float)a[j]);
                break;
            }
            case DBF_FLOAT: {
                float *a = (float *)pt->recordY->array;
                for(j = 0; j < count; j++)
                    CpDataSetYElement(pt->hcp, pt->trace, j, SAFEFLOAT(a[j]));
                break;
            }
            case DBF_ENUM: {
                unsigned short *a = (unsigned short *)pt->recordY->array;
                for(j = 0; j < count; j++)
                    CpDataSetYElement(pt->hcp, pt->trace, j, (float)a[j]);
                break;
            }
            case DBF_CHAR: {
                unsigned char *a = (unsigned char *)pt->recordY->array;
                for(j = 0; j < count; j++)
                    CpDataSetYElement(pt->hcp, pt->trace, j, (float)a[j]);
                break;
            }
            case DBF_LONG: {
                dbr_long_t *a = (dbr_long_t *)pt->recordY->array;
                for(j = 0; j < count; j++)
                    CpDataSetYElement(pt->hcp, pt->trace, j, (float)a[j]);
                break;
            }
            case DBF_DOUBLE: {
                double *a = (double *)pt->recordY->array;
                for(j = 0; j < count; j++)
                    CpDataSetYElement(pt->hcp, pt->trace, j, SAFEFLOAT(a[j]));
                break;
            }
            }
        } else if(pr == pt->recordX) {
            for(j = 0; j < count; j++)
                CpDataSetXElement(pt->hcp, pt->trace, j,
                                  SAFEFLOAT(pt->recordX->value));
        }
        break;

    case CP_XYVector: {
        int dox;
        count = MIN(pt->recordX->elementCount, pt->recordY->elementCount);
#if USECOUNTPV
        if(pcp->countCh.recordX != 0) {
            int chCount = (int)(pcp->countCh.recordX->value + .5);
            if(chCount > 0 && chCount < count) count = chCount;
        }
#endif
        if(dlCartesianPlot->count == 0)
            count = MIN(pt->recordX->currentCount,
                        pt->recordY->currentCount);
        pointsUsed = MAX(count, 0);
        CpDataSetPointsUsed(plot, pt->hcp, pt->trace, pointsUsed);
        if(pr == pt->recordX) dox = 1;
        else if(pr == pt->recordY) dox = 0;
        else break;
        if(pcp->timeScale && pr == pt->recordX) {
            if(!pcp->startTime.nsec) {
                pcp->startTime.secPastEpoch = (int)pr->value;
                pcp->startTime.nsec = 1;
                CpSetTimeBase(plot,
                    timeOffset + pcp->startTime.secPastEpoch);
            }
            switch(pr->dataType) {
            case DBF_LONG: {
                dbr_long_t *a = (dbr_long_t *)pr->array;
                for(j = 0; j < count; j++) {
                    if(dox) CpDataSetXElement(pt->hcp, pt->trace, j,
                                              (double)a[j]);
                    else CpDataSetYElement(pt->hcp, pt->trace, j,
                                           (double)a[j]);
                }
                break;
            }
            case DBF_DOUBLE: {
                double *a = (double *)pr->array;
                for(j = 0; j < count; j++) {
                    if(dox) CpDataSetXElement(pt->hcp, pt->trace, j, a[j]);
                    else CpDataSetYElement(pt->hcp, pt->trace, j, a[j]);
                }
                break;
            }
            default:
                break;
            }
        } else {
            switch(pr->dataType) {
            case DBF_STRING:
                for(j = 0; j < count; j++) {
                    if(dox) CpDataSetXElement(pt->hcp, pt->trace, j, 0.0);
                    else CpDataSetYElement(pt->hcp, pt->trace, j, 0.0);
                }
                break;
            case DBF_INT: {
                short *a = (short *)pr->array;
                for(j = 0; j < count; j++) {
                    if(dox) CpDataSetXElement(pt->hcp, pt->trace, j, (float)a[j]);
                    else CpDataSetYElement(pt->hcp, pt->trace, j, (float)a[j]);
                }
                break;
            }
            case DBF_FLOAT: {
                float *a = (float *)pr->array;
                for(j = 0; j < count; j++) {
                    if(dox) CpDataSetXElement(pt->hcp, pt->trace, j, SAFEFLOAT(a[j]));
                    else CpDataSetYElement(pt->hcp, pt->trace, j, SAFEFLOAT(a[j]));
                }
                break;
            }
            case DBF_ENUM: {
                unsigned short *a = (unsigned short *)pr->array;
                for(j = 0; j < count; j++) {
                    if(dox) CpDataSetXElement(pt->hcp, pt->trace, j, (float)a[j]);
                    else CpDataSetYElement(pt->hcp, pt->trace, j, (float)a[j]);
                }
                break;
            }
            case DBF_CHAR: {
                unsigned char *a = (unsigned char *)pr->array;
                for(j = 0; j < count; j++) {
                    if(dox) CpDataSetXElement(pt->hcp, pt->trace, j, (float)a[j]);
                    else CpDataSetYElement(pt->hcp, pt->trace, j, (float)a[j]);
                }
                break;
            }
            case DBF_LONG: {
                dbr_long_t *a = (dbr_long_t *)pr->array;
                for(j = 0; j < count; j++) {
                    if(dox) CpDataSetXElement(pt->hcp, pt->trace, j, (float)a[j]);
                    else CpDataSetYElement(pt->hcp, pt->trace, j, (float)a[j]);
                }
                break;
            }
            case DBF_DOUBLE: {
                double *a = (double *)pr->array;
                for(j = 0; j < count; j++) {
                    if(dox) CpDataSetXElement(pt->hcp, pt->trace, j, SAFEFLOAT(a[j]));
                    else CpDataSetYElement(pt->hcp, pt->trace, j, SAFEFLOAT(a[j]));
                }
                break;
            }
            }
        }
        break;
    }
    default:
        medmPrintf(1, "\ncartesianPlotUpdateTrace: Unknown dataType\n");
    }
}

static void cartesianPlotSetAxisFromRange(MedmPlot *plot,
                                          DlPlotAxisDefinition *dlAxis,
                                          int cpAxis, XcVType chanMax,
                                          XcVType chanMin)
{
    if(dlAxis->rangeStyle == CHANNEL_RANGE) {
        CpSetAxisMaxMin(plot, cpAxis, chanMax, chanMin);
    } else if(dlAxis->rangeStyle == USER_SPECIFIED_RANGE) {
        char string[24];
        int k, iPrec;
        XcVType minF, maxF, tickF;
        minF.fval = dlAxis->minRange;
        maxF.fval = dlAxis->maxRange;
        tickF.fval = (float)((maxF.fval - minF.fval) / 4.0);
        sprintf(string, "%f", tickF.fval);
        k = (int)strlen(string) - 1;
        while(k >= 0 && string[k] == '0') k--;
        iPrec = k;
        while(k >= 0 && string[k] != '.') k--;
        iPrec = iPrec - k;
        CpSetAxisAll(plot, cpAxis, maxF, minF, tickF, tickF, iPrec);
    }
}

static Boolean cartesianPlotResetPlot(MedmCartesianPlot *pcp)
{
    MedmPlot *w;
    CpDataHandle hcp = NULL, hcpold = NULL, hcp1 = NULL, hcp2 = NULL,
        hcp3 = NULL, hcp4 = NULL, hcpold1 = NULL, hcpold2 = NULL,
        hcpold3 = NULL, hcpold4 = NULL;
    DlCartesianPlot *dlCartesianPlot;
    DisplayInfo *displayInfo;
    float minX, maxX, minY, maxY, minY2, maxY2, minY3, maxY3,
        minY4, maxY4;
    XcVType minXF, maxXF, minYF, maxYF, minY2F, maxY2F, minY3F,
        maxY3F, minY4F, maxY4F;
    int firstTime = 1, count = 0, nPoints = 0, nPointsOld = 0;
    int i, j;
    int iY1, iY2, iY3, iY4;
    int Yaxis, iYaxis, pointSize;

    if(!pcp) {
        medmPostMsg(1, "cartesianPlotResetPlot: Invalid plot");
        return False;
    }
    w = pcp->plot;
    dlCartesianPlot = pcp->dlElement->structure.cartesianPlot;
    displayInfo = pcp->displayInfo;
    if(!w) return False;

    if(pcp->hcp1) firstTime = 0;

    count = dlCartesianPlot->count;
#if USECOUNTPV
    if(pcp->countCh.recordX != 0) {
        int chCount = (int)(pcp->countCh.recordX->value + .5);
        count = (chCount > 0) ? chCount : 0;
    }
#endif
    nPoints = count;
    for(i = 0; i < pcp->nTraces; i++) {
        XYTrace *pt = &(pcp->xyTrace[i]);
        if(pt->recordX)
            nPoints = MAX(nPoints, (int)pt->recordX->elementCount);
        if(pt->recordY)
            nPoints = MAX(nPoints, (int)pt->recordY->elementCount);
    }
    if(nPoints < 1) nPoints = 1;

    if(!firstTime) {
        if(nPoints == nPointsOld) return firstTime;
        nPointsOld = pcp->nPoints;
        hcpold1 = pcp->hcp1;
        hcpold2 = pcp->hcp2;
        hcpold3 = pcp->hcp3;
        hcpold4 = pcp->hcp4;
    }

    CpDataDeleteCurves(w, hcpold1);
    CpDataDeleteCurves(w, hcpold2);
    CpDataDeleteCurves(w, hcpold3);
    CpDataDeleteCurves(w, hcpold4);

    pcp->nPoints = nPoints;
    hcp1 = hcp2 = hcp3 = hcp4 = NULL;
    if(pcp->nTracesY1 > 0) hcp1 = CpDataCreate(w, CP_GENERAL,
        pcp->nTracesY1, nPoints, CP_Y);
    if(pcp->nTracesY2 > 0) hcp2 = CpDataCreate(w, CP_GENERAL,
        pcp->nTracesY2, nPoints, CP_Y2);
    if(pcp->nTracesY3 > 0) hcp3 = CpDataCreate(w, CP_GENERAL,
        pcp->nTracesY3, nPoints, CP_Y3);
    if(pcp->nTracesY4 > 0) hcp4 = CpDataCreate(w, CP_GENERAL,
        pcp->nTracesY4, nPoints, CP_Y4);
    pcp->hcp1 = hcp1;
    pcp->hcp2 = hcp2;
    pcp->hcp3 = hcp3;
    pcp->hcp4 = hcp4;

    pointSize = MAX(2, dlCartesianPlot->object.height / 70);
    iY1 = iY2 = iY3 = iY4 = 0;
    for(i = 0; i < pcp->nTraces; i++) {
        XColor xColor;
        Yaxis = dlCartesianPlot->trace[i].yaxis;
        if(Yaxis == 0) { hcp = hcp1; iY1++; iYaxis = iY1; }
        else if(Yaxis == 1) { hcp = hcp2; iY2++; iYaxis = iY2; }
        else if(Yaxis == 2) { hcp = hcp3; iY3++; iYaxis = iY3; }
        else if(Yaxis == 3) { hcp = hcp4; iY4++; iYaxis = iY4; }
        else { hcp = NULL; iYaxis = 1; }
        xColor.pixel = (displayInfo && displayInfo->colormap) ?
            displayInfo->colormap[dlCartesianPlot->trace[i].data_clr] : 0;
        xColor.red = xColor.green = xColor.blue = 0;
        switch(dlCartesianPlot->style) {
        case POINT_PLOT:
            CpSetAxisStyle(w, hcp, i, CP_LINE_NONE, CP_LINE_NONE,
                xColor, pointSize, Yaxis, iYaxis - 1,
                dlCartesianPlot->trace[i].yside);
            break;
        case LINE_PLOT:
            CpSetAxisStyle(w, hcp, i, CP_LINE_SOLID, CP_LINE_NONE,
                xColor, pointSize, Yaxis, iYaxis - 1,
                dlCartesianPlot->trace[i].yside);
            break;
        case STEP_PLOT:
            CpSetAxisStyle(w, hcp, i, CP_LINE_STEP, CP_LINE_NONE,
                xColor, pointSize, Yaxis, iYaxis - 1,
                dlCartesianPlot->trace[i].yside);
            break;
        case FILL_UNDER_PLOT:
            CpSetAxisStyle(w, hcp, i, CP_LINE_SOLID, CP_LINE_SOLID,
                xColor, pointSize, Yaxis, iYaxis - 1,
                dlCartesianPlot->trace[i].yside);
            break;
        }
    }

    if(!firstTime) {
        for(i = 0; i < pcp->nTraces; i++) {
            XYTrace *pt = &(pcp->xyTrace[i]);
            int pointsUsed;
            if(pt->hcp == hcpold1) { hcp = pt->hcp = hcp1; hcpold = hcpold1; }
            else if(pt->hcp == hcpold2) { hcp = pt->hcp = hcp2; hcpold = hcpold2; }
            else if(pt->hcp == hcpold3) { hcp = pt->hcp = hcp3; hcpold = hcpold3; }
            else if(pt->hcp == hcpold4) { hcp = pt->hcp = hcp4; hcpold = hcpold4; }
            else {
                medmPrintf(1, "\ncartesianPlotResetPlot: "
                           "Invalid handle for trace %d\n", pt->trace);
                hcp = hcpold = NULL;
            }
            if(!hcp || !hcpold) continue;
            pointsUsed = CpDataGetPointsUsed(hcpold, pt->trace);
            if(pointsUsed > count) pointsUsed = count;
            CpDataSetPointsUsed(w, hcp, pt->trace, pointsUsed);
            for(j = 0; j < nPoints; j++) {
                if(j < nPointsOld) {
                    CpDataSetXElement(hcp, pt->trace, j,
                        CpDataGetXElement(hcpold, pt->trace, j));
                    CpDataSetYElement(hcp, pt->trace, j,
                        CpDataGetYElement(hcpold, pt->trace, j));
                } else {
                    CpDataSetXElement(hcp, pt->trace, j, 0.0);
                    CpDataSetYElement(hcp, pt->trace, j, 0.0);
                }
            }
            if(pt->type == CP_XVector || pt->type == CP_XScalar) {
                for(j = nPointsOld; j < nPoints; j++)
                    CpDataSetYElement(hcp, pt->trace, j, (float)j);
            } else if(pt->type == CP_YVector || pt->type == CP_YScalar) {
                for(j = nPointsOld; j < nPoints; j++)
                    CpDataSetXElement(hcp, pt->trace, j, (float)j);
            }
        }
        if(hcpold1) CpDataDestroy(hcpold1);
        if(hcpold2) CpDataDestroy(hcpold2);
        if(hcpold3) CpDataDestroy(hcpold3);
        if(hcpold4) CpDataDestroy(hcpold4);
        return firstTime;
    }

    /* FIRST TIME */
    minX = minY = minY2 = minY3 = minY4 = FLT_MAX;
    maxX = maxY = maxY2 = maxY3 = maxY4 = (float)(-0.99 * FLT_MAX);
    iY1 = iY2 = iY3 = iY4 = 0;
    for(i = 0; i < pcp->nTraces; i++) {
        XYTrace *pt = &(pcp->xyTrace[i]);
        Yaxis = dlCartesianPlot->trace[i].yaxis;
        if(Yaxis <= 0) { CpDataSetPointsUsed(w, hcp1, iY1, 0); iY1++; }
        else if(Yaxis == 1) { CpDataSetPointsUsed(w, hcp2, iY2, 0); iY2++; }
        else if(Yaxis == 2) { CpDataSetPointsUsed(w, hcp3, iY3, 0); iY3++; }
        else { CpDataSetPointsUsed(w, hcp4, iY4, 0); iY4++; }

        if(pt->recordX && pt->recordY) {
            if(pt->recordX->elementCount > 1 && pt->recordY->elementCount > 1)
                pt->type = CP_XYVector;
            else if(pt->recordX->elementCount > 1 &&
                    pt->recordY->elementCount <= 1)
                pt->type = CP_XVectorYScalar;
            else if(pt->recordY->elementCount > 1 &&
                    pt->recordX->elementCount <= 1)
                pt->type = CP_YVectorXScalar;
            else
                pt->type = CP_XYScalar;
            if(Yaxis <= 0) {
                minY = (float)MIN(minY, pt->recordY->lopr);
                maxY = (float)MAX(maxY, pt->recordY->hopr);
            } else if(Yaxis == 1) {
                minY2 = (float)MIN(minY2, pt->recordY->lopr);
                maxY2 = (float)MAX(maxY2, pt->recordY->hopr);
            } else if(Yaxis == 2) {
                minY3 = (float)MIN(minY3, pt->recordY->lopr);
                maxY3 = (float)MAX(maxY3, pt->recordY->hopr);
            } else if(Yaxis == 3) {
                minY4 = (float)MIN(minY4, pt->recordY->lopr);
                maxY4 = (float)MAX(maxY4, pt->recordY->hopr);
            }
            minX = (float)MIN(minX, pt->recordX->lopr);
            maxX = (float)MAX(maxX, pt->recordX->hopr);
        } else if(pt->recordX) {
            if(pt->recordX->elementCount > 1) {
                pt->type = CP_XVector;
                if(Yaxis <= 0) {
                    for(j = 0; j < (int)pt->recordX->elementCount; j++)
                        CpDataSetYElement(hcp1, iY1 - 1, j, (float)j);
                    minY = (float)MIN(minY, 0.);
                    maxY = (float)MAX(maxY,
                        (float)((int)pt->recordX->elementCount - 1));
                } else if(Yaxis == 1) {
                    for(j = 0; j < (int)pt->recordX->elementCount; j++)
                        CpDataSetYElement(hcp2, iY2 - 1, j, (float)j);
                    minY2 = (float)MIN(minY2, 0.);
                    maxY2 = (float)MAX(maxY2,
                        (float)pt->recordX->elementCount - 1);
                } else if(Yaxis == 2) {
                    for(j = 0; j < (int)pt->recordX->elementCount; j++)
                        CpDataSetYElement(hcp3, iY3 - 1, j, (float)j);
                    minY3 = (float)MIN(minY3, 0.);
                    maxY3 = (float)MAX(maxY3,
                        (float)pt->recordX->elementCount - 1);
                } else if(Yaxis == 3) {
                    for(j = 0; j < (int)pt->recordX->elementCount; j++)
                        CpDataSetYElement(hcp4, iY4 - 1, j, (float)j);
                    minY4 = (float)MIN(minY4, 0.);
                    maxY4 = (float)MAX(maxY4,
                        (float)pt->recordX->elementCount - 1);
                }
                minX = (float)MIN(minX, pt->recordX->lopr);
                maxX = (float)MAX(maxX, pt->recordX->hopr);
            } else {
                pt->type = CP_XScalar;
                if(Yaxis <= 0) {
                    for(j = 0; j < count; j++)
                        CpDataSetYElement(hcp1, iY1 - 1, j, (float)j);
                    CpDataSetXElement(hcp1, iY1 - 1, 0,
                                      (float)pt->recordX->value);
                    minY = (float)MIN(minY, 0.);
                    maxY = (float)MAX(maxY, (float)count);
                } else if(Yaxis == 1) {
                    for(j = 0; j < count; j++)
                        CpDataSetYElement(hcp2, iY2 - 1, j, (float)j);
                    CpDataSetXElement(hcp2, iY2 - 1, 0,
                                      (float)pt->recordX->value);
                    minY2 = (float)MIN(minY2, 0.);
                    maxY2 = (float)MAX(maxY2, (float)count);
                } else if(Yaxis == 2) {
                    for(j = 0; j < count; j++)
                        CpDataSetYElement(hcp3, iY3 - 1, j, (float)j);
                    CpDataSetXElement(hcp3, iY3 - 1, 0,
                                      (float)pt->recordX->value);
                    minY3 = (float)MIN(minY3, 0.);
                    maxY3 = (float)MAX(maxY3, (float)count);
                } else if(Yaxis == 3) {
                    for(j = 0; j < count; j++)
                        CpDataSetYElement(hcp4, iY4 - 1, j, (float)j);
                    CpDataSetXElement(hcp4, iY4 - 1, 0,
                                      (float)pt->recordX->value);
                    minY4 = (float)MIN(minY4, 0.);
                    maxY4 = (float)MAX(maxY4, (float)count);
                }
                minX = (float)MIN(minX, pt->recordX->lopr);
                maxX = (float)MAX(maxX, pt->recordX->hopr);
            }
        } else if(pt->recordY) {
            if(pt->recordY->elementCount > 1) {
                pt->type = CP_YVector;
                if(Yaxis <= 0) {
                    for(j = 0; j < (int)pt->recordY->elementCount; j++)
                        CpDataSetXElement(hcp1, iY1 - 1, j, (float)j);
                    minY = (float)MIN(minY, pt->recordY->lopr);
                    maxY = (float)MAX(maxY, pt->recordY->hopr);
                } else if(Yaxis == 1) {
                    for(j = 0; j < pt->recordY->elementCount; j++)
                        CpDataSetXElement(hcp2, iY2 - 1, j, (float)j);
                    minY2 = (float)MIN(minY2, pt->recordY->lopr);
                    maxY2 = (float)MAX(maxY2, pt->recordY->hopr);
                } else if(Yaxis == 2) {
                    for(j = 0; j < pt->recordY->elementCount; j++)
                        CpDataSetXElement(hcp3, iY3 - 1, j, (float)j);
                    minY3 = (float)MIN(minY3, pt->recordY->lopr);
                    maxY3 = (float)MAX(maxY3, pt->recordY->hopr);
                } else if(Yaxis == 3) {
                    for(j = 0; j < pt->recordY->elementCount; j++)
                        CpDataSetXElement(hcp4, iY4 - 1, j, (float)j);
                    minY4 = (float)MIN(minY4, pt->recordY->lopr);
                    maxY4 = (float)MAX(maxY4, pt->recordY->hopr);
                }
                minX = (float)MIN(minX, 0.);
                maxX = (float)MAX(maxX,
                    (float)(pt->recordY->elementCount - 1));
            } else {
                pt->type = CP_YScalar;
                if(Yaxis <= 0) {
                    for(j = 0; j < count; j++)
                        CpDataSetXElement(hcp1, 0, j, (float)j);
                    CpDataSetYElement(hcp1, 0, 0,
                                      (float)pt->recordY->value);
                    minY = (float)MIN(minY, pt->recordY->lopr);
                    maxY = (float)MAX(maxY, pt->recordY->hopr);
                } else if(Yaxis == 1) {
                    for(j = 0; j < count; j++)
                        CpDataSetXElement(hcp2, 0, j, (float)j);
                    CpDataSetYElement(hcp2, 0, 0,
                                      (float)pt->recordY->value);
                    minY2 = (float)MIN(minY2, pt->recordY->lopr);
                    maxY2 = (float)MAX(maxY2, pt->recordY->hopr);
                } else if(Yaxis == 2) {
                    for(j = 0; j < count; j++)
                        CpDataSetXElement(hcp3, 0, j, (float)j);
                    CpDataSetYElement(hcp3, 0, 0,
                                      (float)pt->recordY->value);
                    minY3 = (float)MIN(minY3, pt->recordY->lopr);
                    maxY3 = (float)MAX(maxY3, pt->recordY->hopr);
                } else if(Yaxis == 3) {
                    for(j = 0; j < count; j++)
                        CpDataSetXElement(hcp4, 0, j, (float)j);
                    CpDataSetYElement(hcp4, 0, 0,
                                      (float)pt->recordY->value);
                    minY4 = (float)MIN(minY4, pt->recordY->lopr);
                    maxY4 = (float)MAX(maxY4, pt->recordY->hopr);
                }
                minX = (float)MIN(minX, 0.);
                maxX = (float)MAX(maxX, (float)count);
            }
        }
    }

    iY1 = iY2 = iY3 = iY4 = 0;
    for(i = 0; i < pcp->nTraces; i++) {
        XYTrace *pt = &(pcp->xyTrace[i]);
        Yaxis = dlCartesianPlot->trace[i].yaxis;
        if(Yaxis <= 0) { pt->hcp = hcp1; pt->trace = iY1; iY1++; }
        else if(Yaxis == 1) { pt->hcp = hcp2; pt->trace = iY2; iY2++; }
        else if(Yaxis == 2) { pt->hcp = hcp3; pt->trace = iY3; iY3++; }
        else { pt->hcp = hcp4; pt->trace = iY4; iY4++; }
    }

    pcp->axisRange[X_AXIS_ELEMENT].axisMin = minX;
    pcp->axisRange[X_AXIS_ELEMENT].axisMax = maxX;
    pcp->axisRange[Y1_AXIS_ELEMENT].axisMin = minY;
    pcp->axisRange[Y1_AXIS_ELEMENT].axisMax = maxY;
    pcp->axisRange[Y2_AXIS_ELEMENT].axisMin = minY2;
    pcp->axisRange[Y2_AXIS_ELEMENT].axisMax = maxY2;
    pcp->axisRange[Y3_AXIS_ELEMENT].axisMin = minY3;
    pcp->axisRange[Y3_AXIS_ELEMENT].axisMax = maxY3;
    pcp->axisRange[Y4_AXIS_ELEMENT].axisMin = minY4;
    pcp->axisRange[Y4_AXIS_ELEMENT].axisMax = maxY4;
    for(i = X_AXIS_ELEMENT; i <= Y4_AXIS_ELEMENT; i++) {
        pcp->axisRange[i].isCurrentlyFromChannel =
            (dlCartesianPlot->axis[i].rangeStyle == CHANNEL_RANGE) ?
            True : False;
    }
    minXF.fval = minX; maxXF.fval = maxX;
    minYF.fval = minY; maxYF.fval = maxY;
    minY2F.fval = minY2; maxY2F.fval = maxY2;
    minY3F.fval = minY3; maxY3F.fval = maxY3;
    minY4F.fval = minY4; maxY4F.fval = maxY4;

    cartesianPlotSetAxisFromRange(w, &dlCartesianPlot->axis[X_AXIS_ELEMENT],
                                  CP_X, maxXF, minXF);
    cartesianPlotSetAxisFromRange(w, &dlCartesianPlot->axis[Y1_AXIS_ELEMENT],
                                  CP_Y, maxYF, minYF);
    cartesianPlotSetAxisFromRange(w, &dlCartesianPlot->axis[Y2_AXIS_ELEMENT],
                                  CP_Y2, maxY2F, minY2F);
    cartesianPlotSetAxisFromRange(w, &dlCartesianPlot->axis[Y3_AXIS_ELEMENT],
                                  CP_Y3, maxY3F, minY3F);
    cartesianPlotSetAxisFromRange(w, &dlCartesianPlot->axis[Y4_AXIS_ELEMENT],
                                  CP_Y4, maxY4F, minY4F);
    return firstTime;
}

static void cartesianPlotUpdateGraphicalInfoCb(XtPointer cd)
{
    Record *pr = (Record *)cd;
    XYTrace *pt;
    MedmCartesianPlot *pcp;
    int i;

    if(!pr) return;
    pt = (XYTrace *)pr->clientData;
    if(!pt || !pt->cartesianPlot) return;
    pcp = pt->cartesianPlot;

    medmRecordAddGraphicalInfoCb(pr, NULL);

    if(pcp->eraseCh.recordX && (pcp->eraseCh.recordX->precision < 0))
        return;
    if(pcp->triggerCh.recordX && (pcp->triggerCh.recordX->precision < 0))
        return;
    if(pcp->countCh.recordX && (pcp->countCh.recordX->precision < 0))
        return;
    for(i = 0; i < pcp->nTraces; i++) {
        XYTrace *t = &(pcp->xyTrace[i]);
        if(t->recordX && t->recordX->precision < 0) return;
        if(t->recordY && t->recordY->precision < 0) return;
    }
    cartesianPlotResetPlot(pcp);
    cartesianPlotUpdateScreenFirstTime(cd);
}

static void cartesianPlotUpdateScreenFirstTime(XtPointer cd)
{
    Record *pr = (Record *)cd;
    XYTrace *pt = (XYTrace *)pr->clientData;
    MedmCartesianPlot *pcp = pt->cartesianPlot;
    MedmPlot *w;
    int i;
    Boolean clearDataSet1 = True, clearDataSet2 = True,
        clearDataSet3 = True, clearDataSet4 = True;
    Boolean initialize = True;

    if(!pcp) return;
    w = pcp->plot;
    for(i = 0; i < pcp->nTraces; i++) {
        XYTrace *t = &(pcp->xyTrace[i]);
        if(t->recordX || t->recordY) {
            if(t->hcp == NULL) {
                initialize = False;
                goto INITIALIZE;
            }
            if(t->recordX && (!t->recordX->array ||
                              t->recordX->precision < 0)) {
                initialize = False;
                goto INITIALIZE;
            }
            if(t->recordY && (!t->recordY->array ||
                              t->recordY->precision < 0)) {
                initialize = False;
                goto INITIALIZE;
            }
        }
    }
    if(pcp->triggerCh.recordX &&
       pcp->triggerCh.recordX->precision < 0) initialize = False;
    if(pcp->eraseCh.recordX &&
       pcp->eraseCh.recordX->precision < 0) initialize = False;
    if(pcp->countCh.recordX &&
       pcp->countCh.recordX->precision < 0) initialize = False;

INITIALIZE:
    if(!initialize) {
        if(pcp->displayInfo) medmRequestRedraw(pcp->displayInfo);
        return;
    }

    for(i = 0; i < pcp->nTraces; i++) {
        XYTrace *t = &(pcp->xyTrace[i]);
        if(t->recordX && t->recordY) {
            cartesianPlotUpdateTrace((XtPointer)t->recordX, True);
            cartesianPlotUpdateTrace((XtPointer)t->recordY, True);
        } else if(t->recordX) {
            cartesianPlotUpdateTrace((XtPointer)t->recordX, True);
        } else if(t->recordY) {
            cartesianPlotUpdateTrace((XtPointer)t->recordY, True);
        } else continue;
        if(t->hcp == pcp->hcp1) CpSetData(w, CP_Y, t->hcp);
        else if(t->hcp == pcp->hcp2) CpSetData(w, CP_Y2, t->hcp);
        else if(t->hcp == pcp->hcp3) CpSetData(w, CP_Y3, t->hcp);
        else if(t->hcp == pcp->hcp4) CpSetData(w, CP_Y4, t->hcp);
    }

    if(pcp->eraseCh.recordX) {
        Record *er = pcp->eraseCh.recordX;
        if(((er->value == 0.0) && (pcp->eraseMode == ERASE_IF_ZERO)) ||
           ((er->value != 0.0) &&
            (pcp->eraseMode == ERASE_IF_NOT_ZERO))) {
            for(i = 0; i < pcp->nTraces; i++) {
                XYTrace *t = &(pcp->xyTrace[i]);
                if(t->recordX || t->recordY) {
                    if(t->hcp == pcp->hcp1 && clearDataSet1) {
                        CpEraseData(w, CP_Y, t->hcp); clearDataSet1 = False;
                    } else if(t->hcp == pcp->hcp2 && clearDataSet2) {
                        CpEraseData(w, CP_Y2, t->hcp); clearDataSet2 = False;
                    } else if(t->hcp == pcp->hcp3 && clearDataSet3) {
                        CpEraseData(w, CP_Y3, t->hcp); clearDataSet3 = False;
                    } else if(t->hcp == pcp->hcp4 && clearDataSet4) {
                        CpEraseData(w, CP_Y4, t->hcp); clearDataSet4 = False;
                    }
                    CpDataSetPointsUsed(w, t->hcp, t->trace, 0);
                }
            }
        }
    }

    for(i = 0; i < pcp->nTraces; i++) {
        XYTrace *t = &(pcp->xyTrace[i]);
        if(t->recordX) medmRecordAddUpdateValueCb(t->recordX,
                                                  cartesianPlotUpdateValueCb);
        if(t->recordY) medmRecordAddUpdateValueCb(t->recordY,
                                                  cartesianPlotUpdateValueCb);
    }
    if(pcp->eraseCh.recordX)
        medmRecordAddUpdateValueCb(pcp->eraseCh.recordX,
                                   cartesianPlotUpdateValueCb);
    if(pcp->triggerCh.recordX)
        medmRecordAddUpdateValueCb(pcp->triggerCh.recordX,
                                   cartesianPlotUpdateValueCb);
    if(pcp->countCh.recordX)
        medmRecordAddUpdateValueCb(pcp->countCh.recordX,
                                   cartesianPlotUpdateValueCb);

    CpUpdateWidget(w, CP_FULL);

    if(pcp->triggerCh.recordX == NULL && pcp->scanTimerId == 0) {
        pcp->scanTimerId = medmAddTimeout(1000, cartesianPlotScanTimerCb,
                                          pcp);
    }
}

static void cartesianPlotValueMarkDirty(MedmCartesianPlot *pcp,
                                        XYTrace *pt)
{
    if(pt->hcp == pcp->hcp1) pcp->dirty1 = True;
    else if(pt->hcp == pcp->hcp2) pcp->dirty2 = True;
    else if(pt->hcp == pcp->hcp3) pcp->dirty3 = True;
    else if(pt->hcp == pcp->hcp4) pcp->dirty4 = True;
    else medmPrintf(1, "\ncartesianPlotUpdateValueCb: "
                    "Illegal cpDataSet specified\n");
}

static void cartesianPlotUpdateValueCb(XtPointer cd)
{
    Record *pr = (Record *)cd;
    XYTrace *pt = (XYTrace *)pr->clientData;
    MedmCartesianPlot *pcp;
    MedmPlot *w;
    int i;

    if(!pt || !pt->cartesianPlot) return;
    pcp = pt->cartesianPlot;
    w = pcp->plot;

    if(pr == pcp->eraseCh.recordX) {
        Boolean clearDataSet1 = True, clearDataSet2 = True,
            clearDataSet3 = True, clearDataSet4 = True;
        if(((pr->value == 0) && (pcp->eraseMode == ERASE_IF_NOT_ZERO)) ||
           ((pr->value != 0) && (pcp->eraseMode == ERASE_IF_ZERO)))
            return;
        for(i = 0; i < pcp->nTraces; i++) {
            XYTrace *t = &(pcp->xyTrace[i]);
            if(t->recordX || t->recordY) {
                if(t->hcp == pcp->hcp1 && clearDataSet1) {
                    CpEraseData(w, CP_Y, t->hcp); clearDataSet1 = False;
                    pcp->dirty1 = False;
                } else if(t->hcp == pcp->hcp2 && clearDataSet2) {
                    CpEraseData(w, CP_Y2, t->hcp); clearDataSet2 = False;
                    pcp->dirty2 = False;
                } else if(t->hcp == pcp->hcp3 && clearDataSet3) {
                    CpEraseData(w, CP_Y3, t->hcp); clearDataSet3 = False;
                    pcp->dirty3 = False;
                } else if(t->hcp == pcp->hcp4 && clearDataSet4) {
                    CpEraseData(w, CP_Y4, t->hcp); clearDataSet4 = False;
                    pcp->dirty4 = False;
                }
                CpDataSetPointsUsed(w, t->hcp, t->trace, 0);
            }
        }
        CpUpdateWidget(w, CP_FULL);
        if(pcp->displayInfo) medmRequestRedraw(pcp->displayInfo);
        return;
    }

    if(pcp->triggerCh.recordX) {
        if(pr != pcp->triggerCh.recordX) return;
        for(i = 0; i < pcp->nTraces; i++) {
            XYTrace *t = &(pcp->xyTrace[i]);
            if(t->recordX == NULL && t->recordY == NULL) continue;
            if(t->recordX && t->hcp) {
                cartesianPlotUpdateTrace((XtPointer)t->recordX, True);
                if(t->type == CP_XYVector)
                    cartesianPlotUpdateTrace((XtPointer)t->recordY, True);
                cartesianPlotValueMarkDirty(pcp, t);
            } else if(t->recordY && t->hcp) {
                cartesianPlotUpdateTrace((XtPointer)t->recordY, True);
                cartesianPlotValueMarkDirty(pcp, t);
            }
        }
        if(pcp->displayInfo) medmRequestRedraw(pcp->displayInfo);
        return;
    }

    if(pcp->countCh.recordX && pr == pcp->countCh.recordX) {
        Boolean updateLastPoint = cartesianPlotResetPlot(pcp);
        for(i = 0; i < pcp->nTraces; i++) {
            XYTrace *t = &(pcp->xyTrace[i]);
            if(t->recordX == NULL && t->recordY == NULL) continue;
            if(t->recordX && t->hcp) {
                cartesianPlotUpdateTrace((XtPointer)t->recordX,
                                         updateLastPoint);
                if(t->type == CP_XYVector)
                    cartesianPlotUpdateTrace((XtPointer)t->recordY,
                                             updateLastPoint);
                if(t->hcp == pcp->hcp1) pcp->dirty1 = True;
                else if(t->hcp == pcp->hcp2) pcp->dirty2 = True;
                else if(t->hcp == pcp->hcp3) pcp->dirty3 = True;
                else if(t->hcp == pcp->hcp4) pcp->dirty4 = True;
            } else if(t->recordY && t->hcp) {
                cartesianPlotUpdateTrace((XtPointer)t->recordY,
                                         updateLastPoint);
                if(t->hcp == pcp->hcp1) pcp->dirty1 = True;
                else if(t->hcp == pcp->hcp2) pcp->dirty2 = True;
                else if(t->hcp == pcp->hcp3) pcp->dirty3 = True;
                else if(t->hcp == pcp->hcp4) pcp->dirty4 = True;
            }
        }
        if(pcp->displayInfo) medmRequestRedraw(pcp->displayInfo);
        return;
    }

    cartesianPlotUpdateTrace((XtPointer)pr, True);
    cartesianPlotValueMarkDirty(pcp, pt);
    if(pcp->displayInfo) medmRequestRedraw(pcp->displayInfo);
}

static gboolean cartesianPlotScanTimerCb(gpointer data)
{
    MedmCartesianPlot *pcp = (MedmCartesianPlot *)data;
    double currentTime;
    int i;
    Boolean changed = False;

    if(!pcp) return G_SOURCE_REMOVE;
    if(!pcp->dlElement || pcp->dlElement->hidden ||
       !pcp->dlElement->structure.cartesianPlot) {
        pcp->scanTimerId = 0;
        return G_SOURCE_REMOVE;
    }
    currentTime = getTimerDouble();
    for(i = 0; i < pcp->nTraces; i++) {
        XYTrace *pt = &(pcp->xyTrace[i]);
        if(pt->recordX != NULL) continue;
        if(pt->recordY && pt->hcp && pt->recordY->connected &&
           ((currentTime - timeOffset -
             pt->recordY->time.secPastEpoch) > 1)) {
            cartesianPlotUpdateTrace((XtPointer)pt->recordY, True);
            cartesianPlotValueMarkDirty(pcp, pt);
            changed = True;
        }
    }
    if(changed && pcp->displayInfo) medmRequestRedraw(pcp->displayInfo);
    return G_SOURCE_CONTINUE;
}

static void cartesianPlotDrawOverlay(DisplayInfo *displayInfo,
                                     DlElement *dlElement, cairo_t *cr,
                                     Pixel color)
{
    DlObject *obj = &dlElement->structure.cartesianPlot->object;
    UNREFERENCED(displayInfo);
    cairo_save(cr);
    cairo_set_antialias(cr, CAIRO_ANTIALIAS_NONE);
    medmSetSourcePixel(cr, color);
    cairo_rectangle(cr, obj->x, obj->y, obj->width, obj->height);
    cairo_fill(cr);
    cairo_restore(cr);
}

static void cartesianPlotDrawFake(DisplayInfo *displayInfo,
                                  DlCartesianPlot *dl,
                                  cairo_t *cr)
{
    MedmPlot *plot;
    DlObject *obj = &dl->object;
    if(!displayInfo || !dl || !cr) return;
    plot = medmPlotCreate(displayInfo, dl, NULL);
    if(!plot) return;
    cairo_save(cr);
    cairo_translate(cr, (int)obj->x, (int)obj->y);
    medmPlotRender(plot, cr);
    cairo_restore(cr);
    medmPlotDestroy(plot);
}

static void cartesianPlotDrawElement(DisplayInfo *displayInfo,
                                     DlElement *dlElement, cairo_t *cr)
{
    DlCartesianPlot *dl;
    MedmCartesianPlot *pcp;
    DlObject *obj;
    Boolean connected = True;
    Boolean readAccess = True;
    Boolean validPrecision = True;
    int i;

    if(!displayInfo || !dlElement || !cr || dlElement->hidden) return;
    dl = dlElement->structure.cartesianPlot;
    if(!dl) return;
    obj = &dl->object;

    if(displayInfo->traversalMode != DL_EXECUTE) {
        cartesianPlotDrawFake(displayInfo, dl, cr);
        return;
    }
    pcp = (MedmCartesianPlot *)dlElement->data;
    if(!pcp || !pcp->plot) return;

    for(i = 0; i < pcp->nTraces; i++) {
        Record *pr = pcp->xyTrace[i].recordX;
        if(pr) {
            if(!pr->connected) { connected = False; break; }
            else if(!pr->readAccess) readAccess = False;
            if(pr->precision < 0) validPrecision = False;
        }
        pr = pcp->xyTrace[i].recordY;
        if(pr) {
            if(!pr->connected) { connected = False; break; }
            else if(!pr->readAccess) readAccess = False;
            if(pr->precision < 0) validPrecision = False;
        }
    }
    if(pcp->eraseCh.recordX) {
        Record *pr = pcp->eraseCh.recordX;
        if(!pr->connected) connected = False;
        else if(!pr->readAccess) readAccess = False;
        if(pr->precision < 0) validPrecision = False;
    }
    if(pcp->triggerCh.recordX) {
        Record *pr = pcp->triggerCh.recordX;
        if(!pr->connected) connected = False;
        else if(!pr->readAccess) readAccess = False;
        if(pr->precision < 0) validPrecision = False;
    }
    if(pcp->countCh.recordX) {
        Record *pr = pcp->countCh.recordX;
        if(!pr->connected) connected = False;
        else if(!pr->readAccess) readAccess = False;
        if(pr->precision < 0) validPrecision = False;
    }

    if(!connected) {
        cartesianPlotDrawOverlay(displayInfo, dlElement, cr,
                                 MEDM_RGB(255, 255, 255));
        return;
    }
    if(!readAccess) {
        cartesianPlotDrawOverlay(displayInfo, dlElement, cr,
                                 MEDM_RGB(0, 0, 0));
        return;
    }
    if(!validPrecision) {
        cartesianPlotDrawOverlay(displayInfo, dlElement, cr,
                                 MEDM_RGB(255, 255, 255));
        return;
    }

    if(pcp->dirty1) {
        pcp->dirty1 = False;
        CpSetData(pcp->plot, CP_Y, pcp->hcp1);
    }
    if(pcp->dirty2) {
        pcp->dirty2 = False;
        CpSetData(pcp->plot, CP_Y2, pcp->hcp2);
    }
    if(pcp->dirty3) {
        pcp->dirty3 = False;
        CpSetData(pcp->plot, CP_Y3, pcp->hcp3);
    }
    if(pcp->dirty4) {
        pcp->dirty4 = False;
        CpSetData(pcp->plot, CP_Y4, pcp->hcp4);
    }

    medmPlotResize(pcp->plot, obj->width, obj->height);
    cairo_save(cr);
    cairo_translate(cr, (int)obj->x, (int)obj->y);
    medmPlotRender(pcp->plot, cr);
    cairo_restore(cr);
}

/* ------------------------------------------------------------------ */
/* Dialog hooks (implemented in medmCartesianDialogsGtk.c)            */
/* ------------------------------------------------------------------ */
MedmCartesianPlot *medmGetExecuteCartesianPlotPcp(void)
{
    return executeTimeCartesianPlotPcp;
}

MedmPlot *medmGetExecuteCartesianPlot(void)
{
    return executeTimeCartesianPlotPcp ? executeTimeCartesianPlotPcp->plot
        : NULL;
}

void medmSetExecuteCartesianPlotElement(DlElement *dlElement)
{
    if(dlElement && dlElement->type == DL_CartesianPlot)
        executeTimeCartesianPlotPcp = (MedmCartesianPlot *)dlElement->data;
    else
        executeTimeCartesianPlotPcp = NULL;
}

void medmCartesianPlotMarkDirty(MedmCartesianPlot *pcp)
{
    if(pcp && pcp->displayInfo) medmRequestRedraw(pcp->displayInfo);
}

/* ==== merged from medmCartesianDialogsGtk.c ==== */
/*************************************************************************\
 * GTK4 Cartesian Plot Data and Axis dialogs (port of the dialog parts of
 * medmCartesianPlot.c).
\*************************************************************************/

#include "medm.h"
#include <math.h>
#include "medmPlotGtk.h"

static void stripFmtZeroes(char *s)
{
    int tail = (int)strlen(s);
    while(--tail >= 0 && s[tail] == '0') s[tail] = '\0';
}

static void syncBundleFromCartesianElement(DlElement *el)
{
    DlCartesianPlot *p;
    int i;
    if(!el || el->type != DL_CartesianPlot) return;
    p = el->structure.cartesianPlot;
    globalResourceBundle.x = p->object.x;
    globalResourceBundle.y = p->object.y;
    globalResourceBundle.width = p->object.width;
    globalResourceBundle.height = p->object.height;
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
}

static void applyBundleDataToSelectedCartesian(DisplayInfo *di,
                                               const DlTrace *oldBundle)
{
    MedmUndoPatchBuilder *undo = NULL;
    guint n, j;

    if(!di) return;
    if(oldBundle) {
        undo = medmUndoPatchBuilderNew(di, medmUndoRefreshDisplay, NULL);
        if(undo && memcmp(oldBundle, globalResourceBundle.cpData,
                          sizeof(globalResourceBundle.cpData)) != 0) {
            medmUndoPatchBuilderAdd(undo, globalResourceBundle.cpData,
                oldBundle, globalResourceBundle.cpData,
                sizeof(globalResourceBundle.cpData));
        }
    }
    n = (guint)medmGtkGetSelectionCount(di);
    for(j = 0; j < n; j++) {
        DlElement *el = medmGtkGetSelectionElement(di, j);
        DlCartesianPlot *p;
        if(!el || el->type != DL_CartesianPlot) continue;
        p = el->structure.cartesianPlot;
        if(undo && memcmp(p->trace, globalResourceBundle.cpData,
                          sizeof(p->trace)) != 0) {
            DlTrace oldSel[MAX_TRACES];
            memcpy(oldSel, p->trace, sizeof(oldSel));
            medmUndoPatchBuilderAdd(undo, p->trace, oldSel,
                globalResourceBundle.cpData, sizeof(p->trace));
        }
        memcpy(p->trace, globalResourceBundle.cpData,
               sizeof(p->trace));
    }
    if(undo) medmUndoPatchBuilderCommit(undo);
    medmMarkDisplayBeingEdited(di);
    medmRequestRedraw(di);
    medmResourcePaletteRefresh();
}

static void applyBundleAxesToSelectedCartesian(DisplayInfo *di,
                                               const DlPlotAxisDefinition *oldAxes)
{
    MedmUndoPatchBuilder *undo = NULL;
    guint n, j;

    if(!di) return;
    if(oldAxes) {
        undo = medmUndoPatchBuilderNew(di, medmUndoRefreshDisplay, NULL);
        if(undo && memcmp(oldAxes, globalResourceBundle.axis,
                          sizeof(globalResourceBundle.axis)) != 0) {
            medmUndoPatchBuilderAdd(undo, globalResourceBundle.axis,
                oldAxes, globalResourceBundle.axis,
                sizeof(globalResourceBundle.axis));
        }
    }
    n = (guint)medmGtkGetSelectionCount(di);
    for(j = 0; j < n; j++) {
        DlElement *el = medmGtkGetSelectionElement(di, j);
        DlCartesianPlot *p;
        if(!el || el->type != DL_CartesianPlot) continue;
        p = el->structure.cartesianPlot;
        if(undo && memcmp(p->axis, globalResourceBundle.axis,
                          sizeof(p->axis)) != 0) {
            DlPlotAxisDefinition oldSel[5];
            memcpy(oldSel, p->axis, sizeof(oldSel));
            medmUndoPatchBuilderAdd(undo, p->axis, oldSel,
                globalResourceBundle.axis, sizeof(p->axis));
        }
        memcpy(p->axis, globalResourceBundle.axis, sizeof(p->axis));
    }
    if(undo) medmUndoPatchBuilderCommit(undo);
    medmMarkDisplayBeingEdited(di);
    medmRequestRedraw(di);
    medmResourcePaletteRefresh();
}

/* ------------------------------------------------------------------ */
/* Cartesian Plot Data dialog                                         */
/* ------------------------------------------------------------------ */
#define CP_DIALOG_COLS 5

typedef struct
{
    DlTrace tempTrace[MAX_TRACES];
    GtkWidget *window;
    GtkWidget *entry[MAX_TRACES][2];
    GtkWidget *colorArea[MAX_TRACES];
    GtkWidget *colorButton[MAX_TRACES];
    GtkWidget *colorPopover[MAX_TRACES];
    GtkWidget *yaxisDrop[MAX_TRACES];
    GtkWidget *ysideDrop[MAX_TRACES];
    Boolean updating;
} CpDataDialog;

static CpDataDialog *cpDataDialog = NULL;

static void cpColorDraw(GtkDrawingArea *area, cairo_t *cr,
                        int width, int height, gpointer user_data)
{
    DisplayInfo *di = currentDisplayInfo;
    int clr = GPOINTER_TO_INT(user_data);
    int showColor = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(area),
                                                      "medm-cp-show-color"));
    Pixel p;
    if(!showColor)
        p = MEDM_RGB(238, 238, 238);
    else if(di && di->colormap && clr >= 0 && clr < DL_MAX_COLORS)
        p = di->colormap[clr];
    else
        p = MEDM_RGB(187, 187, 187);
    cairo_set_source_rgb(cr, ((p >> 16) & 0xff) / 255.0,
                         ((p >> 8) & 0xff) / 255.0,
                         (p & 0xff) / 255.0);
    cairo_rectangle(cr, 0, 0, width, height);
    cairo_fill(cr);
    cairo_set_source_rgb(cr, 0.25, 0.25, 0.25);
    cairo_set_line_width(cr, 1.0);
    cairo_rectangle(cr, 0.5, 0.5, width - 1.0, height - 1.0);
    cairo_stroke(cr);
}

static void cpColorSelected(int clr, void *user_data)
{
    CpDataDialog *dlg = cpDataDialog;
    int row = GPOINTER_TO_INT(user_data);

    if(!dlg || row < 0 || row >= MAX_TRACES) return;
    dlg->tempTrace[row].data_clr = clr;
    if(dlg->colorArea[row]) {
        g_object_set_data(G_OBJECT(dlg->colorArea[row]),
                          "medm-cp-show-color", GINT_TO_POINTER(1));
        gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(dlg->colorArea[row]),
            cpColorDraw, GINT_TO_POINTER(clr), NULL);
        gtk_widget_queue_draw(dlg->colorArea[row]);
    }
}

static GtkWidget *cpCreateColorButton(CpDataDialog *dlg, int row)
{
    GtkWidget *btn, *area, *pop;

    btn = gtk_menu_button_new();
    area = gtk_drawing_area_new();
    gtk_drawing_area_set_content_width(GTK_DRAWING_AREA(area), 36);
    gtk_drawing_area_set_content_height(GTK_DRAWING_AREA(area), 18);
    gtk_widget_set_hexpand(area, TRUE);
    dlg->colorArea[row] = area;
    g_object_set_data(G_OBJECT(area), "medm-cp-show-color",
        GINT_TO_POINTER((dlg->tempTrace[row].xdata[0] ||
                         dlg->tempTrace[row].ydata[0]) ? 1 : 0));
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(area),
        cpColorDraw, GINT_TO_POINTER(dlg->tempTrace[row].data_clr), NULL);
    gtk_menu_button_set_child(GTK_MENU_BUTTON(btn), area);
    pop = medmGtkCreateColorPalettePopover(currentDisplayInfo,
                                           cpColorSelected,
                                           GINT_TO_POINTER(row));
    gtk_menu_button_set_popover(GTK_MENU_BUTTON(btn), pop);
    dlg->colorPopover[row] = pop;
    return btn;
}

static void cpDataResetDialog(CpDataDialog *dlg)
{
    int i;
    if(!dlg) return;
    dlg->updating = True;
    for(i = 0; i < MAX_TRACES; i++) {
        DlTrace *t = &dlg->tempTrace[i];
        if(dlg->entry[i][0])
            gtk_editable_set_text(GTK_EDITABLE(dlg->entry[i][0]),
                                  t->xdata);
        if(dlg->entry[i][1])
            gtk_editable_set_text(GTK_EDITABLE(dlg->entry[i][1]),
                                  t->ydata);
        if(dlg->colorArea[i]) {
            g_object_set_data(G_OBJECT(dlg->colorArea[i]),
                "medm-cp-show-color",
                GINT_TO_POINTER((t->xdata[0] || t->ydata[0]) ? 1 : 0));
            gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(dlg->colorArea[i]),
                cpColorDraw, GINT_TO_POINTER(t->data_clr), NULL);
            gtk_widget_queue_draw(dlg->colorArea[i]);
        }
        if(dlg->yaxisDrop[i])
            gtk_drop_down_set_selected(GTK_DROP_DOWN(dlg->yaxisDrop[i]),
                (guint)((t->yaxis >= 0 && t->yaxis <= 3) ? t->yaxis : 0));
        if(dlg->ysideDrop[i])
            gtk_drop_down_set_selected(GTK_DROP_DOWN(dlg->ysideDrop[i]),
                (guint)(t->yside ? 1 : 0));
    }
    dlg->updating = False;
}

static void cpDataStoreEntries(CpDataDialog *dlg)
{
    int i;
    for(i = 0; i < MAX_TRACES; i++) {
        const char *s;
        if(dlg->entry[i][0]) {
            s = gtk_editable_get_text(GTK_EDITABLE(dlg->entry[i][0]));
            g_strlcpy(dlg->tempTrace[i].xdata, s ? s : "",
                      sizeof(dlg->tempTrace[i].xdata));
        }
        if(dlg->entry[i][1]) {
            s = gtk_editable_get_text(GTK_EDITABLE(dlg->entry[i][1]));
            g_strlcpy(dlg->tempTrace[i].ydata, s ? s : "",
                      sizeof(dlg->tempTrace[i].ydata));
        }
    }
}

static void cpDataYAxisChanged(GObject *obj, GParamSpec *pspec,
                               gpointer user_data)
{
    CpDataDialog *dlg = cpDataDialog;
    int row = GPOINTER_TO_INT(user_data);
    guint sel;
    UNREFERENCED(pspec);
    if(!dlg || row < 0 || row >= MAX_TRACES || dlg->updating) return;
    sel = gtk_drop_down_get_selected(GTK_DROP_DOWN(obj));
    if(sel > 3) return;
    dlg->tempTrace[row].yaxis = (int)sel;
    {
        int i;
        for(i = 0; i < MAX_TRACES; i++) {
            if(i == row) continue;
            if(dlg->tempTrace[i].yaxis == dlg->tempTrace[row].yaxis) {
                dlg->tempTrace[row].yside = dlg->tempTrace[i].yside;
                break;
            }
        }
    }
    cpDataResetDialog(dlg);
}

static void cpDataYSideChanged(GObject *obj, GParamSpec *pspec,
                               gpointer user_data)
{
    CpDataDialog *dlg = cpDataDialog;
    int row = GPOINTER_TO_INT(user_data);
    guint sel;
    int i;
    UNREFERENCED(pspec);
    if(!dlg || row < 0 || row >= MAX_TRACES || dlg->updating) return;
    sel = gtk_drop_down_get_selected(GTK_DROP_DOWN(obj));
    if(sel > 1) return;
    dlg->tempTrace[row].yside = (int)sel;
    for(i = 0; i < MAX_TRACES; i++) {
        if(i != row &&
           dlg->tempTrace[i].yaxis == dlg->tempTrace[row].yaxis)
            dlg->tempTrace[i].yside = (int)sel;
    }
    cpDataResetDialog(dlg);
}

static void cpDataApplyClicked(GtkButton *button, gpointer user_data)
{
    CpDataDialog *dlg = cpDataDialog;
    DisplayInfo *di = currentDisplayInfo;
    DlTrace oldTraces[MAX_TRACES];
    int i;
    Boolean changed = False;
    UNREFERENCED(button);
    UNREFERENCED(user_data);
    if(!dlg) return;
    cpDataStoreEntries(dlg);
    memcpy(oldTraces, globalResourceBundle.cpData, sizeof(oldTraces));
    for(i = 0; i < MAX_TRACES; i++) {
        if(strcmp(globalResourceBundle.cpData[i].xdata,
                  dlg->tempTrace[i].xdata) ||
           strcmp(globalResourceBundle.cpData[i].ydata,
                  dlg->tempTrace[i].ydata) ||
           globalResourceBundle.cpData[i].data_clr !=
               dlg->tempTrace[i].data_clr ||
           globalResourceBundle.cpData[i].yaxis != dlg->tempTrace[i].yaxis ||
           globalResourceBundle.cpData[i].yside != dlg->tempTrace[i].yside) {
            changed = True;
            break;
        }
    }
    for(i = 0; i < MAX_TRACES; i++)
        globalResourceBundle.cpData[i] = dlg->tempTrace[i];
    if(changed) applyBundleDataToSelectedCartesian(di, oldTraces);
    else if(di) medmRequestRedraw(di);
}

static void cpDataCloseClicked(GtkButton *button, gpointer user_data)
{
    UNREFERENCED(button);
    UNREFERENCED(user_data);
    if(cpDataDialog && cpDataDialog->window)
        gtk_widget_set_visible(cpDataDialog->window, FALSE);
}

static gboolean cpDataCloseRequest(GtkWindow *window, gpointer data)
{
    UNREFERENCED(window);
    UNREFERENCED(data);
    if(cpDataDialog && cpDataDialog->window)
        gtk_widget_set_visible(cpDataDialog->window, FALSE);
    return TRUE;
}

static void cpDataBuildDialog(void)
{
    CpDataDialog *dlg;
    GtkWidget *win, *outer, *grid, *footer, *browse, *close;
    static const char *headers[CP_DIALOG_COLS] = {
        "X Data", "Y Data", "Color", "Y Axis", "Y Side"
    };
    int i, c;

    dlg = (CpDataDialog *)calloc(1, sizeof(CpDataDialog));
    if(!dlg) return;
    cpDataDialog = dlg;
    for(i = 0; i < MAX_TRACES; i++)
        dlg->tempTrace[i].data_clr = 4;

    win = medmGtkCreateUtilityWindow("Cartesian Plot Data");
    dlg->window = win;
    gtk_window_set_default_size(GTK_WINDOW(win), 656, 337);
    gtk_window_set_resizable(GTK_WINDOW(win), TRUE);
    outer = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_widget_set_margin_start(outer, 4);
    gtk_widget_set_margin_end(outer, 4);
    gtk_widget_set_margin_top(outer, 4);
    gtk_widget_set_margin_bottom(outer, 4);
    grid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(grid), 0);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 4);
    gtk_widget_set_hexpand(grid, TRUE);
    gtk_widget_set_vexpand(grid, TRUE);

    for(c = 0; c < CP_DIALOG_COLS; c++) {
        GtkWidget *lbl = gtk_label_new(headers[c]);
        gtk_widget_set_hexpand(lbl, TRUE);
        gtk_grid_attach(GTK_GRID(grid), lbl, c, 0, 1, 1);
    }
    for(i = 0; i < MAX_TRACES; i++) {
        GtkWidget *e;
        e = gtk_entry_new();
        gtk_entry_set_max_length(GTK_ENTRY(e), MAX_TOKEN_LENGTH - 1);
        gtk_widget_set_hexpand(e, TRUE);
        gtk_editable_set_width_chars(GTK_EDITABLE(e), 14);
        gtk_grid_attach(GTK_GRID(grid), e, 0, i + 1, 1, 1);
        dlg->entry[i][0] = e;
        e = gtk_entry_new();
        gtk_entry_set_max_length(GTK_ENTRY(e), MAX_TOKEN_LENGTH - 1);
        gtk_widget_set_hexpand(e, TRUE);
        gtk_editable_set_width_chars(GTK_EDITABLE(e), 14);
        gtk_grid_attach(GTK_GRID(grid), e, 1, i + 1, 1, 1);
        dlg->entry[i][1] = e;

        dlg->colorButton[i] = cpCreateColorButton(dlg, i);
        gtk_grid_attach(GTK_GRID(grid), dlg->colorButton[i], 2, i + 1, 1, 1);

        dlg->yaxisDrop[i] = gtk_drop_down_new_from_strings(
            (const char *const[]){"Y", "Y2", "Y3", "Y4", NULL});
        gtk_grid_attach(GTK_GRID(grid), dlg->yaxisDrop[i], 3, i + 1, 1, 1);
        g_signal_connect(dlg->yaxisDrop[i], "notify::selected",
                         G_CALLBACK(cpDataYAxisChanged),
                         GINT_TO_POINTER(i));

        dlg->ysideDrop[i] = gtk_drop_down_new_from_strings(
            (const char *const[]){"Left", "Right", NULL});
        gtk_grid_attach(GTK_GRID(grid), dlg->ysideDrop[i], 4, i + 1, 1, 1);
        g_signal_connect(dlg->ysideDrop[i], "notify::selected",
                         G_CALLBACK(cpDataYSideChanged),
                         GINT_TO_POINTER(i));
    }
    gtk_box_append(GTK_BOX(outer), grid);
    footer = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_halign(footer, GTK_ALIGN_END);
    browse = gtk_button_new_with_label("Apply");
    close = gtk_button_new_with_label("Close");
    gtk_box_append(GTK_BOX(footer), browse);
    gtk_box_append(GTK_BOX(footer), close);
    gtk_box_append(GTK_BOX(outer), footer);
    gtk_window_set_child(GTK_WINDOW(win), outer);
    g_signal_connect(browse, "clicked",
                     G_CALLBACK(cpDataApplyClicked), NULL);
    g_signal_connect(close, "clicked",
                     G_CALLBACK(cpDataCloseClicked), NULL);
    g_signal_connect(win, "close-request",
                     G_CALLBACK(cpDataCloseRequest), NULL);
}

void updateCartesianPlotDataDialogGtk(void)
{
    CpDataDialog *dlg = cpDataDialog;
    int i;
    if(!dlg) return;
    for(i = 0; i < MAX_TRACES; i++)
        dlg->tempTrace[i] = globalResourceBundle.cpData[i];
    cpDataResetDialog(dlg);
}

void popupCartesianPlotDataDialog(void)
{
    CpDataDialog *dlg;
    if(!cpDataDialog) cpDataBuildDialog();
    dlg = cpDataDialog;
    if(!dlg || !dlg->window) return;
    /* Original createCartesianPlotDataDialog initialized tempTraces from the
       bundle; updateCartesianPlotDataDialog does the same on popup. */
    for(int i = 0; i < MAX_TRACES; i++)
        dlg->tempTrace[i] = globalResourceBundle.cpData[i];
    cpDataResetDialog(dlg);
    gtk_window_present(GTK_WINDOW(dlg->window));
}

/* ------------------------------------------------------------------ */
/* Cartesian Plot Axis dialog                                         */
/* ------------------------------------------------------------------ */
typedef struct
{
    MedmCartesianPlot *pcp;
    Boolean isMax;
    int axis;
} CpAxisEntryCtx;

typedef struct
{
    GtkWidget *window;
    GtkWidget *styleDrop[5];
    GtkWidget *rangeDrop[5];
    GtkWidget *minEntry[5];
    GtkWidget *maxEntry[5];
    GtkWidget *timeFormatDrop;
    Boolean updating;
    Boolean executeMode;
    MedmCartesianPlot *pcp;
} CpAxisDialog;

static CpAxisDialog *cpAxisDialog = NULL;

static const int cpAxisStyleXVals[] = { LINEAR_AXIS, LOG10_AXIS, TIME_AXIS };
static const int cpAxisStyleYVals[] = { LINEAR_AXIS, LOG10_AXIS };
static const int cpAxisRangeVals[] = { CHANNEL_RANGE, USER_SPECIFIED_RANGE,
                                       AUTO_SCALE_RANGE };

static const char *cpAxisStyleStrings[] = {
    "linear", "log10", "time", NULL
};
static const char *cpAxisStyleYStrings[] = {
    "linear", "log10", NULL
};
static const char *cpAxisRangeStrings[] = {
    "from channel", "user-specified", "auto-scale", NULL
};

static void cpAxisSetEntrySensitive(CpAxisDialog *dlg, int i)
{
    Boolean user = (globalResourceBundle.axis[i].rangeStyle ==
                    USER_SPECIFIED_RANGE);
    if(dlg->minEntry[i]) gtk_widget_set_sensitive(dlg->minEntry[i], user);
    if(dlg->maxEntry[i]) gtk_widget_set_sensitive(dlg->maxEntry[i], user);
}

static void cpAxisSetTimeSensitive(CpAxisDialog *dlg)
{
    Boolean time = (globalResourceBundle.axis[X_AXIS_ELEMENT].axisStyle ==
                    TIME_AXIS);
    if(dlg->timeFormatDrop)
        gtk_widget_set_sensitive(dlg->timeFormatDrop, time);
}

static void cpAxisSetMinMaxText(CpAxisDialog *dlg, int i,
                                double minVal, double maxVal)
{
    char string[MAX_TOKEN_LENGTH];
    if(dlg->minEntry[i]) {
        sprintf(string, "%f", minVal);
        stripFmtZeroes(string);
        gtk_editable_set_text(GTK_EDITABLE(dlg->minEntry[i]), string);
    }
    if(dlg->maxEntry[i]) {
        sprintf(string, "%f", maxVal);
        stripFmtZeroes(string);
        gtk_editable_set_text(GTK_EDITABLE(dlg->maxEntry[i]), string);
    }
}

static void cpAxisDialogApplyChoice(CpAxisDialog *dlg, int i,
                                    Boolean isStyle, int value)
{
    DisplayInfo *di = currentDisplayInfo;
    MedmPlot *plot;
    DlPlotAxisDefinition oldAxes[5];
    Boolean editUndo;

    if(!dlg) return;
    editUndo = (!dlg->executeMode && di) ? True : False;
    if(editUndo) memcpy(oldAxes, globalResourceBundle.axis, sizeof(oldAxes));
    if(dlg->executeMode) {
        dlg->pcp = medmGetExecuteCartesianPlotPcp();
        plot = medmGetExecuteCartesianPlot();
        if(!dlg->pcp || !plot) return;
    } else {
        plot = NULL;
    }

    if(isStyle) {
        globalResourceBundle.axis[i].axisStyle =
            (CartesianPlotAxisStyle)value;
        if(dlg->executeMode && plot) {
            if(i == X_AXIS_ELEMENT) {
                dlg->pcp->timeScale = (value == TIME_AXIS) ? True : False;
                if(value == TIME_AXIS) {
                    int tf = (int)globalResourceBundle.axis[0].timeFormat -
                        (int)FIRST_CP_TIME_FORMAT;
                    if(tf < 0 || tf >= NUM_CP_TIME_FORMAT) tf = 0;
                    CpSetAxisTime(plot, CP_X, time900101,
                                  cpTimeFormatString[tf]);
                } else if(value == LOG10_AXIS) {
                    CpSetAxisLog(plot, CP_X);
                } else {
                    CpSetAxisLinear(plot, CP_X);
                }
            } else {
                switch(i) {
                case Y1_AXIS_ELEMENT:
                    CpSetAxisLinear(plot, CP_Y);
                    if(value == LOG10_AXIS) CpSetAxisLog(plot, CP_Y);
                    break;
                case Y2_AXIS_ELEMENT:
                    CpSetAxisLinear(plot, CP_Y2);
                    if(value == LOG10_AXIS) CpSetAxisLog(plot, CP_Y2);
                    break;
                case Y3_AXIS_ELEMENT:
                    CpSetAxisLinear(plot, CP_Y3);
                    if(value == LOG10_AXIS) CpSetAxisLog(plot, CP_Y3);
                    break;
                case Y4_AXIS_ELEMENT:
                    CpSetAxisLinear(plot, CP_Y4);
                    if(value == LOG10_AXIS) CpSetAxisLog(plot, CP_Y4);
                    break;
                }
            }
        } else if(di) {
            applyBundleAxesToSelectedCartesian(di, editUndo ? oldAxes : NULL);
        }
        cpAxisSetTimeSensitive(dlg);
    } else {
        globalResourceBundle.axis[i].rangeStyle =
            (CartesianPlotRangeStyle)value;
        cpAxisSetEntrySensitive(dlg, i);
        if(dlg->executeMode && plot) {
            int cpAxis = i; /* CP_X..CP_Y4 match axis indices */
            XcVType minF, maxF, tickF;
            if(value == USER_SPECIFIED_RANGE) {
                const char *smin = dlg->minEntry[i] ?
                    gtk_editable_get_text(GTK_EDITABLE(dlg->minEntry[i])) :
                    "";
                const char *smax = dlg->maxEntry[i] ?
                    gtk_editable_get_text(GTK_EDITABLE(dlg->maxEntry[i])) :
                    "";
                if(smin && *smin && smax && *smax) {
                    minF.fval = (float)atof(smin);
                    maxF.fval = (float)atof(smax);
                } else {
                    CpGetAxisMaxMin(plot, cpAxis, &maxF, &minF);
                }
                globalResourceBundle.axis[i].minRange = minF.fval;
                globalResourceBundle.axis[i].maxRange = maxF.fval;
                cpAxisSetMinMaxText(dlg, i, minF.fval, maxF.fval);
                tickF.fval = (float)((maxF.fval - minF.fval) / 4.0);
                {
                    char string[24];
                    int k, iPrec;
                    sprintf(string, "%f", tickF.fval);
                    k = (int)strlen(string) - 1;
                    while(k >= 0 && string[k] == '0') k--;
                    iPrec = k;
                    while(k >= 0 && string[k] != '.') k--;
                    iPrec = iPrec - k;
                    CpSetAxisAll(plot, cpAxis, maxF, minF, tickF, tickF,
                                 iPrec);
                }
                dlg->pcp->axisRange[i].isCurrentlyFromChannel = False;
            } else if(value == CHANNEL_RANGE) {
                minF.fval = dlg->pcp->axisRange[i].axisMin;
                maxF.fval = dlg->pcp->axisRange[i].axisMax;
                CpSetAxisChannel(plot, cpAxis, maxF, minF);
                dlg->pcp->axisRange[i].isCurrentlyFromChannel = True;
            } else {
                CpSetAxisAuto(plot, cpAxis);
                dlg->pcp->axisRange[i].isCurrentlyFromChannel = False;
            }
        } else if(di) {
            if(value == USER_SPECIFIED_RANGE)
                cpAxisSetMinMaxText(dlg, i,
                    globalResourceBundle.axis[i].minRange,
                    globalResourceBundle.axis[i].maxRange);
            applyBundleAxesToSelectedCartesian(di, editUndo ? oldAxes : NULL);
        }
    }
}

static void cpAxisStyleChanged(GObject *obj, GParamSpec *pspec,
                               gpointer user_data)
{
    CpAxisDialog *dlg = cpAxisDialog;
    int i = GPOINTER_TO_INT(user_data);
    guint sel;
    const int *vals = (i == 0) ? cpAxisStyleXVals : cpAxisStyleYVals;
    UNREFERENCED(pspec);
    if(!dlg || dlg->updating) return;
    sel = gtk_drop_down_get_selected(GTK_DROP_DOWN(obj));
    if(i == 0) {
        if(sel > 2) return;
    } else {
        if(sel > 1) return;
    }
    cpAxisDialogApplyChoice(dlg, i, True, vals[sel]);
}

static void cpAxisRangeChanged(GObject *obj, GParamSpec *pspec,
                               gpointer user_data)
{
    CpAxisDialog *dlg = cpAxisDialog;
    int i = GPOINTER_TO_INT(user_data);
    guint sel;
    UNREFERENCED(pspec);
    if(!dlg || dlg->updating) return;
    sel = gtk_drop_down_get_selected(GTK_DROP_DOWN(obj));
    if(sel > 2) return;
    cpAxisDialogApplyChoice(dlg, i, False, cpAxisRangeVals[sel]);
}

static void cpAxisEntryActivate(GtkEditable *editable, gpointer user_data)
{
    CpAxisEntryCtx *ec = (CpAxisEntryCtx *)user_data;
    CpAxisDialog *dlg = cpAxisDialog;
    DisplayInfo *di = currentDisplayInfo;
    const char *s;
    char *end = NULL;
    double val;
    XcVType minF, maxF, tickF;
    MedmPlot *plot;
    DlPlotAxisDefinition oldAxes[5];
    Boolean editUndo;

    if(!dlg || !ec) return;
    s = gtk_editable_get_text(editable);
    if(!s) return;
    val = g_ascii_strtod(s, &end);
    if(!end || end == s || *end) {
        /* restore the committed value */
        char buf[MAX_TOKEN_LENGTH];
        sprintf(buf, "%f", ec->isMax ?
                globalResourceBundle.axis[ec->axis].maxRange :
                globalResourceBundle.axis[ec->axis].minRange);
        stripFmtZeroes(buf);
        gtk_editable_set_text(editable, buf);
        return;
    }
    editUndo = (!dlg->executeMode && di) ? True : False;
    if(editUndo) memcpy(oldAxes, globalResourceBundle.axis, sizeof(oldAxes));
    if(ec->isMax) globalResourceBundle.axis[ec->axis].maxRange = (float)val;
    else globalResourceBundle.axis[ec->axis].minRange = (float)val;

    if(dlg->executeMode) {
        dlg->pcp = medmGetExecuteCartesianPlotPcp();
        plot = medmGetExecuteCartesianPlot();
        if(!dlg->pcp || !plot) return;
        minF.fval = globalResourceBundle.axis[ec->axis].minRange;
        maxF.fval = globalResourceBundle.axis[ec->axis].maxRange;
        tickF.fval = (float)((maxF.fval - minF.fval) / 4.0);
        {
            char string[24];
            int k, iPrec;
            sprintf(string, "%f", tickF.fval);
            k = (int)strlen(string) - 1;
            while(k >= 0 && string[k] == '0') k--;
            iPrec = k;
            while(k >= 0 && string[k] != '.') k--;
            iPrec = iPrec - k;
            if(ec->isMax)
                CpSetAxisMax(plot, ec->axis, maxF, tickF, tickF, iPrec);
            else
                CpSetAxisMin(plot, ec->axis, minF, tickF, tickF, iPrec);
        }
    } else if(di) {
        applyBundleAxesToSelectedCartesian(di, editUndo ? oldAxes : NULL);
    }
}

static void cpAxisTimeFormatChanged(GObject *obj, GParamSpec *pspec,
                                    gpointer user_data)
{
    CpAxisDialog *dlg = cpAxisDialog;
    DlPlotAxisDefinition oldAxes[5];
    Boolean editUndo;
    guint sel;
    UNREFERENCED(pspec);
    UNREFERENCED(user_data);
    if(!dlg || dlg->updating) return;
    sel = gtk_drop_down_get_selected(GTK_DROP_DOWN(obj));
    if(sel >= NUM_CP_TIME_FORMAT) return;
    editUndo = (!dlg->executeMode && currentDisplayInfo) ? True : False;
    if(editUndo) memcpy(oldAxes, globalResourceBundle.axis, sizeof(oldAxes));
    globalResourceBundle.axis[0].timeFormat =
        (CartesianPlotTimeFormat_t)((int)FIRST_CP_TIME_FORMAT + (int)sel);
    if(dlg->executeMode) {
        MedmPlot *plot = medmGetExecuteCartesianPlot();
        if(plot) CpSetTimeFormat(plot, cpTimeFormatString[sel]);
    } else if(currentDisplayInfo) {
        applyBundleAxesToSelectedCartesian(currentDisplayInfo,
                                           editUndo ? oldAxes : NULL);
    }
}

static void cpAxisCloseClicked(GtkButton *button, gpointer user_data);
static gboolean cpAxisCloseRequest(GtkWindow *window, gpointer data);

static void cpAxisBuildDialog(void)
{
    CpAxisDialog *dlg;
    GtkWidget *win, *outer, *grid, *close;
    static const char *frameLabels[5] = {
        "X Axis", "Y1 Axis", "Y2 Axis", "Y3 Axis", "Y4 Axis"
    };
    GtkWidget *timeLabel = NULL;
    int i;

    dlg = (CpAxisDialog *)calloc(1, sizeof(CpAxisDialog));
    if(!dlg) return;
    cpAxisDialog = dlg;
    win = medmGtkCreateUtilityWindow("Cartesian Plot Axis Data");
    dlg->window = win;
    gtk_window_set_default_size(GTK_WINDOW(win), 296, 1030);
    gtk_window_set_resizable(GTK_WINDOW(win), TRUE);
    outer = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_margin_start(outer, 8);
    gtk_widget_set_margin_end(outer, 8);
    gtk_widget_set_margin_top(outer, 8);
    gtk_widget_set_margin_bottom(outer, 8);
    grid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(grid), 4);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 6);
    gtk_widget_set_hexpand(grid, TRUE);
    gtk_widget_set_vexpand(grid, TRUE);

    for(i = 0; i < 5; i++) {
        GtkWidget *frame, *fbox;
        GtkWidget *lbl;

        frame = gtk_frame_new(frameLabels[i]);
        fbox = gtk_grid_new();
        gtk_grid_set_row_spacing(GTK_GRID(fbox), 3);
        gtk_grid_set_column_spacing(GTK_GRID(fbox), 6);
        gtk_widget_set_margin_start(fbox, 6);
        gtk_widget_set_margin_end(fbox, 6);
        gtk_widget_set_margin_top(fbox, 4);
        gtk_widget_set_margin_bottom(fbox, 6);
        gtk_frame_set_child(GTK_FRAME(frame), fbox);

        lbl = gtk_label_new("Axis Style");
        gtk_widget_set_halign(lbl, GTK_ALIGN_END);
        gtk_grid_attach(GTK_GRID(fbox), lbl, 0, 0, 1, 1);
        dlg->styleDrop[i] = gtk_drop_down_new_from_strings(
            i == 0 ? cpAxisStyleStrings : cpAxisStyleYStrings);
        gtk_widget_set_hexpand(dlg->styleDrop[i], TRUE);
        gtk_grid_attach(GTK_GRID(fbox), dlg->styleDrop[i], 1, 0, 1, 1);
        g_signal_connect(dlg->styleDrop[i], "notify::selected",
                         G_CALLBACK(cpAxisStyleChanged), GINT_TO_POINTER(i));

        lbl = gtk_label_new("Axis Range");
        gtk_widget_set_halign(lbl, GTK_ALIGN_END);
        gtk_grid_attach(GTK_GRID(fbox), lbl, 0, 1, 1, 1);
        dlg->rangeDrop[i] = gtk_drop_down_new_from_strings(
            cpAxisRangeStrings);
        gtk_widget_set_hexpand(dlg->rangeDrop[i], TRUE);
        gtk_grid_attach(GTK_GRID(fbox), dlg->rangeDrop[i], 1, 1, 1, 1);
        g_signal_connect(dlg->rangeDrop[i], "notify::selected",
                         G_CALLBACK(cpAxisRangeChanged), GINT_TO_POINTER(i));

        lbl = gtk_label_new("Minimum Value");
        gtk_widget_set_halign(lbl, GTK_ALIGN_END);
        gtk_grid_attach(GTK_GRID(fbox), lbl, 0, 2, 1, 1);
        dlg->minEntry[i] = gtk_entry_new();
        gtk_widget_set_hexpand(dlg->minEntry[i], TRUE);
        gtk_grid_attach(GTK_GRID(fbox), dlg->minEntry[i], 1, 2, 1, 1);

        lbl = gtk_label_new("Maximum Value");
        gtk_widget_set_halign(lbl, GTK_ALIGN_END);
        gtk_grid_attach(GTK_GRID(fbox), lbl, 0, 3, 1, 1);
        dlg->maxEntry[i] = gtk_entry_new();
        gtk_widget_set_hexpand(dlg->maxEntry[i], TRUE);
        gtk_grid_attach(GTK_GRID(fbox), dlg->maxEntry[i], 1, 3, 1, 1);

        if(i == X_AXIS_ELEMENT) {
            timeLabel = gtk_label_new("Time format");
            gtk_widget_set_halign(timeLabel, GTK_ALIGN_END);
            gtk_grid_attach(GTK_GRID(fbox), timeLabel, 0, 4, 1, 1);
            dlg->timeFormatDrop = gtk_drop_down_new_from_strings(
                (const char *const *)cpTimeFormatString);
            gtk_widget_set_hexpand(dlg->timeFormatDrop, TRUE);
            gtk_grid_attach(GTK_GRID(fbox), dlg->timeFormatDrop, 1, 4, 1, 1);
            g_signal_connect(dlg->timeFormatDrop, "notify::selected",
                             G_CALLBACK(cpAxisTimeFormatChanged), NULL);
        }
        {
            CpAxisEntryCtx *cmin = (CpAxisEntryCtx *)calloc(1,
                sizeof(CpAxisEntryCtx));
            CpAxisEntryCtx *cmax = (CpAxisEntryCtx *)calloc(1,
                sizeof(CpAxisEntryCtx));
            cmin->axis = i; cmin->isMax = False;
            cmax->axis = i; cmax->isMax = True;
            g_object_set_data_full(G_OBJECT(dlg->minEntry[i]),
                                   "medm-cp-axis-entry", cmin, free);
            g_object_set_data_full(G_OBJECT(dlg->maxEntry[i]),
                                   "medm-cp-axis-entry", cmax, free);
            g_signal_connect(dlg->minEntry[i], "activate",
                             G_CALLBACK(cpAxisEntryActivate), cmin);
            g_signal_connect(dlg->maxEntry[i], "activate",
                             G_CALLBACK(cpAxisEntryActivate), cmax);
        }
        gtk_grid_attach(GTK_GRID(grid), frame, 0, i, 1, 1);
    }

    {
        GtkWidget *scroll = gtk_scrolled_window_new();
        gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll),
            GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
        gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), grid);
        gtk_widget_set_vexpand(scroll, TRUE);
        gtk_box_append(GTK_BOX(outer), scroll);
    }
    {
        GtkWidget *footer = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        gtk_widget_set_halign(footer, GTK_ALIGN_END);
        close = gtk_button_new_with_label("Close");
        gtk_box_append(GTK_BOX(footer), close);
        gtk_box_append(GTK_BOX(outer), footer);
        g_signal_connect_swapped(close, "clicked",
                                 G_CALLBACK(cpAxisCloseClicked), NULL);
    }
    gtk_window_set_child(GTK_WINDOW(win), outer);
    g_signal_connect(win, "close-request",
                     G_CALLBACK(cpAxisCloseRequest), NULL);
}

static void cpAxisResetDialogFromBundle(CpAxisDialog *dlg)
{
    int i;
    if(!dlg) return;
    dlg->updating = True;
    for(i = X_AXIS_ELEMENT; i <= Y4_AXIS_ELEMENT; i++) {
        int styleIdx = (int)globalResourceBundle.axis[i].axisStyle -
            (int)FIRST_CARTESIAN_PLOT_AXIS_STYLE;
        int rangeIdx = (int)globalResourceBundle.axis[i].rangeStyle -
            (int)FIRST_CARTESIAN_PLOT_RANGE_STYLE;
        if(i == 0) {
            if(styleIdx < 0 || styleIdx > 2) styleIdx = 0;
        } else {
            if(styleIdx < 0 || styleIdx > 1) styleIdx = 0;
        }
        if(rangeIdx < 0 || rangeIdx > 2) rangeIdx = 0;
        gtk_drop_down_set_selected(GTK_DROP_DOWN(dlg->styleDrop[i]),
                                   (guint)styleIdx);
        gtk_drop_down_set_selected(GTK_DROP_DOWN(dlg->rangeDrop[i]),
                                   (guint)rangeIdx);
        if(globalResourceBundle.axis[i].rangeStyle == USER_SPECIFIED_RANGE) {
            cpAxisSetMinMaxText(dlg, i,
                globalResourceBundle.axis[i].minRange,
                globalResourceBundle.axis[i].maxRange);
        }
        cpAxisSetEntrySensitive(dlg, i);
    }
    if(dlg->timeFormatDrop) {
        int tf = (int)globalResourceBundle.axis[0].timeFormat -
            (int)FIRST_CP_TIME_FORMAT;
        if(tf < 0 || tf >= NUM_CP_TIME_FORMAT) tf = 0;
        gtk_drop_down_set_selected(GTK_DROP_DOWN(dlg->timeFormatDrop),
                                   (guint)tf);
    }
    cpAxisSetTimeSensitive(dlg);
    dlg->updating = False;
}

static void cpAxisResetDialogFromPlot(CpAxisDialog *dlg, MedmCartesianPlot *pcp,
                                      MedmPlot *plot)
{
    XtPointer userData = NULL;
    Boolean xTime = False, xLog = False, y1Log = False, y2Log = False,
        y3Log = False, y4Log = False, xAuto = False, y1Auto = False,
        y2Auto = False, y3Auto = False, y4Auto = False;
    char *timeFormat = NULL;
    XcVType xMax, y1Max, y2Max, y3Max, y4Max, xMin, y1Min, y2Min,
        y3Min, y4Min;
    Boolean fromChan[5];
    XcVType mins[5], maxs[5];
    Boolean logs[5], autos[5];
    int i;

    if(!dlg || !plot || !pcp) return;
    memset(&xMax, 0, sizeof(xMax));
    CpGetAxisInfo(plot, &userData, &xTime, &timeFormat,
                  &xLog, &y1Log, &y2Log, &y3Log, &y4Log,
                  &xAuto, &y1Auto, &y2Auto, &y3Auto, &y4Auto,
                  &xMax, &y1Max, &y2Max, &y3Max, &y4Max,
                  &xMin, &y1Min, &y2Min, &y3Min, &y4Min);
    fromChan[0] = pcp->axisRange[X_AXIS_ELEMENT].isCurrentlyFromChannel;
    fromChan[1] = pcp->axisRange[Y1_AXIS_ELEMENT].isCurrentlyFromChannel;
    fromChan[2] = pcp->axisRange[Y2_AXIS_ELEMENT].isCurrentlyFromChannel;
    fromChan[3] = pcp->axisRange[Y3_AXIS_ELEMENT].isCurrentlyFromChannel;
    fromChan[4] = pcp->axisRange[Y4_AXIS_ELEMENT].isCurrentlyFromChannel;
    logs[0] = xLog || xTime; logs[1] = y1Log; logs[2] = y2Log;
    logs[3] = y3Log; logs[4] = y4Log;
    autos[0] = xAuto; autos[1] = y1Auto; autos[2] = y2Auto;
    autos[3] = y3Auto; autos[4] = y4Auto;
    mins[0] = xMin; maxs[0] = xMax;
    mins[1] = y1Min; maxs[1] = y1Max;
    mins[2] = y2Min; maxs[2] = y2Max;
    mins[3] = y3Min; maxs[3] = y3Max;
    mins[4] = y4Min; maxs[4] = y4Max;

    dlg->updating = True;
    for(i = 0; i < 5; i++) {
        int styleIdx;
        int rangeIdx;
        if(i == 0) {
            if(xTime) styleIdx = 2;
            else styleIdx = xLog ? 1 : 0;
        } else {
            styleIdx = logs[i] ? 1 : 0;
        }
        if(fromChan[i]) rangeIdx = 0;
        else if(autos[i]) rangeIdx = 2;
        else rangeIdx = 1;
        gtk_drop_down_set_selected(GTK_DROP_DOWN(dlg->styleDrop[i]),
                                   (guint)styleIdx);
        gtk_drop_down_set_selected(GTK_DROP_DOWN(dlg->rangeDrop[i]),
                                   (guint)rangeIdx);
        if(rangeIdx == 1)
            cpAxisSetMinMaxText(dlg, i, mins[i].fval, maxs[i].fval);
        globalResourceBundle.axis[i].axisStyle =
            (CartesianPlotAxisStyle)((int)FIRST_CARTESIAN_PLOT_AXIS_STYLE +
                                     styleIdx);
        globalResourceBundle.axis[i].rangeStyle =
            (CartesianPlotRangeStyle)((int)FIRST_CARTESIAN_PLOT_RANGE_STYLE +
                                      rangeIdx);
        if(rangeIdx == 1) {
            globalResourceBundle.axis[i].minRange = mins[i].fval;
            globalResourceBundle.axis[i].maxRange = maxs[i].fval;
        }
        cpAxisSetEntrySensitive(dlg, i);
    }
    if(dlg->timeFormatDrop) {
        int tf = 0;
        if(timeFormat) {
            int k;
            for(k = 0; k < NUM_CP_TIME_FORMAT; k++) {
                if(!strcmp(cpTimeFormatString[k], timeFormat)) {
                    tf = k;
                    break;
                }
            }
        }
        gtk_drop_down_set_selected(GTK_DROP_DOWN(dlg->timeFormatDrop),
                                   (guint)tf);
        globalResourceBundle.axis[0].timeFormat =
            (CartesianPlotTimeFormat_t)((int)FIRST_CP_TIME_FORMAT + tf);
    }
    cpAxisSetTimeSensitive(dlg);
    dlg->updating = False;
}

static void cpAxisCloseClicked(GtkButton *button, gpointer user_data)
{
    UNREFERENCED(button);
    UNREFERENCED(user_data);
    if(cpAxisDialog && cpAxisDialog->window)
        gtk_widget_set_visible(cpAxisDialog->window, FALSE);
    if(cpAxisDialog) {
        cpAxisDialog->pcp = NULL;
        cpAxisDialog->executeMode = False;
    }
    medmSetExecuteCartesianPlotElement(NULL);
}

static gboolean cpAxisCloseRequest(GtkWindow *window, gpointer data)
{
    UNREFERENCED(window);
    UNREFERENCED(data);
    cpAxisCloseClicked(NULL, NULL);
    return TRUE;
}

void updateCartesianPlotAxisDialogGtk(void)
{
    CpAxisDialog *dlg = cpAxisDialog;
    if(!dlg) return;
    if(dlg->executeMode) {
        MedmPlot *plot = medmGetExecuteCartesianPlot();
        cpAxisResetDialogFromPlot(dlg, dlg->pcp, plot);
    } else {
        cpAxisResetDialogFromBundle(dlg);
    }
}

void popupCartesianPlotAxisDialog(Boolean execute)
{
    CpAxisDialog *dlg;
    if(!cpAxisDialog) cpAxisBuildDialog();
    dlg = cpAxisDialog;
    if(!dlg || !dlg->window) return;
    dlg->executeMode = (execute && globalDisplayListTraversalMode == DL_EXECUTE)
        ? True : False;
    if(dlg->executeMode) {
        MedmCartesianPlot *pcp = medmGetExecuteCartesianPlotPcp();
        DlElement *el = pcp ? pcp->dlElement : NULL;
        if(!pcp || !pcp->plot || !el) return;
        dlg->pcp = pcp;
        syncBundleFromCartesianElement(el);
        cpAxisResetDialogFromPlot(dlg, pcp, pcp->plot);
    } else {
        dlg->pcp = NULL;
        cpAxisResetDialogFromBundle(dlg);
    }
    gtk_window_present(GTK_WINDOW(dlg->window));
}

void resetCartesianPlotDialogsGtk(void)
{
    if(cpDataDialog && cpDataDialog->window)
        gtk_widget_set_visible(cpDataDialog->window, FALSE);
    if(cpAxisDialog && cpAxisDialog->window)
        gtk_widget_set_visible(cpAxisDialog->window, FALSE);
    if(cpAxisDialog) {
        cpAxisDialog->pcp = NULL;
        cpAxisDialog->executeMode = False;
    }
}
