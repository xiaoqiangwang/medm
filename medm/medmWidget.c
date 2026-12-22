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
 * GTK4 port of MEDM initialisation and display-info list helpers.
 */

#include "medm.h"

void medmInit(char *displayFont)
{
    medmGtkSetDisplayFont(displayFont);

  /* Initialize alarm color pixels (X11 named colors Green3/Yellow/Red/
     White/Gray80) */
    alarmColorPixel[NO_ALARM]      = MEDM_RGB(  0, 205,   0);
    alarmColorPixel[MINOR_ALARM]   = MEDM_RGB(255, 255,   0);
    alarmColorPixel[MAJOR_ALARM]   = MEDM_RGB(255,   0,   0);
    alarmColorPixel[INVALID_ALARM] = MEDM_RGB(255, 255, 255);
    alarmColorPixel[ALARM_MAX-1]   = MEDM_RGB(204, 204, 204);

  /* Initialize Channel Access */
    medmPVInitialize();

  /* Initialize DisplayInfo structures list */
    displayInfoListHead = (DisplayInfo *)calloc(1, sizeof(DisplayInfo));
    displayInfoListHead->next = NULL;
    displayInfoListTail = displayInfoListHead;

  /* Initialize DisplayInfoSave structures list */
    displayInfoSaveListHead = (DisplayInfo *)calloc(1, sizeof(DisplayInfo));
    displayInfoSaveListHead->next = NULL;
    displayInfoSaveListTail = displayInfoSaveListHead;

  /* Load the Pango font table */
    if(medmInitFonts() != 0) {
        medmPostMsg(1, "medmInit: Unable to initialize fonts\n");
    }
}

/*
 * termination of program wrt toolkit; freeing of resources, etc
 */
void dmTerminateX(void)
{
    medmPVTerminate();
}

int initMedmWidget(void)
{
    if(clipboard) return 0;
    clipboard = createDlList();
    if(clipboard) {
	return 0;
    } else {
	return -1;
    }
}

int destroyMedmWidget(void)
{
    int i;

    if(displayInfoListHead) free((char *)displayInfoListHead);
    if(displayInfoSaveListHead) free((char *)displayInfoSaveListHead);
    displayInfoListHead = displayInfoListTail = NULL;
    displayInfoSaveListHead = displayInfoSaveListTail = NULL;
    if(clipboard) {
	clearDlDisplayList(NULL, clipboard);
	free(clipboard);
	clipboard = NULL;
    }
    for(i = 0; i < MAX_FONTS; i++) {
	if(fontTable[i]) {
	    if(fontTable[i]->desc) {
		pango_font_description_free(fontTable[i]->desc);
	    }
	    free(fontTable[i]);
	    fontTable[i] = NULL;
	}
    }
    return 0;
}

void addWidgetEvents(Widget w)
{
    UNREFERENCED(w);
}

void moveDisplayInfoToDisplayInfoSave(DisplayInfo *displayInfo)
{
    DisplayInfo *di;
    char *filename;

    if(!displayInfo || !displayInfo->dlFile) return;
    filename = displayInfo->dlFile->name;

  /* Check if saving is necessary (because started in EDIT mode) */
    if(!saveReplacedDisplays) {
	dmRemoveDisplayInfo(displayInfo);
	return;
    }

  /* Check if it is already there */
    di = displayInfoSaveListHead->next;
    while(di) {
	if(!strcmp(filename, di->dlFile->name)) {
	  /* Already there, remove it */
	    dmRemoveDisplayInfo(displayInfo);
	    return;
	}
	di = di->next;
    }

  /* Remove it from the displayInfo list */
    displayInfo->prev->next = displayInfo->next;
    if(displayInfo->next != NULL)
      displayInfo->next->prev = displayInfo->prev;
    if(displayInfoListTail == displayInfo)
      displayInfoListTail = displayInfoListTail->prev;
    if(displayInfoListTail == displayInfoListHead)
      displayInfoListHead->next = NULL;

  /* Append it to the displayInfoSave List */
    displayInfoSaveListTail->next = displayInfo;
    displayInfo->prev = displayInfoSaveListTail;
    displayInfo->next = NULL;
    displayInfoSaveListTail = displayInfo;
}

void moveDisplayInfoSaveToDisplayInfo(DisplayInfo *displayInfo)
{
  /* Remove it from the displayInfoSave list */
    displayInfo->prev->next = displayInfo->next;
    if(displayInfo->next != NULL)
      displayInfo->next->prev = displayInfo->prev;
    if(displayInfoSaveListTail == displayInfo)
      displayInfoSaveListTail = displayInfoSaveListTail->prev;
    if(displayInfoSaveListTail == displayInfoSaveListHead)
      displayInfoSaveListHead->next = NULL;

  /* Append it to the displayInfo List */
    displayInfoListTail->next = displayInfo;
    displayInfo->prev = displayInfoListTail;
    displayInfo->next = NULL;
    displayInfoListTail = displayInfo;
}
