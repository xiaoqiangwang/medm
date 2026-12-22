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
 * Backend-neutral process variable interface for MEDM.
 *
 * The original MEDM had a compile-time choice between Channel Access and
 * CDEV in medmCA.[ch]/medmCdev.[ch].  This header carries the common Record
 * and backend entry points so that CA and PVA/pvxs can be selected at build
 * time without leaking backend headers into the widgets.
 */

#ifndef __MEDMPV_H__
#define __MEDMPV_H__

#define __USING_TIME_STAMP__

#ifdef ALLOCATE_STORAGE
#define EXTERN
#else
#define EXTERN extern
#endif

#include "medmGtk.h"
#include <epicsTypes.h>
#include <epicsTime.h>
#include <alarm.h>

/*
 * MEDM internal PV type codes.  These keep the values used by the original
 * MEDM/CA implementation so that existing widgets can continue switching on
 * DBF_* without depending on a particular backend.
 */
#define DBF_STRING      0
#define DBF_INT         1
#define DBF_SHORT       1
#define DBF_FLOAT       2
#define DBF_ENUM        3
#define DBF_CHAR        4
#define DBF_LONG        5
#define DBF_DOUBLE      6
#define DBF_NO_ACCESS   7

#define MEDM_PV_MAX_STATES      16
#define MEDM_PV_POLL_TIME       1e-6

typedef struct _Record {
    int       pvId;             /* backend-assigned handle (was caId) */
    int       elementCount;
    int       currentCount;
    short     dataType;
    double    value;
    double    hopr;
    double    lopr;
    short     precision;
    short     status;
    short     severity;
    Boolean   connected;
    Boolean   readAccess;
    Boolean   writeAccess;
    char      *stateStrings[MEDM_PV_MAX_STATES];
    char      *name;
    XtPointer array;
    TS_STAMP  time;

    XtPointer clientData;
    void (*updateValueCb)(XtPointer);
    void (*updateGraphicalInfoCb)(XtPointer);
    Boolean  monitorValueChanged;
    Boolean  monitorStatusChanged;
    Boolean  monitorSeverityChanged;
    Boolean  monitorZeroAndNoneZeroTransition;
} Record;

/* Runtime backend selection (CA is the built-in default unless the build
   sets MEDM_DEFAULT_PV_BACKEND=PVA).  All backend entry points below
   dispatch to the selected backend. */
int  medmPVSelectBackend(const char *name);
const char *medmPVGetBackendName(void);

/* Backend lifecycle */
int  medmPVPreInitialize(void);
int  medmPVInitialize(void);
void medmPVTerminate(void);
const char *medmPVMessage(int status);
void medmPVPoll(double timeout);
void medmPVTaskGetInfo(int *channelCount, int *channelConnected,
                       int *pvEventCount);
void medmPVRetryConnections(void);

/* Record lifecycle and operations.  medmAllocateRecord(),
   medmAllocateRecordDynamicArrays(), and medmAllocateDynamicRecords()
   are declared in proto.h, after the Dl* types are available. */
void medmDestroyRecord(Record *pr);
void medmRecordAddUpdateValueCb(Record *pr, void (*updateValueCb)(XtPointer));
void medmRecordAddGraphicalInfoCb(Record *pr,
                           void (*updateGraphicalInfoCb)(XtPointer));

void medmSendDouble(Record *pr, double data);
void medmSendLong(Record *pr, long data);
void medmSendString(Record *pr, char *data);
void medmSendCharacterArray(Record *pr, char *data, unsigned long size);

/* Collect runtime Records associated with an element (same set used by
   PV Info and execute-mode drag/drop icons). Returns number written. */
int medmCollectElementPvRecords(struct _DlElement *el, Record **out,
                                int maxOut);

/* PV Info functions (popupPvInfo, medmShowPvInfoDialog,
   medmPvInfoHideWindow) are declared in proto.h/medmGtk.h and implemented
   by the selected backend. */

#endif  /* __MEDMPV_H__ */
