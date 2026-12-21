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

#define DEBUG_RELATED_DISPLAY 0
#define DEBUG_POSITION 0
#define DEBUG_REPOSITION 0
#define DEBUG_OPEN 0
#define DEBUG_PARSE 0

#include "medm.h"
#ifdef USE_LOGDAEMON
#include "logDaemonLib.h"
#endif

#include <ctype.h>

#ifdef DEBUG_OPEN
#include <errno.h>
#endif

/* KE: Used to move the display if its x and y are zero
 * The following account for the borders and title bar with the TED WM
 *   Were formerly both 10 (not very aesthetic) */
#define DISPLAY_DEFAULT_X 5
#define DISPLAY_DEFAULT_Y 24

#define MEDM_EXEC_LIST_MAX 1024

/* Geometry parser flags (replacement for XParseGeometry) */
#define MEDM_GEOM_X       (1 << 0)
#define MEDM_GEOM_Y       (1 << 1)
#define MEDM_GEOM_WIDTH   (1 << 2)
#define MEDM_GEOM_HEIGHT  (1 << 3)
#define MEDM_GEOM_XNEG    (1 << 4)
#define MEDM_GEOM_YNEG    (1 << 5)

static int medmParseGeometry(const char *spec, int *x, int *y,
                             unsigned int *width, unsigned int *height)
{
    int mask = 0;
    const char *p = spec;

    if(!spec) return 0;
    if(*p == '=') p++;
    if(isdigit((unsigned char)*p)) {
        char *end;
        long v = strtol(p, &end, 10);
        if(end != p) {
            *width = (unsigned int)v;
            mask |= MEDM_GEOM_WIDTH;
            p = end;
        }
        if(*p == 'x' || *p == 'X') {
            p++;
            v = strtol(p, &end, 10);
            if(end != p) {
                *height = (unsigned int)v;
                mask |= MEDM_GEOM_HEIGHT;
                p = end;
            }
        }
    }
    if(*p == '+' || *p == '-') {
        int neg = (*p == '-');
        char *end;
        long v;
        p++;
        v = strtol(p, &end, 10);
        if(end != p) {
            /* XParseGeometry returns negative values for '-' offsets. */
            *x = neg ? -(int)v : (int)v;
            mask |= MEDM_GEOM_X;
            if(neg) mask |= MEDM_GEOM_XNEG;
            p = end;
        }
        if(*p == '+' || *p == '-') {
            neg = (*p == '-');
            p++;
            v = strtol(p, &end, 10);
            if(end != p) {
                *y = neg ? -(int)v : (int)v;
                mask |= MEDM_GEOM_Y;
                if(neg) mask |= MEDM_GEOM_YNEG;
                p = end;
            }
        }
    }
    return mask;
}

typedef DlElement *(*medmParseFunc)(DisplayInfo *);
typedef struct {
    char *name;
    medmParseFunc func;
} ParseFuncEntry;

typedef struct _parseFuncEntryNode {
    ParseFuncEntry *entry;
    struct _parseFuncEntryNode *next;
    struct _parseFuncEntryNode *prev;
} ParseFuncEntryNode;

/* Global variables */

ParseFuncEntry parseFuncTable[] = {
    {"rectangle",            parseRectangle},
    {"oval",                 parseOval},
    {"arc",                  parseArc},
    {"text",                 parseText},
    {"text update",          parseTextUpdate},
    {"bar",                  parseBar},
    {"indicator",            parseIndicator},
    {"meter",                parseMeter},
    {"strip chart",          parseStripChart},
    {"cartesian plot",       parseCartesianPlot},
    {"polyline",             parsePolyline},
    {"falling line",         parseFallingLine},
    {"rising line",          parseRisingLine},
    {"polygon",              parsePolygon},
    {"image",                parseImage},
    {"valuator",             parseValuator},
    {"text entry",           parseTextEntry},
    {"message button",       parseMessageButton},
    {"choice button",        parseChoiceButton},
    {"button",               parseChoiceButton},
    {"menu",                 parseMenu},
    {"related display",      parseRelatedDisplay},
    {"shell command",        parseShellCommand},
    {"byte",                 parseByte},
    {"wheel switch",         parseWheelSwitch},
    {"composite",            parseComposite},
};

static void getBorders(int *left, int *right, int *top, int *bottom);

static int parseFuncTableSize = sizeof(parseFuncTable)/sizeof(ParseFuncEntry);

/***  displayInfo routines ***/

/*
 * create and return a DisplayInfo structure pointer on tail of displayInfoList
 *  this includes a shell (with it's dialogs and event handlers)
 */
DisplayInfo *allocateDisplayInfo()
{
    DisplayInfo *displayInfo;

/* Allocate a DisplayInfo structure and shell for this display file/list */
    displayInfo = (DisplayInfo *)malloc(sizeof(DisplayInfo));
    if(!displayInfo) return NULL;

    displayInfo->dlElementList = createDlList();
    if(!displayInfo->dlElementList) {
	free(displayInfo);
	return NULL;
    }

    displayInfo->selectedDlElementList = createDlList();
    if(!displayInfo->selectedDlElementList) {
	free(displayInfo->dlElementList);
	free(displayInfo);
	return NULL;
    }
    displayInfo->selectedElementsAreHighlighted = False;

    displayInfo->filePtr = NULL;
    displayInfo->newDisplay = True;
    displayInfo->elementsExecuted = False;
    displayInfo->positionDisplay = False;
    displayInfo->versionNumber = 0;

    displayInfo->shell = 0;
    displayInfo->drawingArea = 0;
    displayInfo->drawingAreaPixmap = 0;
    displayInfo->updatePixmap = 0;
    displayInfo->cartesianPlotPopupMenu = 0;
    displayInfo->selectedCartesianPlot = 0;
    displayInfo->warningDialog = NULL;
    displayInfo->warningDialogAnswer = 0;
    displayInfo->questionDialog = NULL;
    displayInfo->questionDialogAnswer = 0;
    displayInfo->shellCommandPromptD = NULL;

    displayInfo->grid = NULL;
    displayInfo->undoInfo = NULL;

    displayInfo->markerWidgetList = NULL;
    displayInfo->nMarkerWidgets = 0;

    updateTaskInitHead(displayInfo);

    displayInfo->colormap = 0;
    displayInfo->dlColormapCounter = 0;
    displayInfo->dlColormapSize = 0;
    displayInfo->drawingAreaBackgroundColor = globalResourceBundle.bclr;
    displayInfo->drawingAreaForegroundColor = globalResourceBundle.clr;
    displayInfo->gc = 0;

    displayInfo->traversalMode = globalDisplayListTraversalMode;
    displayInfo->hasBeenEditedButNotSaved = False;
    displayInfo->undoCleanUnknown = False;
    displayInfo->executeResizeBase = NULL;
    displayInfo->executeResizeBaseW = 0;
    displayInfo->executeResizeBaseH = 0;
    displayInfo->executeResizeLastW = 0;
    displayInfo->executeResizeLastH = 0;
    displayInfo->lastWindowPosValid = False;
    displayInfo->lastWindowX = 0;
    displayInfo->lastWindowY = 0;
    displayInfo->pendingWindowSize = False;
    displayInfo->pendingWindowW = 0;
    displayInfo->pendingWindowH = 0;
    displayInfo->initialLayoutPending = False;
    displayInfo->initialClampValid = False;
    displayInfo->initialClampW = 0;
    displayInfo->initialClampH = 0;
    displayInfo->fromRelatedDisplayExecution = FALSE;

    displayInfo->nameValueTable = NULL;
    displayInfo->numNameValues = 0;

    displayInfo->dlFile = NULL;
    displayInfo->dlColormap = NULL;

  /* Append to end of the list.  The GTK window is created when the
     display element is executed (executeDlDisplay). */
    displayInfo->next = NULL;
    displayInfo->prev = displayInfoListTail;
    displayInfoListTail->next = displayInfo;
    displayInfoListTail = displayInfo;

    return(displayInfo);
}

/*
 * function which cleans up a given displayInfo in the displayInfoList
 * (including the displayInfo's display list if specified)
 */
void dmCleanupDisplayInfo(DisplayInfo *displayInfo, Boolean cleanupDisplayList)
{
    DlElement *dlElement;
    GtkWidget *drawingArea;

    if(!displayInfo) return;
    medmHiddenMarkersCleanup(displayInfo);
    displayInfo->editPopupMenu = (Widget)0;
    displayInfo->executePopupMenu = (Widget)0;

    /* Save the drawing area and set drawingArea to NULL to signify
       "in cleanup", as original dmCleanupDisplayInfo does so CA callbacks
       ignore the display while records are being released. */
    drawingArea = GTK_WIDGET(displayInfo->drawingArea);
    displayInfo->drawingArea = NULL;

    /* Remove all legacy update tasks (no-op in the GTK port). */
    updateTaskDeleteAllTask(&displayInfo->updateTaskListHead);

    /* Release per-element runtime state and CA records/channels while
       keeping the ADL DlElement tree intact (original update-task destroy
       callbacks). */
    if(displayInfo->dlElementList) {
        dlElement = FirstDlElement(displayInfo->dlElementList);
        while(dlElement) {
            if(dlElement->run && dlElement->run->cleanup) {
                dlElement->run->cleanup(dlElement);
            }
            dlElement->widget = NULL;
            dlElement->data = NULL;
            dlElement = dlElement->next;
        }
    }

    /* Destroy the drawing area (and its child widgets/popovers), keeping
       the shell, analogous to XtDestroyWidget(drawingArea). */
    if(drawingArea) {
        medmGtkDestroyCanvasWidget(displayInfo, drawingArea);
    }

    /* Force a wait for all outstanding CA event completion. */
    ca_pend_event(0.1);

    if(displayInfo->undoInfo) destroyUndoInfo(displayInfo);
    medmDisplayResizeInvalidate(displayInfo);

    if(cleanupDisplayList) {
        medmGtkDestroyDisplayWindow(displayInfo);
        clearDlDisplayList(displayInfo, displayInfo->dlElementList);
    } else {
        /* Original loops element cleanup here; runtime cleanup already
           ran above and the shell remains for executeDlDisplay to rebuild
           a fresh drawing area inside it. */
    }

    if(displayInfo->colormap != NULL) {
        free((char *)displayInfo->colormap);
        displayInfo->colormap = NULL;
        displayInfo->dlColormapCounter = 0;
        displayInfo->dlColormapSize = 0;
    }
    displayInfo->drawingAreaBackgroundColor = 0;
    displayInfo->drawingAreaForegroundColor = 0;
}


void dmRemoveDisplayInfo(DisplayInfo *displayInfo)
{
    displayInfo->prev->next = displayInfo->next;
    if(displayInfo->next != NULL)
      displayInfo->next->prev = displayInfo->prev;
    if(displayInfoListTail == displayInfo)
      displayInfoListTail = displayInfoListTail->prev;
    if(displayInfoListTail == displayInfoListHead )
      displayInfoListHead->next = NULL;

  /* Cleanup resources and free display list */
    dmCleanupDisplayInfo(displayInfo,True);
    freeNameValueTable(displayInfo->nameValueTable,displayInfo->numNameValues);
    if(displayInfo->dlElementList) {
	clearDlDisplayList(displayInfo, displayInfo->dlElementList);
	free ( (char *) displayInfo->dlElementList);
    }
    if(displayInfo->selectedDlElementList) {
	clearDlDisplayList(displayInfo, displayInfo->selectedDlElementList);
	free ( (char *) displayInfo->selectedDlElementList);
    }
    if(displayInfo->dlFile) {
	free((char *)displayInfo->dlFile);
	displayInfo->dlFile = NULL;
    }
    if(displayInfo->dlColormap) {
	free((char *)displayInfo->dlColormap);
	displayInfo->dlColormap = NULL;
    }
    if(displayInfo) {
	free((char *)displayInfo);
	displayInfo = NULL;
    }

    if(displayInfoListHead == displayInfoListTail) {
	currentColormap = defaultColormap;
	currentColormapSize = DL_MAX_COLORS;
	currentDisplayInfo = NULL;
    }

  /* Refresh the display list dialog box */
    refreshDisplayListDlg();
}

/*
 * function to remove ALL displayInfo's
 *   this includes a full cleanup of associated resources and displayList
 */
void dmRemoveAllDisplayInfo()
{
    DisplayInfo *nextDisplay, *displayInfo;

    displayInfo = displayInfoListHead->next;
    while(displayInfo != NULL) {
	nextDisplay = displayInfo->next;
	dmRemoveDisplayInfo(displayInfo);
	displayInfo = nextDisplay;
    }
    displayInfoListHead->next = NULL;
    displayInfoListTail = displayInfoListHead;

    currentColormap = defaultColormap;
    currentColormapSize = DL_MAX_COLORS;
    currentDisplayInfo = NULL;
}

/***  Parsing routines ***/

DlElement *getNextElement(DisplayInfo *pDI, char *token) {
    int i;
    for(i=0; i < parseFuncTableSize; i++) {
	if(!strcmp(token,parseFuncTable[i].name)) {
	    return parseFuncTable[i].func(pDI);
	}
    }
    return 0;
}

TOKEN parseAndAppendDisplayList(DisplayInfo *displayInfo, DlList *dlList,
  char *firstToken, TOKEN firstTokenType)
{
    TOKEN tokenType;
    char token[MAX_TOKEN_LENGTH];
    int nestingLevel = 0;
    static DlBasicAttribute attr;
    static DlDynamicAttribute dynAttr;
    static Boolean init = True;
    int first = 1;

  /* Initialize attributes to defaults for old format */
    if(init && displayInfo->versionNumber < 20200) {
	basicAttributeInit(&attr);
	dynamicAttributeInit(&dynAttr);
	init = False;
    }

  /* Loop over tokens until T_EOF */
    do {
	if(first) {
	    tokenType=firstTokenType;
	    strcpy(token,firstToken);
	    first = 0;
	} else {
	    tokenType=getToken(displayInfo,token);
	}
	switch(tokenType) {
	case T_WORD : {
	    DlElement *pe = getNextElement(displayInfo,token);
	    if(pe) {
	      /* Found an element via the parseFuncTable */
		if(displayInfo->versionNumber < 20200) {
		    switch (pe->type) {
		    case DL_Rectangle :
		    case DL_Oval      :
		    case DL_Arc       :
		    case DL_Text      :
		    case DL_Polyline  :
		    case DL_Polygon   :
		      /* Use the last found attributes */
			pe->structure.rectangle->attr = attr;
#if 0
			pe->structure.rectangle->dynAttr = dynAttr;
		      /* KE: Don't want to do this.  The old format
		       *  relies on them not being reset */
		      /* Reset the attributes to defaults */
			basicAttributeInit(&attr);
			dynamicAttributeInit(&dynAttr);
#else
		      /* KE: This was what was done in MEDM 2.2.9 */
			if(dynAttr.chan[0][0] != '\0') {
			    pe->structure.rectangle->dynAttr = dynAttr;
			    dynAttr.chan[0][0] = '\0';
			}
#endif
			break;
		    default:
			break;
		    }
		}
	    } else if(displayInfo->versionNumber < 20200) {
	      /* Did not find an element and old file version
	       *   Must be an attribute, which appear before the object does */
		if(!strcmp(token,"<<basic atribute>>") ||
		  !strcmp(token,"basic attribute") ||
		  !strcmp(token,"<<basic attribute>>")) {
		    parseOldBasicAttribute(displayInfo,&attr);
		} else if(!strcmp(token,"dynamic attribute") ||
		  !strcmp(token,"<<dynamic attribute>>")) {
		    parseOldDynamicAttribute(displayInfo,&dynAttr);
		}
	    }
	    if(pe) {
#if DEBUG_PARSE
		{
		    static int i=0;

		    print("%3d Element: %s x=%d y=%d width=%d height=%d\n",
		      ++i,
		      elementType(pe->type),
		      (int)pe->structure.display->object.x,
		      (int)pe->structure.display->object.y,
		      (int)pe->structure.display->object.width,
		      (int)pe->structure.display->object.height);
		}
#endif
		appendDlElement(dlList,pe);
	    }
	    break;
	}
	case T_EQUAL:
	    break;
	case T_LEFT_BRACE:
	    nestingLevel++; break;
	case T_RIGHT_BRACE:
	    nestingLevel--; break;
	default :
	    break;
	}
    } while((tokenType != T_RIGHT_BRACE) && (nestingLevel > 0)
      && (tokenType != T_EOF));

  /* Reset the init flag */
    if(tokenType == T_EOF) init = True;
    return tokenType;
}

/*
 * routine which actually parses the display list in the opened file
 *  N.B.  this function must be kept in sync with parseCompositeChildren
 *  which follows...
 */
void dmDisplayListParse(DisplayInfo *displayInfoIn, FILE *filePtr,
  char *argsString, char *filename,  char *geometryString,
  Boolean fromRelatedDisplayExecution)
{
    DisplayInfo *cdi;
    DlDisplay *dlDisplay;
    char token[MAX_TOKEN_LENGTH];
    TOKEN tokenType;
    Position x, y;
    int xg = 0, yg = 0;
    int left, right, top, bottom;
    unsigned int width = 0, height = 0;
    int mask=0;
    int reuse=0;
    DlElement *pE;

#ifdef USE_LOGDAEMON
    LOGHANDLE h;
    if (logOpen(&h, NULL, "medmAudit", "FileDisplayed") == LOG_OK)
      {
        logString(h, filename?filename:"NULL");
        logClose(h);
      }
#endif
#if DEBUG_RELATED_DISPLAY
    print("\ndmDisplayListParse: displayInfoIn=%x\n"
      "  argsString=%s\n"
      "  filename=%s\n"
      "  geometryString=%s\n"
      "  fromRelatedDisplayExecution=%s\n",
      displayInfoIn,
      argsString?argsString:"NULL",
      filename?filename:"NULL",
      geometryString?geometryString:"NULL",
      fromRelatedDisplayExecution?"True":"False");
#endif

    initializeGlobalResourceBundle();

    if(!displayInfoIn) {
      /* Did not come from a display that is to be replaced
       *   Allocate a DisplayInfo structure */
	cdi = currentDisplayInfo = allocateDisplayInfo();
	cdi->filePtr = filePtr;
	cdi->newDisplay = False;
    } else {
      /* Came from a display that is to be replaced */
      /* Preserve the existing display's position (the original queried
         the Xt shell position; GTK4 has no portable toplevel position
         query, so use the display element's recorded position). */
        DlElement *oldDisplayE =
            displayInfoIn->dlElementList ?
                FirstDlElement(displayInfoIn->dlElementList) : NULL;
        if(oldDisplayE && oldDisplayE->type == DL_Display &&
           oldDisplayE->structure.display) {
            x = oldDisplayE->structure.display->object.x;
            y = oldDisplayE->structure.display->object.y;
        } else {
            x = 0;
            y = 0;
        }
      /* See if we want to reuse it or save it */
	if(displayInfoIn->fromRelatedDisplayExecution == True) {
	  /* Not an original, don't save it, reuse it */
	    reuse=1;
	  /* Clear out old display */
	    dmCleanupDisplayInfo(displayInfoIn,False);
	    clearDlDisplayList(displayInfoIn, displayInfoIn->dlElementList);
	  /* dlFile will be created during parsing so free it */
	    if(displayInfoIn->dlFile) {
		free((char *)displayInfoIn->dlFile);
		displayInfoIn->dlFile = NULL;
	    }
	    displayInfoIn->filePtr = filePtr;
	    cdi = currentDisplayInfo = displayInfoIn;
	    cdi->newDisplay = False;
	} else {
	  /* This is an original, pop it down */
	    if(displayInfoIn->shell) {
		gtk_widget_set_visible(displayInfoIn->shell, FALSE);
	    }
#if DEBUG_RELATED_DISPLAY > 1
	    dumpDisplayInfoList(displayInfoListHead,
	      "dmDisplayListParse [1]: displayInfoList");
	    dumpDisplayInfoList(displayInfoSaveListHead,
	      "dmDisplayListParse [1]: displayInfoSaveList");
#endif
	  /* Save it if not already saved */
	    moveDisplayInfoToDisplayInfoSave(displayInfoIn);
#if DEBUG_RELATED_DISPLAY > 1
	    dumpDisplayInfoList(displayInfoListHead,
	      "dmDisplayListParse [2]: displayInfoList");
	    dumpDisplayInfoList(displayInfoSaveListHead,
	      "dmDisplayListParse [2]: displayInfoSaveList");
#endif
	    cdi = currentDisplayInfo = allocateDisplayInfo();
	    cdi->filePtr = filePtr;
	    cdi->newDisplay = False;
	}
    }

    cdi->fromRelatedDisplayExecution = fromRelatedDisplayExecution;

  /* Generate the name-value table for macro substitutions (related display) */
    if(argsString) {
	int numPairs;
	cdi->nameValueTable = generateNameValueTable(argsString,&numPairs);
	cdi->numNameValues = numPairs;
    } else {
	cdi->nameValueTable = NULL;
	cdi->numNameValues = 0;
    }

  /* Read the file block (Must be there) */
  /* If first token isn't "file" then bail out */
    tokenType=getToken(cdi,token);
    if(tokenType == T_WORD && !strcmp(token,"file")) {
	cdi->dlFile = parseFile(cdi);
	if(cdi->dlFile) {
	    cdi->versionNumber = cdi->dlFile->versionNumber;
	    strcpy(cdi->dlFile->name,filename);
	} else {
	    medmPostMsg(1,"dmDisplayListParse: Out of memory\n"
	      "  file: %s\n",filename);
	    cdi->filePtr = NULL;
	    dmRemoveDisplayInfo(cdi);
	    cdi = NULL;
	    return;
	}
    } else {
	medmPostMsg(1,"dmDisplayListParse: Invalid .adl file "
	  "(First block is not file block)\n"
	  "  file: %s\n",filename);
	cdi->filePtr = NULL;
	dmRemoveDisplayInfo(cdi);
	cdi = NULL;
	return;
    }

#if DEBUG_RELATED_DISPLAY
    print("  File: %s\n",cdi->dlFile->name);
#endif

  /* Read the display block (Must be there) */
    tokenType=getToken(cdi,token);
    if(tokenType == T_WORD && !strcmp(token,"display")) {
	parseDisplay(cdi);
    } else {
	medmPostMsg(1,"dmDisplayListParse: Invalid .adl file "
	  "(Second block is not display block)\n"
	  "  file: %s\n",filename);
	cdi->filePtr = NULL;
	dmRemoveDisplayInfo(cdi);
	cdi = NULL;
	return;
    }

  /* Read the colormap if there.  Will also create cdi->dlColormap. */
    tokenType=getToken(cdi,token);
    if(tokenType == T_WORD &&
      (!strcmp(token,"color map") ||
	!strcmp(token,"<<color map>>"))) {
      /* This is a colormap block, parse it */
	cdi->dlColormap=parseColormap(cdi,cdi->filePtr);
	if(cdi->dlColormap) {
	  /* Success.  Get the next token */
	    tokenType=getToken(cdi,token);
	} else {
	  /* Error */
	    medmPostMsg(1,"dmDisplayListParse: Invalid .adl file "
	      "(Cannot parse colormap)\n"
	      "  file: %s\n",filename);
	    cdi->filePtr = NULL;
	    dmRemoveDisplayInfo(cdi);
	    cdi = NULL;
	    return;
	}
    }

  /* Proceed with parsing */
    while(parseAndAppendDisplayList(cdi, cdi->dlElementList, token, tokenType)
      != T_EOF) {
	tokenType=getToken(cdi,token);
    }

  /* NULL the file pointer.  We are done with it.  Do not close the
     file.  Let the calling routine, that opened it, do that after
     this routine returns. */
    cdi->filePtr = NULL;

  /* The display is the first element */
    pE = FirstDlElement(cdi->dlElementList);
    if(!pE || !pE->structure.display) {
      /* Error */
	medmPostMsg(1,"dmDisplayListParse: Invalid .adl file "
	  "(Display is not the first element)\n"
	  "  file: %s\n",filename);
	cdi->filePtr = NULL;
	dmRemoveDisplayInfo(cdi);
	cdi = NULL;
	return;
    }
    dlDisplay = pE->structure.display;

  /* The presense of a cmap overrides the presense of a color map
    block.  If there is a colormap in the displayInfo from parsing a
    color map block, free it. */
    if(*dlDisplay->cmap && cdi->dlColormap) {
	free((char *)cdi->dlColormap);
	cdi->dlColormap = NULL;
    }

  /* Do resizing */
    if(reuse) {
      /* Resize the display to the new size now */
        medmGtkSetWindowSize(displayInfoIn,
            dlDisplay->object.width, dlDisplay->object.height);
    } else if(geometryString && *geometryString) {
      /* Handle geometry string */
      /* Set defaults */
	xg=dlDisplay->object.x;
	yg=dlDisplay->object.y;
	width=dlDisplay->object.width;
	height=dlDisplay->object.height;
      /* Parse the geometry string (mask indicates what was found) */
	mask = medmParseGeometry(geometryString,&xg,&yg,&width,&height);
#if DEBUG_RELATED_DISPLAY
	print("dmDisplayListParse: Geometry values: xg=%d yg=%d\n",xg,yg);
#endif

      /* Change width and height object values now, x and y later */
	if((mask & MEDM_GEOM_WIDTH) && (mask & MEDM_GEOM_HEIGHT)) {
	    dmResizeDisplayList(cdi,(Dimension)width,(Dimension)height);
	}
    }

  /* Mark it to be moved to x, y consistent with object.x,y. */
    cdi->positionDisplay = True;

  /* Get the window manager borders */
    getBorders(&left, &right, &top, &bottom);

  /* Change DlObject values for x and y to be the same as the original
     if it is a Related Display */
    if(displayInfoIn) {
	dlDisplay->object.x = x;
	dlDisplay->object.y = y;
    } else if(geometryString && *geometryString) {
	if((mask & MEDM_GEOM_X) || (mask & MEDM_GEOM_Y)) {
	  /* Handle negative offsets */
	    if(mask & MEDM_GEOM_XNEG || mask & MEDM_GEOM_YNEG) {
                GdkDisplay *gdisp = gdk_display_get_default();
                int screenWidth = 1280, screenHeight = 1024;
                if(gdisp) {
                    GListModel *monitors = gdk_display_get_monitors(gdisp);
                    if(monitors && g_list_model_get_n_items(monitors) > 0) {
                        GdkMonitor *mon =
                            g_list_model_get_item(monitors, 0);
                        if(mon) {
                            GdkRectangle geom;
                            gdk_monitor_get_geometry(mon, &geom);
                            screenWidth = geom.width;
                            screenHeight = geom.height;
                            g_object_unref(mon);
                        }
                    }
                }
		if(mask & MEDM_GEOM_XNEG) {
		    xg = screenWidth - (int)width - left - right + xg;
		}
		if(mask & MEDM_GEOM_YNEG) {
		    yg = screenHeight - (int)height - top - bottom + yg;
		}
	    }
	    dlDisplay->object.x = xg + left;
	    dlDisplay->object.y = yg + top;
	}
    }

  /* Execute all the elements including the display.  Set the
     elementsExecuted flag since this is the first time for this
     display. */
    cdi->elementsExecuted=False;
    dmTraverseDisplayList(cdi);
    cdi->elementsExecuted=True;

  /* Present the window */
    medmGtkPresentWindow(cdi);
    if(cdi->positionDisplay) {
        medmGtkRepositionWindow(cdi);
        cdi->positionDisplay = False;
    }

  /* Refresh the display list dialog box */
    refreshDisplayListDlg();
#if DEBUG_RELATED_DISPLAY
    print("dmDisplayListParse: Done\n");
#endif
}

/* Function to open an ADL file.  If unsuccessful, try to attach path
 * of Related Display parent if given, then each directory in
 * EPICS_DISPLAY_PATH */
FILE *dmOpenUsableFile(char *filename, char *relatedDisplayFilename)
{
    FILE *filePtr;
    int startPos;
    char name[MAX_TOKEN_LENGTH], fullPathName[PATH_MAX],
      dirName[PATH_MAX];
    char *dir, *ptr;

#ifdef WIN32
    convertDirDelimiterToWIN32(filename);
#endif

#if DEBUG_OPEN
    print("\ndmOpenUsableFile\n"
      "  filename=%s\n"
      "  relatedDisplayFilename=%s\n",
      filename?filename:"NULL",
      relatedDisplayFilename?relatedDisplayFilename:"NULL");
#endif

  /* Try to open with the given name first
   *   (Will be in cwd if not an absolute pathname) */
    strncpy(name, filename, MAX_TOKEN_LENGTH);
    name[MAX_TOKEN_LENGTH-1] = '\0';
    filePtr = fopen(name,"r");
    if(filePtr) {
	convertNameToFullPath(name, filename, MAX_TOKEN_LENGTH);
#if DEBUG_OPEN
	print("  [Direct] %s\n",filename?filename:"NULL");
#endif
	return(filePtr);
    }

  /* If the name is a path, then we can do no more */
    if(isPath(name)) {
#if DEBUG_OPEN
	print("  [Fail:IsPath] %s\n",filename?filename:"NULL");
#endif
	return(NULL);
    }

  /* If the name comes from a related display, then try the directory
   * of the related display */
    if(relatedDisplayFilename && *relatedDisplayFilename) {
	strncpy(fullPathName, relatedDisplayFilename, PATH_MAX);
	fullPathName[PATH_MAX-1] = '\0';
	if(fullPathName[0]) {
#ifdef WIN32
	    convertDirDelimiterToWIN32(fullPathName);
#endif
	    ptr = strrchr(fullPathName, MEDM_DIR_DELIMITER_CHAR);
	    if(ptr) {
		*(++ptr) = '\0';
		strcat(fullPathName, name);
#if DEBUG_OPEN
		print("  [RD:Try] %s\n",fullPathName);
		errno=0;
#endif
		filePtr = fopen(fullPathName, "r");
		if(filePtr) {
		    strncpy(filename, fullPathName, MAX_TOKEN_LENGTH);
		    filename[MAX_TOKEN_LENGTH-1] = '\0';
#if DEBUG_OPEN
		    print("  [RD] %s\n",filename?filename:"NULL");
#endif
		    return (filePtr);
		}
#if DEBUG_OPEN
		perror("  Error");
#endif
	    }
	}
    }

  /* Look in EPICS_DISPLAY_PATH directories */
    dir = getenv("EPICS_DISPLAY_PATH");
    if(dir != NULL) {
	startPos = 0;
	while(filePtr == NULL &&
	  extractStringBetweenColons(dir,dirName,startPos,&startPos)) {
	    strncpy(fullPathName, dirName, PATH_MAX);
	    fullPathName[PATH_MAX-1] = '\0';
#ifdef WIN32
	    convertDirDelimiterToWIN32(fullPathName);
#endif
	    strcat(fullPathName, MEDM_DIR_DELIMITER_STRING);
	    strcat(fullPathName, name);
#if DEBUG_OPEN
	    print("  [EDP:Try] %s\n",fullPathName);
#endif
	    filePtr = fopen(fullPathName, "r");
	    if(filePtr) {
		strncpy(filename, fullPathName, MAX_TOKEN_LENGTH);
		filename[MAX_TOKEN_LENGTH-1] = '\0';
#if DEBUG_OPEN
		print("  [EDP] %s\n",filename?filename:"NULL");
#endif
		return (filePtr);
	    }
	}
    }

  /* Not found */
#if DEBUG_OPEN
    print("  [Fail:NotFound] %s",filename?filename:"NULL");
#endif
    return (NULL);
}

/*** Other routines ***/

/*
 * clean up the memory-resident display list (if there is one)
 */
void clearDlDisplayList(DisplayInfo *displayInfo, DlList *list)
{
    DlElement *dlElement, *pE;

    if(list->count == 0) return;
    dlElement = FirstDlElement(list);
    while(dlElement) {
	pE = dlElement;
	dlElement = dlElement->next;
	if(pE->run->destroy) {
	    pE->run->destroy(displayInfo, pE);
	} else {
	    genericDestroy(displayInfo, pE);
	}
    }
    emptyDlList(list);
}

/*
 * Same as clearDlDisplayList except that it does not clear the display
 * and it destroys any widgets
 */
void removeDlDisplayListElementsExceptDisplay(DisplayInfo * displayInfo,
  DlList *list)
{
    DlElement *dlElement, *pE;
    DlElement *psave = NULL;

    if(list->count == 0) return;
    dlElement = FirstDlElement(list);
    while(dlElement) {
	pE = dlElement;
	if(dlElement->type != DL_Display) {
	    dlElement = dlElement->next;
	    destroyElementWidgets(pE);
	    if(pE->run->destroy) {
		pE->run->destroy(displayInfo, pE);
	    } else {
		genericDestroy(displayInfo, pE);
	    }
	} else {
	    psave = pE;
	    dlElement = dlElement->next;
	}
    }
    emptyDlList(list);

  /* Put the display back if there was one */
    if(psave) {
	appendDlElement(list, psave);
    }
}

/*
 * Traverse (execute) specified displayInfo's display list
 */
void dmTraverseDisplayList(DisplayInfo *displayInfo)
{
    DlElement *pE;
    Dimension width, height;

  /* Traverse the display list */
#if DEBUG_TRAVERSAL
    print("\n[dmTraverseDisplayList: displayInfo->dlElementList:\n");
    dumpDlElementList(displayInfo->dlElementList);
#endif
    pE = FirstDlElement(displayInfo->dlElementList);
    width = pE->structure.display->object.width;
    height = pE->structure.display->object.height;
    while(pE) {
	if(pE->run->execute) (pE->run->execute)(displayInfo,pE);
	pE = pE->next;
    }

  /* Update the window (GTK4 Cairo canvas) */
    UNREFERENCED(width);
    UNREFERENCED(height);
    medmRequestRedraw(displayInfo);

  /* Poll CA */
#ifdef __MONITOR_CA_PEND_EVENT__
    {
	double t;
	t = medmTime();
	ca_pend_event(CA_PEND_EVENT_TIME);
	t = medmTime() - t;
	if(t > 0.5) {
	    print("dmTraverseDisplayList : time used by ca_pend_event = %8.1f\n",t);
	}
    }
#else
    ca_pend_event(CA_PEND_EVENT_TIME);
#endif
}



/* Traverse (execute) all displayInfos and display lists.  Could call
 * dmTraverseDisplayList inside the displayInfo traversal, but only
 * need one XFlush and one ca_pend_event this way.  This is only
 * called from modeCallback and is used for initialization. */
void dmTraverseAllDisplayLists()
{
    DisplayInfo *displayInfo;
    DlElement *pE;
    Dimension width, height;

    displayInfo = displayInfoListHead->next;

  /* Traverse the displayInfo list */
    while(displayInfo != NULL) {

      /* Traverse the display list for this displayInfo */
#if DEBUG_TRAVERSAL
	print("\n[dmTraverseAllDisplayLists: displayInfo->dlElementList:\n");
	dumpDlElementList(displayInfo->dlElementList);
#endif
      /* Set the elementsExecuted flag since this is the first time
       *  for this display. */
	displayInfo->elementsExecuted = False;
	pE = FirstDlElement(displayInfo->dlElementList);
	width = pE->structure.display->object.width;
	height = pE->structure.display->object.height;
	while(pE) {

	    pE->updateType = WIDGET;
	    pE->hidden = False;
	    pE->data = NULL;
	    if(pE->run->execute) (pE->run->execute)(displayInfo,pE);
	    pE = pE->next;
	}
      /* Set elementsExecuted to True since first time is done */
	displayInfo->elementsExecuted = True;

      /* Update the window */
	UNREFERENCED(width);
	UNREFERENCED(height);
	medmRequestRedraw(displayInfo);

	displayInfo = displayInfo->next;
    }

  /* Poll CA */
#ifdef __MONITOR_CA_PEND_EVENT__
    {
	double t;
	t = medmTime();
	ca_pend_event(CA_PEND_EVENT_TIME);
	t = medmTime() - t;
	if(t > 0.5) {
	    print("dmTraverseAllDisplayLists : time used by ca_pend_event = %8.1f\n",t);
	}
    }
#else
    ca_pend_event(CA_PEND_EVENT_TIME);
#endif

}

/* Traverse (execute) specified displayInfo's display list non-widget
 * elements.  Should only be called in EDIT mode. */
void dmTraverseNonWidgetsInDisplayList(DisplayInfo *displayInfo)
{
    DlElement *pE;

    if(displayInfo == NULL) return;

  /* Unhighlight any selected elements */
    unhighlightSelectedElements();

  /* Draw grid */
    if(displayInfo->grid && displayInfo->grid->gridOn &&
       globalDisplayListTraversalMode == DL_EDIT)
     drawGrid(displayInfo);

  /* Traverse the display list */
  /* Loop over elements not including the display */
    pE = SecondDlElement(displayInfo->dlElementList);
    while(pE) {
	if(!pE->widget) {
	    if(pE->run && pE->run->execute) {
		(pE->run->execute)(displayInfo, pE);
	    }
	}
	pE = pE->next;
    }

  /* Update the window */
    medmRequestRedraw(displayInfo);

  /* Highlight any selected elements */
    highlightSelectedElements();
}

/*
 * find the DisplayInfo corresponding to a GTK canvas/widget
 */
DisplayInfo *dmGetDisplayInfoFromWidget(Widget widget)
{
    DisplayInfo *displayInfo = NULL;

    if(!widget) return NULL;
    displayInfo = displayInfoListHead->next;
    while(displayInfo) {
        if(displayInfo->shell == widget || displayInfo->drawingArea == widget) {
            return displayInfo;
        }
        displayInfo = displayInfo->next;
    }
  /* Fall back to walking up the widget hierarchy */
    {
        Widget w = widget;
        while(w && !GTK_IS_WINDOW(w)) {
            w = gtk_widget_get_parent(w);
        }
        displayInfo = displayInfoListHead->next;
        while(displayInfo && displayInfo->shell != w) {
            displayInfo = displayInfo->next;
        }
    }
    return displayInfo;
}

/*
 * write specified displayInfo's display list
 */
void dmWriteDisplayList(DisplayInfo *displayInfo, FILE *stream)
{
    DlElement *pE;
    DlDisplay *dlDisplay = NULL;

    writeDlFile(stream,displayInfo->dlFile,0);
    pE = FirstDlElement(displayInfo->dlElementList);
    if(pE) {
      /* This must be DL_DISPLAY */
	(pE->run->write)(stream,pE,0);
	dlDisplay=pE->structure.display;
    }

  /* Write the colormap unless there is a cmap defined for the display */
    if(displayInfo->dlColormap && dlDisplay && !*dlDisplay->cmap)
      writeDlColormap(stream,displayInfo->dlColormap,0);

  /* Traverse the display list */
    pE = pE->next;
    while(pE) {
	(pE->run->write)(stream,pE,0);
	pE = pE->next;
    }
    fprintf(stream,"\n");
}

void medmSetDisplayTitle(DisplayInfo *displayInfo)
{
    char str[MAX_FILE_CHARS+10];

    if(!displayInfo) return;
    if(displayInfo->dlFile) {
	char *tmp, *tmp1;
	tmp = tmp1 = displayInfo->dlFile->name;
	while(*tmp != '\0')
	  if(*tmp++ == MEDM_DIR_DELIMITER_CHAR) tmp1 = tmp;
	if(displayInfo->hasBeenEditedButNotSaved) {
	    strcpy(str,tmp1);
	    strcat(str," (edited)");
	} else {
	    strcpy(str,tmp1);
	}
	if(displayInfo->shell && GTK_IS_WINDOW(displayInfo->shell)) {
            gtk_window_set_title(GTK_WINDOW(displayInfo->shell), str);
        }
    }
}

void medmMarkDisplayBeingEdited(DisplayInfo *displayInfo)
{
    if(globalDisplayListTraversalMode == DL_EDIT) {
	displayInfo->hasBeenEditedButNotSaved = True;
	medmSetDisplayTitle(displayInfo);
    }
}

/* Window positioning is left to the window manager under GTK4. */
int repositionDisplay(DisplayInfo *displayInfo)
{
    UNREFERENCED(displayInfo);
    return 0;
}

/* GTK window managers handle decorations; no border calculation needed. */
static void getBorders(int *left, int *right, int *top, int *bottom)
{
    *left = *right = *top = *bottom = 0;
}
