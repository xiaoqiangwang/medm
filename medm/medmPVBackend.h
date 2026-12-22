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
 * Private backend-operation table for the always-linked MEDM PV backends.
 * Include after "medm.h" so the DlElement/DisplayInfo types are available.
 */

#ifndef __MEDMPVBACKEND_H__
#define __MEDMPVBACKEND_H__

#include "medmPV.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct _MedmPVBackendOps {
    const char *name;

    int  (*preInitialize)(void);
    int  (*initialize)(void);
    void (*terminate)(void);
    const char *(*message)(int status);
    void (*poll)(double timeout);
    void (*taskGetInfo)(int *channelCount, int *channelConnected,
                        int *pvEventCount);
    void (*retryConnections)(void);

    Record *(*allocateRecord)(char *name,
                              void (*updateValueCb)(XtPointer),
                              void (*updateGraphicalInfoCb)(XtPointer),
                              XtPointer clientData);
    Record *(*allocateRecordDynamicArrays)(char *name,
                              void (*updateValueCb)(XtPointer),
                              void (*updateGraphicalInfoCb)(XtPointer),
                              XtPointer clientData);
    Record **(*allocateDynamicRecords)(DlDynamicAttribute *attr,
                              void (*updateValueCb)(XtPointer),
                              void (*updateGraphicalInfoCb)(XtPointer),
                              XtPointer clientData);
    void (*destroyRecord)(Record *pr);
    void (*recordAddUpdateValueCb)(Record *pr,
                              void (*updateValueCb)(XtPointer));
    void (*recordAddGraphicalInfoCb)(Record *pr,
                              void (*updateGraphicalInfoCb)(XtPointer));

    void (*sendDouble)(Record *pr, double data);
    void (*sendLong)(Record *pr, long data);
    void (*sendString)(Record *pr, char *data);
    void (*sendCharacterArray)(Record *pr, char *data,
                               unsigned long size);

    int  (*collectElementPvRecords)(DlElement *el, Record **out, int maxOut);
    void (*popupPvInfo)(DisplayInfo *displayInfo);
    void (*showPvInfoDialog)(DisplayInfo *di, DlElement *el);
    void (*hidePvInfoWindow)(void);
} MedmPVBackendOps;

extern const MedmPVBackendOps medmCAPvBackendOps;
extern const MedmPVBackendOps medmPVAPvBackendOps;

#ifdef __cplusplus
}
#endif

#endif  /* __MEDMPVBACKEND_H__ */
