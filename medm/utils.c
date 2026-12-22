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
 * GTK4 port of common utility routines (original utils.c filename).
 * Edit-mode functionality lives in medmEditGtk.c; compatibility stubs
 * remain for legacy calls not yet migrated.
 */

#include "medm.h"
#include <ctype.h>
#include <postfix.h>
#include <time.h>
#include <sys/time.h>

/* Wall-clock microsecond time.  GLib's g_get_real_time() is available on
   every platform MEDM builds on (including MinGW, where the traditional
   gettimeofday() is not guaranteed by the C library headers). */
static struct timeval medmGetRealTimeval(void)
{
    gint64 now = g_get_real_time();
    struct timeval tv;
    tv.tv_sec = (time_t)(now / G_GINT64_CONSTANT(1000000));
    tv.tv_usec = (long)(now % G_GINT64_CONSTANT(1000000));
    return tv;
}

static struct timeval medmTimerTime0 = {0, 0};

static double medmMonotonicTime(void)
{
    struct timeval tv = medmGetRealTimeval();
    return (double)tv.tv_sec + 1.e-6 * (double)tv.tv_usec;
}

double medmTime(void)
{
    return medmMonotonicTime();
}

void resetTimer(void)
{
    medmTimerTime0 = medmGetRealTimeval();
}

double getTimerDouble(void)
{
    struct timeval now = medmGetRealTimeval();
    return (double)now.tv_sec - (double)medmTimerTime0.tv_sec +
        1.e-6 * ((double)now.tv_usec - (double)medmTimerTime0.tv_usec);
}

struct timeval getTimerTimeval(void)
{
    struct timeval now = medmGetRealTimeval();
    now.tv_sec -= medmTimerTime0.tv_sec;
    now.tv_usec -= medmTimerTime0.tv_usec;
    return now;
}

/*
 * Set time base values
 * Note that the time base in MEDM is set as Jan. 1, 1990, 00:00:00, local time
 *   whereas the EPICS time base is Jan. 1, 1990, 00:00:00 GMT.  This has the
 *   effect of making EPICS values appear as local time rather than the non-
 *   intuitive GMT.  Note that UNIX time is relative to Jan. 1, 1970,
 *   00:00:00 GMT.
 */
void setTimeValues(void)
{
    struct tm ltime;

    memset(&ltime, 0, sizeof(ltime));
    ltime.tm_year = 70;  /* year */
    ltime.tm_mon = 0;    /* January */
    ltime.tm_mday = 1;   /* day */
    ltime.tm_isdst = -1; /* mktime figures out TZ effect */
    time700101 = mktime(&ltime);

    ltime.tm_year = 90;  /* year */
    ltime.tm_mon = 0;    /* January */
    ltime.tm_mday = 1;   /* day */
    ltime.tm_isdst = -1; /* mktime figures out TZ effect */
    time900101 = mktime(&ltime);
    timeOffset = time900101 - time700101;
}

/* ------------------------------------------------------------------ */
/* Font selection                                                     */
/* ------------------------------------------------------------------ */
/*
 * function to return the best fitting font for the field and string
 *   if textWidthFlag = TRUE:  use the text string and find width also
 *   if textWidthFlag = FALSE: ignore text,w fields and
 *	make judgment based on height info only & return
 *	width of largest character as *usedW
 * KE: This algorithm is flakey
 *   Can never return 0 or MAX_FONTS-1
 *   Doesn't pick scaled fonts uniformly
 */
int dmGetBestFontWithInfo(XFontStruct **fonts, int nFonts, char *text,
                          int h, int w, int *usedH, int *usedW,
                          Boolean textWidthFlag)
{
    int i, temp, count, upper, lower;

    if(!fonts || nFonts < 1) return 0;
    i = nFonts / 2;
    upper = nFonts - 1;
    lower = 0;
    count = 0;

    /* first select based on height of bounding box */
    while((i > 0) && (i < nFonts) && ((upper - lower) > 2) &&
          (count < nFonts / 2)) {
        int fh;
        count++;
        fh = (fonts[i] ? fonts[i]->ascent + fonts[i]->descent : 0);
        if(fh > h) {
            upper = i;
            i = upper - (upper - lower) / 2;
        } else if(fh < h) {
            lower = i;
            i = lower + (upper - lower) / 2;
        } else {
            break;
        }
    }
    if(i < 0) i = 0;
    if(i >= nFonts) i = nFonts - 1;

    if(usedH) *usedH = fonts[i] ? fonts[i]->ascent + fonts[i]->descent : 0;
    if(usedW) *usedW = fonts[i] ? fonts[i]->max_bounds.width : 0;

    if(textWidthFlag && text) {
        /* now select on width of bounding box */
        temp = medmFontTextWidth(fonts[i], text);
        while((temp > w) && (i > 0)) {
            i--;
            temp = medmFontTextWidth(fonts[i], text);
        }
        if(usedW) *usedW = temp;
    }
    return i;
}

/* ------------------------------------------------------------------ */
/* String helpers                                                     */
/* ------------------------------------------------------------------ */
/*
 *  extract strings between colons from input to output
 *    this function works as an iterator...
 */
Boolean extractStringBetweenColons(char *input, char *output,
                                   int startPos, int *endPos)
{
    int i, j;

    i = startPos;
    j = 0;
    while(input[i] != '\0') {
        if(input[i] != MEDM_PATH_DELIMITER) {
            output[j++] = input[i];
        } else {
            break;
        }
        i++;
    }
    output[j] = '\0';
    if(input[i] != '\0') i++;
    *endPos = i;
    return (j == 0) ? False : True;
}

/* Check if the name is a pathname */
int isPath(const char *fileString)
{
    int pathTest;

    /* Look for the appropriate leading character */
#if defined(VMS)
    pathTest = (strchr(fileString, '[') != NULL);
#elif defined(WIN32)
    /* A drive specification will also indicate a full path name */
    pathTest = (fileString[0] == MEDM_DIR_DELIMITER_CHAR ||
                (fileString[0] != '\0' && fileString[1] == ':'));
#else
    pathTest = (fileString[0] == MEDM_DIR_DELIMITER_CHAR);
#endif

    /* Note: Do not assume names starting with . or .. are full path
       names.  Paths can be prepended to these as for the related
       display, so we don't want to eliminate them. */

    return pathTest;
}

/* Convert name to a full path name.  Returns 1 if converted, 0 if
   failed. */
int convertNameToFullPath(const char *name, char *pathName, int nChars)
{
    int retVal = 1;

    if(isPath(name)) {
        /* Is a full path name */
        strncpy(pathName, name, nChars);
        pathName[nChars - 1] = '\0';
    } else {
        char currentDirectoryName[PATH_MAX];

        /* Insert the path before the file name */
        currentDirectoryName[0] = '\0';
        if(getcwd(currentDirectoryName, PATH_MAX) == NULL) {
            currentDirectoryName[0] = '\0';
        }
        if(strlen(currentDirectoryName) + strlen(name) + 1 <
           (size_t)nChars) {
            strcpy(pathName, currentDirectoryName);
            if(currentDirectoryName[0] != '\0') {
                strcat(pathName, MEDM_DIR_DELIMITER_STRING);
            }
            strcat(pathName, name);
        } else {
            /* Hopefully won't get here */
            strncpy(pathName, name, nChars);
            pathName[nChars - 1] = '\0';
            retVal = 0;
        }
    }
    return retVal;
}

/* Function to convert / to \ to avoid inconsistencies in WIN32.
   Matches the original MEDM helper (compiled on all hosts; harmless on
   POSIX where the display path code never calls it). */
void convertDirDelimiterToWIN32(char *pathName)
{
    char *ptr;

    if(!pathName) return;
    ptr = strchr(pathName, '/');
    while(ptr) {
        *ptr = '\\';
        ptr = strchr(ptr, '/');
    }
}

/* Returns a pointer to the short part of the ADL file name */
char *shortName(char *filename)
{
    char *result = NULL, *ptr;

    if(filename) {
        ptr = result = filename;
        while(*ptr != '\0') {
            if(*ptr++ == MEDM_DIR_DELIMITER_CHAR) result = ptr;
        }
    }
    return result;
}

/*
 * Heap sort routine
 *  Sorts an array of length n into ascending order and puts the sorted
 *    indices in indx
 */
void hsort(double array[], int indx[], int n)
{
    int l, j, ir, indxt, i;
    double q;

    /* All done if none or one element */
    if(n == 0) return;
    if(n == 1) {
        indx[0] = 0;
        return;
    }
    /* Initialize indx array */
    for(j = 0; j < n; j++) indx[j] = j;
    /* Loop over elements */
    l = (n >> 1);
    ir = n - 1;
    for(;;) {
        if(l > 0) {
            q = array[(indxt = indx[--l])];
        } else {
            q = array[(indxt = indx[ir])];
            indx[ir] = indx[0];
            if(--ir == 0) {
                indx[0] = indxt;
                return;
            }
        }
        i = l;
        j = (l << 1) + 1;
        while(j <= ir) {
            if(j < ir && array[indx[j]] < array[indx[j + 1]]) j++;
            if(q < array[indx[j]]) {
                indx[i] = indx[j];
                j += ((i = j) + 1);
            } else {
                break;
            }
        }
        indx[i] = indxt;
    }
}

/* ------------------------------------------------------------------ */
/* Name/value tables and macro substitution                           */
/* ------------------------------------------------------------------ */
/*** Name value table routines ***/

/*
 * generate a name-value table from the passed-in argument string
 *	returns a pointer to a NameValueTable as the function value,
 *	and the number of values in the second parameter
 *	Syntax: argsString: "a=b,c=d,..."
 */
NameValueTable *generateNameValueTable(char *argsString, int *numNameValues)
{
    char *copyOfArgsString;
    char *name, *value;
    char *s1;
    char nameEntry[80], valueEntry[80];
    int i = 0, j = 0, tableIndex = 0, numPairs = 0, numEntries = 0;
    NameValueTable *nameTable;
    Boolean first;

    nameTable = NULL;
    copyOfArgsString = NULL;

    if(argsString != NULL) {
        copyOfArgsString = STRDUP(argsString);
        /* see how many a=b name/value pairs are in the string */
        numPairs = 0;
        i = 0;
        while(copyOfArgsString[i++] != '\0') {
            if(copyOfArgsString[i] == '=') numPairs++;
        }

        tableIndex = 0;
        first = True;
        for(numEntries = 0; numEntries < numPairs; numEntries++) {
            /* at least one pair, proceed */
            if(first) {
                first = False;
                nameTable = (NameValueTable *)calloc(1,
                    numPairs * sizeof(NameValueTable));
                /* name = value, name = value, ...  therefore */
                /* name delimited by "=" and value delimited by ","  */
                s1 = copyOfArgsString;
            } else {
                s1 = NULL;
            }
            name = strtok(s1, "=");
            value = strtok(NULL, ",");
            if(name != NULL && value != NULL) {
                /* found legitimate name/value pair, put in table */
                j = 0;
                for(i = 0; i < (int)strlen(name); i++) {
                    if(!isspace((unsigned char)name[i])) nameEntry[j++] = name[i];
                }
                nameEntry[j] = '\0';
                j = 0;
                for(i = 0; i < (int)strlen(value); i++) {
                    if(!isspace((unsigned char)value[i])) valueEntry[j++] = value[i];
                }
                valueEntry[j] = '\0';
                nameTable[tableIndex].name = STRDUP(nameEntry);
                nameTable[tableIndex].value = STRDUP(valueEntry);
                tableIndex++;
            }
        }
        if(copyOfArgsString) free(copyOfArgsString);
    }
    *numNameValues = tableIndex;
    return nameTable;
}

/*
 * lookup name in name-value table, return associated value (or NULL if no
 *	match)
 */
char *lookupNameValue(NameValueTable *nameValueTable, int numEntries,
                      char *name)
{
    int i;

    if(nameValueTable != NULL && numEntries > 0) {
        for(i = 0; i < numEntries; i++) {
            if(!strcmp(nameValueTable[i].name, name)) {
                return nameValueTable[i].value;
            }
        }
    }
    return NULL;
}

/*
 * free the name value table
 *	first, all the strings pointed to by its entries
 *	then the table itself
 */
void freeNameValueTable(NameValueTable *nameValueTable, int numEntries)
{
    int i;

    if(nameValueTable != NULL) {
        for(i = 0; i < numEntries; i++) {
            if(nameValueTable[i].name != NULL) {
                free((char *)nameValueTable[i].name);
            }
            if(nameValueTable[i].value != NULL) {
                free((char *)nameValueTable[i].value);
            }
        }
        free((char *)nameValueTable);
    }
}

/* Find an already open display matching filename and macro arguments. */
DisplayInfo *findDisplay(char *filename, char *argsString,
                         char *relatedDisplayFilename)
{
    DisplayInfo *retVal = NULL;
    DisplayInfo *di;
    NameValueTable *nameTable;
    int numNameValues = 0;
    int i, matched;
    char pathName[MAX_TOKEN_LENGTH];
    FILE *filePtr;

    if(!filename) return NULL;
    /* Generate the name-value table for these args */
    if(argsString && *argsString) {
        nameTable = generateNameValueTable(argsString, &numNameValues);
    } else {
        nameTable = NULL;
        numNameValues = 0;
    }
    /* Open the file so we can get the name that would be used */
    strncpy(pathName, filename, MAX_TOKEN_LENGTH - 1);
    pathName[MAX_TOKEN_LENGTH - 1] = '\0';
    filePtr = dmOpenUsableFile(pathName, relatedDisplayFilename);
    if(!filePtr) {
        /* It can't be opened anyway */
        if(nameTable) freeNameValueTable(nameTable, numNameValues);
        return NULL;
    }
    /* We just wanted the pathName */
    fclose(filePtr);

    /* Loop over displays */
    if(displayInfoListHead) {
        for(di = displayInfoListHead->next; di; di = di->next) {
            if(!di->dlFile) continue;
            /* Continue if the pathName does not match */
            if(strcmp(di->dlFile->name, pathName)) {
                char fullExisting[MAX_TOKEN_LENGTH];
                convertNameToFullPath(di->dlFile->name, fullExisting,
                                      MAX_TOKEN_LENGTH);
                if(strcmp(fullExisting, pathName)) continue;
            }
            /* Continue if the number of name-values does not match */
            if(di->numNameValues != numNameValues) continue;
            /* Check each name and value for a match */
            matched = 1;
            for(i = 0; i < di->numNameValues; i++) {
                if(!di->nameValueTable || !nameTable ||
                   strcmp(di->nameValueTable[i].name, nameTable[i].name) ||
                   strcmp(di->nameValueTable[i].value, nameTable[i].value)) {
                    matched = 0;
                    break;
                }
            }
            /* Return if everything matched */
            if(matched) {
                retVal = di;
                break;
            }
        }
    }
    /* Free the nameTable */
    if(nameTable) freeNameValueTable(nameTable, numNameValues);
    return retVal;
}

/*
 * Utility function to perform macro substitutions on input string, putting
 *   substituted string in specified output string (up to sizeOfOutputString
 *   bytes)
 */
void performMacroSubstitutions(DisplayInfo *displayInfo,
                               char *inputString, char *outputString,
                               int sizeOfOutputString)
{
    int i, j, k, n;
    char *value, name[MAX_TOKEN_LENGTH];

    outputString[0] = '\0';
    if(!displayInfo) {
        strncpy(outputString, inputString, sizeOfOutputString - 1);
        outputString[sizeOfOutputString - 1] = '\0';
        return;
    }

    i = 0;
    j = 0;
    k = 0;
    if(inputString && strlen(inputString) > 0) {
        while(inputString[i] != '\0' && j < sizeOfOutputString - 1) {
            if(inputString[i] != '$') {
                outputString[j++] = inputString[i++];
            } else {
                /* found '$', see if followed by '(' */
                if(inputString[i + 1] == '(') {
                    i = i + 2;
                    while(inputString[i] != ')' && inputString[i] != '\0' &&
                          k < MAX_TOKEN_LENGTH - 1) {
                        name[k++] = inputString[i++];
                    }
                    name[k] = '\0';
                    /* now lookup macro */
                    value = lookupNameValue(displayInfo->nameValueTable,
                                            displayInfo->numNameValues, name);
                    if(value) {
                        n = 0;
                        while(value[n] != '\0' &&
                              j < sizeOfOutputString - 1) {
                            outputString[j++] = value[n++];
                        }
                    }
                    /* to skip over ')' */
                    if(inputString[i] == ')') i++;
                } else {
                    outputString[j++] = inputString[i++];
                }
            }
            outputString[j] = '\0';
        }
    } else {
        outputString[0] = '\0';
    }
    if(j >= sizeOfOutputString - 1) {
        medmPostMsg(1, "performMacroSubstitutions: Substitutions failed\n"
                    "  Output buffer not large enough\n");
    }
}

/* ------------------------------------------------------------------ */
/* Display list helpers                                               */
/* ------------------------------------------------------------------ */
DlList *createDlList(void)
{
    DlList *dlList = malloc(sizeof(DlList));

    if(dlList) {
        dlList->head = &(dlList->data);
        dlList->tail = dlList->head;
        dlList->head->next = NULL;
        dlList->head->prev = NULL;
        dlList->count = 0;
    }
    return dlList;
}

/* Put element at the end of the list (Doesn't create element) */
void appendDlElement(DlList *l, DlElement *p)
{
    p->prev = l->tail;
    p->next = NULL;
    l->tail->next = p;
    l->tail = p;
    l->count++;
}

/* Put element at the head of the list */
void insertDlElement(DlList *l, DlElement *p)
{
    p->prev = l->head;
    p->next = l->head->next;
    if(l->tail == l->head) {
        l->tail = p;
    } else {
        l->head->next->prev = p;
    }
    l->head->next = p;
    l->count++;
}

/* Adjusts pointers to include (Doesn't create element) */
void insertAfter(DlList *l, DlElement *p1, DlElement *p2)
{
    p2->prev = p1;
    p2->next = p1->next;
    if(l->tail == p1) {
        l->tail = p2;
    } else {
        p1->next->prev = p2;
    }
    p1->next = p2;
    l->count++;
}

/* Moves elements from src to after an element in dest */
void insertDlListAfter(DlList *pDest, DlElement *p, DlList *pSrc)
{
    if(IsEmpty(pSrc)) return;
    FirstDlElement(pSrc)->prev = p;
    LastDlElement(pSrc)->next = p->next;
    if(pDest->tail == p) {
        pDest->tail = LastDlElement(pSrc);
    } else {
        p->next->prev = LastDlElement(pSrc);
    }
    p->next = FirstDlElement(pSrc);
    pDest->count += pSrc->count;
    emptyDlList(pSrc);
}

/* Moves elements from src to the end of dest */
void appendDlList(DlList *pDest, DlList *pSrc)
{
    DlElement *p;

    if(pSrc->count <= 0) return;
    pDest->count += pSrc->count;
    pSrc->count = 0;
    p = pSrc->head->next;
    pSrc->head->next = NULL;
    p->prev = pDest->tail;
    pDest->tail->next = p;
    pDest->tail = pSrc->tail;
    pSrc->tail = pSrc->head;
}

/* Adjusts pointers to be empty list (Doesn't free elements) */
void emptyDlList(DlList *l)
{
    l->head->next = 0;
    l->tail = l->head;
    l->count = 0;
}

/* Adjusts pointers to eliminate element (Doesn't free element) */
void removeDlElement(DlList *l, DlElement *p)
{
    l->count--;
    p->prev->next = p->next;
    if(l->tail == p) {
        l->tail = p->prev;
    } else {
        p->next->prev = p->prev;
    }
    p->next = p->prev = 0;
}

/* Prints the elements in a list */
void dumpDlElementList(DlList *l)
{
    DlElement *p;
    int i = 0;

    print("Number of Elements = %ld\n", l->count);
    p = FirstDlElement(l);
    while(p) {
        print("%03d %s [%p] x=%d y=%d width=%u height=%u\n", i++,
              elementType(p->type), (void *)p->structure.composite,
              p->structure.composite->object.x,
              p->structure.composite->object.y,
              p->structure.composite->object.width,
              p->structure.composite->object.height);
        p = p->next;
    }
}

/* ------------------------------------------------------------------ */
/* Dynamic attributes / calc engine                                   */
/* ------------------------------------------------------------------ */
/*
 * Returns False if any valid record is not connected.  Otherwise
 *   returns True.  Doesn't check for the case that all records are
 *   NULL, which should not be the case.
 */
Boolean isConnected(Record **records)
{
    int i;

    if(!records) return False;
    for(i = 0; i < MAX_CALC_RECORDS; i++) {
        if(records[i] && !records[i]->connected) return False;
    }
    return True;
}

/*
 * Returns True if vis = V_STATIC and, if includeColor is True, also
 *   clr = Static.  That is, the object has an updateTask but does not
 *   need a PV.
 */
Boolean isStaticDynamic(DlDynamicAttribute *dynAttr, Boolean includeColor)
{
    if(dynAttr) {
        if(dynAttr->vis == V_STATIC) {
            if(includeColor) {
                return (dynAttr->clr == STATIC) ? True : False;
            }
            return True;
        }
    }
    return False;
}

/*** CALC routines ***/

Boolean calcVisibility(DlDynamicAttribute *attr, Record **records)
{
    int i;

    if(!attr) return False;
    /* Determine whether to draw or not */
    switch(attr->vis) {
    case V_STATIC:
        return True;
    case IF_NOT_ZERO:
        return (records && records[0] && records[0]->value != 0.0) ?
            True : False;
    case IF_ZERO:
        return (records && records[0] && records[0]->value == 0.0) ?
            True : False;
    case V_CALC:
        /* Determine the result of the calculation */
        if(attr->validCalc && records && records[0]) {
            Record *pr = records[0];
            double valueArray[MAX_CALC_INPUTS];
            double result;
            long status;

            /* Fill in the input array */
            for(i = 0; i < MAX_CALC_RECORDS; i++) {
                if(*attr->chan[i] && records[i] && records[i]->connected) {
                    valueArray[i] = records[i]->value;
                } else {
                    valueArray[i] = 0.0;
                }
            }
            valueArray[4] = 0.0;              /* E: Reserved */
            valueArray[5] = 0.0;              /* F: Reserved */
            valueArray[6] = pr->elementCount; /* G: count */
            valueArray[7] = pr->hopr;         /* H: hopr */
            valueArray[8] = pr->status;       /* I: status */
            valueArray[9] = pr->severity;     /* J: severity */
            valueArray[10] = pr->precision;   /* K: precision */
            valueArray[11] = pr->lopr;        /* L: lopr */

            /* Perform the calculation */
            status = calcPerform(valueArray, &result, attr->post);
            if(!status) {
                /* Result is valid */
                return (result ? True : False);
            }
        }
        /* Result or calc expression is invalid */
        return False;
    default:
        medmPrintf(1, "\ncalcVisibility: Unknown visibility: %d\n", attr->vis);
        return False;
    }
}

void calcPostfix(DlDynamicAttribute *attr)
{
    if(*attr->chan[0] && attr->vis == V_CALC && *attr->calc) {
        long status;
        short errnum;

        status = postfix(attr->calc, attr->post, &errnum);
        if(status) {
            medmPostMsg(1, "calcPostFix:\n"
                        "  Invalid calc expression [error %d]: %s\n",
                        errnum, attr->calc);
            *attr->post = '\0';
            attr->validCalc = False;
        } else {
            attr->validCalc = True;
        }
    } else {
        /* If VisibilityMode = calc, print an error message */
        if(attr->vis == V_CALC) {
            int i;
            medmPostMsg(1, "calcPostFix: Cannot calculate postfix expression:\n");
            medmPrintf(1, "    calc: %s\n",
                       *attr->calc ? attr->calc : "None");
            for(i = 0; i < MAX_CALC_RECORDS; i++) {
                medmPrintf(1, "    Channel %c: %s\n",
                           'A' + i, *attr->chan[i] ? attr->chan[i] : "None");
            }
        }
        *attr->post = '\0';
        attr->validCalc = False;
    }
}

/* Determines if a calc expression uses status (I) */
int calcUsesStatus(char *calc)
{
    char *cur, *prev;

    if(!calc || !*calc) return 0;
    cur = calc;
    while(*cur) {
        if(*cur == 'i' || *cur == 'I') {
            /* See if it is the first character */
            if(cur == calc) return 1;
            /* See if it is not preceded by a letter as in sin, asin,
               sinh, min, ceil, nint, pi */
            prev = cur - 1;
            if(!((*prev >= 'A' && *prev <= 'Z') ||
                 (*prev >= 'a' && *prev <= 'z'))) return 1;
        }
        cur++;
    }
    return 0;
}

/* Determines if a calc expression uses severity (J) */
int calcUsesSeverity(char *calc)
{
    char *cur, *prev;

    if(!calc || !*calc) return 0;
    cur = calc;
    while(*cur) {
        if(*cur == 'j' || *cur == 'J') {
            /* See if it is the first character */
            if(cur == calc) return 1;
            /* See if it is not preceded by a letter even though there
               are no current operands that contain j */
            prev = cur - 1;
            if(!((*prev >= 'A' && *prev <= 'Z') ||
                 (*prev >= 'a' && *prev <= 'z'))) return 1;
        }
        cur++;
    }
    return 0;
}

/* Set when we want an update value callback for objects with a
 * Dynamic Attribute */
void setDynamicAttrMonitorFlags(DlDynamicAttribute *attr, Record **records)
{
    int i;

    if(!attr || !records) return;
    for(i = 0; i < MAX_CALC_RECORDS; i++) {
        Record *pR = records[i];

        /* Skip over NULL records */
        if(!pR) continue;
        if(i == 0) {
            /* The main record */
            /* Set all requirements to zero */
            pR->monitorValueChanged = False;
            pR->monitorStatusChanged = False;
            pR->monitorSeverityChanged = False;
            pR->monitorZeroAndNoneZeroTransition = False;
            /* Set the minimum requirement for ColorMode */
            switch(attr->clr) {
            case STATIC:
                /* Even though it is static, we need to monitor the
                   value change to be able to redraw it when hiding and
                   unhiding */
                pR->monitorValueChanged = True;
                break;
            case ALARM:
                pR->monitorSeverityChanged = True;
                break;
            case DISCRETE:
                break;
            }
            /* Set the minimum requirement for each VisibilityMode */
            switch(attr->vis) {
            case V_STATIC:
                /* Even though it is static, we need to monitor the
                   value change to be able to redraw it when hiding and
                   unhiding */
                pR->monitorValueChanged = True;
                break;
            case IF_NOT_ZERO:
            case IF_ZERO:
                pR->monitorZeroAndNoneZeroTransition = True;
                break;
            case V_CALC:
                if(attr->validCalc) {
                    pR->monitorValueChanged = True;
                    if(calcUsesStatus(attr->calc)) pR->monitorStatusChanged = True;
                    if(calcUsesSeverity(attr->calc)) pR->monitorSeverityChanged = True;
                }
                break;
            }
        } else {
            /* Not the main record */
            /* Set all requirements to zero */
            pR->monitorValueChanged = False;
            pR->monitorSeverityChanged = False;
            pR->monitorZeroAndNoneZeroTransition = False;
            /* Set the minimum requirement for each VisibilityMode */
            if(attr->vis == V_CALC) pR->monitorValueChanged = True;
        }
    }
}

Pixel alarmColor(int type)
{
    if(type >= 0 && type < ALARM_MAX) {
        return alarmColorPixel[type];
    }
    /* In case it is not defined properly */
    return alarmColorPixel[ALARM_MAX - 1];
}

/* ------------------------------------------------------------------ */
/* PV limits                                                          */
/* ------------------------------------------------------------------ */
/* Resets members of the limits struct argument.  Only affects the
   limits struct. */
void updatePvLimits(DlLimits *limits)
{
    if(!limits) return;
    /* LOPR */
    if(globalDisplayListTraversalMode == DL_EDIT) {
        limits->loprSrc = limits->loprSrc0;
    }
    switch(limits->loprSrc) {
    case PV_LIMITS_CHANNEL: limits->lopr = limits->loprChannel; break;
    case PV_LIMITS_DEFAULT: limits->lopr = limits->loprDefault; break;
    case PV_LIMITS_USER:    limits->lopr = limits->loprUser; break;
    }
    /* HOPR */
    if(globalDisplayListTraversalMode == DL_EDIT) {
        limits->hoprSrc = limits->hoprSrc0;
    }
    switch(limits->hoprSrc) {
    case PV_LIMITS_CHANNEL: limits->hopr = limits->hoprChannel; break;
    case PV_LIMITS_DEFAULT: limits->hopr = limits->hoprDefault; break;
    case PV_LIMITS_USER:    limits->hopr = limits->hoprUser; break;
    }
    /* PREC */
    if(globalDisplayListTraversalMode == DL_EDIT) {
        limits->precSrc = limits->precSrc0;
    }
    switch(limits->precSrc) {
    case PV_LIMITS_CHANNEL: limits->prec = limits->precChannel; break;
    case PV_LIMITS_DEFAULT: limits->prec = limits->precDefault; break;
    case PV_LIMITS_USER:    limits->prec = limits->precUser; break;
    }
}

/* ------------------------------------------------------------------ */
/* Update-task compatibility (GTK canvas repaints directly)           */
/* ------------------------------------------------------------------ */
/* Called when initializing a DisplayInfo for
 *   DisplayInfo->updateTaskListHead only.  The GTK canvas repaints
 *   directly, so the legacy update-task list is only an inert head node.
 */
void updateTaskInitHead(DisplayInfo *displayInfo)
{
    UpdateTask *pt;

    if(!displayInfo) return;
    pt = &(displayInfo->updateTaskListHead);
    memset(pt, 0, sizeof(UpdateTask));
    pt->next = NULL;
    pt->prev = NULL;
    pt->displayInfo = displayInfo;
    displayInfo->updateTaskListTail = pt;
    displayInfo->periodicTaskCount = 0;
}

/* Delete all update tasks on the display associated with a given task.
 *   The GTK port repaints directly, so there are no queued tasks to free.
 */
void updateTaskDeleteAllTask(UpdateTask *head)
{
    UNREFERENCED(head);
}

/* ------------------------------------------------------------------ */
/* Compatibility stubs for legacy edit/palette entry points           */
/* ------------------------------------------------------------------ */
/* Selection highlighting and edit-state changes are handled by
   medmEditGtk.c; these legacy hooks remain as no-ops for unported callers. */
void unhighlightSelectedElements(void) {}
void highlightSelectedElements(void) {}
void unselectElementsInDisplay(void) {}
void disableEditFunctions(void) {}
void enableEditFunctions(void) {}
/* Function to delete all widgets in an element and its children.
   The GTK port has no Xt child widgets; element cleanup is handled by the
   per-element cleanup/destroy callbacks. */
void destroyElementWidgets(DlElement *element) { UNREFERENCED(element); }
/* Free undo information during teardown or mode switching without changing
   whether the display is still marked as edited. */
void destroyUndoInfo(DisplayInfo *displayInfo)
{
    if(displayInfo && displayInfo->undoInfo) {
        Boolean edited = displayInfo->hasBeenEditedButNotSaved;
        clearUndoInfo(displayInfo);
        /* Teardown/mode-switch cleanup releases undo history without
           changing whether the display still has unsaved edits. */
        displayInfo->undoCleanUnknown = edited ? True : False;
        if(displayInfo->hasBeenEditedButNotSaved != edited) {
            displayInfo->hasBeenEditedButNotSaved = edited;
            medmSetDisplayTitle(displayInfo);
        }
        free(displayInfo->undoInfo);
        displayInfo->undoInfo = NULL;
    }
}
/* Grid rendering is performed on the Cairo canvas in medmGtk.c. */
void drawGrid(DisplayInfo *displayInfo) { UNREFERENCED(displayInfo); }
/* Legacy X11 pointer-grab initialization; GTK event controllers handle
   editing gestures. */
void initializeRubberbanding(void) {}

/* ------------------------------------------------------------------ */
/* Display resizing (used for -dg geometry)                           */
/* ------------------------------------------------------------------ */
void resizeDlElementList(DlList *dlElementList, int x, int y,
                         float scaleX, float scaleY)
{
    DlElement *pE;

    if(dlElementList->count < 1) return;
    /* Loop over elements */
    pE = FirstDlElement(dlElementList);
    while(pE) {
        if(pE->type != DL_Display) {
            int w = (int)pE->structure.rectangle->object.width;
            int h = (int)pE->structure.rectangle->object.height;
            int xOffset = (int)(scaleX * (float)w + 0.5) - w;
            int yOffset = (int)(scaleY * (float)h + 0.5) - h;

            if(pE->run && pE->run->scale) {
                pE->run->scale(pE, xOffset, yOffset);
            }
            w = pE->structure.rectangle->object.x - x;
            h = pE->structure.rectangle->object.y - y;
            xOffset = (int)(scaleX * (float)w + 0.5) - w;
            yOffset = (int)(scaleY * (float)h + 0.5) - h;
            if(pE->run && pE->run->move) {
                pE->run->move(pE, xOffset, yOffset);
            }
        }
        pE = pE->next;
    }
}

Boolean dmResizeDisplayList(DisplayInfo *displayInfo,
                            Dimension newWidth, Dimension newHeight)
{
    DlElement *elementPtr;
    float sX = 1.0, sY = 1.0;
    Dimension oldWidth, oldHeight;
    Boolean reuseBase = False;

    if(!displayInfo || !displayInfo->dlElementList) return False;
    /* The first element is the display */
    elementPtr = FirstDlElement(displayInfo->dlElementList);
    if(!elementPtr) return False;
    oldWidth = (int)elementPtr->structure.display->object.width;
    oldHeight = (int)elementPtr->structure.display->object.height;

    /* Simply return False if no real change */
    if(oldWidth == newWidth && oldHeight == newHeight) return False;

    /* Scale from a baseline captured before the first resize of a sequence.
       Scaling from already-rounded current geometry on every window resize
       event accumulates rounding drift and shifts elements. */
    if(displayInfo->executeResizeBase &&
       displayInfo->executeResizeLastW == (int)oldWidth &&
       displayInfo->executeResizeLastH == (int)oldHeight &&
       medmDisplayResizeBaseValid(displayInfo,
                                  displayInfo->executeResizeBase)) {
        reuseBase = True;
    }
    if(!reuseBase) {
        medmDisplayResizeInvalidate(displayInfo);
        displayInfo->executeResizeBase =
            medmDisplayResizeCapture(displayInfo);
        displayInfo->executeResizeBaseW = (int)oldWidth;
        displayInfo->executeResizeBaseH = (int)oldHeight;
        displayInfo->executeResizeLastW = (int)oldWidth;
        displayInfo->executeResizeLastH = (int)oldHeight;
    }

    /* Resize the display, then scale the elements */
    elementPtr->structure.display->object.width = newWidth;
    elementPtr->structure.display->object.height = newHeight;

    /* Proceed with scaling */
    if(displayInfo->executeResizeBase) {
        medmDisplayResizeApplyScale(displayInfo,
                                    displayInfo->executeResizeBase,
                                    displayInfo->executeResizeBaseW,
                                    displayInfo->executeResizeBaseH,
                                    (int)newWidth, (int)newHeight);
    } else {
        if(oldWidth) sX = (float)newWidth / (float)oldWidth;
        if(oldHeight) sY = (float)newHeight / (float)oldHeight;
        resizeDlElementList(displayInfo->dlElementList, 0, 0, sX, sY);
    }
    displayInfo->executeResizeLastW = (int)newWidth;
    displayInfo->executeResizeLastH = (int)newHeight;
    return True;
}

/* ------------------------------------------------------------------ */
/* Message/question dialogs (simple GTK implementation for now)       */
/* ------------------------------------------------------------------ */
/*
 * function to create (if necessary), set and popup a display's warning dialog
 */
void dmSetAndPopupWarningDialog(DisplayInfo *displayInfo,
  char *message, char *okBtnLabel, char *cancelBtnLabel, char *helpBtnLabel)
{
    UNREFERENCED(okBtnLabel);
    UNREFERENCED(cancelBtnLabel);
    UNREFERENCED(helpBtnLabel);
    medmPostMsg(1, "%s\n", message ? message : "");
    if(displayInfo) displayInfo->warningDialogAnswer = 1;
}

/*
 * function to create (if necessary), set and popup a display's question dialog
 */
void dmSetAndPopupQuestionDialog(DisplayInfo *displayInfo,
  char *message, char *okBtnLabel, char *cancelBtnLabel, char *helpBtnLabel)
{
    UNREFERENCED(okBtnLabel);
    UNREFERENCED(cancelBtnLabel);
    UNREFERENCED(helpBtnLabel);
    medmPostMsg(1, "%s\n", message ? message : "");
    if(displayInfo) displayInfo->questionDialogAnswer = 1;
}
