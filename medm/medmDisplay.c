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
/*
 * GTK4 port: display element creation, display windows and display list
 * parsing/writing.
 */

#include "medm.h"

/* Function prototypes */
static void displayGetValues(ResourceBundle *pRCB, DlElement *p);
static void displaySetBackgroundColor(ResourceBundle *pRCB, DlElement *p);
static void displaySetForegroundColor(ResourceBundle *pRCB, DlElement *p);

static DlDispatchTable displayDlDispatchTable = {
    createDlDisplay,
    NULL,
    executeDlDisplay,
    NULL,
    writeDlDisplay,
    NULL,
    displayGetValues,
    NULL,
    displaySetBackgroundColor,
    displaySetForegroundColor,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL
};

/* Create a new, empty display.  Only called in EDIT mode. */
DisplayInfo *createDisplay(void)
{
    DisplayInfo *displayInfo;
    DlElement *pE;

  /* Clear currentDisplayInfo - not really one yet */
    currentDisplayInfo = NULL;
    initializeGlobalResourceBundle();

    if(!(displayInfo = allocateDisplayInfo())) return NULL;

  /* General scheme: update globalResourceBundle, then do creates */
    globalResourceBundle.x = 0;
    globalResourceBundle.y = 0;
    globalResourceBundle.width = DEFAULT_DISPLAY_WIDTH;
    globalResourceBundle.height = DEFAULT_DISPLAY_HEIGHT;
    globalResourceBundle.gridSpacing = DEFAULT_GRID_SPACING;
    globalResourceBundle.gridOn = DEFAULT_GRID_ON;
    globalResourceBundle.snapToGrid = DEFAULT_GRID_SNAP;
    strcpy(globalResourceBundle.name, DEFAULT_FILE_NAME);
    displayInfo->dlFile = createDlFile(displayInfo);
    pE = createDlDisplay(NULL);
    if(pE) {
	DlDisplay *dlDisplay = pE->structure.display;
	dlDisplay->object.x = globalResourceBundle.x;
	dlDisplay->object.y = globalResourceBundle.y;
	dlDisplay->object.width = globalResourceBundle.width;
	dlDisplay->object.height = globalResourceBundle.height;
	dlDisplay->clr = globalResourceBundle.clr;
	dlDisplay->bclr = globalResourceBundle.bclr;
	dlDisplay->grid.gridSpacing = globalResourceBundle.gridSpacing;
	dlDisplay->grid.gridOn = globalResourceBundle.gridOn;
	dlDisplay->grid.snapToGrid = globalResourceBundle.snapToGrid;
	appendDlElement(displayInfo->dlElementList,pE);
    } else {
      /* Cleanup up displayInfo */
	return NULL;
    }
  /* Do not create the colormap now.  Do it in the execute method.
     The value of displayInfo->dlColormap is used as a flag to decide
     when and how to create it */
    displayInfo->dlColormap = NULL;
  /* Execute the display (the only element) */
    (pE->run->execute)(displayInfo, pE);
  /* Pop it up */
    medmGtkPresentWindow(displayInfo);
  /* Make it be the current displayInfo */
    currentDisplayInfo = displayInfo;
  /* Refresh the display list dialog box */
    refreshDisplayListDlg();

    return(displayInfo);
}

void closeDisplay(Widget w)
{
    DisplayInfo *newDisplayInfo;

    newDisplayInfo = dmGetDisplayInfoFromWidget(w);
    if(!newDisplayInfo) return;
    if(newDisplayInfo->hasBeenEditedButNotSaved) {
        char warningString[2 * MAX_FILE_CHARS];
        char *tmp, *tmp1;
        int answer;

        strcpy(warningString, "Save before closing display :\n");
        tmp = tmp1 = newDisplayInfo->dlFile ? newDisplayInfo->dlFile->name : "";
        while(*tmp != '\0') {
            if(*tmp++ == MEDM_DIR_DELIMITER_CHAR) tmp1 = tmp;
        }
        strcat(warningString, tmp1);
        answer = medmGtkQuestionDialog(newDisplayInfo, warningString,
                                       "Yes", "No", "Cancel");
        if(answer == 1) {
            if(!medmSaveDisplay(newDisplayInfo,
                                newDisplayInfo->dlFile ?
                                    newDisplayInfo->dlFile->name : "", True)) {
                return;
            }
        } else if(answer != 2) {
            /* No or Cancel: original mapping is Yes=1, No=2, Cancel=3;
               Cancel/default abort close. */
            return;
        }
    }
    if(newDisplayInfo == currentDisplayInfo) {
      /* Unselect any selected elements */
	unselectElementsInDisplay();
	currentDisplayInfo = NULL;
    }
  /* Remove newDisplayInfo from displayInfoList and cleanup */
    dmRemoveDisplayInfo(newDisplayInfo);
    if(displayInfoListHead->next == NULL) {
	disableEditFunctions();
    }
    medmMainWindowSyncMode();
}

#define DISPLAY_DEFAULT_X 10
#define DISPLAY_DEFAULT_Y 10

DlElement *createDlDisplay(DlElement *p)
{
    DlDisplay *dlDisplay;
    DlElement *dlElement;

    dlDisplay = (DlDisplay *)malloc(sizeof(DlDisplay));
    if(!dlDisplay) return 0;
    if(p) {
	*dlDisplay = *p->structure.display;
    } else {
	objectAttributeInit(&(dlDisplay->object));
	dlDisplay->object.x = DISPLAY_DEFAULT_X;
	dlDisplay->object.y = DISPLAY_DEFAULT_Y;
	dlDisplay->clr = 0;
	dlDisplay->bclr = 1;
	dlDisplay->cmap[0] = '\0';
	dlDisplay->grid.gridSpacing = DEFAULT_GRID_SPACING;
	dlDisplay->grid.gridOn = DEFAULT_GRID_ON;
	dlDisplay->grid.snapToGrid = DEFAULT_GRID_SNAP;
    }

    if(!(dlElement = createDlElement(DL_Display,(XtPointer)dlDisplay,
      &displayDlDispatchTable))) {
	free(dlDisplay);
    }

    return(dlElement);
}

/*
 * Execute a display element: create the GTK window and canvas, establish
 * the display colormap and request a repaint.
 */
void executeDlDisplay(DisplayInfo *displayInfo, DlElement *dlElement)
{
    DlDisplay *dlDisplay;
    int width, height;

    if(!displayInfo || !dlElement) return;
    dlDisplay = dlElement->structure.display;

  /* Set the display's foreground and background colors */
    displayInfo->drawingAreaBackgroundColor = dlDisplay->bclr;
    displayInfo->drawingAreaForegroundColor = dlDisplay->clr;
    displayInfo->grid = &(dlDisplay->grid);

    width = (int)dlDisplay->object.width;
    height = (int)dlDisplay->object.height;
    if(width < 1) width = 1;
    if(height < 1) height = 1;

    if(!displayInfo->shell) {
        medmGtkCreateDisplayWindow(displayInfo,
            (displayInfo->dlFile && displayInfo->dlFile->name[0]) ?
                displayInfo->dlFile->name : "Display",
            width, height);
    } else if(!displayInfo->drawingArea) {
        /* Canvas was destroyed during a mode switch; rebuild it inside
           the existing shell, as original executeDlDisplay does. */
        medmGtkCreateCanvas(displayInfo, width, height);
    } else {
        medmGtkSetWindowSize(displayInfo, width, height);
    }
    medmSetDisplayTitle(displayInfo);

  /* Resolve the colormap: external file, parsed block, or default */
    if(!displayInfo->dlColormap) {
	if(*dlDisplay->cmap) {
	    char cmap[MAX_TOKEN_LENGTH];
	    strcpy(cmap, dlDisplay->cmap);
	    displayInfo->dlColormap =
                parseAndExtractExternalColormap(displayInfo, cmap);
	    if(!displayInfo->dlColormap) {
		medmPostMsg(1,"executeDlDisplay: "
		  "Cannot parse and execute external colormap\n"
		  "  File=%s\n"
		  "  Using the default colormap\n", dlDisplay->cmap);
	    }
	}
	if(!displayInfo->dlColormap) {
	    displayInfo->dlColormap = createDlColormap(displayInfo);
	}
    }

  /* Execute the colormap */
    executeDlColormap(displayInfo, displayInfo->dlColormap);
    medmRequestRedraw(displayInfo);
}

void refreshDisplay(DisplayInfo *displayInfo)
{
    if(!displayInfo) return;
    /* Original execute-mode refresh only remaps widget windows and repaints
       the update region; edit-mode refresh recreates widgets/non-widgets.
       The GTK canvas has no Xt widgets to remap, so redraw without
       re-executing/reinitializing the display tree (which restarted
       animations/timers and reset state). */
    medmRequestRedraw(displayInfo);
}

DlElement *parseDisplay(DisplayInfo *displayInfo)
{
    char token[MAX_TOKEN_LENGTH];
    TOKEN tokenType;
    int nestingLevel = 0;
    DlDisplay *dlDisplay;
    DlElement *dlElement = createDlDisplay(NULL);

    if(!dlElement) return 0;
    dlDisplay = dlElement->structure.display;

    do {
        switch( (tokenType=getToken(displayInfo,token)) ) {
	case T_WORD:
	    if(!strcmp(token,"object")) {
		parseObject(displayInfo,&(dlDisplay->object));
	    } else if(!strcmp(token,"grid")) {
		parseGrid(displayInfo,&(dlDisplay->grid));
	    } else if(!strcmp(token,"cmap")) {
	      /* Parse separate display list to get and use that colormap */
		getToken(displayInfo,token);
		getToken(displayInfo,token);
		if(strlen(token) > (size_t) 0) {
		    strcpy(dlDisplay->cmap,token);
		}
	    } else if(!strcmp(token,"bclr")) {
		getToken(displayInfo,token);
		getToken(displayInfo,token);
		dlDisplay->bclr = atoi(token) % DL_MAX_COLORS;
		displayInfo->drawingAreaBackgroundColor =
		  dlDisplay->bclr;
	    } else if(!strcmp(token,"clr")) {
		getToken(displayInfo,token);
		getToken(displayInfo,token);
		dlDisplay->clr = atoi(token) % DL_MAX_COLORS;
		displayInfo->drawingAreaForegroundColor =
		  dlDisplay->clr;
	    } else if(!strcmp(token,"gridSpacing")) {
		getToken(displayInfo,token);
		getToken(displayInfo,token);
		dlDisplay->grid.gridSpacing = atoi(token);
	    } else if(!strcmp(token,"gridOn")) {
		getToken(displayInfo,token);
		getToken(displayInfo,token);
		dlDisplay->grid.gridOn = atoi(token);
	    } else if(!strcmp(token,"snapToGrid")) {
		getToken(displayInfo,token);
		getToken(displayInfo,token);
		dlDisplay->grid.snapToGrid = atoi(token);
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

    appendDlElement(displayInfo->dlElementList,dlElement);
  /* fix up x,y so that 0,0 (old defaults) are replaced */
    if(dlDisplay->object.x <= 0) dlDisplay->object.x = DISPLAY_DEFAULT_X;
    if(dlDisplay->object.y <= 0) dlDisplay->object.y = DISPLAY_DEFAULT_Y;

    return dlElement;
}

void writeDlDisplay(FILE *stream, DlElement *dlElement, int level)
{
    int i;
    char indent[16];
    DlDisplay *dlDisplay = dlElement->structure.display;

    for(i = 0; i < level; i++) indent[i] = '\t';
    indent[i] = '\0';

    fprintf(stream,"\n%sdisplay {",indent);
    writeDlObject(stream,&(dlDisplay->object),level+1);
    fprintf(stream,"\n%s\tclr=%d",indent,dlDisplay->clr);
    fprintf(stream,"\n%s\tbclr=%d",indent,dlDisplay->bclr);
    fprintf(stream,"\n%s\tcmap=\"%s\"",indent,dlDisplay->cmap);
    fprintf(stream,"\n%s\tgridSpacing=%d",indent,dlDisplay->grid.gridSpacing);
    fprintf(stream,"\n%s\tgridOn=%d",indent,dlDisplay->grid.gridOn);
    fprintf(stream,"\n%s\tsnapToGrid=%d",indent,dlDisplay->grid.snapToGrid);
    fprintf(stream,"\n%s}",indent);
}

static void displayGetValues(ResourceBundle *pRCB, DlElement *p)
{
    DlDisplay *dlDisplay = p->structure.display;
    int initWidth, initHeight, finalWidth, finalHeight;

    initWidth = dlDisplay->object.width;
    initHeight = dlDisplay->object.height;
    medmGetValues(pRCB,
      X_RC,            &(dlDisplay->object.x),
      Y_RC,            &(dlDisplay->object.y),
      WIDTH_RC,        &(dlDisplay->object.width),
      HEIGHT_RC,       &(dlDisplay->object.height),
      CLR_RC,          &(dlDisplay->clr),
      BCLR_RC,         &(dlDisplay->bclr),
      CMAP_RC,         &(dlDisplay->cmap),
      GRID_SPACING_RC, &(dlDisplay->grid.gridSpacing),
      GRID_ON_RC,      &(dlDisplay->grid.gridOn),
      GRID_SNAP_RC,    &(dlDisplay->grid.snapToGrid),
      -1);
    if(currentDisplayInfo) {
        currentDisplayInfo->drawingAreaBackgroundColor =
            globalResourceBundle.bclr;
        currentDisplayInfo->drawingAreaForegroundColor =
            globalResourceBundle.clr;
    }
    finalWidth = dlDisplay->object.width;
    finalHeight = dlDisplay->object.height;
    if(currentDisplayInfo &&
       ((initWidth != finalWidth) || (initHeight != finalHeight))) {
        medmGtkSetWindowSize(currentDisplayInfo, finalWidth, finalHeight);
    }
    /* x/y are a record of the window position used when opening; property
       changes must not reposition the already-open window. */
    medmRequestRedraw(currentDisplayInfo);
}

static void displaySetBackgroundColor(ResourceBundle *pRCB, DlElement *p)
{
    DlDisplay *dlDisplay = p->structure.display;

    medmGetValues(pRCB,
      BCLR_RC,       &(dlDisplay->bclr),
      -1);
    if(currentDisplayInfo) {
        currentDisplayInfo->drawingAreaBackgroundColor =
            globalResourceBundle.bclr;
    }
    medmRequestRedraw(currentDisplayInfo);
}

static void displaySetForegroundColor(ResourceBundle *pRCB, DlElement *p)
{
    DlDisplay *dlDisplay = p->structure.display;

    medmGetValues(pRCB,
      CLR_RC,        &(dlDisplay->clr),
      -1);
    if(currentDisplayInfo) {
        currentDisplayInfo->drawingAreaForegroundColor =
            globalResourceBundle.clr;
    }
    medmRequestRedraw(currentDisplayInfo);
}
