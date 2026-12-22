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
 * Runtime dispatch between the always-linked CA and PVA/pvxs backends.
 */

#include "medm.h"
#include "medmPVBackend.h"

#if defined(MEDM_DEFAULT_PV_BACKEND_PVA)
static const MedmPVBackendOps *medmActiveBackend = &medmPVAPvBackendOps;
#else
static const MedmPVBackendOps *medmActiveBackend = &medmCAPvBackendOps;
#endif

int medmPVSelectBackend(const char *name)
{
    if(!name || !*name) return 0;
    if(!g_ascii_strcasecmp(name, "ca")) {
        medmActiveBackend = &medmCAPvBackendOps;
        return 1;
    }
    if(!g_ascii_strcasecmp(name, "pva")) {
        medmActiveBackend = &medmPVAPvBackendOps;
        return 1;
    }
    return 0;
}

const char *medmPVGetBackendName(void)
{
    return medmActiveBackend ? medmActiveBackend->name : "unknown";
}

int medmPVPreInitialize(void)
{
    return medmActiveBackend->preInitialize();
}

int medmPVInitialize(void)
{
    return medmActiveBackend->initialize();
}

void medmPVTerminate(void)
{
    medmActiveBackend->terminate();
}

const char *medmPVMessage(int status)
{
    return medmActiveBackend->message(status);
}

void medmPVPoll(double timeout)
{
    medmActiveBackend->poll(timeout);
}

void medmPVTaskGetInfo(int *channelCount, int *channelConnected,
                       int *pvEventCount)
{
    medmActiveBackend->taskGetInfo(channelCount, channelConnected,
                                   pvEventCount);
}

void medmPVRetryConnections(void)
{
    medmActiveBackend->retryConnections();
}

Record *medmAllocateRecordDynamicArrays(char *name,
                                        void (*updateValueCb)(XtPointer),
                                        void (*updateGraphicalInfoCb)(XtPointer),
                                        XtPointer clientData)
{
    return medmActiveBackend->allocateRecordDynamicArrays(
        name, updateValueCb, updateGraphicalInfoCb, clientData);
}

Record *medmAllocateRecord(char *name, void (*updateValueCb)(XtPointer),
                           void (*updateGraphicalInfoCb)(XtPointer),
                           XtPointer clientData)
{
    return medmActiveBackend->allocateRecord(name, updateValueCb,
                                             updateGraphicalInfoCb,
                                             clientData);
}

Record **medmAllocateDynamicRecords(DlDynamicAttribute *attr,
                                    void (*updateValueCb)(XtPointer),
                                    void (*updateGraphicalInfoCb)(XtPointer),
                                    XtPointer clientData)
{
    return medmActiveBackend->allocateDynamicRecords(
        attr, updateValueCb, updateGraphicalInfoCb, clientData);
}

void medmDestroyRecord(Record *pr)
{
    medmActiveBackend->destroyRecord(pr);
}

void medmRecordAddUpdateValueCb(Record *pr, void (*updateValueCb)(XtPointer))
{
    medmActiveBackend->recordAddUpdateValueCb(pr, updateValueCb);
}

void medmRecordAddGraphicalInfoCb(Record *pr,
                                  void (*updateGraphicalInfoCb)(XtPointer))
{
    medmActiveBackend->recordAddGraphicalInfoCb(pr, updateGraphicalInfoCb);
}

void medmSendDouble(Record *pr, double data)
{
    medmActiveBackend->sendDouble(pr, data);
}

void medmSendLong(Record *pr, long data)
{
    medmActiveBackend->sendLong(pr, data);
}

void medmSendString(Record *pr, char *data)
{
    medmActiveBackend->sendString(pr, data);
}

void medmSendCharacterArray(Record *pr, char *data, unsigned long size)
{
    medmActiveBackend->sendCharacterArray(pr, data, size);
}

int medmCollectElementPvRecords(DlElement *el, Record **out, int maxOut)
{
    return medmActiveBackend->collectElementPvRecords(el, out, maxOut);
}

void medmShowPvInfoDialog(DisplayInfo *di, DlElement *el)
{
    medmActiveBackend->showPvInfoDialog(di, el);
}

void popupPvInfo(DisplayInfo *displayInfo)
{
    medmActiveBackend->popupPvInfo(displayInfo);
}

void medmPvInfoHideWindow(void)
{
    medmActiveBackend->hidePvInfoWindow();
}
