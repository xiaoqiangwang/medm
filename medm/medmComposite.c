/*************************************************************************\
* Copyright (c) 2002 The University of Chicago, as Operator of Argonne
* National Laboratory.
* Copyright (c) 2002 The Regents of the University of California, as
* Operator of Los Alamos National Laboratory.
* This file is distributed subject to a Software License Agreement found
* in the file LICENSE that is included with this distribution.
\*************************************************************************/
/*
 * GTK4/Cairo implementations of MEDM Byte monitor, Wheel Switch and
 * Composite objects.
 */

#include "medm.h"
/*
 * GTK4/Cairo Composite object (original medmComposite.c filename).
 */

#include "medm.h"
#include <float.h>

static DlDispatchTable compositeDlDispatchTableGtk;

/* ================================================================== */
/* Composite                                                          */
/* ================================================================== */
typedef struct _MedmComposite {
    DlElement        *dlElement;
    Record           **records;
    DisplayInfo      *displayInfo;
} MedmComposite;

static void compositeUpdateValueCb(XtPointer cd);
static void compositeDestroy(DisplayInfo *displayInfo, DlElement *dlElement);
static void compositeMove(DlElement *element, int xOffset, int yOffset);
static void compositeScale(DlElement *element, int xOffset, int yOffset);
static void compositeOrient(DlElement *dlElement, int type, int xCenter,
  int yCenter);
static void compositeGetValues(ResourceBundle *pRCB, DlElement *p);
static void compositeCleanup(DlElement *element);
static void compositeDrawElement(DisplayInfo *displayInfo,
                                 DlElement *dlElement, cairo_t *cr);
static void compositeFileParseGtk(DisplayInfo *displayInfo,
                                  DlElement *dlElement);

static void compositeUpdateValueCb(XtPointer cd)
{
    Record *pR = (Record *)cd;
    MedmComposite *pc = (MedmComposite *)pR->clientData;
    if(pc && pc->displayInfo) medmRequestRedraw(pc->displayInfo);
}

static void executeCompositeChildrenGtk(DisplayInfo *displayInfo,
                                        DlElement *dlElement)
{
    DlElement *pE;
    DlComposite *dlComposite = dlElement->structure.composite;

    pE = FirstDlElement(dlComposite->dlElementList);
    while(pE) {
        pE->hidden = False;
        if(pE->run && pE->run->execute) {
            pE->run->execute(displayInfo, pE);
        }
        pE = pE->next;
    }
}

void executeDlComposite(DisplayInfo *displayInfo, DlElement *dlElement)
{
    DlComposite *dlComposite;

    if(!displayInfo || !dlElement) return;
    dlComposite = dlElement->structure.composite;
    if(dlElement->hidden) return;

    if(displayInfo->traversalMode == DL_EXECUTE &&
      *dlComposite->dynAttr.chan[0]) {
        MedmComposite *pc;
        if(dlElement->data) {
            pc = (MedmComposite *)dlElement->data;
            pc->displayInfo = displayInfo;
        } else {
            pc = (MedmComposite *)calloc(1, sizeof(MedmComposite));
            if(!pc) return;
            dlElement->data = (void *)pc;
            pc->dlElement = dlElement;
            pc->displayInfo = displayInfo;
            dlElement->updateType = DYNAMIC_GRAPHIC;
            if(!isStaticDynamic(&dlComposite->dynAttr, False)) {
                pc->records = medmAllocateDynamicRecords(&dlComposite->dynAttr,
                    compositeUpdateValueCb, NULL, (XtPointer)pc);
                calcPostfix(&dlComposite->dynAttr);
                setDynamicAttrMonitorFlags(&dlComposite->dynAttr,
                                           pc->records);
            }
        }
    } else {
        dlElement->updateType = STATIC_GRAPHIC;
    }
    /* Match original executeDlComposite: in edit mode, a composite with a
       Composite File but no children gets its children by parsing the file. */
    if(displayInfo->traversalMode == DL_EDIT &&
       dlComposite->dlElementList &&
       IsEmpty(dlComposite->dlElementList) &&
       *dlComposite->compositeFile) {
        compositeFileParseGtk(displayInfo, dlElement);
    }
    executeCompositeChildrenGtk(displayInfo, dlElement);
    medmRequestRedraw(displayInfo);
}

void hideDlComposite(DisplayInfo *displayInfo, DlElement *dlElement)
{
    hideDrawnElement(displayInfo, dlElement);
}

/* Return composite render state used by canvas layer rendering:
   0 hidden, 1 normal/draw children, 2 read-denied black overlay,
   3 disconnected white overlay. */
int medmCompositeRenderState(DisplayInfo *displayInfo, DlElement *dlElement)
{
    DlComposite *dc;
    MedmComposite *pc;
    Record *pRec;

    if(!displayInfo || !dlElement || dlElement->hidden) return 0;
    dc = dlElement->structure.composite;
    if(!dc) return 0;
    if(displayInfo->traversalMode != DL_EXECUTE) {
        return medmCompositeIsVisible(displayInfo, dlElement) ? 1 : 0;
    }
    if(!*dc->dynAttr.chan[0]) {
        return medmCompositeIsVisible(displayInfo, dlElement) ? 1 : 0;
    }
    pc = (MedmComposite *)dlElement->data;
    if(pc && pc->records) {
        pRec = pc->records[0];
        if(isConnected(pc->records)) {
            if(pRec && !pRec->readAccess) return 2;
            if(!calcVisibility(&dc->dynAttr, pc->records)) return 0;
            return 1;
        }
        if(isStaticDynamic(&dc->dynAttr, False)) return 1;
        return 3;
    }
    if(isStaticDynamic(&dc->dynAttr, False)) return 1;
    return 3;
}

static void compositeDrawElement(DisplayInfo *displayInfo,
                                 DlElement *dlElement, cairo_t *cr)
{
    DlComposite *dlComposite;
    MedmComposite *pc;
    DlElement *pE;

    if(!displayInfo || !dlElement || !cr || dlElement->hidden) return;
    dlComposite = dlElement->structure.composite;
    pc = (MedmComposite *)dlElement->data;

    if(pc && pc->records && *dlComposite->dynAttr.chan[0]) {
        Record *pRec = pc->records[0];
        if(isConnected(pc->records)) {
            if(pRec && !pRec->readAccess) {
                cairo_set_source_rgb(cr, 0, 0, 0);
                cairo_rectangle(cr, dlComposite->object.x,
                    dlComposite->object.y, dlComposite->object.width,
                    dlComposite->object.height);
                cairo_fill(cr);
                return;
            }
            if(!calcVisibility(&dlComposite->dynAttr, pc->records)) {
                return;
            }
        } else if(isStaticDynamic(&dlComposite->dynAttr, False)) {
            /* draw children */
        } else {
            cairo_set_source_rgb(cr, 1, 1, 1);
            cairo_rectangle(cr, dlComposite->object.x,
                dlComposite->object.y, dlComposite->object.width,
                dlComposite->object.height);
            cairo_fill(cr);
            return;
        }
    }

    pE = FirstDlElement(dlComposite->dlElementList);
    while(pE) {
        if(!pE->hidden && pE->run && pE->run->draw) {
            pE->run->draw(displayInfo, pE, cr);
        }
        pE = pE->next;
    }
}

Boolean medmCompositeIsVisible(DisplayInfo *displayInfo, DlElement *el)
{
    DlComposite *dlComposite;
    MedmComposite *pc;

    if(!el) return False;
    if(el->type != DL_Composite) return !el->hidden;
    if(el->hidden) return False;
    dlComposite = el->structure.composite;
    pc = (MedmComposite *)el->data;
    if(displayInfo && displayInfo->traversalMode == DL_EXECUTE &&
       *dlComposite->dynAttr.chan[0]) {
        if(!pc || !pc->records) {
            return isStaticDynamic(&dlComposite->dynAttr, False);
        }
        if(isConnected(pc->records)) {
            if(pc->records[0] && !pc->records[0]->readAccess) return False;
            return calcVisibility(&dlComposite->dynAttr, pc->records);
        }
        return isStaticDynamic(&dlComposite->dynAttr, False);
    }
    return True;
}

DlElement *createDlComposite(DlElement *p)
{
    DlComposite *dlComposite;
    DlElement *dlElement;

    dlComposite = (DlComposite *)malloc(sizeof(DlComposite));
    if(!dlComposite) return 0;
    if(p) {
	DlElement *child;
	*dlComposite = *p->structure.composite;
	dlComposite->dlElementList = createDlList();
	if(!dlComposite->dlElementList) {
	    free(dlComposite);
	    return NULL;
	}
	child = FirstDlElement(p->structure.composite->dlElementList);
	while(child) {
	    DlElement *copy = child->run->create(child);
	    if(copy) appendDlElement(dlComposite->dlElementList, copy);
	    child = child->next;
	}
    } else {
	objectAttributeInit(&(dlComposite->object));
	dynamicAttributeInit(&(dlComposite->dynAttr));
	dlComposite->compositeName[0] = '\0';
	dlComposite->compositeFile[0] = '\0';
	dlComposite->dlElementList = createDlList();
	if(!dlComposite->dlElementList) {
	    free(dlComposite);
	    return NULL;
	}
    }
    if(!(dlElement = createDlElement(DL_Composite, (XtPointer)dlComposite,
      &compositeDlDispatchTableGtk))) {
	free(dlComposite->dlElementList);
	free(dlComposite);
	return NULL;
    }
    return dlElement;
}

DlElement *parseComposite(DisplayInfo *displayInfo)
{
    char token[MAX_TOKEN_LENGTH];
    TOKEN tokenType;
    int nestingLevel = 0;
    DlComposite *newDlComposite;
    DlElement *dlElement = createDlComposite(NULL);

    if(!dlElement) return 0;
    newDlComposite = dlElement->structure.composite;

    do {
        switch(tokenType=getToken(displayInfo,token)) {
	case T_WORD:
	    if(!strcmp(token,"object")) {
		parseObject(displayInfo,&(newDlComposite->object));
	    } else if(!strcmp(token,"dynamic attribute")) {
		parseDynamicAttribute(displayInfo,&(newDlComposite->dynAttr));
	    } else if(!strcmp(token,"composite name")) {
		getToken(displayInfo,token); getToken(displayInfo,token);
		strcpy(newDlComposite->compositeName,token);
	    } else if(!strcmp(token,"composite file")) {
		getToken(displayInfo,token); getToken(displayInfo,token);
		strcpy(newDlComposite->compositeFile,token);
		compositeFileParseGtk(displayInfo,dlElement);
	    } else if(!strcmp(token,"children")) {
		tokenType=getToken(displayInfo,token);
		parseAndAppendDisplayList(displayInfo,
		  newDlComposite->dlElementList,token,tokenType);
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
    return dlElement;
}

static void compositeFileParseGtk(DisplayInfo *displayInfo,
                                  DlElement *dlElement)
{
    FILE *filePtr, *savedFilePtr;
    int parentVersionNumber;
    NameValueTable *savedNameValueTable = NULL;
    int savedNumNameValues = 0;
    char filename[MAX_TOKEN_LENGTH];
    char macroString[MAX_TOKEN_LENGTH];
    char token[MAX_TOKEN_LENGTH];
    TOKEN tokenType;
    DlElement *pE, *pD;
    DlObject *pO;
    DlComposite *dlComposite;
    int minX, minY, maxX, maxY, oldX, oldY;
    int displayH, displayW;
    static char versionBuffer[32];

    if(!displayInfo || !dlElement) return;
    dlComposite = dlElement->structure.composite;

    strncpy(filename, dlComposite->compositeFile, MAX_TOKEN_LENGTH - 1);
    filename[MAX_TOKEN_LENGTH - 1] = '\0';
    *macroString = '\0';
    if(filename[0]) {
        char *ptr = strchr(filename, ';');
        if(ptr) {
            *ptr = '\0';
            strncpy(macroString, ptr + 1, MAX_TOKEN_LENGTH - 1);
            macroString[MAX_TOKEN_LENGTH - 1] = '\0';
        }
    }

    filePtr = dmOpenUsableFile(filename,
        (displayInfo->dlFile && displayInfo->dlFile->name[0]) ?
            displayInfo->dlFile->name : NULL);
    if(!filePtr) {
        medmPrintf(1, "\ncompositeFileParse: Cannot open file\n"
                   "  filename: %s\n", dlComposite->compositeFile);
        return;
    }

    parsingCompositeFile = True;
    savedFilePtr = displayInfo->filePtr;
    parentVersionNumber = displayInfo->versionNumber;
    displayInfo->filePtr = filePtr;
    if(*macroString) {
        int numPairs;
        savedNameValueTable = displayInfo->nameValueTable;
        savedNumNameValues = displayInfo->numNameValues;
        displayInfo->nameValueTable =
            generateNameValueTable(macroString, &numPairs);
        displayInfo->numNameValues = numPairs;
    }

    tokenType = getToken(displayInfo, token);
    if(tokenType == T_WORD && !strcmp(token, "file")) {
        /* parse version if available, then skip block */
        int nest = 0;
        do {
            tokenType = getToken(displayInfo, token);
            if(tokenType == T_WORD && !strcmp(token, "version")) {
                getToken(displayInfo, token);
                tokenType = getToken(displayInfo, token);
                if(tokenType == T_WORD) {
                    displayInfo->versionNumber = atoi(token);
                }
            } else if(tokenType == T_LEFT_BRACE) {
                nest++;
            } else if(tokenType == T_RIGHT_BRACE) {
                nest--;
                if(nest == 0) break;
            }
        } while(tokenType != T_EOF);
    } else {
        medmPostMsg(1, "compositeFileParse: Invalid .adl file\n"
                    "  file: %s\n", filename);
        fclose(filePtr);
        goto RETURN;
    }

    tokenType = getToken(displayInfo, token);
    if(tokenType == T_WORD && !strcmp(token, "display")) {
        parseAndSkip(displayInfo);
        tokenType = getToken(displayInfo, token);
    }
    if(tokenType == T_WORD &&
      (!strcmp(token, "color map") || !strcmp(token, "<<color map>>"))) {
        parseAndSkip(displayInfo);
        tokenType = getToken(displayInfo, token);
    }

    while(parseAndAppendDisplayList(displayInfo, dlComposite->dlElementList,
      token, tokenType) != T_EOF) {
        tokenType = getToken(displayInfo, token);
    }
    fclose(filePtr);
    UNREFERENCED(versionBuffer);

    if(IsEmpty(dlComposite->dlElementList)) {
        goto RETURN;
    }

    minX = INT_MAX; minY = INT_MAX;
    maxX = INT_MIN; maxY = INT_MIN;
    pE = FirstDlElement(dlComposite->dlElementList);
    while(pE) {
        pO = &(pE->structure.composite->object);
        minX = MIN(minX, pO->x);
        maxX = MAX(maxX, (int)(pO->x + pO->width));
        minY = MIN(minY, pO->y);
        maxY = MAX(maxY, (int)(pO->y + pO->height));
        pE = pE->next;
    }
    oldX = dlComposite->object.x;
    oldY = dlComposite->object.y;
    dlComposite->object.x = minX;
    dlComposite->object.y = minY;
    dlComposite->object.width = maxX - minX;
    dlComposite->object.height = maxY - minY;
    compositeMove(dlElement, oldX - minX, oldY - minY);

    displayW = displayH = 0;
    pD = FirstDlElement(displayInfo->dlElementList);
    pO = &(dlComposite->object);
    if(pD && pO) {
        displayW = pD->structure.display->object.width;
        displayH = pD->structure.display->object.height;
        if(pO->x > displayW || pO->x + (int)pO->width < 0 ||
           pO->y > displayH || pO->y + (int)pO->height < 0 ||
           pO->x < 0 || pO->x + (int)pO->width > displayW ||
           pO->y < 0 || pO->y + (int)pO->height > displayH) {
            medmPrintf(1, "\ncompositeFileParse: "
                       "Composite from file extends beyond display:\n"
                       "  File: %s\n", filename);
        }
    }

  RETURN:
    displayInfo->filePtr = savedFilePtr;
    displayInfo->versionNumber = parentVersionNumber;
    if(*macroString) {
        freeNameValueTable(displayInfo->nameValueTable,
                           displayInfo->numNameValues);
        displayInfo->nameValueTable = savedNameValueTable;
        displayInfo->numNameValues = savedNumNameValues;
    }
    parsingCompositeFile = False;
}

/* Clear a composite's current children and (re)load them from its
   Composite File attribute.  Used by the Resource Palette field and the
   Composite-from-file creation workflow. */
Boolean medmCompositeReloadFile(DisplayInfo *displayInfo,
                                DlElement *dlElement)
{
    DlComposite *dlComposite;

    if(!displayInfo || !dlElement || dlElement->type != DL_Composite)
        return False;
    dlComposite = dlElement->structure.composite;
    if(!dlComposite) return False;
    medmDisplayResizeInvalidate(displayInfo);
    if(dlComposite->dlElementList &&
       !IsEmpty(dlComposite->dlElementList)) {
        clearDlDisplayList(displayInfo, dlComposite->dlElementList);
    }
    if(*dlComposite->compositeFile) {
        compositeFileParseGtk(displayInfo, dlElement);
    }
    return (dlComposite->dlElementList &&
            !IsEmpty(dlComposite->dlElementList)) ? True : False;
}

void writeDlCompositeChildren(FILE *stream, DlElement *dlElement, int level)
{
    int i;
    char indent[16];
    DlElement *element;
    DlComposite *dlComposite = dlElement->structure.composite;

    for(i = 0; i < level; i++) indent[i] = '\t';
    indent[i] = '\0';
    fprintf(stream,"\n%schildren {",indent);
    element = FirstDlElement(dlComposite->dlElementList);
    while(element != NULL) {
	(element->run->write)(stream, element, level+1);
	element = element->next;
    }
    fprintf(stream,"\n%s}",indent);
}

void writeDlComposite(FILE *stream, DlElement *dlElement, int level)
{
    int i;
    char indent[16];
    DlComposite *dlComposite = dlElement->structure.composite;

    for(i = 0; i < level; i++) indent[i] = '\t';
    indent[i] = '\0';
    fprintf(stream,"\n%scomposite {",indent);
    writeDlObject(stream,&(dlComposite->object),level+1);
    fprintf(stream,"\n%s\t\"composite name\"=\"%s\"",indent,
      dlComposite->compositeName);
    if(*dlComposite->compositeFile) {
	fprintf(stream,"\n%s\t\"composite file\"=\"%s\"",indent,
	  dlComposite->compositeFile);
    } else {
	writeDlCompositeChildren(stream,dlElement,level+1);
    }
    writeDlDynamicAttribute(stream,&(dlComposite->dynAttr),level+1);
    fprintf(stream,"\n%s}",indent);
}

static void compositeMove(DlElement *dlElement, int xOffset, int yOffset)
{
    DlElement *ele;

    if(!dlElement || dlElement->type != DL_Composite) return;
    ele = FirstDlElement(dlElement->structure.composite->dlElementList);
    while(ele != NULL) {
	if(ele->type != DL_Display) {
	    if(ele->run && ele->run->move)
	      ele->run->move(ele, xOffset, yOffset);
	}
	ele = ele->next;
    }
    dlElement->structure.composite->object.x += xOffset;
    dlElement->structure.composite->object.y += yOffset;
}

static void compositeScale(DlElement *dlElement, int xOffset, int yOffset)
{
    int width, height;
    float scaleX = 1.0, scaleY = 1.0;

    if(!dlElement || dlElement->type != DL_Composite) return;
    width = MAX(1, (int)dlElement->structure.composite->object.width + xOffset);
    height = MAX(1, (int)dlElement->structure.composite->object.height + yOffset);
    if(dlElement->structure.composite->object.width)
      scaleX = (float)width / dlElement->structure.composite->object.width;
    if(dlElement->structure.composite->object.height)
      scaleY = (float)height / dlElement->structure.composite->object.height;
    resizeDlElementList(dlElement->structure.composite->dlElementList,
      dlElement->structure.composite->object.x,
      dlElement->structure.composite->object.y,
      scaleX, scaleY);
    dlElement->structure.composite->object.width = width;
    dlElement->structure.composite->object.height = height;
}

static void compositeOrient(DlElement *dlElement, int type, int xCenter,
  int yCenter)
{
    DlElement *ele;

    if(!dlElement || dlElement->type != DL_Composite) return;
    ele = FirstDlElement(dlElement->structure.composite->dlElementList);
    while(ele != NULL) {
	if(ele->type != DL_Display) {
	    if(ele->run && ele->run->orient)
	      ele->run->orient(ele, type, xCenter, yCenter);
	}
	ele = ele->next;
    }
    genericOrient(dlElement, type, xCenter, yCenter);
}

static void compositeGetValues(ResourceBundle *pRCB, DlElement *p)
{
    DlComposite *dlComposite = p->structure.composite;
    int x, y;
    unsigned int width, height;
    int xOffset, yOffset;

    medmGetValues(pRCB,
      X_RC,          &x,
      Y_RC,          &y,
      WIDTH_RC,      &width,
      HEIGHT_RC,     &height,
      VIS_RC,        &(dlComposite->dynAttr.vis),
      VIS_CALC_RC,   &(dlComposite->dynAttr.calc),
      CHAN_A_RC,     &(dlComposite->dynAttr.chan[0]),
      CHAN_B_RC,     &(dlComposite->dynAttr.chan[1]),
      CHAN_C_RC,     &(dlComposite->dynAttr.chan[2]),
      CHAN_D_RC,     &(dlComposite->dynAttr.chan[3]),
      COMPOSITE_FILE_RC, &(dlComposite->compositeFile),
      -1);
    xOffset = (int)width - (int)dlComposite->object.width;
    yOffset = (int)height - (int)dlComposite->object.height;
    if(xOffset || yOffset) compositeScale(p, xOffset, yOffset);
    xOffset = x - dlComposite->object.x;
    yOffset = y - dlComposite->object.y;
    if(xOffset || yOffset) compositeMove(p, xOffset, yOffset);
}

static void compositeCleanup(DlElement *dlElement)
{
    DlElement *pE;
    DlComposite *dlComposite;
    MedmComposite *pc;

    if(!dlElement || dlElement->type != DL_Composite) return;
    dlComposite = dlElement->structure.composite;
    pc = (MedmComposite *)dlElement->data;
    if(pc) {
        if(pc->records) {
            int i;
            for(i = 0; i < MAX_CALC_RECORDS; i++) {
                if(pc->records[i]) medmDestroyRecord(pc->records[i]);
            }
            free((char *)pc->records);
        }
        dlElement->data = NULL;
        free((char *)pc);
    }
    if(dlComposite && dlComposite->dlElementList) {
        pE = FirstDlElement(dlComposite->dlElementList);
        while(pE) {
            if(pE->run && pE->run->cleanup) pE->run->cleanup(pE);
            pE->widget = NULL;
            pE->data = NULL;
            pE = pE->next;
        }
    }
    dlElement->widget = NULL;
}

static void compositeDestroy(DisplayInfo *displayInfo, DlElement *dlElement)
{
    DlComposite *dlComposite;

    if(!dlElement) return;
    dlComposite = dlElement->structure.composite;
    compositeCleanup(dlElement);
    clearDlDisplayList(displayInfo, dlComposite->dlElementList);
    free((char *)dlComposite->dlElementList);
    free((char *)dlComposite);
    destroyDlElement(displayInfo, dlElement);
}

CompositeUpdateState getCompositeUpdateState(DlElement *dlElement)
{
    UNREFERENCED(dlElement);
    return COMPOSITE_NEW;
}

void setCompositeUpdateState(DlElement *dlElement, CompositeUpdateState state)
{
    UNREFERENCED(dlElement);
    UNREFERENCED(state);
}
static DlDispatchTable compositeDlDispatchTableGtk = {
    createDlComposite,
    compositeDestroy,
    executeDlComposite,
    hideDlComposite,
    writeDlComposite,
    NULL,
    compositeGetValues,
    NULL,
    NULL,
    NULL,
    compositeMove,
    compositeScale,
    compositeOrient,
    NULL,
    compositeCleanup,
    compositeDrawElement
};

