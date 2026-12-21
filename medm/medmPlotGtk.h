/*************************************************************************\
 * GTK4/Cairo plot backend for Cartesian Plot.
 *
 * This header preserves the generic Cp* data/axis API and the MedmCartesianPlot
 * runtime model from medmCartesianPlot.h/medmSciPlot.h, replacing the Xt/SciPlot
 * widget with an opaque Cairo plot object.
\*************************************************************************/

#ifndef __MEDM_PLOTGTK_H__
#define __MEDM_PLOTGTK_H__

#include "medm.h"

#ifndef CP_X
#  define CP_X 0
#  define CP_Y 1
#  define CP_Y2 2
#  define CP_Y3 3
#  define CP_Y4 4
#endif

#ifndef CP_LINE_SOLID
#  define CP_LINE_SOLID 0
#  define CP_LINE_NONE 1
#  define CP_LINE_STEP 2
#endif

#ifndef CP_FAST
#  define CP_FAST 0
#  define CP_FULL 1
#endif

#ifndef CP_GENERAL
#  define CP_GENERAL 0
#  define INVALID_LISTID -1
#endif

#ifndef XtLINE_NONE
#  define XtLINE_NONE 0
#  define XtLINE_SOLID 1
#  define XtLINE_DOTTED 2
#  define XtLINE_WIDEDOT 3
#  define XtLINE_USERDASH 4
#  define XtLINE_STEP 5
#endif

#ifndef XtMARKER_NONE
#  define XtMARKER_NONE 0
#  define XtMARKER_CIRCLE 1
#  define XtMARKER_SQUARE 2
#  define XtMARKER_UTRIANGLE 3
#  define XtMARKER_DTRIANGLE 4
#  define XtMARKER_LTRIANGLE 5
#  define XtMARKER_RTRIANGLE 6
#  define XtMARKER_DIAMOND 7
#  define XtMARKER_HOURGLASS 8
#  define XtMARKER_BOWTIE 9
#  define XtMARKER_FCIRCLE 10
#  define XtMARKER_FSQUARE 11
#  define XtMARKER_FUTRIANGLE 12
#  define XtMARKER_FDTRIANGLE 13
#  define XtMARKER_FLTRIANGLE 14
#  define XtMARKER_FRTRIANGLE 15
#  define XtMARKER_FDIAMOND 16
#  define XtMARKER_FHOURGLASS 17
#  define XtMARKER_FBOWTIE 18
#  define XtMARKER_DOT 19
#  define XtMARKER_HTEXT 20
#  define XtMARKER_VTEXT 21
#endif

#ifndef TITLE_SCALE_FACTOR
#  define TITLE_SCALE_FACTOR 20
#endif
#ifndef AXES_SCALE_FACTOR
#  define AXES_SCALE_FACTOR 27
#endif

/* Structures */

typedef struct
{
    int npoints;
    int pointsUsed;
    int listid;
    double *xp;
    double *yp;
} CpDataSet;

typedef struct
{
    int        nsets;
    CpDataSet *data;
} CpData, *CpDataHandle;

typedef int CpDataType;

/* Runtime state for Cartesian Plot (kept close to original
 * medmCartesianPlot.h) */

typedef struct
{
    float axisMin;
    float axisMax;
    Boolean isCurrentlyFromChannel;
} CartesianPlotAxisRange;

typedef enum
{
    CP_XYScalar,
    CP_XScalar,
    CP_YScalar,
    CP_XVector,
    CP_YVector,
    CP_XVectorYScalar,
    CP_YVectorXScalar,
    CP_XYVector
} XYChannelTypeEnum;

typedef struct _MedmPlot MedmPlot;

typedef struct
{
    struct _MedmCartesianPlot *cartesianPlot;
    CpDataHandle hcp;
    int trace;
    Record *recordX;
    Record *recordY;
    XYChannelTypeEnum type;
} XYTrace;

typedef struct _MedmCartesianPlot
{
    DlElement *dlElement;   /* Must be first */
    XYTrace xyTrace[MAX_TRACES];
    XYTrace eraseCh;
    XYTrace triggerCh;
    XYTrace countCh;
    int nTraces;
    int nTracesY1;
    int nTracesY2;
    int nTracesY3;
    int nTracesY4;
    int nPoints;
    CpDataHandle hcp1, hcp2, hcp3, hcp4;
    CartesianPlotAxisRange axisRange[5];
    eraseMode_t eraseMode;
    Boolean dirty1;
    Boolean dirty2;
    Boolean dirty3;
    Boolean dirty4;
    TS_STAMP startTime;
    Boolean timeScale;
    /* GTK/Cairo runtime additions */
    MedmPlot *plot;
    DisplayInfo *displayInfo;
    guint scanTimerId;
} MedmCartesianPlot;

/* ------------------------------------------------------------------ */
/* Cairo plot backend (medmSciPlotGtk.c)                              */
/* ------------------------------------------------------------------ */
MedmPlot *medmPlotCreate(DisplayInfo *displayInfo,
                         DlCartesianPlot *dlCartesianPlot,
                         MedmCartesianPlot *pcp);
void medmPlotDestroy(MedmPlot *w);
void medmPlotResize(MedmPlot *w, unsigned int width, unsigned int height);
void medmPlotRender(MedmPlot *w, cairo_t *cr);
void medmPlotSetDisplayInfo(MedmPlot *w, DisplayInfo *displayInfo);

/* Cp data/axis API (ports of medmSciPlot.c / SciPlot.c) */
CpDataHandle CpDataCreate(MedmPlot *w, CpDataType type, int nsets,
                          int npoints, int axis);
void CpDataDeleteCurves(MedmPlot *w, CpDataHandle hData);
int CpDataGetPointsUsed(CpDataHandle hData, int set);
double CpDataGetXElement(CpDataHandle hData, int set, int point);
double CpDataGetYElement(CpDataHandle hData, int set, int point);
void CpDataDestroy(CpDataHandle hData);
int CpDataSetHole(CpDataHandle hData, double hole);
int CpDataSetPointsUsed(MedmPlot *w, CpDataHandle hData, int set,
                        int npoints);
int CpDataSetXElement(CpDataHandle hData, int set, int point, double x);
int CpDataSetYElement(CpDataHandle hData, int set, int point, double y);

void CpEraseData(MedmPlot *w, int axis, CpDataHandle hData);
void CpGetAxisInfo(MedmPlot *w,
                   XtPointer *userData, Boolean *xAxisIsTime,
                   char **timeFormat,
                   Boolean *xAxisIsLog, Boolean *yAxisIsLog,
                   Boolean *y2AxisIsLog, Boolean *y3AxisIsLog,
                   Boolean *y4AxisIsLog,
                   Boolean *xAxisIsAuto, Boolean *yAxisIsAuto,
                   Boolean *y2AxisIsAuto, Boolean *y3AxisIsAuto,
                   Boolean *y4AxisIsAuto,
                   XcVType *xMaxF, XcVType *yMaxF, XcVType *y2MaxF,
                   XcVType *y3MaxF, XcVType *y4MaxF,
                   XcVType *xMinF, XcVType *yMinF, XcVType *y2MinF,
                   XcVType *y3MinF, XcVType *y4MinF);
void CpGetAxisMaxMin(MedmPlot *w, int axis, XcVType *maxF, XcVType *minF);
void CpSetAxisStyle(MedmPlot *w, CpDataHandle hData, int trace,
                    int lineType, int fillType, XColor color,
                    int pointSize, int Yaxis, int nYaxis, int Yside);
void CpSetAxisAll(MedmPlot *w, int axis, XcVType max, XcVType min,
                  XcVType tick, XcVType num, int precision);
void CpSetAxisMax(MedmPlot *w, int axis, XcVType max, XcVType tick,
                  XcVType num, int precision);
void CpSetAxisMin(MedmPlot *w, int axis, XcVType min, XcVType tick,
                  XcVType num, int precision);
void CpSetAxisAuto(MedmPlot *w, int axis);
void CpSetAxisChannel(MedmPlot *w, int axis, XcVType max, XcVType min);
void CpSetAxisLinear(MedmPlot *w, int axis);
void CpSetAxisLog(MedmPlot *w, int axis);
void CpSetAxisMaxMin(MedmPlot *w, int axis, XcVType max, XcVType min);
void CpSetAxisTime(MedmPlot *w, int axis, time_t base, char *format);
void CpSetData(MedmPlot *w, int axis, CpDataHandle hData);
void CpSetTimeBase(MedmPlot *w, time_t base);
void CpSetTimeFormat(MedmPlot *w, char *format);
void CpUpdateWidget(MedmPlot *w, int full);

/* Time format strings (also used by dialogs) */
extern char *cpTimeFormatString[NUM_CP_TIME_FORMAT];

/* Cartesian plot dialogs / interaction (medmCartesianDialogsGtk.c) */
void popupCartesianPlotDataDialog(void);
void popupCartesianPlotAxisDialog(Boolean execute);
void updateCartesianPlotAxisDialogGtk(void);
void updateCartesianPlotDataDialogGtk(void);
void resetCartesianPlotDialogsGtk(void);
MedmCartesianPlot *medmGetExecuteCartesianPlotPcp(void);
MedmPlot *medmGetExecuteCartesianPlot(void);
void medmSetExecuteCartesianPlotElement(DlElement *dlElement);
void medmCartesianPlotMarkDirty(MedmCartesianPlot *pcp);

#endif /* __MEDM_PLOTGTK_H__ */
