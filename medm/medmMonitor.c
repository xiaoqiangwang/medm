/*************************************************************************\
 * Copyright (c) 2002 The University of Chicago, as Operator of Argonne
 * National Laboratory.
 * Copyright (c) 2002 The Regents of the University of California, as
 * Operator of Los Alamos National Laboratory.
 * This file is distributed subject to a Software License Agreement found
 * in the file LICENSE that is included with this distribution.
\*************************************************************************/
/*****************************************************************************
 *
 *     Original Author : Mark Anderson
 *     Second Author   : Frederick Vong
 *     Third Author    : Kenneth Evans, Jr.
 *
 *****************************************************************************
 */

#include "medm.h"
#include "cvtFast.h"
#define DEFAULT_CLR 14
#define DEFAULT_BCLR 3

void monitorAttributeInit(DlMonitor *monitor)
{
  monitor->rdbk[0] = '\0';
  monitor->clr = DEFAULT_CLR;
  monitor->bclr = DEFAULT_BCLR;
}

void plotcomAttributeInit(DlPlotcom *plotcom)
{
  plotcom->title[0] = '\0';
  plotcom->xlabel[0] = '\0';
  plotcom->ylabel[0] = '\0';
  plotcom->y2label[0] = '\0';
  plotcom->y3label[0] = '\0';
  plotcom->y4label[0] = '\0';
  plotcom->clr = DEFAULT_CLR;
  plotcom->bclr = DEFAULT_BCLR;
}

void plotAxisDefinitionInit(DlPlotAxisDefinition *axisDefinition)
{
  axisDefinition->axisStyle = LINEAR_AXIS;
  axisDefinition->rangeStyle = CHANNEL_RANGE;
  axisDefinition->minRange = 0.0;
  axisDefinition->maxRange = 1.0;
  axisDefinition->timeFormat = HHMMSS;
}

void penAttributeInit(DlPen *pen)
{
  pen->chan[0] = '\0';
  pen->clr = DEFAULT_CLR;
  limitsAttributeInit(&(pen->limits));
}

void traceAttributeInit(DlTrace *trace)
{
  trace->xdata[0] = '\0';
  trace->ydata[0] = '\0';
  trace->data_clr = DEFAULT_CLR;
  trace->yaxis = 1;
  trace->yside = 1;
}

void parseMonitor(DisplayInfo *displayInfo, DlMonitor *monitor)
{
  char token[MAX_TOKEN_LENGTH];
  TOKEN tokenType;
  int nestingLevel = 0;

  do
    {
      switch ((tokenType = getToken(displayInfo, token)))
        {
        case T_WORD:
          if (!strcmp(token, "rdbk") ||
              !strcmp(token, "chan"))
            {
              getToken(displayInfo, token);
              getToken(displayInfo, token);
              strcpy(monitor->rdbk, token);
            }
          else if (!strcmp(token, "clr"))
            {
              getToken(displayInfo, token);
              getToken(displayInfo, token);
              monitor->clr = atoi(token) % DL_MAX_COLORS;
            }
          else if (!strcmp(token, "bclr"))
            {
              getToken(displayInfo, token);
              getToken(displayInfo, token);
              monitor->bclr = atoi(token) % DL_MAX_COLORS;
            }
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
    }
  while ((tokenType != T_RIGHT_BRACE) && (nestingLevel > 0) && (tokenType != T_EOF));
}

void parsePlotcom(DisplayInfo *displayInfo, DlPlotcom *plotcom)
{
  char token[MAX_TOKEN_LENGTH];
  TOKEN tokenType;
  int nestingLevel = 0;

  do
    {
      switch ((tokenType = getToken(displayInfo, token)))
        {
        case T_WORD:
          if (!strcmp(token, "title"))
            {
              getToken(displayInfo, token);
              getToken(displayInfo, token);
              strcpy(plotcom->title, token);
            }
          else if (!strcmp(token, "xlabel"))
            {
              getToken(displayInfo, token);
              getToken(displayInfo, token);
              strcpy(plotcom->xlabel, token);
            }
          else if (!strcmp(token, "ylabel"))
            {
              getToken(displayInfo, token);
              getToken(displayInfo, token);
              strcpy(plotcom->ylabel, token);
            }
          else if (!strcmp(token, "y2label"))
            {
              getToken(displayInfo, token);
              getToken(displayInfo, token);
              strcpy(plotcom->y2label, token);
            }
          else if (!strcmp(token, "y3label"))
            {
              getToken(displayInfo, token);
              getToken(displayInfo, token);
              strcpy(plotcom->y3label, token);
            }
          else if (!strcmp(token, "y4label"))
            {
              getToken(displayInfo, token);
              getToken(displayInfo, token);
              strcpy(plotcom->y4label, token);
            }
          else if (!strcmp(token, "package"))
            {
              getToken(displayInfo, token);
              getToken(displayInfo, token);
              strcpy(plotcom->package, token);
            }
          else if (!strcmp(token, "clr"))
            {
              getToken(displayInfo, token);
              getToken(displayInfo, token);
              plotcom->clr = atoi(token) % DL_MAX_COLORS;
            }
          else if (!strcmp(token, "bclr"))
            {
              getToken(displayInfo, token);
              getToken(displayInfo, token);
              plotcom->bclr = atoi(token) % DL_MAX_COLORS;
            }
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
    }
  while ((tokenType != T_RIGHT_BRACE) && (nestingLevel > 0) && (tokenType != T_EOF));
}

/***
 *** PlotAxisDefinition element in each plot type object
 ***/

void parsePlotAxisDefinition(DisplayInfo *displayInfo, DlPlotAxisDefinition *dlPlotAxisDefinition)
{
  char token[MAX_TOKEN_LENGTH];
  TOKEN tokenType;
  int nestingLevel = 0;

  do
    {
      switch ((tokenType = getToken(displayInfo, token)))
        {
        case T_WORD:
          if (!strcmp(token, "axisStyle"))
            {
              getToken(displayInfo, token);
              getToken(displayInfo, token);
              if (!strcmp(token, "linear"))
                dlPlotAxisDefinition->axisStyle = LINEAR_AXIS;
              else if (!strcmp(token, "log10"))
                dlPlotAxisDefinition->axisStyle = LOG10_AXIS;
              else if (!strcmp(token, "time"))
                dlPlotAxisDefinition->axisStyle = TIME_AXIS;
            }
          else if (!strcmp(token, "rangeStyle"))
            {
              getToken(displayInfo, token);
              getToken(displayInfo, token);
              if (!strcmp(token, "from channel"))
                dlPlotAxisDefinition->rangeStyle = CHANNEL_RANGE;
              else if (!strcmp(token, "user-specified"))
                dlPlotAxisDefinition->rangeStyle = USER_SPECIFIED_RANGE;
              else if (!strcmp(token, "auto-scale"))
                dlPlotAxisDefinition->rangeStyle = AUTO_SCALE_RANGE;
            }
          else if (!strcmp(token, "minRange"))
            {
              getToken(displayInfo, token);
              getToken(displayInfo, token);
              dlPlotAxisDefinition->minRange = (float)atof(token);
            }
          else if (!strcmp(token, "maxRange"))
            {
              getToken(displayInfo, token);
              getToken(displayInfo, token);
              dlPlotAxisDefinition->maxRange = (float)atof(token);
            }
          else if (!strcmp(token, "timeFormat"))
            {
              int i;
              getToken(displayInfo, token);
              getToken(displayInfo, token);
              for (i = FIRST_CP_TIME_FORMAT;
                   i < FIRST_CP_TIME_FORMAT + NUM_CP_TIME_FORMAT; i++)
                {
                  if (!strcmp(token, stringValueTable[i]))
                    {
                      dlPlotAxisDefinition->timeFormat = i;
                      break;
                    }
                }
            }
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
    }
  while ((tokenType != T_RIGHT_BRACE) && (nestingLevel > 0) && (tokenType != T_EOF));
}

/***
 *** pen element in each strip chart
 ***/

void parsePen(DisplayInfo *displayInfo, DlPen *pen)
{
  char token[MAX_TOKEN_LENGTH];
  TOKEN tokenType;
  int nestingLevel = 0;

  do
    {
      switch ((tokenType = getToken(displayInfo, token)))
        {
        case T_WORD:
          if (!strcmp(token, "chan"))
            {
              getToken(displayInfo, token);
              getToken(displayInfo, token);
              strcpy(pen->chan, token);
            }
          else if (!strcmp(token, "clr"))
            {
              getToken(displayInfo, token);
              getToken(displayInfo, token);
              pen->clr = atoi(token) % DL_MAX_COLORS;
            }
          else if (!strcmp(token, "limits"))
            {
              parseLimits(displayInfo, &pen->limits);
            }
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
    }
  while ((tokenType != T_RIGHT_BRACE) && (nestingLevel > 0) && (tokenType != T_EOF));
}

/***
 *** trace element in each cartesian plot
 ***/

void parseTrace(DisplayInfo *displayInfo, DlTrace *trace)
{
  char token[MAX_TOKEN_LENGTH];
  TOKEN tokenType;
  int nestingLevel = 0;

  do
    {
      switch ((tokenType = getToken(displayInfo, token)))
        {
        case T_WORD:
          if (!strcmp(token, "xdata"))
            {
              getToken(displayInfo, token);
              getToken(displayInfo, token);
              strcpy(trace->xdata, token);
            }
          else if (!strcmp(token, "ydata"))
            {
              getToken(displayInfo, token);
              getToken(displayInfo, token);
              strcpy(trace->ydata, token);
            }
          else if (!strcmp(token, "data_clr"))
            {
              getToken(displayInfo, token);
              getToken(displayInfo, token);
              trace->data_clr = atoi(token) % DL_MAX_COLORS;
#if defined(XRTGRAPH) || defined(SCIPLOT)
            }
          else if (!strcmp(token, "yaxis"))
            {
              getToken(displayInfo, token);
              getToken(displayInfo, token);
              trace->yaxis = atoi(token);
#endif
#if defined(SCIPLOT)
            }
          else if (!strcmp(token, "yside"))
            {
              getToken(displayInfo, token);
              getToken(displayInfo, token);
              trace->yside = atoi(token);
#endif
            }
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
    }
  while ((tokenType != T_RIGHT_BRACE) && (nestingLevel > 0) && (tokenType != T_EOF));
}

void writeDlMonitor(FILE *stream, DlMonitor *dlMonitor, int level)
{
  int i;
  char indent[16];

  for (i = 0; i < level; i++)
    indent[i] = '\t';
  indent[i] = '\0';

#ifdef SUPPORT_0201XX_FILE_FORMAT
  if (MedmUseNewFileFormat)
    {
#endif
      fprintf(stream, "\n%smonitor {", indent);
      if (dlMonitor->rdbk[0] != '\0')
        fprintf(stream, "\n%s\tchan=\"%s\"", indent, dlMonitor->rdbk);
      fprintf(stream, "\n%s\tclr=%d", indent, dlMonitor->clr);
      fprintf(stream, "\n%s\tbclr=%d", indent, dlMonitor->bclr);
      fprintf(stream, "\n%s}", indent);
#ifdef SUPPORT_0201XX_FILE_FORMAT
    }
  else
    {
      fprintf(stream, "\n%smonitor {", indent);
      fprintf(stream, "\n%s\trdbk=\"%s\"", indent, dlMonitor->rdbk);
      fprintf(stream, "\n%s\tclr=%d", indent, dlMonitor->clr);
      fprintf(stream, "\n%s\tbclr=%d", indent, dlMonitor->bclr);
      fprintf(stream, "\n%s}", indent);
    }
#endif
}

void writeDlPlotcom(FILE *stream, DlPlotcom *dlPlotcom, int level)
{
  int i;
  char indent[16];

  for (i = 0; i < level; i++)
    indent[i] = '\t';
  indent[i] = '\0';

#ifdef SUPPORT_0201XX_FILE_FORMAT
  if (MedmUseNewFileFormat)
    {
#endif
      fprintf(stream, "\n%splotcom {", indent);
      if (dlPlotcom->title[0] != '\0')
        fprintf(stream, "\n%s\ttitle=\"%s\"", indent, dlPlotcom->title);
      if (dlPlotcom->xlabel[0] != '\0')
        fprintf(stream, "\n%s\txlabel=\"%s\"", indent, dlPlotcom->xlabel);
      if (dlPlotcom->ylabel[0] != '\0')
        fprintf(stream, "\n%s\tylabel=\"%s\"", indent, dlPlotcom->ylabel);
      if (dlPlotcom->y2label[0] != '\0')
        fprintf(stream, "\n%s\ty2label=\"%s\"", indent, dlPlotcom->y2label);
      if (dlPlotcom->y3label[0] != '\0')
        fprintf(stream, "\n%s\ty3label=\"%s\"", indent, dlPlotcom->y3label);
      if (dlPlotcom->y4label[0] != '\0')
        fprintf(stream, "\n%s\ty4label=\"%s\"", indent, dlPlotcom->y4label);
      fprintf(stream, "\n%s\tclr=%d", indent, dlPlotcom->clr);
      fprintf(stream, "\n%s\tbclr=%d", indent, dlPlotcom->bclr);
      fprintf(stream, "\n%s}", indent);
#ifdef SUPPORT_0201XX_FILE_FORMAT
    }
  else
    {
      fprintf(stream, "\n%splotcom {", indent);
      fprintf(stream, "\n%s\ttitle=\"%s\"", indent, dlPlotcom->title);
      fprintf(stream, "\n%s\txlabel=\"%s\"", indent, dlPlotcom->xlabel);
      fprintf(stream, "\n%s\tylabel=\"%s\"", indent, dlPlotcom->ylabel);
      fprintf(stream, "\n%s\tclr=%d", indent, dlPlotcom->clr);
      fprintf(stream, "\n%s\tbclr=%d", indent, dlPlotcom->bclr);
      fprintf(stream, "\n%s\tpackage=\"%s\"", indent, dlPlotcom->package);
      fprintf(stream, "\n%s}", indent);
    }
#endif
}

void writeDlPen(FILE *stream, DlPen *dlPen, int index, int level)
{
  int i;
  char indent[16];

#ifdef SUPPORT_0201XX_FILE_FORMAT
  if (MedmUseNewFileFormat)
    {
#endif
      if (dlPen->chan[0] == '\0')
        return;
#ifdef SUPPORT_0201XX_FILE_FORMAT
    }
#endif

  for (i = 0; i < level; i++)
    indent[i] = '\t';
  indent[i] = '\0';

  fprintf(stream, "\n%spen[%d] {", indent, index);
  fprintf(stream, "\n%s\tchan=\"%s\"", indent, dlPen->chan);
  fprintf(stream, "\n%s\tclr=%d", indent, dlPen->clr);
  writeDlLimits(stream, &dlPen->limits, level + 1);
  fprintf(stream, "\n%s}", indent);
}

void writeDlTrace(FILE *stream, DlTrace *dlTrace, int index, int level)
{
  int i;
  char indent[16];

#ifdef SUPPORT_0201XX_FILE_FORMAT
  if (MedmUseNewFileFormat)
    {
#endif
      if ((dlTrace->xdata[0] == '\0') &&
          (dlTrace->ydata[0] == '\0'))
        return;
#ifdef SUPPORT_0201XX_FILE_FORMAT
    }
#endif

  for (i = 0; i < level; i++)
    indent[i] = '\t';
  indent[i] = '\0';

  fprintf(stream, "\n%strace[%d] {", indent, index);
#ifdef SUPPORT_0201XX_FILE_FORMAT
  if (MedmUseNewFileFormat)
    {
#endif
      if (dlTrace->xdata[0] != '\0')
        fprintf(stream, "\n%s\txdata=\"%s\"", indent, dlTrace->xdata);
      if (dlTrace->ydata[0] != '\0')
        fprintf(stream, "\n%s\tydata=\"%s\"", indent, dlTrace->ydata);
#ifdef SUPPORT_0201XX_FILE_FORMAT
    }
  else
    {
      fprintf(stream, "\n%s\txdata=\"%s\"", indent, dlTrace->xdata);
      fprintf(stream, "\n%s\tydata=\"%s\"", indent, dlTrace->ydata);
    }
#endif
  fprintf(stream, "\n%s\tdata_clr=%d", indent, dlTrace->data_clr);
  fprintf(stream, "\n%s\tyaxis=%d", indent, dlTrace->yaxis);
#if defined(SCIPLOT)
  fprintf(stream, "\n%s\tyside=%d", indent, dlTrace->yside);
#endif
  fprintf(stream, "\n%s}", indent);
}

void writeDlPlotAxisDefinition(FILE *stream, DlPlotAxisDefinition *dlPlotAxisDefinition,
                               int axisNumber, int level)
{
  int i;
  char indent[16];

#ifdef SUPPORT_0201XX_FILE_FORMAT
  if (MedmUseNewFileFormat)
    {
#endif
      if ((dlPlotAxisDefinition->axisStyle == LINEAR_AXIS) &&
          (dlPlotAxisDefinition->rangeStyle == CHANNEL_RANGE) &&
          (dlPlotAxisDefinition->minRange == 0.0) &&
          (dlPlotAxisDefinition->maxRange == 1.0))
        return;
#ifdef SUPPORT_0201XX_FILE_FORMAT
    }
#endif

  for (i = 0; i < level; i++)
    indent[i] = '\t';
  indent[i] = '\0';

  switch (axisNumber)
    {
    case X_AXIS_ELEMENT:
      fprintf(stream, "\n%sx_axis {", indent);
      break;
    case Y1_AXIS_ELEMENT:
      fprintf(stream, "\n%sy1_axis {", indent);
      break;
    case Y2_AXIS_ELEMENT:
      fprintf(stream, "\n%sy2_axis {", indent);
      break;
    case Y3_AXIS_ELEMENT:
      fprintf(stream, "\n%sy3_axis {", indent);
      break;
    case Y4_AXIS_ELEMENT:
      fprintf(stream, "\n%sy4_axis {", indent);
      break;
    }
#ifdef SUPPORT_0201XX_FILE_FORMAT
  if (MedmUseNewFileFormat)
    {
#endif
      if (dlPlotAxisDefinition->axisStyle != LINEAR_AXIS)
        fprintf(stream, "\n%s\taxisStyle=\"%s\"", indent,
                stringValueTable[dlPlotAxisDefinition->axisStyle]);
      if (dlPlotAxisDefinition->rangeStyle != CHANNEL_RANGE)
        fprintf(stream, "\n%s\trangeStyle=\"%s\"", indent,
                stringValueTable[dlPlotAxisDefinition->rangeStyle]);
      if (dlPlotAxisDefinition->minRange != 0.0)
        fprintf(stream, "\n%s\tminRange=%f", indent, dlPlotAxisDefinition->minRange);
      if (dlPlotAxisDefinition->maxRange != 1.0)
        fprintf(stream, "\n%s\tmaxRange=%f", indent, dlPlotAxisDefinition->maxRange);
      if (dlPlotAxisDefinition->timeFormat != HHMMSS)
        {
          fprintf(stream, "\n%s\ttimeFormat=\"%s\"", indent,
                  stringValueTable[dlPlotAxisDefinition->timeFormat]);
        }
#ifdef SUPPORT_0201XX_FILE_FORMAT
    }
  else
    {
      fprintf(stream, "\n%s\taxisStyle=\"%s\"", indent,
              stringValueTable[dlPlotAxisDefinition->axisStyle]);
      fprintf(stream, "\n%s\trangeStyle=\"%s\"", indent,
              stringValueTable[dlPlotAxisDefinition->rangeStyle]);
      fprintf(stream, "\n%s\tminRange=%f", indent, dlPlotAxisDefinition->minRange);
      fprintf(stream, "\n%s\tmaxRange=%f", indent, dlPlotAxisDefinition->maxRange);
    }
#endif
  fprintf(stream, "\n%s}", indent);
}

/* GTK/Cairo shared monitor runtime and drawing helpers */
/* ------------------------------------------------------------------ */
/* Shared monitor helpers                                             */
/* ------------------------------------------------------------------ */
void monitorUpdateValueCb(XtPointer cd)
{
    Record *pR = (Record *)cd;
    MedmMonitor *mm = (MedmMonitor *)pR->clientData;
    if(mm && mm->displayInfo) medmRequestRedraw(mm->displayInfo);
}

void monitorUpdateGraphicalInfoCb(XtPointer cd)
{
    Record *pr = (Record *)cd;
    MedmMonitor *mm = (MedmMonitor *)pr->clientData;
    DlLimits *limits;
    double hopr, lopr;
    short precision;

    if(!mm || !mm->limits) return;
    limits = mm->limits;

    switch(pr->dataType) {
    case DBF_STRING:
	medmPostMsg(1, "monitorUpdateGraphicalInfoCb:\n"
	      "  Illegal channel type for %s\n",
	      mm->monitor ? mm->monitor->rdbk : "");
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
	medmPostMsg(1, "monitorUpdateGraphicalInfoCb:\n"
	      "  Unknown channel type for %s\n",
	      mm->monitor ? mm->monitor->rdbk : "");
	return;
    }
    if((hopr == 0.0) && (lopr == 0.0)) hopr += 1.0;

    limits->loprChannel = lopr;
    if(limits->loprSrc != PV_LIMITS_USER &&
      limits->loprUser == LOPR_DEFAULT) {
	limits->loprUser = lopr;
    }
    limits->hoprChannel = hopr;
    if(limits->hoprSrc != PV_LIMITS_USER &&
      limits->hoprUser == HOPR_DEFAULT) {
	limits->hoprUser = hopr;
    }
    limits->precChannel = precision;
    if(limits->precSrc != PV_LIMITS_USER &&
      limits->precUser == PREC_DEFAULT) {
	limits->precUser = precision;
    }
    if(limits->loprSrc == PV_LIMITS_CHANNEL) limits->lopr = lopr;
    if(limits->hoprSrc == PV_LIMITS_CHANNEL) limits->hopr = hopr;
    if(limits->precSrc == PV_LIMITS_CHANNEL) limits->prec = precision;

    if(mm->displayInfo) medmRequestRedraw(mm->displayInfo);
}

void monitorExecute(DisplayInfo *displayInfo, DlElement *dlElement,
                           DlMonitor *monitor, DlLimits *limits)
{
    MedmMonitor *mm;

    if(!displayInfo || !dlElement) return;
    if(dlElement->hidden) return;
    updatePvLimits(limits);

    if(displayInfo->traversalMode == DL_EXECUTE) {
	if(dlElement->data) {
	    mm = (MedmMonitor *)dlElement->data;
	    mm->displayInfo = displayInfo;
	} else {
	    mm = (MedmMonitor *)calloc(1, sizeof(MedmMonitor));
	    if(!mm) {
		medmPrintf(1, "executeDlMonitor: Memory allocation error\n");
		return;
	    }
	    dlElement->data = (void *)mm;
	    mm->dlElement = dlElement;
	    mm->displayInfo = displayInfo;
	    mm->monitor = monitor;
	    mm->limits = limits;
	    mm->record = medmAllocateRecord(monitor->rdbk,
	      monitorUpdateValueCb,
	      monitorUpdateGraphicalInfoCb,
	      (XtPointer)mm);
	}
	dlElement->updateType = DYNAMIC_GRAPHIC;
    } else {
	dlElement->updateType = STATIC_GRAPHIC;
    }
    medmRequestRedraw(displayInfo);
}

void monitorCleanup(DlElement *dlElement)
{
    MedmMonitor *mm;

    if(!dlElement) return;
    mm = (MedmMonitor *)dlElement->data;
    if(mm) {
	if(mm->record) medmDestroyRecord(mm->record);
	dlElement->data = NULL;
	free((char *)mm);
    }
    dlElement->widget = NULL;
}

void monitorDestroy(DisplayInfo *displayInfo, DlElement *dlElement,
                           size_t structSize)
{
    if(!dlElement) return;
    monitorCleanup(dlElement);
    if(dlElement->structure.composite) {
	free((char *)dlElement->structure.composite);
    }
    destroyDlElement(displayInfo, dlElement);
}

Boolean monitorGetStatus(DisplayInfo *displayInfo, DlElement *dlElement,
                                MedmMonitor *mm, double *value,
                                Pixel *fg, Pixel *bg, cairo_t *cr)
{
    DlObject *obj = &dlElement->structure.composite->object;
    Record *pr = mm ? mm->record : NULL;
    DlMonitor *mon = NULL;

    if(mm) mon = mm->monitor;
    if(!mon) return False;

    *bg = displayInfo->colormap ?
        displayInfo->colormap[mon->bclr] : MEDM_RGB(187,187,187);
    *fg = displayInfo->colormap ?
        displayInfo->colormap[mon->clr] : MEDM_RGB(0,0,0);
    *value = 0.0;

    if(displayInfo->traversalMode == DL_EXECUTE) {
        if(!pr || !pr->connected) {
            cairo_set_source_rgb(cr, 1, 1, 1);
            cairo_rectangle(cr, obj->x, obj->y, obj->width, obj->height);
            cairo_fill(cr);
            return False;
        }
        if(!pr->readAccess) {
            cairo_set_source_rgb(cr, 0, 0, 0);
            cairo_rectangle(cr, obj->x, obj->y, obj->width, obj->height);
            cairo_fill(cr);
            return False;
        }
        *value = pr->value;
        if(mm && mm->dlElement) {
            ColorMode cm = STATIC;
            switch(mm->dlElement->type) {
            case DL_Bar:       cm = mm->dlElement->structure.bar->clrmod; break;
            case DL_Indicator: cm = mm->dlElement->structure.indicator->clrmod; break;
            case DL_Meter:     cm = mm->dlElement->structure.meter->clrmod; break;
            default: break;
            }
            if(cm == ALARM) {
                pr->monitorSeverityChanged = True;
                *fg = alarmColor(pr->severity);
            }
        }
    }
    return True;
}

Pixel pixelBlend(Pixel a, Pixel b, double t)
{
    int ar = (a >> 16) & 0xff, ag = (a >> 8) & 0xff, ab = a & 0xff;
    int br = (b >> 16) & 0xff, bg = (b >> 8) & 0xff, bb = b & 0xff;
    int r = ar + (int)((br - ar) * t);
    int g = ag + (int)((bg - ag) * t);
    int bl = ab + (int)((bb - ab) * t);
    return MEDM_RGB(r, g, bl);
}

void medmBevel(cairo_t *cr, double x, double y, double w, double h,
                      Boolean raised, Pixel face)
{
    int t = 2;
    Pixel light = pixelBlend(face, MEDM_RGB(255,255,255), 0.55);
    Pixel dark  = pixelBlend(face, MEDM_RGB(0,0,0), 0.45);
    Pixel tl = raised ? light : dark;
    Pixel br = raised ? dark : light;

    medmSetSourcePixel(cr, face);
    cairo_rectangle(cr, x, y, w, h);
    cairo_fill(cr);

    medmSetSourcePixel(cr, tl);
    cairo_rectangle(cr, x, y, w, t);
    cairo_fill(cr);
    cairo_rectangle(cr, x, y, t, h);
    cairo_fill(cr);

    medmSetSourcePixel(cr, br);
    cairo_rectangle(cr, x, y + h - t, w, t);
    cairo_fill(cr);
    cairo_rectangle(cr, x + w - t, y, t, h);
    cairo_fill(cr);
}

double medmCorrelate(double from_val, double from_range, double to_range)
{
    double percent;

    if(from_range == 0.0) return 0.0;
    percent = (from_val * 100.0) / from_range;
    if(percent < 0.0) percent = 0.0;
    if(percent > 100.0) percent = 100.0;
    return to_range * (percent / 100.0);
}

void monitorFormatValue(double value, short prec, char *buf, size_t n)
{
    /* Original Xc Value uses float formatting; decimals outside 0..8
       are reset to 2 (Value.c MIN_DECIMALS/MAX_DECIMALS). */
    if(prec < 0 || prec > 8) prec = 2;
    cvtFloatToString((float)value, buf, (unsigned short)prec);
    buf[n - 1] = '\0';
}

void monitorFillRect(cairo_t *cr, int x, int y, int w, int h,
                            Pixel color)
{
    if(w <= 0 || h <= 0) return;
    cairo_save(cr);
    cairo_set_antialias(cr, CAIRO_ANTIALIAS_NONE);
    medmSetSourcePixel(cr, color);
    cairo_rectangle(cr, x, y, w, h);
    cairo_fill(cr);
    cairo_restore(cr);
}

void monitorHLine(cairo_t *cr, int x1, int x2, int y, Pixel color)
{
    int t;
    if(x1 > x2) { t = x1; x1 = x2; x2 = t; }
    monitorFillRect(cr, x1, y, x2 - x1 + 1, 1, color);
}

void monitorVLine(cairo_t *cr, int x, int y1, int y2, Pixel color)
{
    int t;
    if(y1 > y2) { t = y1; y1 = y2; y2 = t; }
    monitorFillRect(cr, x, y1, 1, y2 - y1 + 1, color);
}

/* Integer scanline polygon fill matching X11 XFillPolygon pixel coverage
   (sample at pixel coordinates, ceiling of edge intersections, right edge
   exclusive as ceil(right)-1). */
void monitorFillPolygon(cairo_t *cr, const int pts[][2], int n,
                               int clipX, int clipY, int clipW, int clipH,
                               Pixel color)
{
    int minY = pts[0][1], maxY = pts[0][1];
    int y, i;
    int clipX2 = clipX + clipW, clipY2 = clipY + clipH;

    if(n < 3 || clipW <= 0 || clipH <= 0) return;
    for(i = 1; i < n; i++) {
        if(pts[i][1] < minY) minY = pts[i][1];
        if(pts[i][1] > maxY) maxY = pts[i][1];
    }
    if(minY < clipY) minY = clipY;
    if(maxY > clipY2) maxY = clipY2;
    for(y = minY; y < maxY; y++) {
        double xs[16];
        int nx = 0, k;
        for(i = 0; i < n; i++) {
            int j = (i + 1) % n;
            int y1 = pts[i][1], y2 = pts[j][1];
            int x1 = pts[i][0], x2 = pts[j][0];
            int lo = MIN(y1, y2), hi = MAX(y1, y2);
            if(y1 == y2) continue;
            if(y >= lo && y < hi) {
                double t = (double)(y - y1) / (double)(y2 - y1);
                xs[nx++] = (double)x1 + t * (double)(x2 - x1);
                if(nx >= 16) break;
            }
        }
        for(i = 0; i < nx; i++) {
            for(k = i + 1; k < nx; k++) {
                if(xs[k] < xs[i]) {
                    double tmp = xs[i]; xs[i] = xs[k]; xs[k] = tmp;
                }
            }
        }
        for(i = 0; i + 1 < nx; i += 2) {
            int xStart = (int)ceil(xs[i]);
            int xEnd = (int)ceil(xs[i + 1]) - 1;
            if(xStart < clipX) xStart = clipX;
            if(xEnd >= clipX2) xEnd = clipX2 - 1;
            if(xEnd >= xStart) {
                monitorFillRect(cr, xStart, y, xEnd - xStart + 1, 1, color);
            }
        }
    }
}

/* Bresenham 1-pixel line matching X11 core line rasterization closely. */
void monitorLine(cairo_t *cr, int x1, int y1, int x2, int y2,
                        Pixel color)
{
    int dx = abs(x2 - x1), sx = x1 < x2 ? 1 : -1;
    int dy = -abs(y2 - y1), sy = y1 < y2 ? 1 : -1;
    int err = dx + dy;
    cairo_save(cr);
    cairo_set_antialias(cr, CAIRO_ANTIALIAS_NONE);
    medmSetSourcePixel(cr, color);
    for(;;) {
        cairo_rectangle(cr, x1, y1, 1, 1);
        if(x1 == x2 && y1 == y2) break;
        {
            int e2 = 2 * err;
            if(e2 >= dy) { err += dy; x1 += sx; }
            if(e2 <= dx) { err += dx; y1 += sy; }
        }
    }
    cairo_fill(cr);
    cairo_restore(cr);
}

/* Xc Value Position_val (justify center default). */
void monitorValuePosition(int fontIdx, const char *text,
                                 int boxX, int boxY, int boxW, int boxH,
                                 int *vx, int *vy)
{
    int textWidth = medmTextWidth(fontIdx, text);
    *vx = boxX + boxW / 2 - textWidth / 2;
    *vy = boxY + (boxH - medmFontHeight(fontIdx)) / 2 +
          medmFontAscent(fontIdx) + 1;
}

void monitorDrawValueText(cairo_t *cr, int fontIdx,
                                 int boxX, int boxY, int boxW, int boxH,
                                 const char *text)
{
    int vx, vy;
    if(!text || !*text || boxW <= 0 || boxH <= 0) return;
    monitorFillRect(cr, boxX, boxY, boxW, boxH, MEDM_RGB(255, 255, 255));
    monitorValuePosition(fontIdx, text, boxX, boxY, boxW, boxH, &vx, &vy);
    medmDrawTextClipped(cr, fontIdx, vx, vy, text, MEDM_RGB(0, 0, 0),
                        boxX, boxY, boxW, boxH);
}

int monitorFontIndex(double preferredHeight)
{
    int usedH = 0, usedW = 0;
    if(preferredHeight < 4) preferredHeight = 4;
    return dmGetBestFontWithInfo(fontTable, MAX_FONTS, NULL,
        (int)preferredHeight, 0, &usedH, &usedW, FALSE);
}

void monitorDrawValueBox(cairo_t *cr, DlObject *obj, int ix, int iy,
                                int iw, int ih, int fontIdx, Pixel bg,
                                Pixel fg, double value, short prec)
{
    int fontH = medmFontAscent(fontIdx) + medmFontDescent(fontIdx);
    int boxH = fontH + 4;
    int boxY = iy + ih - boxH;
    char buf[64];
    int tw;

    if(boxH < 4 || ih < 10) return;
    medmBevel(cr, ix, boxY, iw, boxH, False, bg);
    monitorFormatValue(value, prec, buf, sizeof(buf));
    tw = medmTextWidth(fontIdx, buf);
    medmDrawTextClipped(cr, fontIdx,
        ix + (iw - tw) / 2.0,
        boxY + 2 + medmFontAscent(fontIdx),
        buf, fg, ix + 2, boxY + 2, iw - 4, boxH - 3);
    UNREFERENCED(obj);
}

void monitorDrawLabel(cairo_t *cr, int ix, int iy, const char *label,
                             int fontIdx, Pixel fg)
{
    if(!label || !*label) return;
    medmDrawText(cr, fontIdx, ix + 1, iy + medmFontAscent(fontIdx),
                 label, fg);
}

float monitorCorrelateF(float from_val, float from_range, float to_range)
{
    double percent;
    if(from_range == 0.0f) return 0.0f;
    percent = ((from_val * 100.0) / from_range);
    if(percent < 0.0) percent = 0.0;
    if(percent > 100.0) percent = 100.0;
    return (float)(to_range * (percent / 100.0));
}

