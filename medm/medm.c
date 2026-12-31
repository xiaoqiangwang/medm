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
 * MEDM main entry point (GTK4 port).
 */

#define ALLOCATE_STORAGE
#include "medm.h"

#include <signal.h>
#include <time.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <errno.h>

typedef enum {
  EDIT,
  EXECUTE,
  HELP,
  VERSION
} opMode_t;
typedef enum {
  ATTACH,
  CLEANUP,
  LOCAL
} medmMode_t;
typedef enum {
  FIXED_FONT,
  SCALABLE_FONT
} fontStyle_t;

typedef struct
{
  opMode_t opMode;
  medmMode_t medmMode;
  fontStyle_t fontStyle;
  Boolean privateCmap;
  char *macroString;
  char displayFont[256];
  char *displayName;
  char *displayGeometry;
  int fileCnt;
  char **fileList;
} request_t;

static request_t *medmRequest = NULL;
int medmUseBigCursor = 0;

static void requestDestroy(request_t *request)
{
  if(request) {
    if(request->macroString) free(request->macroString);
    if(request->displayName) free(request->displayName);
    if(request->displayGeometry) free(request->displayGeometry);
    if(request->fileList) {
      int i;
      for(i = 0; i < request->fileCnt; i++) {
        if(request->fileList[i]) free(request->fileList[i]);
      }
      free((char *)request->fileList);
    }
    free((char *)request);
  }
}

request_t *parseCommandLine(int argc, char *argv[])
{
  int i;
  int argsUsed = 0;
  int fileEntryTableSize = 0;
  request_t *request = NULL;
  char fullPathName[PATH_MAX];

  request = (request_t *)calloc(1, sizeof(request_t));
  if(request == NULL) return request;
  request->opMode = EDIT;
  request->medmMode = LOCAL;
  request->fontStyle = MEDM_DEFAULT_FONT_STYLE;
  request->privateCmap = False;
  request->macroString = NULL;
  strcpy(request->displayFont, MEDM_DEFAULT_DISPLAY_FONT);
  request->displayName = NULL;
  request->displayGeometry = NULL;
  request->fileCnt = 0;
  request->fileList = NULL;

  for(i = 1; i < argc; i++) {
    if(!strcmp(argv[i], "-x") || !strcmp(argv[i], "-e")) {
      request->opMode = EXECUTE;
      argsUsed = i;
    } else if(!strcmp(argv[i], "-help") || !strcmp(argv[i], "-h") ||
              !strcmp(argv[i], "-?")) {
      request->opMode = HELP;
      argsUsed = i;
    } else if(!strcmp(argv[i], "-version")) {
      request->opMode = VERSION;
      argsUsed = i;
    } else if(!strcmp(argv[i], "-local")) {
      request->medmMode = LOCAL;
      argsUsed = i;
    } else if(!strcmp(argv[i], "-attach")) {
      request->medmMode = ATTACH;
      argsUsed = i;
    } else if(!strcmp(argv[i], "-cleanup")) {
      request->medmMode = CLEANUP;
      argsUsed = i;
    } else if(!strcmp(argv[i], "-cmap")) {
      request->privateCmap = True;
      argsUsed = i;
    } else if(!strcmp(argv[i], "-macro")) {
      char *tmp;
      argsUsed = i;
      tmp = (((i + 1) < argc) ? argv[++i] : NULL);
      if(tmp) {
        size_t len;
        argsUsed = i;
        request->macroString = STRDUP(tmp);
        if(request->macroString != NULL) {
          if(request->macroString[0] == '"') request->macroString[0] = ' ';
          len = strlen(request->macroString);
          if(len > 0 && request->macroString[len - 1] == '"') {
            request->macroString[len - 1] = ' ';
          }
        }
      }
    } else if(!strcmp(argv[i], "-displayFont")) {
      char *tmp;
      argsUsed = i;
      tmp = (((i + 1) < argc) ? argv[++i] : NULL);
      if(tmp) {
        argsUsed = i;
        strncpy(request->displayFont, tmp, sizeof(request->displayFont) - 1);
        request->displayFont[sizeof(request->displayFont) - 1] = '\0';
      }
    } else if(!strcmp(argv[i], "-display")) {
      char *tmp;
      argsUsed = i;
      tmp = (((i + 1) < argc) ? argv[++i] : NULL);
      if(tmp) {
        argsUsed = i;
        request->displayName = STRDUP(tmp);
      }
    } else if((!strcmp(argv[i], "-displayGeometry")) ||
              (!strcmp(argv[i], "-dg"))) {
      char *tmp;
      argsUsed = i;
      tmp = (((i + 1) < argc) ? argv[++i] : NULL);
      if(tmp) {
        argsUsed = i;
        request->displayGeometry = STRDUP(tmp);
      }
    } else if(!strcmp(argv[i], "-bigMousePointer")) {
      medmUseBigCursor = 1;
      argsUsed = i;
    } else if(!strcmp(argv[i], "-noMsg")) {
      medmRaiseMessageWindow = 0;
      argsUsed = i;
    } else if(!strcmp(argv[i], "-pvBackend")) {
      char *tmp;
      argsUsed = i;
      tmp = (((i + 1) < argc) ? argv[++i] : NULL);
      if(tmp) argsUsed = i;
      if(!tmp || !medmPVSelectBackend(tmp)) {
        medmPrintf(1, "\nInvalid PV backend: %s\n",
                   tmp ? tmp : "(missing)");
        request->opMode = HELP;
      }
    } else if(argv[i][0] == '-') {
      medmPrintf(1, "\nInvalid option: %s\n", argv[i]);
      request->opMode = HELP;
      argsUsed = i;
    }
  }

  /* Parse display names */
  for(i = argsUsed + 1; i < argc; i++) {
    Boolean canAccess = False;
    char *fileStr = argv[i];

    if(strstr(fileStr, DISPLAY_FILE_ASCII_SUFFIX) == NULL) {
      medmPrintf(1, "\nFile has wrong suffix: %s\n", fileStr);
      continue;
    }
    if(strlen(fileStr) > (size_t)(PATH_MAX - 1)) {
      medmPrintf(1, "\nFile name too long: %s\n", fileStr);
      continue;
    }
    fullPathName[0] = '\0';
    canAccess = !access(fileStr, R_OK | F_OK);
    if(canAccess) {
      if(!convertNameToFullPath(fileStr, fullPathName, PATH_MAX)) {
        canAccess = False;
      }
    } else {
      char *dir = getenv("EPICS_DISPLAY_PATH");
      if(dir != NULL) {
        char name[PATH_MAX];
        int startPos = 0;
        while(extractStringBetweenColons(dir, name, startPos, &startPos)) {
          if(strlen(name) + strlen(fileStr) < (size_t)(PATH_MAX - 1)) {
            strcpy(fullPathName, name);
            strcat(fullPathName, MEDM_DIR_DELIMITER_STRING);
            strcat(fullPathName, fileStr);
            canAccess = !access(fullPathName, R_OK | F_OK);
            if(canAccess) break;
          }
        }
      }
    }
    if(canAccess) {
      if(fileEntryTableSize == 0) {
        fileEntryTableSize = 10;
        request->fileList =
          (char **)malloc(fileEntryTableSize * sizeof(char *));
      } else if(request->fileCnt >= fileEntryTableSize) {
        fileEntryTableSize *= 2;
        request->fileList =
          (char **)realloc(request->fileList,
                           fileEntryTableSize * sizeof(char *));
      }
      if(request->fileList) {
        request->fileList[request->fileCnt] = STRDUP(fullPathName);
        request->fileCnt++;
      }
    } else {
      medmPrintf(1, "\nCannot access file: %s\n", fileStr);
    }
  }
  return request;
}

char token[MAX_TOKEN_LENGTH];

DisplayInfo *parseDisplayFile(char *filename)
{
  DisplayInfo *displayInfo = NULL;
  FILE *filePtr;
  TOKEN tokenType;

  filePtr = fopen(filename, "r");
  if(filePtr) {
    displayInfo = (DisplayInfo *)calloc(1, sizeof(DisplayInfo));
    displayInfo->dlElementList = createDlList();
    currentDisplayInfo = displayInfo;
    displayInfo->filePtr = filePtr;
    displayInfo->drawingAreaBackgroundColor = 4;
    displayInfo->drawingAreaForegroundColor = 14;

    tokenType = getToken(displayInfo, token);
    if(tokenType == T_WORD && !strcmp(token, "file")) {
      displayInfo->dlFile = parseFile(displayInfo);
      if(displayInfo->dlFile) {
        displayInfo->versionNumber = displayInfo->dlFile->versionNumber;
        strcpy(displayInfo->dlFile->name, filename);
      }
    } else {
      fclose(filePtr);
      return NULL;
    }
    tokenType = getToken(displayInfo, token);
    if(tokenType == T_WORD && !strcmp(token, "display")) {
      parseDisplay(displayInfo);
    }
    tokenType = getToken(displayInfo, token);
    if(tokenType == T_WORD && (!strcmp(token, "color map") ||
                               !strcmp(token, "<<color map>>"))) {
      displayInfo->dlColormap = parseColormap(displayInfo,
                                              displayInfo->filePtr);
      tokenType = getToken(displayInfo, token);
    } else {
      fclose(filePtr);
      return NULL;
    }
    while(parseAndAppendDisplayList(displayInfo, displayInfo->dlElementList,
                                    token, tokenType) != T_EOF) {
      tokenType = getToken(displayInfo, token);
    }
    displayInfo->filePtr = NULL;
    fclose(filePtr);
  }
  return displayInfo;
}

/* ------------------------------------------------------------------ */
/* Opening displays                                                    */
/* ------------------------------------------------------------------ */
void medmOpenDisplayPath(const char *path, const char *macroString,
                         const char *geometry)
{
    FILE *filePtr;

    if(!path) return;
    filePtr = fopen(path, "r");
    if(filePtr) {
        dmDisplayListParse(NULL, filePtr,
            (char *)macroString, (char *)path,
            (char *)geometry, False);
        fclose(filePtr);
    } else {
        medmPrintf(1, "\nCannot open display file: \"%s\"\n", path);
    }
}

void medmOpenRemoteDisplay(const char *path, const char *macroString,
                           const char *geometry)
{
    DisplayInfo *existing;
    FILE *filePtr;

    if(!path || !*path) return;
    medmPrintf(0, "\nFile Dispatch Request:\n");
    medmPrintf(0, "  filename = %s\n", path);
    if(macroString && *macroString) {
        medmPrintf(0, "  macro = %s\n", macroString);
    }
    if(geometry && *geometry) {
        medmPrintf(0, "  geometry = %s\n", geometry);
    }
    if(popupExistingDisplay) {
        existing = findDisplay((char *)path,
            (macroString && *macroString) ? (char *)macroString : NULL,
            NULL);
        if(existing) {
            currentDisplayInfo = existing;
            medmGtkPresentWindow(existing);
            medmPrintf(0, "  Found existing display with same parameters\n");
            return;
        }
    }
    filePtr = fopen(path, "r");
    if(filePtr) {
        dmDisplayListParse(NULL, filePtr,
            (macroString && *macroString) ? (char *)macroString : NULL,
            (char *)path,
            (geometry && *geometry) ? (char *)geometry : NULL,
            False);
        fclose(filePtr);
        if(globalDisplayListTraversalMode == DL_EDIT) {
            medmPaletteSync();
            medmMainWindowSyncMode();
        }
    } else {
        medmPrintf(1, "  Could not open requested file: \"%s\"\n", path);
    }
}

static Boolean medmRequestHasRemoteFiles(void)
{
    int i;

    if(!medmRequest) return False;
    for(i = 0; i < medmRequest->fileCnt; i++) {
        if(medmRequest->fileList && medmRequest->fileList[i]) return True;
    }
    return False;
}

Boolean medmSendRemoteRequests(GApplication *app)
{
    int i;
    Boolean sent = False;

    if(!app || !medmRequest) return False;
    if(!medmRequestHasRemoteFiles()) {
        medmPrintf(0, "\nAborting: No valid display specified and already "
                   "a remote MEDM running.\n");
        medmPrintf(0, "(Use -local to not use existing MEDM or be available "
                   "as an existing MEDM\n"
                   "  or -cleanup to set this MEDM as the existing one)\n");
        return False;
    }
    medmPrintf(0, "\nAttaching to existing MEDM\n");
    for(i = 0; i < medmRequest->fileCnt; i++) {
        const char *path = medmRequest->fileList ?
            medmRequest->fileList[i] : NULL;
        GVariant *param;
        if(!path) continue;
        param = g_variant_new("(sss)", path,
            medmRequest->macroString ? medmRequest->macroString : "",
            medmRequest->displayGeometry ?
                medmRequest->displayGeometry : "");
        g_variant_ref_sink(param);
        g_action_group_activate_action(G_ACTION_GROUP(app), "open-display",
                                       param);
        g_variant_unref(param);
        medmPrintf(0, "  Dispatched: %s\n", path);
        sent = True;
    }
    medmPrintf(0, "(Use -local to not use existing MEDM or be available as "
               "an existing MEDM\n"
               "  or -cleanup to set this MEDM as the existing one)\n");
    return sent;
}

void medmOpenRelatedDisplay(DisplayInfo *parent, const char *name,
                            const char *args, const char *geometry,
                            Boolean replace)
{
    char pathName[MAX_TOKEN_LENGTH];
    char processedArgs[2 * MAX_TOKEN_LENGTH];
    FILE *filePtr;

    if(!name || !*name) return;
    strncpy(pathName, name, MAX_TOKEN_LENGTH - 1);
    pathName[MAX_TOKEN_LENGTH - 1] = '\0';
    processedArgs[0] = '\0';
    if(args && *args) {
        performMacroSubstitutions(parent, (char *)args, processedArgs,
                                  2 * MAX_TOKEN_LENGTH);
    }
    if(popupExistingDisplay && parent && parent->dlFile) {
        DisplayInfo *existing = findDisplay(pathName,
            processedArgs[0] ? processedArgs : NULL, parent->dlFile->name);
        if(existing) {
            if(replace && existing != parent && parent->drawingArea) {
                closeDisplay(parent->drawingArea);
            }
            currentDisplayInfo = existing;
            medmGtkPresentWindow(existing);
            return;
        }
    }
    filePtr = dmOpenUsableFile(pathName,
        (parent && parent->dlFile) ? parent->dlFile->name : NULL);
    if(!filePtr) {
        char msg[2 * MAX_TOKEN_LENGTH + 128];
        snprintf(msg, sizeof(msg),
            "Cannot open related display:\n  %s\nCheck %s\n",
            name, "EPICS_DISPLAY_PATH");
        medmPostMsg(1, "%s", msg);
        medmShowMessageDialog(parent, "Warning", msg);
        refreshDisplayListDlg();
        return;
    }
    dmDisplayListParse(replace ? parent : NULL, filePtr,
        processedArgs[0] ? processedArgs : NULL, pathName,
        (char *)geometry, True);
    fclose(filePtr);
}

/* Called by medmGtk.c once the GTK main loop is active. */
void medmStartup(void)
{
    int i;

    if(!medmRequest) return;

    medmInit(medmRequest->displayFont);
    initializeRubberbanding();
    initMedmCommon();

    /* Main window is always present, as in original createMain(). */
    medmMainWindowCreateGtk();
    medmMainWindowPresent();

    /* Start polling for edit selection so the Resource Palette is created
       only when a widget is selected/activated; palettes are not shown at
       startup. */
    medmResourcePaletteStartPoll();

    for(i = 0; i < medmRequest->fileCnt; i++) {
        if(medmRequest->fileList[i]) {
            medmOpenDisplayPath(medmRequest->fileList[i],
                                medmRequest->macroString,
                                medmRequest->displayGeometry);
        }
    }
    medmMainWindowSyncMode();
}

int main(int argc, char *argv[])
{
  int i;
  char versionString[60];
  char *envHelpPath;
  int status;

  parsingCompositeFile = False;
  maxLabelWidth = 0;
  maxLabelHeight = 0;
  dashes = "******";
  cpMatrix = cpForm = NULL;
  windowPropertyAtom = 0;
  medmWorkProcId = 0;
  medmUpdateRequestCount = 0;
  medmCAEventCount = 0;
  medmScreenUpdateCount = 0;
  medmUpdateMissedCount = 0;
  MedmUseNewFileFormat = True;
  medmRaiseMessageWindow = 1;
  popupExistingDisplay = POPUP_EXISTING_DISPLAY;
  setTimeValues();
  printOrientation = DEFAULT_PRINT_ORIENTATION;
  printSize = DEFAULT_PRINT_SIZE;
  printToFile = DEFAULT_PRINT_TOFILE;
  printTitle = DEFAULT_PRINT_TITLE;
  printTime = DEFAULT_PRINT_TIME;
  printDate = DEFAULT_PRINT_DATE;
  printWidth = printHeight = 0.0;
  printRemoveTempFiles = PRINT_REMOVE_TEMP_FILES;
  strcpy(printFile, DEFAULT_PRINT_FILENAME);
  strcpy(printTitleString, DEFAULT_PRINT_TITLE_STRING);
  {
    char *envPrintCommand = getenv("MEDM_PRINT_CMD");
    if(envPrintCommand != NULL) {
      strncpy(printCommand, envPrintCommand, PRINT_BUF_SIZE - 1);
      printCommand[PRINT_BUF_SIZE - 1] = '\0';
    } else {
      strncpy(printCommand, DEFAULT_PRINT_CMD, PRINT_BUF_SIZE - 1);
      printCommand[PRINT_BUF_SIZE - 1] = '\0';
    }
  }

  /* Help URL */
  envHelpPath = getenv("MEDM_HELP_PATH");
  if(envHelpPath != NULL) {
    strncpy(medmHelpPath, envHelpPath, PATH_MAX - 1);
  } else {
    strncpy(medmHelpPath, MEDM_HELP_PATH, PATH_MAX - 1);
  }
  medmHelpPath[PATH_MAX - 1] = '\0';
  strcpy(xwdFile, PRINT_XWD_FILE);

  /* File conversions (-c21x / -c22x) do not need a UI */
  if(argc == 4 && (!strcmp(argv[1], "-c21x") ||
                   !strcmp(argv[1], "-c22x"))) {
    DisplayInfo *displayInfo = NULL;
    FILE *filePtr;
    initMedmCommon();
    displayInfo = parseDisplayFile(argv[2]);
    if(displayInfo) {
      filePtr = fopen(argv[3], "w+");
      if(filePtr) {
        strcpy(displayInfo->dlFile->name, argv[3]);
        MedmUseNewFileFormat = strcmp(argv[1], "-c21x") ? True : False;
        dmWriteDisplayList(displayInfo, filePtr);
        fclose(filePtr);
      } else {
        medmPrintf(1, "\nCannot create display file: \"%s\"\n", argv[3]);
      }
    } else {
      medmPrintf(1, "\nCannot open display file: \"%s\"\n", argv[2]);
    }
    return 0;
  }

  medmRequest = parseCommandLine(argc, argv);

  if(medmRequest->macroString != NULL && medmRequest->opMode != EXECUTE) {
    medmPrintf(0, "\nIgnored -macro command line option\n"
               "  (Only valid for Execute (-x) mode operation)\n");
    free(medmRequest->macroString);
    medmRequest->macroString = NULL;
  }

  if(medmRequest->opMode == HELP) {
    print("\n%s\n", MEDM_VERSION_STRING);
    print("Usage:\n"
          "  medm [-help | -h | -?]\n"
          "  [-version]\n"
          "  [-x | -e]\n"
          "  [-local | -attach | -cleanup]\n"
          "  [-cmap]\n"
          "  [-bigMousePointer]\n"
          "  [-noMsg]\n"
          "  [-pvBackend ca|pva]\n"
          "  [-displayFont font-spec]\n"
          "  [-macro \"xxx=aaa,yyy=bbb, ...\"]\n"
          "  [-dg [xpos[xypos]][+xoffset[+yoffset]]\n"
          "  [display-files]\n"
          "\n");
    return 0;
  } else if(medmRequest->opMode == VERSION) {
    print("\n%s\n", MEDM_VERSION_STRING);
    return 0;
  }

  status = medmPVPreInitialize();
  if(status != 0) {
    medmPostMsg(1, "main: PV backend initialization failed: %s\n",
                medmPVMessage(status));
  }

  if(medmRequest->displayName) {
    g_setenv("DISPLAY", medmRequest->displayName, TRUE);
  }

  if(medmRequest->opMode == EXECUTE) {
    globalDisplayListTraversalMode = DL_EXECUTE;
  } else {
    globalDisplayListTraversalMode = DL_EDIT;
  }
  saveReplacedDisplays =
      (globalDisplayListTraversalMode == DL_EDIT) ? True : False;

  globalModifiedFlag = False;
  mainMW = NULL;
  objectS = NULL;
  objectMW = NULL;
  colorS = NULL;
  colorMW = NULL;
  resourceS = NULL;
  resourceMW = NULL;
  channelS = NULL;
  channelMW = NULL;
  relatedDisplayS = NULL;
  shellCommandS = NULL;
  cmdForm = NULL;
  cartesianPlotS = NULL;
  cartesianPlotAxisS = NULL;
  stripChartS = NULL;
  cpAxisForm = NULL;
  executeTimeCartesianPlotWidget = NULL;
  executeTimePvLimitsElement = NULL;
  executeTimeStripChartElement = NULL;
  currentDisplayInfo = NULL;
  pointerInDisplayInfo = NULL;
  resourceBundleCounter = 0;
  currentElementType = 0;
  unphysicalPixel = MEDM_RGB(0, 0, 0);
  currentActionType = SELECT_ACTION;

  /* Default colormap values (RGB) */
  for(i = 0; i < DL_MAX_COLORS; i++) {
    defaultColormap[i] = MEDM_RGB(defaultDlColormap.dl_color[i].r,
                                  defaultDlColormap.dl_color[i].g,
                                  defaultDlColormap.dl_color[i].b);
  }
  currentColormap = defaultColormap;
  currentColormapSize = DL_MAX_COLORS;

  /* Initialize the global resource bundle */
  initializeGlobalResourceBundle();
  globalResourceBundle.next = NULL;
  globalResourceBundle.prev = NULL;

  initMedmWidget();

  medmGtkSetApplicationMode(medmRequest->medmMode != LOCAL,
                            medmRequest->medmMode == CLEANUP,
                            medmRequest->opMode == EXECUTE);

  /* Start GTK4; medmStartup() is invoked from the activate handler. */
  medmGtkInit(argc, argv);
  medmGtkRun();

  destroyMedmWidget();
  medmPVTerminate();
  requestDestroy(medmRequest);
  UNREFERENCED(versionString);
  return 0;
}

/* ==== merged from medmMainWindowGtk.c ==== */
/*************************************************************************\
* Copyright (c) 2002 The University of Chicago, as Operator of Argonne
* National Laboratory.
* Copyright (c) 2002 The Regents of the University of California, as
* Operator of Los Alamos National Laboratory.
* This file is distributed subject to a Software License Agreement found
* in the file LICENSE that is included with this distribution.
\*************************************************************************/
/*
 * GTK4 MEDM main window and legacy menu shell.
 *
 * Mirrors the original createMain()/mainFileMenuSimpleCallback()/
 * editMenuSimpleCallback()/viewMenuSimpleCallback()/
 * palettesMenuSimpleCallback()/helpMenuSimpleCallback() and modeCallback()
 * structure, adapted to GTK4 menu models and widgets.
 */

#include "medm.h"
#include <gio/gio.h>
#include <math.h>

typedef enum {
    MAIN_ACT_NEW = 0,
    MAIN_ACT_OPEN,
    MAIN_ACT_SAVE,
    MAIN_ACT_SAVE_ALL,
    MAIN_ACT_SAVE_AS,
    MAIN_ACT_CLOSE,
    MAIN_ACT_PRINT,
    MAIN_ACT_EXIT,
    MAIN_ACT_UNDO,
    MAIN_ACT_REDO,
    MAIN_ACT_CUT,
    MAIN_ACT_COPY,
    MAIN_ACT_PASTE,
    MAIN_ACT_RAISE,
    MAIN_ACT_LOWER,
    MAIN_ACT_GROUP,
    MAIN_ACT_UNGROUP,
    MAIN_ACT_ALIGN_LEFT,
    MAIN_ACT_ALIGN_HCENTER,
    MAIN_ACT_ALIGN_RIGHT,
    MAIN_ACT_ALIGN_TOP,
    MAIN_ACT_ALIGN_VCENTER,
    MAIN_ACT_ALIGN_BOTTOM,
    MAIN_ACT_ALIGN_POS_GRID,
    MAIN_ACT_ALIGN_EDGE_GRID,
    MAIN_ACT_SPACE_H,
    MAIN_ACT_SPACE_V,
    MAIN_ACT_SPACE_2D,
    MAIN_ACT_CENTER_H,
    MAIN_ACT_CENTER_V,
    MAIN_ACT_CENTER_BOTH,
    MAIN_ACT_ORIENT_H,
    MAIN_ACT_ORIENT_V,
    MAIN_ACT_ORIENT_CW,
    MAIN_ACT_ORIENT_CCW,
    MAIN_ACT_SIZE_SAME,
    MAIN_ACT_SIZE_TEXT,
    MAIN_ACT_GRID_SHOW,
    MAIN_ACT_GRID_SNAP,
    MAIN_ACT_GRID_SPACING,
    MAIN_ACT_UNSELECT,
    MAIN_ACT_SELECT_ALL,
    MAIN_ACT_SELECT_DISPLAY,
    MAIN_ACT_FIND_OUTLIERS,
    MAIN_ACT_REFRESH,
    MAIN_ACT_SUMMARY,
    MAIN_ACT_VIEW_MESSAGE,
    MAIN_ACT_VIEW_STATISTICS,
    MAIN_ACT_VIEW_DISPLAY_LIST,
    MAIN_ACT_PALETTE_OBJECT,
    MAIN_ACT_PALETTE_RESOURCE,
    MAIN_ACT_PALETTE_COLOR,
    MAIN_ACT_HELP_OVERVIEW,
    MAIN_ACT_HELP_CONTENTS,
    MAIN_ACT_HELP_OBJECTS,
    MAIN_ACT_HELP_EDIT,
    MAIN_ACT_HELP_NEW,
    MAIN_ACT_HELP_TECH,
    MAIN_ACT_HELP_ONHELP,
    MAIN_ACT_HELP_VERSION,
    MAIN_ACT_COUNT
} MainActionId;

static const char *mainActionNames[MAIN_ACT_COUNT] = {
    "file-new", "file-open", "file-save", "file-save-all", "file-save-as",
    "file-close", "file-print", "file-exit",
    "edit-undo", "edit-redo", "edit-cut", "edit-copy", "edit-paste",
    "edit-raise", "edit-lower", "edit-group", "edit-ungroup",
    "edit-align-left", "edit-align-hcenter", "edit-align-right",
    "edit-align-top", "edit-align-vcenter", "edit-align-bottom",
    "edit-align-pos-grid", "edit-align-edge-grid",
    "edit-space-h", "edit-space-v", "edit-space-2d",
    "edit-center-h", "edit-center-v", "edit-center-both",
    "edit-orient-h", "edit-orient-v", "edit-orient-cw", "edit-orient-ccw",
    "edit-size-same", "edit-size-text",
    "edit-grid-show", "edit-grid-snap", "edit-grid-spacing",
    "edit-unselect", "edit-select-all", "edit-select-display",
    "edit-find-outliers", "edit-refresh", "edit-summary",
    "view-message", "view-statistics", "view-display-list",
    "palette-object", "palette-resource", "palette-color",
    "help-overview", "help-contents", "help-objects", "help-edit",
    "help-new", "help-tech", "help-onhelp", "help-version"
};

static const MainActionId mainEditFileActions[] = {
    MAIN_ACT_NEW, MAIN_ACT_SAVE, MAIN_ACT_SAVE_ALL, MAIN_ACT_SAVE_AS
};

static const MainActionId mainEditDisplayActions[] = {
    MAIN_ACT_UNDO, MAIN_ACT_REDO, MAIN_ACT_CUT, MAIN_ACT_COPY, MAIN_ACT_PASTE,
    MAIN_ACT_RAISE, MAIN_ACT_LOWER, MAIN_ACT_GROUP, MAIN_ACT_UNGROUP,
    MAIN_ACT_ALIGN_LEFT, MAIN_ACT_ALIGN_HCENTER, MAIN_ACT_ALIGN_RIGHT,
    MAIN_ACT_ALIGN_TOP, MAIN_ACT_ALIGN_VCENTER, MAIN_ACT_ALIGN_BOTTOM,
    MAIN_ACT_ALIGN_POS_GRID, MAIN_ACT_ALIGN_EDGE_GRID,
    MAIN_ACT_SPACE_H, MAIN_ACT_SPACE_V, MAIN_ACT_SPACE_2D,
    MAIN_ACT_CENTER_H, MAIN_ACT_CENTER_V, MAIN_ACT_CENTER_BOTH,
    MAIN_ACT_ORIENT_H, MAIN_ACT_ORIENT_V, MAIN_ACT_ORIENT_CW,
    MAIN_ACT_ORIENT_CCW, MAIN_ACT_SIZE_SAME, MAIN_ACT_SIZE_TEXT,
    MAIN_ACT_GRID_SHOW, MAIN_ACT_GRID_SNAP, MAIN_ACT_GRID_SPACING,
    MAIN_ACT_UNSELECT, MAIN_ACT_SELECT_ALL, MAIN_ACT_SELECT_DISPLAY,
    MAIN_ACT_FIND_OUTLIERS, MAIN_ACT_REFRESH, MAIN_ACT_SUMMARY,
    MAIN_ACT_PALETTE_OBJECT, MAIN_ACT_PALETTE_RESOURCE,
    MAIN_ACT_PALETTE_COLOR
};

static GtkWidget *mainWindow = NULL;
static GActionGroup *mainActionGroup = NULL;
static GSimpleAction *mainActionObjs[MAIN_ACT_COUNT];
static GtkWidget *modeEditToggle = NULL;
static GtkWidget *modeExecToggle = NULL;
static Boolean mainStartedExecuteOnly = False;
static Boolean mainModeSyncing = False;

enum {
    MAIN_PROMPT_EXIT = 1,
    MAIN_PROMPT_SAVE_ALL = 2
};

static GtkWidget *mainPromptWin = NULL;
static DisplayInfo *mainPromptDi = NULL;
static int mainPromptKind = 0;
static Boolean mainPromptSaveAll = False;

/* ------------------------------------------------------------------ */
/* Display helpers                                                    */
/* ------------------------------------------------------------------ */
static Boolean mainDisplayIsOpen(DisplayInfo *di)
{
    DisplayInfo *p;

    if(!di || !displayInfoListHead) return False;
    for(p = displayInfoListHead->next; p; p = p->next) {
        if(p == di) return True;
    }
    return False;
}

static DisplayInfo *mainTargetDisplay(void)
{
    if(currentDisplayInfo && mainDisplayIsOpen(currentDisplayInfo)) {
        return currentDisplayInfo;
    }
    if(displayInfoListHead && displayInfoListHead->next) {
        return displayInfoListHead->next;
    }
    return NULL;
}

static DisplayInfo *mainFirstEditedDisplay(void)
{
    DisplayInfo *di;

    if(!displayInfoListHead) return NULL;
    for(di = displayInfoListHead->next; di; di = di->next) {
        if(di->hasBeenEditedButNotSaved) return di;
    }
    return NULL;
}

static DisplayInfo *mainNextEditedDisplay(DisplayInfo *after)
{
    DisplayInfo *di;

    if(!displayInfoListHead) return NULL;
    di = after ? after->next : displayInfoListHead->next;
    for(; di; di = di->next) {
        if(di->hasBeenEditedButNotSaved) return di;
    }
    return NULL;
}

static const char *mainDisplayBaseName(DisplayInfo *di)
{
    const char *name;
    const char *base;

    if(!di || !di->dlFile || !di->dlFile->name[0]) return "display";
    name = di->dlFile->name;
    base = strrchr(name, MEDM_DIR_DELIMITER_CHAR);
    return base ? base + 1 : name;
}

/* ------------------------------------------------------------------ */
/* Save/exit prompts (original question dialog flow)                   */
/* ------------------------------------------------------------------ */
static void mainPromptHandleAction(int action);

static void mainPromptDestroy(void)
{
    if(mainPromptWin) {
        GtkWidget *win = mainPromptWin;
        mainPromptWin = NULL;
        gtk_window_destroy(GTK_WINDOW(win));
    }
}

static gboolean mainPromptCloseRequest(GtkWindow *window, gpointer user_data)
{
    UNREFERENCED(user_data);
    if(GTK_WIDGET(window) == mainPromptWin) {
        /* Closing the exit prompt acts like Cancel; closing the Save All
           prompt acts like No. */
        mainPromptHandleAction(mainPromptKind == MAIN_PROMPT_EXIT ? 0 : 1);
    }
    return TRUE;
}

static void mainPromptButton(GtkButton *button, gpointer user_data)
{
    int action = GPOINTER_TO_INT(user_data);
    UNREFERENCED(button);
    mainPromptHandleAction(action);
}

static void mainPromptStart(int kind, DisplayInfo *di, Boolean saveAll)
{
    GtkWidget *win, *box, *label, *btnBox, *b1, *b2, *b3;
    char msg[2 * MAX_TOKEN_LENGTH + 128];

    if(!di) return;
    if(mainPromptWin) {
        mainPromptDestroy();
        mainPromptWin = NULL;
    }
    mainPromptKind = kind;
    mainPromptDi = di;
    mainPromptSaveAll = saveAll;
    if(kind == MAIN_PROMPT_EXIT) {
        snprintf(msg, sizeof(msg), "Save display \"%s\" before exit?",
                 mainDisplayBaseName(di));
    } else {
        snprintf(msg, sizeof(msg), "Save \"%s\" ?",
                 (di->dlFile && di->dlFile->name[0]) ?
                 di->dlFile->name : "newDisplay.adl");
    }
    win = medmGtkCreateUtilityWindow(
        kind == MAIN_PROMPT_EXIT ? "Exit" : "Save All");
    mainPromptWin = win;
    if(mainWindow) {
        gtk_window_set_transient_for(GTK_WINDOW(win), GTK_WINDOW(mainWindow));
    }
    gtk_window_set_modal(GTK_WINDOW(win), TRUE);
    box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 9);
    gtk_widget_set_margin_start(box, 12);
    gtk_widget_set_margin_end(box, 12);
    gtk_widget_set_margin_top(box, 12);
    gtk_widget_set_margin_bottom(box, 12);
    label = gtk_label_new(msg);
    gtk_widget_set_halign(label, GTK_ALIGN_START);
    gtk_box_append(GTK_BOX(box), label);

    btnBox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_halign(btnBox, GTK_ALIGN_END);
    b1 = gtk_button_new_with_label("Yes");
    b2 = gtk_button_new_with_label("No");
    if(kind == MAIN_PROMPT_EXIT) {
        b3 = gtk_button_new_with_label("Cancel");
        g_signal_connect(b1, "clicked", G_CALLBACK(mainPromptButton),
                         GINT_TO_POINTER(2));
        g_signal_connect(b2, "clicked", G_CALLBACK(mainPromptButton),
                         GINT_TO_POINTER(1));
        g_signal_connect(b3, "clicked", G_CALLBACK(mainPromptButton),
                         GINT_TO_POINTER(0));
    } else {
        b3 = gtk_button_new_with_label("All Remaining");
        g_signal_connect(b1, "clicked", G_CALLBACK(mainPromptButton),
                         GINT_TO_POINTER(2));
        g_signal_connect(b2, "clicked", G_CALLBACK(mainPromptButton),
                         GINT_TO_POINTER(1));
        g_signal_connect(b3, "clicked", G_CALLBACK(mainPromptButton),
                         GINT_TO_POINTER(3));
    }
    gtk_box_append(GTK_BOX(btnBox), b1);
    gtk_box_append(GTK_BOX(btnBox), b2);
    gtk_box_append(GTK_BOX(btnBox), b3);
    gtk_box_append(GTK_BOX(box), btnBox);
    g_signal_connect(win, "close-request",
                     G_CALLBACK(mainPromptCloseRequest), NULL);
    gtk_window_set_child(GTK_WINDOW(win), box);
    gtk_window_present(GTK_WINDOW(win));
}

static void mainPromptHandleAction(int action)
{
    int kind = mainPromptKind;
    DisplayInfo *di = mainPromptDi;
    Boolean saveAll = mainPromptSaveAll;

    mainPromptDestroy();
    mainPromptDi = NULL;
    mainPromptKind = 0;
    mainPromptSaveAll = False;

    if(!di) return;
    if(kind == MAIN_PROMPT_EXIT) {
        DisplayInfo *next;
        if(action == 0) return; /* Cancel */
        if(action == 2) {
            if(!di->dlFile ||
               !medmSaveDisplay(di, di->dlFile->name, True)) {
                return;
            }
        }
        next = mainNextEditedDisplay(di);
        if(!next) {
            medmAppQuit();
        } else {
            mainPromptStart(MAIN_PROMPT_EXIT, next, False);
        }
    } else if(kind == MAIN_PROMPT_SAVE_ALL) {
        DisplayInfo *next;
        if(action == 3) saveAll = True;
        if((action == 2 || action == 3) && di->dlFile) {
            medmSaveDisplay(di, di->dlFile->name,
                            di->newDisplay ? False : True);
        }
        next = mainNextEditedDisplay(di);
        if(!next) return;
        if(saveAll) {
            while(next) {
                if(next->dlFile) {
                    medmSaveDisplay(next, next->dlFile->name,
                                    next->newDisplay ? False : True);
                }
                next = mainNextEditedDisplay(next);
            }
        } else {
            mainPromptStart(MAIN_PROMPT_SAVE_ALL, next, False);
        }
    }
}

static void mainExitFlow(void)
{
    DisplayInfo *di = mainFirstEditedDisplay();
    if(!di) {
        medmAppQuit();
        return;
    }
    mainPromptStart(MAIN_PROMPT_EXIT, di, False);
}

/* ------------------------------------------------------------------ */
/* Multi-display selection (original XmTrackingEvent cursors)          */
/* ------------------------------------------------------------------ */
typedef enum {
    MAIN_PICK_NONE = 0,
    MAIN_PICK_SAVE,
    MAIN_PICK_SAVE_AS,
    MAIN_PICK_CLOSE,
    MAIN_PICK_PRINT
} MainPickAction;

typedef struct {
    DisplayInfo *di;
    GtkWidget *overlay;   /* weak */
    GtkWidget *shield;    /* weak */
} MainPickShield;

typedef struct {
    Boolean isDisplay;
    DisplayInfo *di;
} MainPickTarget;

typedef struct {
    GtkWidget *win;       /* weak */
    GtkEventController *ctl;
    MainPickTarget *target;
} MainPickCtl;

static Boolean mainPickActive = False;
static Boolean mainPickPending = False;
static MainPickAction mainPickAction = MAIN_PICK_NONE;
static GPtrArray *mainPickShields = NULL;
static GPtrArray *mainPickCtls = NULL;
static GdkCursor *mainPickCursor = NULL;

static void mainPickCleanup(void)
{
    guint i;

    if(mainPickShields) {
        for(i = 0; i < mainPickShields->len; i++) {
            MainPickShield *item = (MainPickShield *)
                g_ptr_array_index(mainPickShields, i);
            GtkWidget *overlay = item->overlay;
            GtkWidget *shield = item->shield;
            if(overlay) {
                g_object_remove_weak_pointer(G_OBJECT(overlay),
                    (gpointer *)&item->overlay);
                item->overlay = NULL;
            }
            if(shield) {
                g_object_remove_weak_pointer(G_OBJECT(shield),
                    (gpointer *)&item->shield);
                item->shield = NULL;
                if(gtk_widget_get_parent(shield)) {
                    gtk_widget_unparent(shield);
                }
            }
            free(item);
        }
        g_ptr_array_free(mainPickShields, TRUE);
        mainPickShields = NULL;
    }
    if(mainPickCtls) {
        for(i = 0; i < mainPickCtls->len; i++) {
            MainPickCtl *item = (MainPickCtl *)
                g_ptr_array_index(mainPickCtls, i);
            if(item->win) {
                GtkWidget *win = item->win;
                g_object_remove_weak_pointer(G_OBJECT(win),
                    (gpointer *)&item->win);
                if(item->target) {
                    gtk_widget_set_cursor(win, NULL);
                }
                if(item->ctl) {
                    gtk_widget_remove_controller(win, item->ctl);
                }
                item->win = NULL;
            }
            free(item->target);
            free(item);
        }
        g_ptr_array_free(mainPickCtls, TRUE);
        mainPickCtls = NULL;
    }
    if(mainWindow) {
        gtk_widget_set_cursor(GTK_WIDGET(mainWindow), NULL);
    }
    if(mainPickCursor) {
        g_object_unref(mainPickCursor);
        mainPickCursor = NULL;
    }
    mainPickAction = MAIN_PICK_NONE;
    mainPickActive = False;
    mainPickPending = False;
}

static GdkCursor *mainPickCreateCursor(const char *label)
{
    cairo_surface_t *surface;
    cairo_t *cr;
    cairo_text_extents_t ext;
    int width, height, hotspotX, hotspotY, stride;
    unsigned char *data;
    GBytes *bytes;
    GdkTexture *texture;
    GdkCursor *cursor;

    if(!label) label = "";
    surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 1, 1);
    cr = cairo_create(surface);
    cairo_select_font_face(cr, "monospace", CAIRO_FONT_SLANT_NORMAL,
                           CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 12.0);
    cairo_text_extents(cr, label, &ext);
    cairo_destroy(cr);
    cairo_surface_destroy(surface);

    width = (int)(ext.x_bearing + ext.width) + 18;
    if(width < 24) width = 24;
    height = 20;
    hotspotX = 5;
    hotspotY = height / 2;

    surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height);
    cr = cairo_create(surface);
    /* Small target circle at the hotspot plus action label, matching the
       original Save/Close/Print pixmap cursors. */
    cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.95);
    cairo_arc(cr, hotspotX, hotspotY, 4.2, 0.0, 2.0 * M_PI);
    cairo_fill(cr);
    cairo_set_source_rgb(cr, 0.0, 0.0, 0.0);
    cairo_arc(cr, hotspotX, hotspotY, 2.3, 0.0, 2.0 * M_PI);
    cairo_fill(cr);

    {
        double tx = hotspotX + 6.0;
        double ty = hotspotY - (ext.y_bearing + ext.height / 2.0);
        cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.95);
        cairo_set_line_width(cr, 2.5);
        cairo_move_to(cr, tx, ty);
        cairo_text_path(cr, label);
        cairo_stroke(cr);
        cairo_set_source_rgb(cr, 0.0, 0.0, 0.0);
        cairo_move_to(cr, tx, ty);
        cairo_show_text(cr, label);
    }
    cairo_surface_flush(surface);
    stride = cairo_image_surface_get_stride(surface);
    data = cairo_image_surface_get_data(surface);
    bytes = g_bytes_new(data, (gsize)stride * (gsize)height);
    texture = gdk_memory_texture_new(width, height,
        GDK_MEMORY_B8G8R8A8_PREMULTIPLIED, bytes, (gsize)stride);
    g_bytes_unref(bytes);
    cursor = gdk_cursor_new_from_texture(texture, hotspotX, hotspotY, NULL);
    g_object_unref(texture);
    cairo_destroy(cr);
    cairo_surface_destroy(surface);
    return cursor;
}

static int mainOpenDisplayCount(void)
{
    DisplayInfo *di;
    int n = 0;

    if(!displayInfoListHead) return 0;
    for(di = displayInfoListHead->next; di; di = di->next) n++;
    return n;
}

static DisplayInfo *mainFirstDisplay(void)
{
    return (displayInfoListHead && displayInfoListHead->next) ?
        displayInfoListHead->next : NULL;
}

static void mainPerformSave(DisplayInfo *di, Boolean saveAs)
{
    if(!di) return;
    currentDisplayInfo = di;
    if(saveAs || di->newDisplay || !di->dlFile || !di->dlFile->name[0]) {
        medmEditSaveAs(di);
    } else {
        medmSaveDisplay(di, di->dlFile->name, True);
    }
}

static void mainPerformClose(DisplayInfo *di)
{
    if(!di) return;
    currentDisplayInfo = di;
    medmGtkCloseDisplayWindow(di);
}

static void mainPerformPrint(DisplayInfo *di)
{
    if(!di) return;
    currentDisplayInfo = di;
    medmPrintDisplay(di);
}

static gboolean mainPickDispatch(gpointer data)
{
    DisplayInfo *di = (DisplayInfo *)data;
    MainPickAction action = mainPickAction;

    mainPickPending = False;
    mainPickCleanup();
    if(di && mainDisplayIsOpen(di)) {
        switch(action) {
        case MAIN_PICK_SAVE:
            mainPerformSave(di, False);
            break;
        case MAIN_PICK_SAVE_AS:
            mainPerformSave(di, True);
            break;
        case MAIN_PICK_CLOSE:
            mainPerformClose(di);
            break;
        case MAIN_PICK_PRINT:
            mainPerformPrint(di);
            break;
        default:
            break;
        }
    }
    return G_SOURCE_REMOVE;
}

static void mainPickRequestFinish(DisplayInfo *di)
{
    if(!mainPickActive || mainPickPending) return;
    mainPickPending = True;
    g_idle_add(mainPickDispatch, di);
}

static gboolean mainPickWindowEvent(GtkEventControllerLegacy *controller,
                                    GdkEvent *event, gpointer user_data)
{
    MainPickTarget *target = (MainPickTarget *)user_data;
    GdkEventType type;

    UNREFERENCED(controller);
    if(!target || !event) return FALSE;
    type = gdk_event_get_event_type(event);
    if(type == GDK_BUTTON_PRESS) {
        mainPickRequestFinish(target->isDisplay ? target->di : NULL);
        return TRUE;
    }
    if(type == GDK_KEY_PRESS) {
        guint keyval = gdk_key_event_get_keyval(event);
        if(keyval == GDK_KEY_Escape) {
            mainPickRequestFinish(NULL);
            return TRUE;
        }
    }
    return FALSE;
}

static void mainPickStart(MainPickAction action)
{
    DisplayInfo *di;
    GList *toplevels, *l;
    const char *label;

    mainPickCleanup();
    mainPickAction = action;
    mainPickActive = True;
    mainPickPending = False;
    if(action == MAIN_PICK_CLOSE) label = "Close";
    else if(action == MAIN_PICK_PRINT) label = "Print";
    else label = "Save";
    mainPickCursor = mainPickCreateCursor(label);
    mainPickShields = g_ptr_array_new();
    mainPickCtls = g_ptr_array_new();

    /* Transparent overlay shields provide the action cursor over each
       display drawing area; the shell capture controller handles clicks. */
    if(displayInfoListHead) {
        for(di = displayInfoListHead->next; di; di = di->next) {
            GtkWidget *overlay = medmGtkGetDisplayOverlay(di);
            GtkWidget *shield;
            MainPickShield *item;
            if(!overlay) continue;
            shield = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
            gtk_widget_set_hexpand(shield, TRUE);
            gtk_widget_set_vexpand(shield, TRUE);
            gtk_widget_set_halign(shield, GTK_ALIGN_FILL);
            gtk_widget_set_valign(shield, GTK_ALIGN_FILL);
            gtk_widget_set_can_target(shield, TRUE);
            if(mainPickCursor) {
                gtk_widget_set_cursor(shield, mainPickCursor);
            }
            gtk_overlay_add_overlay(GTK_OVERLAY(overlay), shield);
            gtk_widget_set_visible(shield, TRUE);
            item = (MainPickShield *)calloc(1, sizeof(MainPickShield));
            if(!item) continue;
            item->di = di;
            item->overlay = overlay;
            item->shield = shield;
            g_object_add_weak_pointer(G_OBJECT(overlay),
                (gpointer *)&item->overlay);
            g_object_add_weak_pointer(G_OBJECT(shield),
                (gpointer *)&item->shield);
            g_ptr_array_add(mainPickShields, item);
        }
    }

    /* Capture the next button press in any MEDM window: a display window
       selects that display, any other window cancels (original
       XmTrackingEvent behavior). Escape also cancels. */
    toplevels = gtk_window_list_toplevels();
    for(l = toplevels; l; l = l->next) {
        GtkWidget *win = GTK_WIDGET(l->data);
        DisplayInfo *winDi = NULL;
        MainPickTarget *target;
        MainPickCtl *item;
        GtkEventController *ctl;

        if(displayInfoListHead) {
            for(di = displayInfoListHead->next; di; di = di->next) {
                if(di->shell == win) {
                    winDi = di;
                    break;
                }
            }
        }
        target = (MainPickTarget *)calloc(1, sizeof(MainPickTarget));
        if(!target) continue;
        target->isDisplay = (winDi != NULL) ? True : False;
        target->di = winDi;
        ctl = gtk_event_controller_legacy_new();
        gtk_event_controller_set_propagation_phase(ctl, GTK_PHASE_CAPTURE);
        g_signal_connect(ctl, "event", G_CALLBACK(mainPickWindowEvent), target);
        gtk_widget_add_controller(win, ctl);
        item = (MainPickCtl *)calloc(1, sizeof(MainPickCtl));
        if(!item) {
            free(target);
            continue;
        }
        item->win = win;
        item->ctl = ctl;
        item->target = target;
        g_object_add_weak_pointer(G_OBJECT(win), (gpointer *)&item->win);
        g_ptr_array_add(mainPickCtls, item);
        if(mainPickCursor) {
            gtk_widget_set_cursor(win, mainPickCursor);
        }
    }
    g_list_free(toplevels);
}


/* ------------------------------------------------------------------ */
/* Help                                                               */
/* ------------------------------------------------------------------ */
static void mainOpenHelpDone(GObject *source, GAsyncResult *result,
                             gpointer user_data)
{
    char *url = (char *)user_data;
    GError *error = NULL;

    UNREFERENCED(source);
    if(!g_app_info_launch_default_for_uri_finish(result, &error)) {
        char msg[PATH_MAX + 512];
        snprintf(msg, sizeof(msg), "Unable to launch browser for:\n%s\n\n%s",
                 url ? url : "", error ? error->message : "");
        medmShowMessageDialog(mainTargetDisplay(), "Help", msg);
        if(error) g_error_free(error);
    }
    g_free(url);
}

static void mainOpenHelp(const char *bookmark)
{
    char url[PATH_MAX + 128];

    snprintf(url, sizeof(url), "%s%s", medmHelpPath, bookmark ? bookmark : "");
    /* Use the async URI launch.  The synchronous GIO call crashes on macOS
       when GDK drains the main thread autorelease pool afterwards. */
    g_app_info_launch_default_for_uri_async(url, NULL, NULL,
                                            mainOpenHelpDone, g_strdup(url));
}

void medmOpenHelpBookmark(const char *bookmark)
{
    mainOpenHelp(bookmark);
}

/* ------------------------------------------------------------------ */
/* File menu actions                                                  */
/* ------------------------------------------------------------------ */
static void mainOpenResponse(GObject *source, GAsyncResult *result,
                             gpointer user_data)
{
    GFile *file;
    GError *error = NULL;
    UNREFERENCED(user_data);

    file = gtk_file_dialog_open_finish(GTK_FILE_DIALOG(source), result, &error);
    if(file) {
        char *path = g_file_get_path(file);
        g_object_unref(file);
        if(path) {
            medmOpenDisplayPath(path, NULL, NULL);
            medmMainWindowSyncMode();
        }
        g_free(path);
    } else if(error) {
        if(!g_error_matches(error, GTK_DIALOG_ERROR,
                            GTK_DIALOG_ERROR_CANCELLED)) {
            medmPostMsg(1, "mainOpenResponse: %s\n", error->message);
        }
        g_error_free(error);
    }
}

static void mainOpenDialog(void)
{
    GtkFileDialog *dialog;
    GtkFileFilter *filter;
    GListStore *filters;
    GtkWindow *parent = mainWindow ? GTK_WINDOW(mainWindow) : NULL;

    dialog = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dialog, "Open");
    filter = gtk_file_filter_new();
    gtk_file_filter_set_name(filter, "ADL Display (*.adl)");
    gtk_file_filter_add_pattern(filter, "*.adl");
    gtk_file_filter_add_suffix(filter, "adl");
    filters = g_list_store_new(GTK_TYPE_FILE_FILTER);
    g_list_store_append(filters, filter);
    gtk_file_dialog_set_filters(dialog, G_LIST_MODEL(filters));
    gtk_file_dialog_set_default_filter(dialog, filter);
    g_object_unref(filters);
    g_object_unref(filter);
    gtk_file_dialog_open(dialog, parent, NULL, mainOpenResponse, NULL);
    g_object_unref(dialog);
}

/* ------------------------------------------------------------------ */
/* Menu actions                                                       */
/* ------------------------------------------------------------------ */
static void mainDoAction(int id)
{
    DisplayInfo *di = mainTargetDisplay();
    MedmEditState *es = (di && globalDisplayListTraversalMode == DL_EDIT) ?
        medmGtkGetEditState(di) : NULL;

    if(di) currentDisplayInfo = di;

    switch((MainActionId)id) {
    case MAIN_ACT_NEW:
        if(globalDisplayListTraversalMode != DL_EDIT) break;
        {
            DisplayInfo *newDi = createDisplay();
            if(newDi) {
                currentDisplayInfo = newDi;
                medmGtkPresentWindow(newDi);
                medmPaletteSync();
                medmMainWindowSyncMode();
            }
        }
        break;
    case MAIN_ACT_OPEN:
        mainOpenDialog();
        break;
    case MAIN_ACT_SAVE:
        if(!mainFirstDisplay()) break;
        if(mainOpenDisplayCount() > 1) {
            mainPickStart(MAIN_PICK_SAVE);
        } else {
            mainPerformSave(mainFirstDisplay(), False);
        }
        break;
    case MAIN_ACT_SAVE_ALL:
        {
            DisplayInfo *first = mainFirstEditedDisplay();
            if(first) mainPromptStart(MAIN_PROMPT_SAVE_ALL, first, False);
        }
        break;
    case MAIN_ACT_SAVE_AS:
        if(!mainFirstDisplay()) break;
        if(mainOpenDisplayCount() > 1) {
            mainPickStart(MAIN_PICK_SAVE_AS);
        } else {
            mainPerformSave(mainFirstDisplay(), True);
        }
        break;
    case MAIN_ACT_CLOSE:
        if(!mainFirstDisplay()) break;
        if(mainOpenDisplayCount() > 1) {
            mainPickStart(MAIN_PICK_CLOSE);
        } else {
            mainPerformClose(mainFirstDisplay());
        }
        break;
    case MAIN_ACT_PRINT:
        if(!mainFirstDisplay()) break;
        if(mainOpenDisplayCount() > 1) {
            mainPickStart(MAIN_PICK_PRINT);
        } else {
            mainPerformPrint(mainFirstDisplay());
        }
        break;
    case MAIN_ACT_EXIT:
        mainExitFlow();
        break;
    case MAIN_ACT_UNDO:
        if(di && es) medmEditUndo(di, es);
        break;
    case MAIN_ACT_REDO:
        if(di && es) medmEditRedo(di, es);
        break;
    case MAIN_ACT_CUT:
        if(di && es) medmEditCut(di, es);
        break;
    case MAIN_ACT_COPY:
        if(di && es) medmEditCopy(di, es);
        break;
    case MAIN_ACT_PASTE:
        if(di && es) medmEditPaste(di, es);
        break;
    case MAIN_ACT_RAISE:
        if(di && es) medmEditRaise(di, es);
        break;
    case MAIN_ACT_LOWER:
        if(di && es) medmEditLower(di, es);
        break;
    case MAIN_ACT_GROUP:
        if(di && es) medmEditGroup(di, es);
        break;
    case MAIN_ACT_UNGROUP:
        if(di && es) medmEditUngroup(di, es);
        break;
    case MAIN_ACT_ALIGN_LEFT:
        if(di && es) medmEditAlign(di, es, ALIGN_HORIZ_LEFT);
        break;
    case MAIN_ACT_ALIGN_HCENTER:
        if(di && es) medmEditAlign(di, es, ALIGN_HORIZ_CENTER);
        break;
    case MAIN_ACT_ALIGN_RIGHT:
        if(di && es) medmEditAlign(di, es, ALIGN_HORIZ_RIGHT);
        break;
    case MAIN_ACT_ALIGN_TOP:
        if(di && es) medmEditAlign(di, es, ALIGN_VERT_TOP);
        break;
    case MAIN_ACT_ALIGN_VCENTER:
        if(di && es) medmEditAlign(di, es, ALIGN_VERT_CENTER);
        break;
    case MAIN_ACT_ALIGN_BOTTOM:
        if(di && es) medmEditAlign(di, es, ALIGN_VERT_BOTTOM);
        break;
    case MAIN_ACT_ALIGN_POS_GRID:
        if(di && es) medmEditAlignToGrid(di, es, False);
        break;
    case MAIN_ACT_ALIGN_EDGE_GRID:
        if(di && es) medmEditAlignToGrid(di, es, True);
        break;
    case MAIN_ACT_SPACE_H:
        if(di && es) medmEditSpace(di, es, SPACE_HORIZ);
        break;
    case MAIN_ACT_SPACE_V:
        if(di && es) medmEditSpace(di, es, SPACE_VERT);
        break;
    case MAIN_ACT_SPACE_2D:
        if(di && es) medmEditSpace2D(di, es);
        break;
    case MAIN_ACT_CENTER_H:
        if(di && es) medmEditCenter(di, es, 0);
        break;
    case MAIN_ACT_CENTER_V:
        if(di && es) medmEditCenter(di, es, 1);
        break;
    case MAIN_ACT_CENTER_BOTH:
        if(di && es) medmEditCenter(di, es, 2);
        break;
    case MAIN_ACT_ORIENT_H:
        if(di && es) medmEditOrient(di, es, ORIENT_HORIZ);
        break;
    case MAIN_ACT_ORIENT_V:
        if(di && es) medmEditOrient(di, es, ORIENT_VERT);
        break;
    case MAIN_ACT_ORIENT_CW:
        if(di && es) medmEditOrient(di, es, ORIENT_CW);
        break;
    case MAIN_ACT_ORIENT_CCW:
        if(di && es) medmEditOrient(di, es, ORIENT_CCW);
        break;
    case MAIN_ACT_SIZE_SAME:
        if(di && es) medmEditEqualSize(di, es);
        break;
    case MAIN_ACT_SIZE_TEXT:
        if(di && es) medmEditSizeText(di, es);
        break;
    case MAIN_ACT_GRID_SHOW:
        if(di && di->grid) {
            di->grid->gridOn = !di->grid->gridOn;
            medmMarkDisplayBeingEdited(di);
            medmRequestRedraw(di);
        }
        break;
    case MAIN_ACT_GRID_SNAP:
        if(di && di->grid) {
            di->grid->snapToGrid = !di->grid->snapToGrid;
            medmMarkDisplayBeingEdited(di);
            medmRequestRedraw(di);
        }
        break;
    case MAIN_ACT_GRID_SPACING:
        if(di) {
            currentDisplayInfo = di;
            medmShowGridSpacing();
        }
        break;
    case MAIN_ACT_UNSELECT:
        if(di && es) medmEditClearSelection(di, es);
        break;
    case MAIN_ACT_SELECT_ALL:
        if(di && es) medmEditSelectAll(di, es);
        break;
    case MAIN_ACT_SELECT_DISPLAY:
        if(di && es) medmEditSelectDisplay(di, es);
        break;
    case MAIN_ACT_FIND_OUTLIERS:
        if(di && es) medmEditFindOutliers(di, es);
        break;
    case MAIN_ACT_REFRESH:
        if(di) refreshDisplay(di);
        break;
    case MAIN_ACT_SUMMARY:
        if(di) medmEditSummary(di);
        break;
    case MAIN_ACT_VIEW_MESSAGE:
        medmShowMessageWindow(True);
        break;
    case MAIN_ACT_VIEW_STATISTICS:
        medmShowStatisticsWindow();
        break;
    case MAIN_ACT_VIEW_DISPLAY_LIST:
        popupDisplayListDlg();
        break;
    case MAIN_ACT_PALETTE_OBJECT:
        medmPaletteCreateWindow();
        break;
    case MAIN_ACT_PALETTE_RESOURCE:
        medmResourcePaletteCreateWindow();
        break;
    case MAIN_ACT_PALETTE_COLOR:
        medmShowMessageDialog(di, "Color Palette",
            "The separate MEDM Color Palette window is not migrated.\n"
            "Use the color swatch popover in the Resource Palette to edit "
            "foreground/background colors.");
        break;
    case MAIN_ACT_HELP_OVERVIEW:
        mainOpenHelp("#Overview");
        break;
    case MAIN_ACT_HELP_CONTENTS:
        mainOpenHelp("#Contents");
        break;
    case MAIN_ACT_HELP_OBJECTS:
        mainOpenHelp("#ObjectIndex");
        break;
    case MAIN_ACT_HELP_EDIT:
        mainOpenHelp("#Editing");
        break;
    case MAIN_ACT_HELP_NEW:
        mainOpenHelp("#NewFeatures");
        break;
    case MAIN_ACT_HELP_TECH:
        mainOpenHelp("#TechSupport");
        break;
    case MAIN_ACT_HELP_ONHELP: {
        char msg[1024];
        snprintf(msg, sizeof(msg),
            "Help uses the default web browser to open MEDM HTML help.\n\n"
            "Set MEDM_HELP_PATH to override the help URL:\n  %s\n\n"
            "The current URL is:\n  %s",
            "MEDM_HELP_PATH", medmHelpPath);
        medmShowMessageDialog(di, "Help System", msg);
        break;
    }
    case MAIN_ACT_HELP_VERSION: {
        char msg[1024];
        snprintf(msg, sizeof(msg),
            "Motif-Based Editor & Display Manager (GTK4 port)\n\n"
            "MEDM %s\n%s\n\n"
            "Developed at Argonne National Laboratory\n"
            "by Mark Anderson, Fred Vong, & Ken Evans",
            MEDM_VERSION_STRING, EPICS_VERSION_STRING);
        medmShowMessageDialog(di, "Version", msg);
        break;
    }
    default:
        break;
    }
}

static void mainActionActivated(GSimpleAction *action, GVariant *parameter,
                                gpointer user_data)
{
    int id = GPOINTER_TO_INT(user_data);
    UNREFERENCED(action);
    UNREFERENCED(parameter);
    mainDoAction(id);
}

/* ------------------------------------------------------------------ */
/* Menu construction                                                  */
/* ------------------------------------------------------------------ */
static void mainMenuAddAction(GMenu *menu, const char *label, MainActionId id)
{
    char detailed[128];
    GMenuItem *item;

    snprintf(detailed, sizeof(detailed), "main.%s", mainActionNames[id]);
    item = g_menu_item_new(label, detailed);
    g_menu_append_item(menu, item);
    g_object_unref(item);
}

static void mainMenuAddSection(GMenu *menu, GMenu *section)
{
    g_menu_append_section(menu, NULL, G_MENU_MODEL(section));
    g_object_unref(section);
}

static void mainMenuBuildEditSubmenu(GMenu *editMenu)
{
    GMenu *section;

    section = g_menu_new();
    {
        GMenu *align = g_menu_new();
        mainMenuAddAction(align, "Left", MAIN_ACT_ALIGN_LEFT);
        mainMenuAddAction(align, "Horizontal Center", MAIN_ACT_ALIGN_HCENTER);
        mainMenuAddAction(align, "Right", MAIN_ACT_ALIGN_RIGHT);
        mainMenuAddAction(align, "Top", MAIN_ACT_ALIGN_TOP);
        mainMenuAddAction(align, "Vertical Center", MAIN_ACT_ALIGN_VCENTER);
        mainMenuAddAction(align, "Bottom", MAIN_ACT_ALIGN_BOTTOM);
        mainMenuAddAction(align, "Position to Grid", MAIN_ACT_ALIGN_POS_GRID);
        mainMenuAddAction(align, "Edges to Grid", MAIN_ACT_ALIGN_EDGE_GRID);
        g_menu_append_submenu(section, "Align", G_MENU_MODEL(align));
        g_object_unref(align);
    }
    {
        GMenu *space = g_menu_new();
        mainMenuAddAction(space, "Horizontal", MAIN_ACT_SPACE_H);
        mainMenuAddAction(space, "Vertical", MAIN_ACT_SPACE_V);
        mainMenuAddAction(space, "2-D", MAIN_ACT_SPACE_2D);
        g_menu_append_submenu(section, "Space Evenly", G_MENU_MODEL(space));
        g_object_unref(space);
    }
    {
        GMenu *center = g_menu_new();
        mainMenuAddAction(center, "Horizontally in Display",
                          MAIN_ACT_CENTER_H);
        mainMenuAddAction(center, "Vertically in Display", MAIN_ACT_CENTER_V);
        mainMenuAddAction(center, "Both", MAIN_ACT_CENTER_BOTH);
        g_menu_append_submenu(section, "Center", G_MENU_MODEL(center));
        g_object_unref(center);
    }
    {
        GMenu *orient = g_menu_new();
        mainMenuAddAction(orient, "Flip Horizontally", MAIN_ACT_ORIENT_H);
        mainMenuAddAction(orient, "Flip Vertically", MAIN_ACT_ORIENT_V);
        mainMenuAddAction(orient, "Rotate Clockwise", MAIN_ACT_ORIENT_CW);
        mainMenuAddAction(orient, "Rotate Counterclockwise",
                          MAIN_ACT_ORIENT_CCW);
        g_menu_append_submenu(section, "Orient", G_MENU_MODEL(orient));
        g_object_unref(orient);
    }
    {
        GMenu *size = g_menu_new();
        mainMenuAddAction(size, "Same Size", MAIN_ACT_SIZE_SAME);
        mainMenuAddAction(size, "Text to Contents", MAIN_ACT_SIZE_TEXT);
        g_menu_append_submenu(section, "Size", G_MENU_MODEL(size));
        g_object_unref(size);
    }
    {
        GMenu *grid = g_menu_new();
        mainMenuAddAction(grid, "Toggle Show Grid", MAIN_ACT_GRID_SHOW);
        mainMenuAddAction(grid, "Toggle Snap To Grid", MAIN_ACT_GRID_SNAP);
        mainMenuAddAction(grid, "Grid Spacing...", MAIN_ACT_GRID_SPACING);
        g_menu_append_submenu(section, "Grid", G_MENU_MODEL(grid));
        g_object_unref(grid);
    }
    mainMenuAddSection(editMenu, section);

    section = g_menu_new();
    mainMenuAddAction(section, "Unselect", MAIN_ACT_UNSELECT);
    mainMenuAddAction(section, "Select All", MAIN_ACT_SELECT_ALL);
    mainMenuAddAction(section, "Select Display", MAIN_ACT_SELECT_DISPLAY);
    mainMenuAddSection(editMenu, section);

    section = g_menu_new();
    mainMenuAddAction(section, "Find Outliers", MAIN_ACT_FIND_OUTLIERS);
    mainMenuAddAction(section, "Refresh", MAIN_ACT_REFRESH);
    mainMenuAddAction(section, "Edit Summary...", MAIN_ACT_SUMMARY);
    mainMenuAddSection(editMenu, section);
}

static GMenu *mainMenuBuildFileMenu(void)
{
    GMenu *menu = g_menu_new();
    GMenu *section;

    section = g_menu_new();
    mainMenuAddAction(section, "New", MAIN_ACT_NEW);
    mainMenuAddAction(section, "Open...", MAIN_ACT_OPEN);
    mainMenuAddAction(section, "Save", MAIN_ACT_SAVE);
    mainMenuAddAction(section, "Save All", MAIN_ACT_SAVE_ALL);
    mainMenuAddAction(section, "Save As...", MAIN_ACT_SAVE_AS);
    mainMenuAddAction(section, "Close", MAIN_ACT_CLOSE);
    mainMenuAddSection(menu, section);

    section = g_menu_new();
    mainMenuAddAction(section, "Print", MAIN_ACT_PRINT);
    mainMenuAddSection(menu, section);

    section = g_menu_new();
    mainMenuAddAction(section, "Exit", MAIN_ACT_EXIT);
    mainMenuAddSection(menu, section);
    return menu;
}

static GMenu *mainMenuBuildEditMenu(void)
{
    GMenu *menu = g_menu_new();
    GMenu *section;

    section = g_menu_new();
    mainMenuAddAction(section, "Undo", MAIN_ACT_UNDO);
    mainMenuAddAction(section, "Redo", MAIN_ACT_REDO);
    mainMenuAddSection(menu, section);

    section = g_menu_new();
    mainMenuAddAction(section, "Cut", MAIN_ACT_CUT);
    mainMenuAddAction(section, "Copy", MAIN_ACT_COPY);
    mainMenuAddAction(section, "Paste", MAIN_ACT_PASTE);
    mainMenuAddSection(menu, section);

    section = g_menu_new();
    mainMenuAddAction(section, "Raise", MAIN_ACT_RAISE);
    mainMenuAddAction(section, "Lower", MAIN_ACT_LOWER);
    mainMenuAddSection(menu, section);

    section = g_menu_new();
    mainMenuAddAction(section, "Group", MAIN_ACT_GROUP);
    mainMenuAddAction(section, "Ungroup", MAIN_ACT_UNGROUP);
    mainMenuAddSection(menu, section);

    mainMenuBuildEditSubmenu(menu);

    return menu;
}

static GMenu *mainMenuBuildViewMenu(void)
{
    GMenu *menu = g_menu_new();
    GMenu *section = g_menu_new();

    mainMenuAddAction(section, "Message Window", MAIN_ACT_VIEW_MESSAGE);
    mainMenuAddAction(section, "Statistics Window",
                      MAIN_ACT_VIEW_STATISTICS);
    mainMenuAddAction(section, "Display List", MAIN_ACT_VIEW_DISPLAY_LIST);
    mainMenuAddSection(menu, section);
    return menu;
}

static GMenu *mainMenuBuildPalettesMenu(void)
{
    GMenu *menu = g_menu_new();
    GMenu *section = g_menu_new();

    mainMenuAddAction(section, "Object", MAIN_ACT_PALETTE_OBJECT);
    mainMenuAddAction(section, "Resource", MAIN_ACT_PALETTE_RESOURCE);
    mainMenuAddAction(section, "Color", MAIN_ACT_PALETTE_COLOR);
    mainMenuAddSection(menu, section);
    return menu;
}

static GMenu *mainMenuBuildHelpMenu(void)
{
    GMenu *menu = g_menu_new();
    GMenu *section = g_menu_new();

    mainMenuAddAction(section, "Overview", MAIN_ACT_HELP_OVERVIEW);
    mainMenuAddAction(section, "Contents", MAIN_ACT_HELP_CONTENTS);
    mainMenuAddAction(section, "Object Index", MAIN_ACT_HELP_OBJECTS);
    mainMenuAddAction(section, "Editing", MAIN_ACT_HELP_EDIT);
    mainMenuAddAction(section, "New Features", MAIN_ACT_HELP_NEW);
    mainMenuAddAction(section, "Technical Support", MAIN_ACT_HELP_TECH);
    mainMenuAddAction(section, "On Help", MAIN_ACT_HELP_ONHELP);
    mainMenuAddAction(section, "On Version", MAIN_ACT_HELP_VERSION);
    mainMenuAddSection(menu, section);
    return menu;
}

static void mainActionGroupCreate(void)
{
    int i;

    mainActionGroup = G_ACTION_GROUP(g_simple_action_group_new());
    for(i = 0; i < MAIN_ACT_COUNT; i++) {
        GSimpleAction *action = g_simple_action_new(mainActionNames[i], NULL);
        mainActionObjs[i] = action;
        g_signal_connect(action, "activate",
                         G_CALLBACK(mainActionActivated),
                         GINT_TO_POINTER(i));
        g_action_map_add_action(G_ACTION_MAP(mainActionGroup),
                                G_ACTION(action));
    }
}

/* ------------------------------------------------------------------ */
/* Mode switching                                                     */
/* ------------------------------------------------------------------ */
static void mainModeToggled(GtkToggleButton *button, gpointer user_data)
{
    DlTraversalMode mode = (DlTraversalMode)(intptr_t)user_data;

    if(mainModeSyncing) return;
    if(!gtk_toggle_button_get_active(button)) {
        /* Keep one of the radio buttons selected. */
        medmMainWindowSyncMode();
        return;
    }
    if(globalDisplayListTraversalMode != mode) {
        medmGtkSetTraversalMode((int)mode);
    } else {
        medmMainWindowSyncMode();
    }
}

void medmMainWindowSyncMode(void)
{
    int i;
    Boolean editMode = (globalDisplayListTraversalMode == DL_EDIT &&
                        !mainStartedExecuteOnly) ? True : False;
    Boolean hasDisplay = (displayInfoListHead &&
                          displayInfoListHead->next != NULL) ? True : False;

    mainModeSyncing = True;
    if(modeEditToggle && modeExecToggle) {
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(modeEditToggle),
                                     editMode);
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(modeExecToggle),
                                     editMode ? FALSE : TRUE);
    }
    mainModeSyncing = False;

    /* Original modeCallback() toggles File New/Save/Save All/Save As
       sensitivity on mode alone, so a new display can be created when
       none is open. */
    for(i = 0; i < (int)(sizeof(mainEditFileActions) /
                         sizeof(mainEditFileActions[0])); i++) {
        MainActionId id = mainEditFileActions[i];
        if(mainActionObjs[id]) {
            g_simple_action_set_enabled(mainActionObjs[id], editMode);
        }
    }

    /* Original Edit and Palettes menus are disabled when no display is
       open (disableEditFunctions). */
    for(i = 0; i < (int)(sizeof(mainEditDisplayActions) /
                         sizeof(mainEditDisplayActions[0])); i++) {
        MainActionId id = mainEditDisplayActions[i];
        if(mainActionObjs[id]) {
            g_simple_action_set_enabled(mainActionObjs[id],
                                        editMode && hasDisplay);
        }
    }
}

/* ------------------------------------------------------------------ */
/* Main window creation and lifecycle                                 */
/* ------------------------------------------------------------------ */
static gboolean mainWindowCloseRequest(GtkWindow *window, gpointer user_data)
{
    UNREFERENCED(window);
    UNREFERENCED(user_data);
    mainExitFlow();
    return TRUE;
}

static GMenuModel *mainMenuBuildModel(void)
{
    GMenu *root = g_menu_new();
    GMenu *fileMenu = mainMenuBuildFileMenu();
    GMenu *editMenu = mainMenuBuildEditMenu();
    GMenu *viewMenu = mainMenuBuildViewMenu();
    GMenu *palMenu = mainMenuBuildPalettesMenu();
    GMenu *helpMenu = mainMenuBuildHelpMenu();

    g_menu_append_submenu(root, "File", G_MENU_MODEL(fileMenu));
    g_menu_append_submenu(root, "Edit", G_MENU_MODEL(editMenu));
    g_menu_append_submenu(root, "View", G_MENU_MODEL(viewMenu));
    g_menu_append_submenu(root, "Palettes", G_MENU_MODEL(palMenu));
    g_menu_append_submenu(root, "Help", G_MENU_MODEL(helpMenu));
    g_object_unref(fileMenu);
    g_object_unref(editMenu);
    g_object_unref(viewMenu);
    g_object_unref(palMenu);
    g_object_unref(helpMenu);
    return G_MENU_MODEL(root);
}

Widget medmMainWindowCreateGtk(void)
{
    GtkWidget *win, *box, *menuBar, *frame, *modeBox;
    GMenuModel *model;

    if(mainWindow) return mainWindow;
    mainStartedExecuteOnly =
        (globalDisplayListTraversalMode == DL_EXECUTE) ? True : False;
    win = medmGtkCreateUtilityWindow("Medm");
    mainWindow = win;
    g_object_add_weak_pointer(G_OBJECT(win), (gpointer *)&mainWindow);
    gtk_window_set_default_size(GTK_WINDOW(win), 282, 102);
    gtk_window_set_resizable(GTK_WINDOW(win), FALSE);

    mainActionGroupCreate();
    gtk_widget_insert_action_group(win, "main", mainActionGroup);
    {
        GApplication *app = g_application_get_default();
        if(app) {
            const char *openAccels[] = { "<Control>o", NULL };
            const char *saveAccels[] = { "<Control>s", NULL };
            const char *saveAllAccels[] = { "<Control>l", NULL };
            const char *exitAccels[] = { "<Control>x", NULL };
            const char *cutAccels[] = { "<Shift>Delete", NULL };
            const char *copyAccels[] = { "<Control>Insert", NULL };
            const char *pasteAccels[] = { "<Shift>Insert", NULL };
            gtk_application_set_accels_for_action(GTK_APPLICATION(app),
                "win.main.file-open", openAccels);
            gtk_application_set_accels_for_action(GTK_APPLICATION(app),
                "win.main.file-save", saveAccels);
            gtk_application_set_accels_for_action(GTK_APPLICATION(app),
                "win.main.file-save-all", saveAllAccels);
            gtk_application_set_accels_for_action(GTK_APPLICATION(app),
                "win.main.file-exit", exitAccels);
            gtk_application_set_accels_for_action(GTK_APPLICATION(app),
                "win.main.edit-cut", cutAccels);
            gtk_application_set_accels_for_action(GTK_APPLICATION(app),
                "win.main.edit-copy", copyAccels);
            gtk_application_set_accels_for_action(GTK_APPLICATION(app),
                "win.main.edit-paste", pasteAccels);
        }
    }

    box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    model = mainMenuBuildModel();
    menuBar = gtk_popover_menu_bar_new_from_model(model);
    g_object_unref(model);
    gtk_box_append(GTK_BOX(box), menuBar);

    {
        GtkWidget *bb = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
        gtk_widget_set_margin_start(bb, 18);
        gtk_widget_set_margin_end(bb, 18);
        gtk_widget_set_margin_top(bb, 6);
        gtk_widget_set_margin_bottom(bb, 6);

        frame = gtk_frame_new("Mode");
        modeBox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
        gtk_widget_set_margin_start(modeBox, 2);
        gtk_widget_set_margin_end(modeBox, 2);
        gtk_widget_set_margin_top(modeBox, 2);
        gtk_widget_set_margin_bottom(modeBox, 2);

        if(!mainStartedExecuteOnly) {
            modeEditToggle = gtk_toggle_button_new_with_label("Edit");
            modeExecToggle = gtk_toggle_button_new_with_label("Execute");
            gtk_widget_set_size_request(modeEditToggle, 70, 24);
            gtk_widget_set_size_request(modeExecToggle, 70, 24);
            g_signal_connect(modeEditToggle, "toggled",
                             G_CALLBACK(mainModeToggled),
                             GINT_TO_POINTER(DL_EDIT));
            g_signal_connect(modeExecToggle, "toggled",
                             G_CALLBACK(mainModeToggled),
                             GINT_TO_POINTER(DL_EXECUTE));
            gtk_box_append(GTK_BOX(modeBox), modeEditToggle);
            gtk_box_append(GTK_BOX(modeBox), modeExecToggle);
        } else {
            GtkWidget *label = gtk_label_new("Execute-Only");
            gtk_widget_set_size_request(label, 90, 24);
            gtk_box_append(GTK_BOX(modeBox), label);
        }
        gtk_frame_set_child(GTK_FRAME(frame), modeBox);
        gtk_box_append(GTK_BOX(bb), frame);
        gtk_box_append(GTK_BOX(box), bb);
    }

    g_signal_connect(win, "close-request",
                     G_CALLBACK(mainWindowCloseRequest), NULL);
    gtk_window_set_child(GTK_WINDOW(win), box);
    medmMainWindowSyncMode();
    return win;
}

void medmMainWindowPresent(void)
{
    if(!mainWindow) return;
    gtk_window_present(GTK_WINDOW(mainWindow));
}
