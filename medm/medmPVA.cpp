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
 * PVA (pvxs) backend for MEDM.
 *
 * Value and metadata updates are driven only by PVXS monitor subscriptions.
 * MEDM's three PV types (NTScalar, NTScalarArray, NTEnum) are decoded into
 * the existing backend-neutral Record layout so the widgets and plots keep
 * using the same code paths as the Channel Access backend.
 *
 * pvxs callbacks run on PVXS worker threads.  All Record/widget mutation is
 * marshalled to the GLib main context; pvxs Values are converted to plain
 * snapshots on the worker thread before being queued.
 */

#include <algorithm>
#include <cerrno>
#include <cstdarg>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include <epicsTypes.h>
#include <epicsTime.h>
#include <alarm.h>

#include <pvxs/client.h>
#include <pvxs/data.h>
#include <pvxs/nt.h>
#include <pvxs/sharedArray.h>

#include "medm.h"
#include "medmPVBackend.h"

namespace {

const char *const PVA_NOT_AVAILABLE = "Not available";

/* ------------------------------------------------------------------ */
/* Worker-thread -> main-thread event queue                           */
/* ------------------------------------------------------------------ */

struct PVAChannel;

struct PVAData {
    int dataType = DBF_STRING;
    int elementCount = 0;
    double value = 0.0;
    std::vector<unsigned char> arrayData;

    double lopr = 0.0;
    double hopr = 0.0;
    int precision = 0;

    bool hasAlarm = false;
    short status = 0;
    short severity = 0;

    bool hasTime = false;
    TS_STAMP time = {0, 0};

    bool hasDescriptor = false;
    std::string descriptor;

    bool isEnum = false;
    int enumCount = 0;
    char stateStrings[MEDM_PV_MAX_STATES][MAX_STRING_SIZE];

    unsigned char valueTypeCode = 0;
    bool isArray = false;
    std::string valueString;

    PVAData() { memset(stateStrings, 0, sizeof(stateStrings)); }
};

enum class PVAEventKind {
    Connected,
    Disconnected,
    Data,
    Error
};

struct PVAEvent {
    PVAEventKind kind = PVAEventKind::Error;
    std::shared_ptr<PVAChannel> ch;
    std::string text;
    PVAData data;
};

struct PVAChannel {
    int id = -1;
    Record *pr = nullptr;
    std::string name;
    std::shared_ptr<pvxs::client::Subscription> sub;
    std::atomic<bool> deleted{false};

    /* Main-thread fields */
    bool connected = false;
    bool metadataPending = false;
    bool metadataSeen = false;
    bool unsupportedWarned = false;
    std::string peerName;
    std::string description;
    bool descriptionValid = false;
    std::string valueString;
    unsigned char *arrayData = nullptr;
    size_t arrayCapacity = 0;
    char stateStrings[MEDM_PV_MAX_STATES][MAX_STRING_SIZE];
    pvxs::TypeCode valueType;
    bool isEnum = false;
    int enumCount = 0;

    PVAChannel() { memset(stateStrings, 0, sizeof(stateStrings)); }
    ~PVAChannel()
    {
        if(arrayData) free(arrayData);
    }
};

struct PVAPutValue {
    enum Kind { Double, Long, String, CharArray } kind = Double;
    double d = 0.0;
    long l = 0;
    std::string str;
    std::vector<unsigned char> bytes;
    int enumIndex = 0;
    bool isEnum = false;
    std::string pvName;
    std::string opName;
};

struct PendingPut {
    std::shared_ptr<pvxs::client::Operation> op;
    std::shared_ptr<std::atomic<bool> > done;
};

/* Main-thread ownership for these containers; worker callbacks only touch
   the mutex-protected event queue and atomics. */
std::unique_ptr<pvxs::client::Context> gContext;
std::map<int, std::shared_ptr<PVAChannel> > gChannels;
int gNextChannelId = 1;
std::deque<std::unique_ptr<PVAEvent> > gEventQueue;
std::mutex gQueueMutex;
std::atomic<bool> gDrainScheduled(false);
std::atomic<int> gChannelCount(0);
std::atomic<int> gChannelConnected(0);
std::atomic<int> gEventCount(0);
std::vector<PendingPut> gPendingPuts;

/* Forward declarations */
static gboolean pvaDrainMain(gpointer unused);
static void pvaApplyEvent(PVAEvent &ev);
static void pvaApplyData(PVAChannel *ch, PVAData &data);
static void pvaApplyConnected(PVAChannel *ch, const std::string &peerName);
static void pvaApplyDisconnected(PVAChannel *ch);
static bool pvaDecodeUpdate(const pvxs::Value &val, PVAData &out,
                            std::string &error);
static void pvaOnSubscriptionEvent(std::weak_ptr<PVAChannel> weak,
                                   pvxs::client::Subscription &sub);
static void pvaPurgePuts(void);
static void pvaPostMessage(int priority, const char *fmt, ...);

/* ------------------------------------------------------------------ */
/* Small helpers                                                      */
/* ------------------------------------------------------------------ */

static bool pvaStartsWith(const std::string &s, const char *prefix)
{
    size_t n = strlen(prefix);
    return s.size() >= n && s.compare(0, n, prefix) == 0;
}

static void pvaPostMessage(int priority, const char *fmt, ...)
{
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    buf[sizeof(buf) - 1] = '\0';
    medmPostMsg(priority, (char *)"%s", buf);
}

static std::shared_ptr<PVAChannel> pvaFindChannelById(int id)
{
    auto it = gChannels.find(id);
    if(it == gChannels.end()) return std::shared_ptr<PVAChannel>();
    return it->second;
}

static std::shared_ptr<PVAChannel> pvaFindChannelForRecord(Record *pr)
{
    if(!pr || pr->pvId < 0) return std::shared_ptr<PVAChannel>();
    return pvaFindChannelById(pr->pvId);
}

static void pvaQueueEvent(std::unique_ptr<PVAEvent> ev)
{
    bool schedule = false;
    {
        std::lock_guard<std::mutex> lock(gQueueMutex);
        gEventQueue.push_back(std::move(ev));
        if(!gDrainScheduled.exchange(true)) {
            schedule = true;
        }
    }
    if(schedule) {
        /* Attach an idle source rather than g_main_context_invoke(): the
           latter may run the callback directly in the calling (pvxs worker)
           thread if the main context is not currently acquired.  pvxs
           callbacks must never run Record/widget code off the main thread. */
        GSource *source = g_idle_source_new();
        g_source_set_callback(source, pvaDrainMain, NULL, NULL);
        g_source_attach(source, g_main_context_default());
        g_source_unref(source);
    }
}

static std::string pvaNumString(double v)
{
    char buf[64];
    snprintf(buf, sizeof(buf), "%g", v);
    return std::string(buf);
}

static std::string pvaIntString(long long v)
{
    char buf[64];
    snprintf(buf, sizeof(buf), "%lld", v);
    return std::string(buf);
}

static std::string pvaUIntString(unsigned long long v)
{
    char buf[64];
    snprintf(buf, sizeof(buf), "%llu", v);
    return std::string(buf);
}

static void pvaSetNumericValueString(PVAData &out)
{
    switch(out.dataType) {
    case DBF_INT:
    case DBF_LONG:
    case DBF_CHAR:
        out.valueString = pvaIntString((long long)out.value);
        break;
    case DBF_FLOAT:
    case DBF_DOUBLE:
        out.valueString = pvaNumString(out.value);
        break;
    default:
        break;
    }
}

/* Read a pvxs numeric scalar as double without relying on implicit casts
   from every integer width. */
static bool pvaValueToDouble(const pvxs::Value &v, double &out)
{
    if(!v.valid()) return false;
    switch(v.type().code) {
    case pvxs::TypeCode::Bool: {
        bool x = false;
        if(v.as(x)) { out = x ? 1.0 : 0.0; return true; }
        break;
    }
    case pvxs::TypeCode::Int8: {
        int8_t x = 0;
        if(v.as(x)) { out = (double)x; return true; }
        break;
    }
    case pvxs::TypeCode::Int16: {
        int16_t x = 0;
        if(v.as(x)) { out = (double)x; return true; }
        break;
    }
    case pvxs::TypeCode::Int32: {
        int32_t x = 0;
        if(v.as(x)) { out = (double)x; return true; }
        break;
    }
    case pvxs::TypeCode::Int64: {
        int64_t x = 0;
        if(v.as(x)) { out = (double)x; return true; }
        break;
    }
    case pvxs::TypeCode::UInt8: {
        uint8_t x = 0;
        if(v.as(x)) { out = (double)x; return true; }
        break;
    }
    case pvxs::TypeCode::UInt16: {
        uint16_t x = 0;
        if(v.as(x)) { out = (double)x; return true; }
        break;
    }
    case pvxs::TypeCode::UInt32: {
        uint32_t x = 0;
        if(v.as(x)) { out = (double)x; return true; }
        break;
    }
    case pvxs::TypeCode::UInt64: {
        uint64_t x = 0;
        if(v.as(x)) { out = (double)x; return true; }
        break;
    }
    case pvxs::TypeCode::Float32: {
        float x = 0;
        if(v.as(x)) { out = (double)x; return true; }
        break;
    }
    case pvxs::TypeCode::Float64: {
        double x = 0;
        if(v.as(x)) { out = x; return true; }
        break;
    }
    default:
        break;
    }
    return false;
}

static bool pvaValueToInt64(const pvxs::Value &v, int64_t &out)
{
    if(!v.valid()) return false;
    switch(v.type().code) {
    case pvxs::TypeCode::Bool: {
        bool x = false;
        if(v.as(x)) { out = x ? 1 : 0; return true; }
        break;
    }
    case pvxs::TypeCode::Int8: {
        int8_t x = 0;
        if(v.as(x)) { out = x; return true; }
        break;
    }
    case pvxs::TypeCode::Int16: {
        int16_t x = 0;
        if(v.as(x)) { out = x; return true; }
        break;
    }
    case pvxs::TypeCode::Int32: {
        int32_t x = 0;
        if(v.as(x)) { out = x; return true; }
        break;
    }
    case pvxs::TypeCode::Int64: {
        int64_t x = 0;
        if(v.as(x)) { out = x; return true; }
        break;
    }
    case pvxs::TypeCode::UInt8: {
        uint8_t x = 0;
        if(v.as(x)) { out = (int64_t)x; return true; }
        break;
    }
    case pvxs::TypeCode::UInt16: {
        uint16_t x = 0;
        if(v.as(x)) { out = (int64_t)x; return true; }
        break;
    }
    case pvxs::TypeCode::UInt32: {
        uint32_t x = 0;
        if(v.as(x)) { out = (int64_t)x; return true; }
        break;
    }
    case pvxs::TypeCode::UInt64: {
        uint64_t x = 0;
        if(v.as(x)) { out = (int64_t)x; return true; }
        break;
    }
    case pvxs::TypeCode::Float32: {
        float x = 0;
        if(v.as(x)) { out = (int64_t)x; return true; }
        break;
    }
    case pvxs::TypeCode::Float64: {
        double x = 0;
        if(v.as(x)) { out = (int64_t)x; return true; }
        break;
    }
    default:
        break;
    }
    return false;
}

static bool pvaValueToInt32(const pvxs::Value &v, int32_t &out)
{
    int64_t x = 0;
    if(!pvaValueToInt64(v, x)) return false;
    out = (int32_t)x;
    return true;
}

static void pvaCopyString(char *dst, size_t dstSize, const std::string &src)
{
    if(dstSize == 0) return;
    size_t n = src.size();
    if(n >= dstSize) n = dstSize - 1;
    memcpy(dst, src.data(), n);
    dst[n] = '\0';
}

/* ------------------------------------------------------------------ */
/* Decoding pvxs Values                                               */
/* ------------------------------------------------------------------ */

static void pvaSetScalarNumeric(PVAData &out, int dataType, double value,
                                const void *elem, size_t elemSize)
{
    out.dataType = dataType;
    out.elementCount = 1;
    out.value = value;
    out.arrayData.assign(static_cast<const unsigned char *>(elem),
                         static_cast<const unsigned char *>(elem) + elemSize);
    pvaSetNumericValueString(out);
}

template<typename Native, typename Target>
static void pvaDecodeNumericArray(PVAData &out, const pvxs::Value &vf,
                                  int dataType, int targetElementSize)
{
    pvxs::shared_array<const Native> arr;
    if(!vf.as(arr)) {
        out.dataType = dataType;
        out.elementCount = 0;
        out.value = 0.0;
        out.arrayData.clear();
        out.valueString.clear();
        return;
    }
    const int count = static_cast<int>(arr.size());
    out.dataType = dataType;
    out.elementCount = count;
    out.value = 0.0;
    out.arrayData.resize(static_cast<size_t>(count) *
                         static_cast<size_t>(targetElementSize));
    if(count > 0) {
        Target *dst = reinterpret_cast<Target *>(out.arrayData.data());
        for(int i = 0; i < count; ++i) {
            dst[i] = static_cast<Target>(arr[static_cast<size_t>(i)]);
        }
        out.value = static_cast<double>(arr[0]);
    }
    if(dataType == DBF_CHAR) {
        if(count > 0) {
            size_t n = static_cast<size_t>(count);
            if(n > MAX_STRING_SIZE - 1) n = MAX_STRING_SIZE - 1;
            out.valueString.assign(reinterpret_cast<const char *>(out.arrayData.data()), n);
            size_t nul = out.valueString.find('\0');
            if(nul != std::string::npos) out.valueString.resize(nul);
        } else {
            out.valueString.clear();
        }
    } else {
        pvaSetNumericValueString(out);
    }
}

template<typename Native>
static bool pvaDecodeScalarTyped(const pvxs::Value &vf, Native &val)
{
    return vf.as(val);
}

static void pvaDecodeScalarFromDouble(PVAData &out, int dataType, double value,
                                      const void *elem, size_t elemSize)
{
    pvaSetScalarNumeric(out, dataType, value, elem, elemSize);
}

static bool pvaDecodeValue(const pvxs::Value &vf, PVAData &out)
{
    if(!vf.valid()) return false;

    const bool structValue = (vf.type().kind() == pvxs::Kind::Compound);
    const bool indexValid = vf["index"].valid();
    const bool choicesValid = vf["choices"].valid();
    const bool isEnum = structValue && indexValid && choicesValid;

    out.isEnum = isEnum;
    out.isArray = vf.type().isarray();
    out.valueTypeCode = static_cast<unsigned char>(vf.type().code);

    if(isEnum) {
        int32_t index = 0;
        if(!vf["index"].as(index)) index = 0;
        out.dataType = DBF_ENUM;
        out.elementCount = 1;
        out.value = static_cast<double>(index);

        uint16_t uv = static_cast<uint16_t>(index < 0 ? 0 : index);
        out.arrayData.resize(sizeof(uint16_t));
        memcpy(out.arrayData.data(), &uv, sizeof(uv));

        const pvxs::Value choices = vf["choices"];
        pvxs::shared_array<const std::string> carr;
        int n = 0;
        if(choices.valid() && choices.as(carr)) {
            n = static_cast<int>(carr.size());
        }
        if(n > MEDM_PV_MAX_STATES) n = MEDM_PV_MAX_STATES;
        out.enumCount = n;
        memset(out.stateStrings, 0, sizeof(out.stateStrings));
        for(int i = 0; i < n; ++i) {
            pvaCopyString(out.stateStrings[i], MAX_STRING_SIZE,
                          carr[static_cast<size_t>(i)]);
        }
        out.hopr = (n > 0) ? static_cast<double>(n - 1) : -1.0;
        out.lopr = 0.0;
        out.precision = 0;
        if(index >= 0 && index < n) {
            out.valueString = out.stateStrings[index];
        } else {
            out.valueString = pvaIntString(index);
        }
        return true;
    }

    if(out.isArray) {
        const auto base = vf.type().scalarOf();
        switch(base.code) {
        case pvxs::TypeCode::Bool:
            pvaDecodeNumericArray<bool, int16_t>(out, vf, DBF_INT, sizeof(int16_t));
            break;
        case pvxs::TypeCode::Int8:
            pvaDecodeNumericArray<int8_t, int16_t>(out, vf, DBF_INT, sizeof(int16_t));
            break;
        case pvxs::TypeCode::Int16:
            pvaDecodeNumericArray<int16_t, int16_t>(out, vf, DBF_INT, sizeof(int16_t));
            break;
        case pvxs::TypeCode::Int32:
            pvaDecodeNumericArray<int32_t, int32_t>(out, vf, DBF_LONG, sizeof(int32_t));
            break;
        case pvxs::TypeCode::Int64:
            pvaDecodeNumericArray<int64_t, double>(out, vf, DBF_DOUBLE, sizeof(double));
            break;
        case pvxs::TypeCode::UInt8:
            pvaDecodeNumericArray<uint8_t, uint8_t>(out, vf, DBF_CHAR, sizeof(uint8_t));
            break;
        case pvxs::TypeCode::UInt16:
            pvaDecodeNumericArray<uint16_t, int32_t>(out, vf, DBF_LONG, sizeof(int32_t));
            break;
        case pvxs::TypeCode::UInt32:
            pvaDecodeNumericArray<uint32_t, double>(out, vf, DBF_DOUBLE, sizeof(double));
            break;
        case pvxs::TypeCode::UInt64:
            pvaDecodeNumericArray<uint64_t, double>(out, vf, DBF_DOUBLE, sizeof(double));
            break;
        case pvxs::TypeCode::Float32:
            pvaDecodeNumericArray<float, float>(out, vf, DBF_FLOAT, sizeof(float));
            break;
        case pvxs::TypeCode::Float64:
            pvaDecodeNumericArray<double, double>(out, vf, DBF_DOUBLE, sizeof(double));
            break;
        case pvxs::TypeCode::String: {
            pvxs::shared_array<const std::string> arr;
            if(!vf.as(arr)) return false;
            const int count = static_cast<int>(arr.size());
            out.dataType = DBF_STRING;
            out.elementCount = count;
            out.value = 0.0;
            out.arrayData.assign(static_cast<size_t>(count) * MAX_STRING_SIZE, 0);
            for(int i = 0; i < count; ++i) {
                char *dst = reinterpret_cast<char *>(out.arrayData.data()) +
                            static_cast<size_t>(i) * MAX_STRING_SIZE;
                pvaCopyString(dst, MAX_STRING_SIZE, arr[static_cast<size_t>(i)]);
            }
            out.valueString = count > 0 ? arr[0] : std::string();
            break;
        }
        default:
            return false;
        }
        return true;
    }

    switch(vf.type().code) {
    case pvxs::TypeCode::Bool: {
        bool x = false;
        if(!pvaDecodeScalarTyped(vf, x)) return false;
        int16_t v = x ? 1 : 0;
        pvaDecodeScalarFromDouble(out, DBF_INT, x ? 1.0 : 0.0, &v, sizeof(v));
        out.valueString = x ? "1" : "0";
        break;
    }
    case pvxs::TypeCode::Int8: {
        int8_t x = 0;
        if(!pvaDecodeScalarTyped(vf, x)) return false;
        int16_t v = x;
        pvaDecodeScalarFromDouble(out, DBF_INT, (double)x, &v, sizeof(v));
        out.valueString = pvaIntString(x);
        break;
    }
    case pvxs::TypeCode::Int16: {
        int16_t x = 0;
        if(!pvaDecodeScalarTyped(vf, x)) return false;
        pvaDecodeScalarFromDouble(out, DBF_INT, (double)x, &x, sizeof(x));
        out.valueString = pvaIntString(x);
        break;
    }
    case pvxs::TypeCode::Int32: {
        int32_t x = 0;
        if(!pvaDecodeScalarTyped(vf, x)) return false;
        pvaDecodeScalarFromDouble(out, DBF_LONG, (double)x, &x, sizeof(x));
        out.valueString = pvaIntString(x);
        break;
    }
    case pvxs::TypeCode::Int64: {
        int64_t x = 0;
        if(!pvaDecodeScalarTyped(vf, x)) return false;
        double d = static_cast<double>(x);
        pvaDecodeScalarFromDouble(out, DBF_DOUBLE, d, &d, sizeof(d));
        out.valueString = pvaIntString(x);
        break;
    }
    case pvxs::TypeCode::UInt8: {
        uint8_t x = 0;
        if(!pvaDecodeScalarTyped(vf, x)) return false;
        pvaDecodeScalarFromDouble(out, DBF_CHAR, (double)x, &x, sizeof(x));
        out.valueString = pvaUIntString(x);
        break;
    }
    case pvxs::TypeCode::UInt16: {
        uint16_t x = 0;
        if(!pvaDecodeScalarTyped(vf, x)) return false;
        int32_t v = x;
        pvaDecodeScalarFromDouble(out, DBF_LONG, (double)x, &v, sizeof(v));
        out.valueString = pvaUIntString(x);
        break;
    }
    case pvxs::TypeCode::UInt32: {
        uint32_t x = 0;
        if(!pvaDecodeScalarTyped(vf, x)) return false;
        double d = static_cast<double>(x);
        pvaDecodeScalarFromDouble(out, DBF_DOUBLE, d, &d, sizeof(d));
        out.valueString = pvaUIntString(x);
        break;
    }
    case pvxs::TypeCode::UInt64: {
        uint64_t x = 0;
        if(!pvaDecodeScalarTyped(vf, x)) return false;
        double d = static_cast<double>(x);
        pvaDecodeScalarFromDouble(out, DBF_DOUBLE, d, &d, sizeof(d));
        out.valueString = pvaUIntString(x);
        break;
    }
    case pvxs::TypeCode::Float32: {
        float x = 0;
        if(!pvaDecodeScalarTyped(vf, x)) return false;
        pvaDecodeScalarFromDouble(out, DBF_FLOAT, (double)x, &x, sizeof(x));
        out.valueString = pvaNumString((double)x);
        break;
    }
    case pvxs::TypeCode::Float64: {
        double x = 0;
        if(!pvaDecodeScalarTyped(vf, x)) return false;
        pvaDecodeScalarFromDouble(out, DBF_DOUBLE, x, &x, sizeof(x));
        out.valueString = pvaNumString(x);
        break;
    }
    case pvxs::TypeCode::String: {
        std::string s;
        if(!vf.as(s)) return false;
        out.dataType = DBF_STRING;
        out.elementCount = 1;
        out.value = 0.0;
        out.arrayData.assign(s.begin(), s.end());
        out.arrayData.push_back('\0');
        out.valueString = s;
        break;
    }
    default:
        return false;
    }
    return true;
}

static void pvaDecodeMetadata(const pvxs::Value &val, PVAData &out)
{
    /* descriptor / display.description */
    {
        const pvxs::Value desc = val["descriptor"];
        if(desc.valid() && desc.type() == pvxs::TypeCode::String) {
            std::string s;
            if(desc.as(s)) {
                out.hasDescriptor = true;
                out.descriptor = s;
            }
        }
    }

    const pvxs::Value disp = val["display"];
    if(disp.valid()) {
        if(!out.hasDescriptor) {
            const pvxs::Value ddesc = disp["description"];
            if(ddesc.valid() && ddesc.type() == pvxs::TypeCode::String) {
                std::string s;
                if(ddesc.as(s)) {
                    out.hasDescriptor = true;
                    out.descriptor = s;
                }
            }
        }
        if(!out.isEnum && out.dataType != DBF_STRING) {
            double lo = 0.0, hi = 0.0;
            if(pvaValueToDouble(disp["limitLow"], lo) &&
               pvaValueToDouble(disp["limitHigh"], hi)) {
                out.lopr = lo;
                out.hopr = hi;
                int32_t prec = 0;
                if(!pvaValueToInt32(disp["precision"], prec)) prec = 0;
                out.precision = static_cast<int>(prec);
            }
        }
    }

    const pvxs::Value alarm = val["alarm"];
    if(alarm.valid()) {
        int32_t sev = 0, stat = 0;
        bool okSev = pvaValueToInt32(alarm["severity"], sev);
        bool okStat = pvaValueToInt32(alarm["status"], stat);
        if(okSev || okStat) {
            out.hasAlarm = true;
            if(okSev) out.severity = static_cast<short>(sev);
            if(okStat) out.status = static_cast<short>(stat);
        }
    }

    const pvxs::Value ts = val["timeStamp"];
    if(ts.valid()) {
        int64_t sec = 0;
        int32_t ns = 0;
        bool okSec = pvaValueToInt64(ts["secondsPastEpoch"], sec);
        bool okNs = pvaValueToInt32(ts["nanoseconds"], ns);
        if(okSec) {
            int64_t epicsSec = sec - static_cast<int64_t>(POSIX_TIME_AT_EPICS_EPOCH);
            if(epicsSec < 0) epicsSec = 0;
            if(epicsSec > 0xffffffffLL) epicsSec = 0xffffffffLL;
            out.time.secPastEpoch = static_cast<epicsUInt32>(epicsSec);
            if(okNs) {
                if(ns < 0) ns = 0;
                if(ns > 999999999) ns = 999999999;
                out.time.nsec = static_cast<epicsUInt32>(ns);
            } else {
                out.time.nsec = 0;
            }
            out.hasTime = true;
        }
    }
}

static bool pvaDecodeUpdate(const pvxs::Value &val, PVAData &out,
                            std::string &error)
{
    if(!val.valid()) {
        error = "Invalid (empty) PV value";
        return false;
    }
    const std::string &id = val.id();
    const pvxs::Value vf = val["value"];
    if(!vf.valid()) {
        error = "PV structure has no value field";
        return false;
    }
    const bool known = pvaStartsWith(id, "epics:nt/NTScalar:") ||
                       pvaStartsWith(id, "epics:nt/NTScalarArray:") ||
                       pvaStartsWith(id, "epics:nt/NTEnum:");
    if(!known) {
        /* Accept compatible structures by inspecting their value field. */
        const bool looksEnum = vf.type().kind() == pvxs::Kind::Compound &&
                               vf["index"].valid() && vf["choices"].valid();
        const bool looksScalar = vf.type().kind() != pvxs::Kind::Compound;
        if(!looksEnum && !looksScalar) {
            error = "Unsupported PV structure type: " + id;
            return false;
        }
    }
    PVAData tmp;
    if(!pvaDecodeValue(vf, tmp)) {
        error = "Unable to decode PV value field";
        return false;
    }
    pvaDecodeMetadata(val, tmp);
    out = std::move(tmp);
    return true;
}

/* ------------------------------------------------------------------ */
/* Applying updates on the GTK/GLib main thread                       */
/* ------------------------------------------------------------------ */

static void pvaApplyData(PVAChannel *ch, PVAData &data)
{
    if(!ch) return;
    Record *pr = ch->pr;
    if(!pr || ch->deleted.load()) return;

    if(!pr->connected) {
        /* Fallback if a value arrives before/without a Connected event. */
        pr->connected = True;
        pr->readAccess = True;
        pr->writeAccess = True;
        ch->connected = true;
        gChannelConnected.fetch_add(1);
        ch->metadataPending = !ch->metadataSeen;
        if(pr->updateValueCb) pr->updateValueCb((XtPointer)pr);
    }

    bool statusChanged = False;
    bool severityChanged = False;
    bool zeroAndNoneZeroTransition = False;

    /* Replace the array/value storage.  Keep at least one byte allocated so
       Record.array is non-NULL, matching the CA backend's buffer lifetime. */
    const size_t need = data.arrayData.size();
    const size_t alloc = need ? need : 1;
    if(alloc > ch->arrayCapacity) {
        unsigned char *nb = (unsigned char *)malloc(alloc);
        if(!nb) {
            pvaPostMessage(1, "medmPVA: Memory allocation error for %s",
                           pr->name ? pr->name : "Unknown");
            return;
        }
        if(ch->arrayData) free(ch->arrayData);
        ch->arrayData = nb;
        ch->arrayCapacity = alloc;
    }
    if(need) {
        memcpy(ch->arrayData, data.arrayData.data(), need);
    } else {
        ch->arrayData[0] = 0;
    }
    pr->array = (XtPointer)ch->arrayData;

    const double oldValue = pr->value;
    if(((data.value == 0.0) && (oldValue != 0.0)) ||
       ((data.value != 0.0) && (oldValue == 0.0))) {
        zeroAndNoneZeroTransition = True;
    }

    pr->dataType = static_cast<short>(data.dataType);
    pr->elementCount = data.elementCount;
    pr->currentCount = data.elementCount;
    pr->value = data.value;
    if(data.hasTime) pr->time = data.time;
    if(data.hasAlarm) {
        if(pr->status != data.status) {
            pr->status = data.status;
            statusChanged = True;
        }
        if(pr->severity != data.severity) {
            pr->severity = data.severity;
            severityChanged = True;
        }
    }

    ch->valueString = data.valueString;
    ch->valueType = pvxs::TypeCode(data.valueTypeCode);
    ch->isEnum = data.isEnum;
    ch->enumCount = data.enumCount;
    if(data.hasDescriptor) {
        ch->description = data.descriptor;
        ch->descriptionValid = true;
    }

    if(ch->metadataPending) {
        pr->hopr = data.hopr;
        pr->lopr = data.lopr;
        short prec = static_cast<short>(data.precision);
        if(prec < 0) {
            pvaPostMessage(0, "medmPVA: pv = \"%s\" precision = %d",
                           pr->name ? pr->name : "", prec);
            prec = 0;
        } else if(prec > 17) {
            pvaPostMessage(1, "medmPVA: pv = \"%s\" precision = %d",
                           pr->name ? pr->name : "", prec);
            prec = 17;
        }
        pr->precision = prec;

        for(int i = 0; i < MEDM_PV_MAX_STATES; ++i) {
            pr->stateStrings[i] = NULL;
        }
        if(data.isEnum) {
            int n = data.enumCount;
            if(n > MEDM_PV_MAX_STATES) n = MEDM_PV_MAX_STATES;
            for(int i = 0; i < n; ++i) {
                pvaCopyString(ch->stateStrings[i], MAX_STRING_SIZE,
                              data.stateStrings[i]);
                pr->stateStrings[i] = ch->stateStrings[i];
            }
        }
        ch->metadataPending = false;
        ch->metadataSeen = true;

        /* Mirrors CA's CTRL get callback: graphical info first, with a
           fallback to the value callback when no graphical cb is set. */
        if(pr->updateGraphicalInfoCb) {
            pr->updateGraphicalInfoCb((XtPointer)pr);
        } else if(pr->updateValueCb) {
            pr->updateValueCb((XtPointer)pr);
        }
    }

    /* Mirrors CA's time/value monitor callback selection. */
    if(pr->updateValueCb) {
        if(pr->monitorValueChanged) {
            pr->updateValueCb((XtPointer)pr);
        } else if(pr->monitorStatusChanged && statusChanged) {
            pr->updateValueCb((XtPointer)pr);
        } else if(pr->monitorSeverityChanged && severityChanged) {
            pr->updateValueCb((XtPointer)pr);
        } else if(pr->monitorZeroAndNoneZeroTransition &&
                  zeroAndNoneZeroTransition) {
            pr->updateValueCb((XtPointer)pr);
        }
    }
}

static void pvaApplyConnected(PVAChannel *ch, const std::string &peerName)
{
    if(!ch) return;
    Record *pr = ch->pr;
    if(!pr || ch->deleted.load()) return;

    ch->peerName = peerName;
    if(ch->connected) return;

    ch->connected = true;
    gChannelConnected.fetch_add(1);
    pr->connected = True;
    pr->readAccess = True;
    /* PVA has no access-rights metadata; optimistically permit writes and
       report access errors from put() callbacks. */
    pr->writeAccess = True;
    if(!ch->metadataSeen) ch->metadataPending = true;
    if(pr->updateValueCb) pr->updateValueCb((XtPointer)pr);
}

static void pvaApplyDisconnected(PVAChannel *ch)
{
    if(!ch) return;
    Record *pr = ch->pr;
    if(!pr || ch->deleted.load()) return;
    if(!ch->connected && !pr->connected) return;

    if(ch->connected) {
        ch->connected = false;
        gChannelConnected.fetch_sub(1);
    }
    if(pr->connected) {
        pr->connected = False;
        if(pr->updateValueCb) pr->updateValueCb((XtPointer)pr);
    }
}

static void pvaApplyEvent(PVAEvent &ev)
{
    if(ev.kind == PVAEventKind::Error && !ev.ch) {
        pvaPostMessage(1, "%s", ev.text.c_str());
        return;
    }
    if(!ev.ch) return;
    if(ev.ch->deleted.load()) return;

    ++gEventCount;

    switch(ev.kind) {
    case PVAEventKind::Connected:
        pvaApplyConnected(ev.ch.get(), ev.text);
        break;
    case PVAEventKind::Disconnected:
        pvaApplyDisconnected(ev.ch.get());
        break;
    case PVAEventKind::Data:
        pvaApplyData(ev.ch.get(), ev.data);
        break;
    case PVAEventKind::Error:
        pvaPostMessage(1, "%s", ev.text.c_str());
        break;
    }
}

static gboolean pvaDrainMain(gpointer unused)
{
    (void)unused;
    for(;;) {
        std::deque<std::unique_ptr<PVAEvent> > events;
        {
            std::lock_guard<std::mutex> lock(gQueueMutex);
            events.swap(gEventQueue);
            gDrainScheduled.store(false);
            if(events.empty()) {
                return G_SOURCE_REMOVE;
            }
        }
        for(auto &ev : events) {
            if(ev) pvaApplyEvent(*ev);
        }
        pvaPurgePuts();
    }
}

/* ------------------------------------------------------------------ */
/* pvxs callback (PVXS worker thread)                                 */
/* ------------------------------------------------------------------ */

static void pvaOnSubscriptionEvent(std::weak_ptr<PVAChannel> weak,
                                   pvxs::client::Subscription &sub)
{
    std::shared_ptr<PVAChannel> ch = weak.lock();
    if(!ch || ch->deleted.load()) return;

    for(;;) {
        try {
            pvxs::Value update = sub.pop();
            if(!update) break;
            std::unique_ptr<PVAEvent> ev(new PVAEvent());
            ev->kind = PVAEventKind::Data;
            ev->ch = ch;
            std::string decodeError;
            if(!pvaDecodeUpdate(update, ev->data, decodeError)) {
                ev->kind = PVAEventKind::Error;
                ev->text = ch->name + ": " + decodeError;
            }
            pvaQueueEvent(std::move(ev));
        } catch(const pvxs::client::Connected &con) {
            std::unique_ptr<PVAEvent> ev(new PVAEvent());
            ev->kind = PVAEventKind::Connected;
            ev->ch = ch;
            ev->text = con.peerName;
            pvaQueueEvent(std::move(ev));
        } catch(const pvxs::client::Finished &) {
            std::unique_ptr<PVAEvent> ev(new PVAEvent());
            ev->kind = PVAEventKind::Disconnected;
            ev->ch = ch;
            pvaQueueEvent(std::move(ev));
            break;
        } catch(const pvxs::client::Disconnect &) {
            std::unique_ptr<PVAEvent> ev(new PVAEvent());
            ev->kind = PVAEventKind::Disconnected;
            ev->ch = ch;
            pvaQueueEvent(std::move(ev));
        } catch(const pvxs::client::RemoteError &err) {
            std::unique_ptr<PVAEvent> ev(new PVAEvent());
            ev->kind = PVAEventKind::Error;
            ev->ch = ch;
            ev->text = ch->name + ": " + err.what();
            pvaQueueEvent(std::move(ev));
        } catch(const std::exception &err) {
            std::unique_ptr<PVAEvent> ev(new PVAEvent());
            ev->kind = PVAEventKind::Error;
            ev->ch = ch;
            ev->text = ch->name + ": " + err.what();
            pvaQueueEvent(std::move(ev));
            break;
        }
    }
}

/* ------------------------------------------------------------------ */
/* Writing values (pvxs put)                                          */
/* ------------------------------------------------------------------ */

static void pvaPurgePuts(void)
{
    for(size_t i = 0; i < gPendingPuts.size();) {
        if(!gPendingPuts[i].done || gPendingPuts[i].done->load()) {
            gPendingPuts.erase(gPendingPuts.begin() + static_cast<long>(i));
        } else {
            ++i;
        }
    }
}

static void pvaAssignScalarDouble(pvxs::Value &field, double v)
{
    switch(field.type().code) {
    case pvxs::TypeCode::Bool:
        field = (v != 0.0);
        break;
    case pvxs::TypeCode::Int8:
        field = static_cast<int8_t>(v);
        break;
    case pvxs::TypeCode::Int16:
        field = static_cast<int16_t>(v);
        break;
    case pvxs::TypeCode::Int32:
        field = static_cast<int32_t>(v);
        break;
    case pvxs::TypeCode::Int64:
        field = static_cast<int64_t>(v);
        break;
    case pvxs::TypeCode::UInt8:
        field = static_cast<uint8_t>(v);
        break;
    case pvxs::TypeCode::UInt16:
        field = static_cast<uint16_t>(v);
        break;
    case pvxs::TypeCode::UInt32:
        field = static_cast<uint32_t>(v);
        break;
    case pvxs::TypeCode::UInt64:
        field = static_cast<uint64_t>(v);
        break;
    case pvxs::TypeCode::Float32:
        field = static_cast<float>(v);
        break;
    case pvxs::TypeCode::Float64:
        field = v;
        break;
    case pvxs::TypeCode::String:
        field = pvaNumString(v);
        break;
    default:
        throw std::runtime_error("Unsupported scalar PV value type");
    }
}

static void pvaAssignScalarLong(pvxs::Value &field, long long v)
{
    switch(field.type().code) {
    case pvxs::TypeCode::Bool:
        field = (v != 0);
        break;
    case pvxs::TypeCode::Int8:
        field = static_cast<int8_t>(v);
        break;
    case pvxs::TypeCode::Int16:
        field = static_cast<int16_t>(v);
        break;
    case pvxs::TypeCode::Int32:
        field = static_cast<int32_t>(v);
        break;
    case pvxs::TypeCode::Int64:
        field = static_cast<int64_t>(v);
        break;
    case pvxs::TypeCode::UInt8:
        field = static_cast<uint8_t>(v);
        break;
    case pvxs::TypeCode::UInt16:
        field = static_cast<uint16_t>(v);
        break;
    case pvxs::TypeCode::UInt32:
        field = static_cast<uint32_t>(v);
        break;
    case pvxs::TypeCode::UInt64:
        field = static_cast<uint64_t>(v);
        break;
    case pvxs::TypeCode::Float32:
        field = static_cast<float>(v);
        break;
    case pvxs::TypeCode::Float64:
        field = static_cast<double>(v);
        break;
    case pvxs::TypeCode::String:
        field = pvaIntString(v);
        break;
    default:
        throw std::runtime_error("Unsupported scalar PV value type");
    }
}

static void pvaAssignScalarString(pvxs::Value &field, const std::string &s)
{
    switch(field.type().code) {
    case pvxs::TypeCode::String:
        field = s;
        break;
    case pvxs::TypeCode::Bool:
    case pvxs::TypeCode::Int8:
    case pvxs::TypeCode::Int16:
    case pvxs::TypeCode::Int32:
    case pvxs::TypeCode::Int64:
    case pvxs::TypeCode::UInt8:
    case pvxs::TypeCode::UInt16:
    case pvxs::TypeCode::UInt32:
    case pvxs::TypeCode::UInt64:
    case pvxs::TypeCode::Float32:
    case pvxs::TypeCode::Float64: {
        char *end = NULL;
        errno = 0;
        double v = strtod(s.c_str(), &end);
        if(end == s.c_str() || (end && *end != '\0')) {
            throw std::runtime_error("Unable to convert string to numeric PV type");
        }
        pvaAssignScalarDouble(field, v);
        break;
    }
    default:
        throw std::runtime_error("Unsupported PV value type for string put");
    }
}

template<typename T>
static void pvaSetOneElementArray(pvxs::Value &field, double v)
{
    pvxs::shared_array<T> arr(1);
    arr[0] = static_cast<T>(v);
    auto cf = arr.freeze();
    field = cf;
}

template<typename T>
static void pvaSetByteArray(pvxs::Value &field,
                            const std::vector<unsigned char> &bytes)
{
    pvxs::shared_array<T> arr(bytes.size());
    for(size_t i = 0; i < bytes.size(); ++i) {
        arr[i] = static_cast<T>(bytes[i]);
    }
    auto cf = arr.freeze();
    field = cf;
}

static void pvaAssignArrayDouble(pvxs::Value &field, double v)
{
    switch(field.type().scalarOf().code) {
    case pvxs::TypeCode::Bool: pvaSetOneElementArray<bool>(field, v); break;
    case pvxs::TypeCode::Int8: pvaSetOneElementArray<int8_t>(field, v); break;
    case pvxs::TypeCode::Int16: pvaSetOneElementArray<int16_t>(field, v); break;
    case pvxs::TypeCode::Int32: pvaSetOneElementArray<int32_t>(field, v); break;
    case pvxs::TypeCode::Int64: pvaSetOneElementArray<int64_t>(field, v); break;
    case pvxs::TypeCode::UInt8: pvaSetOneElementArray<uint8_t>(field, v); break;
    case pvxs::TypeCode::UInt16: pvaSetOneElementArray<uint16_t>(field, v); break;
    case pvxs::TypeCode::UInt32: pvaSetOneElementArray<uint32_t>(field, v); break;
    case pvxs::TypeCode::UInt64: pvaSetOneElementArray<uint64_t>(field, v); break;
    case pvxs::TypeCode::Float32: pvaSetOneElementArray<float>(field, v); break;
    case pvxs::TypeCode::Float64: pvaSetOneElementArray<double>(field, v); break;
    case pvxs::TypeCode::String: {
        pvxs::shared_array<std::string> arr(1);
        arr[0] = pvaNumString(v);
        auto cf = arr.freeze();
        field = cf;
        break;
    }
    default:
        throw std::runtime_error("Unsupported array PV value type");
    }
}

static void pvaAssignArrayLong(pvxs::Value &field, long long v)
{
    switch(field.type().scalarOf().code) {
    case pvxs::TypeCode::Bool: pvaSetOneElementArray<bool>(field, v != 0); break;
    case pvxs::TypeCode::Int8: pvaSetOneElementArray<int8_t>(field, (double)v); break;
    case pvxs::TypeCode::Int16: pvaSetOneElementArray<int16_t>(field, (double)v); break;
    case pvxs::TypeCode::Int32: pvaSetOneElementArray<int32_t>(field, (double)v); break;
    case pvxs::TypeCode::Int64: pvaSetOneElementArray<int64_t>(field, (double)v); break;
    case pvxs::TypeCode::UInt8: pvaSetOneElementArray<uint8_t>(field, (double)v); break;
    case pvxs::TypeCode::UInt16: pvaSetOneElementArray<uint16_t>(field, (double)v); break;
    case pvxs::TypeCode::UInt32: pvaSetOneElementArray<uint32_t>(field, (double)v); break;
    case pvxs::TypeCode::UInt64: pvaSetOneElementArray<uint64_t>(field, (double)v); break;
    case pvxs::TypeCode::Float32: pvaSetOneElementArray<float>(field, (double)v); break;
    case pvxs::TypeCode::Float64: pvaSetOneElementArray<double>(field, (double)v); break;
    case pvxs::TypeCode::String: {
        pvxs::shared_array<std::string> arr(1);
        arr[0] = pvaIntString(v);
        auto cf = arr.freeze();
        field = cf;
        break;
    }
    default:
        throw std::runtime_error("Unsupported array PV value type");
    }
}

static void pvaAssignArrayString(pvxs::Value &field, const std::string &s)
{
    if(field.type().scalarOf().code != pvxs::TypeCode::String) {
        char *end = NULL;
        double v = strtod(s.c_str(), &end);
        if(end == s.c_str() || (end && *end != '\0')) {
            throw std::runtime_error("Unable to convert string to numeric array PV");
        }
        pvaAssignArrayDouble(field, v);
        return;
    }
    pvxs::shared_array<std::string> arr(1);
    arr[0] = s;
    auto cf = arr.freeze();
    field = cf;
}

static void pvaAssignArrayBytes(pvxs::Value &field,
                                const std::vector<unsigned char> &bytes)
{
    switch(field.type().scalarOf().code) {
    case pvxs::TypeCode::Bool: pvaSetByteArray<bool>(field, bytes); break;
    case pvxs::TypeCode::Int8: pvaSetByteArray<int8_t>(field, bytes); break;
    case pvxs::TypeCode::Int16: pvaSetByteArray<int16_t>(field, bytes); break;
    case pvxs::TypeCode::Int32: pvaSetByteArray<int32_t>(field, bytes); break;
    case pvxs::TypeCode::Int64: pvaSetByteArray<int64_t>(field, bytes); break;
    case pvxs::TypeCode::UInt8: pvaSetByteArray<uint8_t>(field, bytes); break;
    case pvxs::TypeCode::UInt16: pvaSetByteArray<uint16_t>(field, bytes); break;
    case pvxs::TypeCode::UInt32: pvaSetByteArray<uint32_t>(field, bytes); break;
    case pvxs::TypeCode::UInt64: pvaSetByteArray<uint64_t>(field, bytes); break;
    case pvxs::TypeCode::Float32: pvaSetByteArray<float>(field, bytes); break;
    case pvxs::TypeCode::Float64: pvaSetByteArray<double>(field, bytes); break;
    case pvxs::TypeCode::String: {
        pvxs::shared_array<std::string> arr(bytes.size() ? 1u : 0u);
        if(!bytes.empty()) {
            size_t n = bytes.size();
            std::string s(reinterpret_cast<const char *>(bytes.data()), n);
            size_t nul = s.find('\0');
            if(nul != std::string::npos) s.resize(nul);
            arr[0] = s;
        }
        auto cf = arr.freeze();
        field = cf;
        break;
    }
    default:
        throw std::runtime_error("Unsupported array PV value type");
    }
}

static void pvaAssignPutValue(pvxs::Value &valueField, const PVAPutValue &pv)
{
    pvxs::Value idxField = valueField["index"];
    pvxs::Value choicesField = valueField["choices"];
    if(idxField.valid() && choicesField.valid()) {
        pvaAssignScalarLong(idxField, pv.enumIndex);
        return;
    }
    if(pv.kind == PVAPutValue::CharArray) {
        if(valueField.type().isarray()) {
            pvaAssignArrayBytes(valueField, pv.bytes);
        } else if(valueField.type().code == pvxs::TypeCode::String) {
            std::string s(reinterpret_cast<const char *>(pv.bytes.data()),
                          pv.bytes.size());
            size_t nul = s.find('\0');
            if(nul != std::string::npos) s.resize(nul);
            pvaAssignScalarString(valueField, s);
        } else {
            throw std::runtime_error("Character array put to scalar PV");
        }
        return;
    }
    if(pv.kind == PVAPutValue::String) {
        if(valueField.type().isarray()) {
            pvaAssignArrayString(valueField, pv.str);
        } else {
            pvaAssignScalarString(valueField, pv.str);
        }
        return;
    }
    if(valueField.type().isarray()) {
        if(pv.kind == PVAPutValue::Long) {
            pvaAssignArrayLong(valueField, static_cast<long long>(pv.l));
        } else {
            pvaAssignArrayDouble(valueField, pv.d);
        }
    } else {
        if(pv.kind == PVAPutValue::Long) {
            pvaAssignScalarLong(valueField, static_cast<long long>(pv.l));
        } else {
            pvaAssignScalarDouble(valueField, pv.d);
        }
    }
}

static void pvaSubmitPut(const PVAPutValue &pv)
{
    if(!gContext) return;
    pvaPurgePuts();
    if(pv.pvName.empty()) return;

    std::shared_ptr<std::atomic<bool> > done(new std::atomic<bool>(false));
    const std::string pvName = pv.pvName;
    const std::string opName = pv.opName;
    try {
        auto op = gContext->put(pv.pvName)
            .fetchPresent(pv.isEnum)
            .build([pv](pvxs::Value &&prototype) -> pvxs::Value {
                pvxs::Value val(std::move(prototype));
                val.unmark(false, true);
                pvxs::Value valueField = val["value"];
                if(!valueField.valid()) {
                    throw std::runtime_error("PV structure has no value field");
                }
                pvaAssignPutValue(valueField, pv);
                return val;
            })
            .result([done, pvName, opName](pvxs::client::Result &&result) {
                try {
                    result();
                } catch(const std::exception &err) {
                    std::unique_ptr<PVAEvent> ev(new PVAEvent());
                    ev->kind = PVAEventKind::Error;
                    ev->text = opName + ": put failed for " + pvName + ": " + err.what();
                    pvaQueueEvent(std::move(ev));
                }
                done->store(true);
            })
            .exec();
        PendingPut pp;
        pp.op = op;
        pp.done = done;
        gPendingPuts.push_back(pp);
        if(gContext) gContext->hurryUp();
    } catch(const std::exception &err) {
        pvaPostMessage(1, "%s: put failed for %s: %s",
                       opName.c_str(), pvName.c_str(), err.what());
        done->store(true);
    }
}

/* ------------------------------------------------------------------ */
/* PV Info (PVA lives in Record/Channel monitor snapshots)            */
/* ------------------------------------------------------------------ */

static int pvaCollectPvRecords(DlElement *el, Record **out, int maxOut)
{
    int n = 0;
    void **data;
    int i;

    if(!el || !el->data || maxOut <= 0) return 0;
    data = (void **)el->data;
    switch(el->type) {
    case DL_Rectangle:
    case DL_Oval:
    case DL_Arc:
    case DL_Text:
    case DL_Polyline:
    case DL_Polygon:
    case DL_Image:
    case DL_Composite: {
        Record **recs = (Record **)data[1];
        if(recs) {
            for(i = 0; i < MAX_CALC_RECORDS && n < maxOut; i++) {
                if(recs[i]) out[n++] = recs[i];
            }
        }
        break;
    }
    case DL_ChoiceButton:
    case DL_Menu:
    case DL_MessageButton:
    case DL_RelatedDisplay:
    case DL_ShellCommand:
    case DL_TextEntry:
    case DL_Valuator:
    case DL_WheelSwitch:
    case DL_Bar:
    case DL_Byte:
    case DL_Indicator:
    case DL_Meter:
    case DL_TextUpdate: {
        Record *r = (Record *)data[1];
        if(r && n < maxOut) out[n++] = r;
        break;
    }
    default:
        break;
    }
    return n;
}

static GtkWidget *pvInfoWindow = NULL;
static GtkTextBuffer *pvInfoBuffer = NULL;
static DisplayInfo *pvInfoDisplay = NULL;

static gboolean pvaPvInfoCloseRequest(GtkWindow *window, gpointer data)
{
    (void)data;
    if(GTK_WIDGET(window) == pvInfoWindow) {
        pvInfoWindow = NULL;
        pvInfoBuffer = NULL;
    }
    gtk_window_destroy(window);
    return TRUE;
}

static void pvaPvInfoCloseClicked(GtkButton *button, gpointer user_data)
{
    (void)button;
    if(user_data) {
        pvaPvInfoCloseRequest(GTK_WINDOW(user_data), NULL);
    }
}

static void pvaPvInfoEnsureWindow(DisplayInfo *di)
{
    GtkWidget *box, *scroll, *view, *close;

    if(pvInfoWindow) return;
    {
        GtkWidget *win = medmGtkCreateUtilityWindow("PV Info");
        pvInfoWindow = win;
        if(di && di->shell && GTK_IS_WINDOW(di->shell)) {
            gtk_window_set_transient_for(GTK_WINDOW(win),
                                         GTK_WINDOW(di->shell));
        }
        gtk_window_set_default_size(GTK_WINDOW(win), 307, 433);

        box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
        gtk_widget_set_margin_start(box, 8);
        gtk_widget_set_margin_end(box, 8);
        gtk_widget_set_margin_top(box, 8);
        gtk_widget_set_margin_bottom(box, 8);

        view = gtk_text_view_new();
        gtk_text_view_set_editable(GTK_TEXT_VIEW(view), FALSE);
        gtk_text_view_set_monospace(GTK_TEXT_VIEW(view), TRUE);
        gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(view), GTK_WRAP_WORD_CHAR);
        pvInfoBuffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(view));
        scroll = gtk_scrolled_window_new();
        gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll),
            GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
        gtk_widget_set_vexpand(scroll, TRUE);
        gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), view);
        gtk_box_append(GTK_BOX(box), scroll);

        close = gtk_button_new_with_label("Close");
        {
            GtkWidget *btnBox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
            GtkWidget *help = gtk_button_new_with_label("Help");
            gtk_widget_set_halign(btnBox, GTK_ALIGN_END);
            gtk_box_append(GTK_BOX(btnBox), help);
            gtk_box_append(GTK_BOX(btnBox), close);
            gtk_box_append(GTK_BOX(box), btnBox);
            g_signal_connect_swapped(help, "clicked",
                G_CALLBACK(medmOpenHelpBookmark),
                (gpointer)"#PVInfoDialogBox");
        }
        g_signal_connect(close, "clicked",
                         G_CALLBACK(pvaPvInfoCloseClicked), win);
        g_signal_connect(win, "close-request",
                         G_CALLBACK(pvaPvInfoCloseRequest), NULL);
        gtk_window_set_child(GTK_WINDOW(win), box);
    }
}

static const char *pvaDbfTypeName(int dataType)
{
    switch(dataType) {
    case DBF_STRING: return "DBF_STRING";
    case DBF_INT: return "DBF_INT";
    case DBF_FLOAT: return "DBF_FLOAT";
    case DBF_ENUM: return "DBF_ENUM";
    case DBF_CHAR: return "DBF_CHAR";
    case DBF_LONG: return "DBF_LONG";
    case DBF_DOUBLE: return "DBF_DOUBLE";
    default: return "DBF_NO_ACCESS";
    }
}

static void pvaPvInfoWrite(DisplayInfo *di, DlElement *el)
{
    time_t now;
    struct tm *tblock;
    char timeStampStr[81];
    GString *text;
    char *elementTypeName;
    int i, j;

    (void)di;
    if(!el) return;
    text = g_string_new(NULL);

    time(&now);
    tblock = localtime(&now);
    timeStampStr[0] = '\0';
    if(tblock) {
        strftime(timeStampStr, sizeof(timeStampStr),
                 STRFTIME_FORMAT "\n", tblock);
    }
    timeStampStr[sizeof(timeStampStr) - 1] = '\0';

    if(el->type >= MIN_DL_ELEMENT_TYPE && el->type <= MAX_DL_ELEMENT_TYPE) {
        elementTypeName = (char *)elementType(el->type);
    } else {
        elementTypeName = (char *)"Unknown";
    }
    g_string_append_printf(text,
        "           PV Information\n\nObject: %s\n%s\n",
        elementTypeName, timeStampStr);

    {
        Record *records[MAX_CALC_RECORDS * 2];
        int n = pvaCollectPvRecords(el, records,
                                    (int)(sizeof(records) / sizeof(records[0])));
        for(i = 0; i < n; ++i) {
            Record *pR = records[i];
            if(!pR) continue;
            auto it = gChannels.find(pR->pvId);
            if(it == gChannels.end()) continue;
            std::shared_ptr<PVAChannel> &ch = it->second;
            if(!ch) continue;

            g_string_append_printf(text,
                "%s\n======================================\n",
                pR->name ? pR->name : "");
            if(ch->descriptionValid) {
                g_string_append_printf(text, "DESC: %s\n",
                                       ch->description.c_str());
            } else {
                g_string_append_printf(text, "DESC: %s\n", PVA_NOT_AVAILABLE);
            }
            g_string_append_printf(text, "TYPE: %s\n",
                                   pvaDbfTypeName(pR->dataType));
            int count = pR->elementCount;
            if(count < 0) count = 0;
            g_string_append_printf(text, "COUNT: %d\n", count);
            g_string_append_printf(text, "ACCESS: %s%s\n",
                (pR->connected && pR->readAccess) ? "R" : "",
                (pR->connected && pR->writeAccess) ? "W" : "");
            g_string_append_printf(text, "HOST: %s\n",
                                   ch->peerName.c_str());
            if(count == 1) {
                g_string_append_printf(text, "VALUE: %s\n",
                                       ch->valueString.c_str());
            } else {
                g_string_append_printf(text, "FIRST VALUE: %s\n",
                                       ch->valueString.c_str());
            }
            {
                char fracPart[10];
                char temp[1024];
                time_t stampNow = (time_t)((unsigned long)pR->time.secPastEpoch
                                           + 631152000ul);
                struct tm tmbuf;
                struct tm *tm = localtime(&stampNow);
                if(tm) tmbuf = *tm;
                else memset(&tmbuf, 0, sizeof(tmbuf));
                timeStampStr[0] = '\0';
                strftime(timeStampStr, sizeof(timeStampStr),
                         "%a %b %d, %Y %H:%M:%S", &tmbuf);
                timeStampStr[sizeof(timeStampStr) - 1] = '\0';
                snprintf(fracPart, sizeof(fracPart), "%09d",
                         (int)pR->time.nsec);
                fracPart[3] = '\0';
                snprintf(temp, sizeof(temp), "%s.%s", timeStampStr, fracPart);
                strncpy(timeStampStr, temp, sizeof(timeStampStr) - 1);
                timeStampStr[sizeof(timeStampStr) - 1] = '\0';
                g_string_append_printf(text, "STAMP: %s\n", timeStampStr);
            }
            switch(pR->severity) {
            case NO_ALARM:
                g_string_append(text, "ALARM: NO\n"); break;
            case MINOR_ALARM:
                g_string_append(text, "ALARM: MINOR\n"); break;
            case MAJOR_ALARM:
                g_string_append(text, "ALARM: MAJOR\n"); break;
            case INVALID_ALARM:
                g_string_append(text, "ALARM: INVALID\n"); break;
            default:
                g_string_append(text, "ALARM: Unknown\n"); break;
            }
            g_string_append(text, "\n");
            switch(pR->dataType) {
            case DBF_STRING:
                break;
            case DBF_ENUM: {
                int nStates = (int)(pR->hopr + 1.1);
                if(nStates < 0) nStates = 0;
                g_string_append_printf(text, "STATES: %d\n", nStates);
                if(nStates > 16) nStates = 16;
                for(j = 0; j < nStates; ++j) {
                    g_string_append_printf(text, "STATE %2d: %s\n", j,
                        pR->stateStrings[j] ? pR->stateStrings[j] : "");
                }
                break;
            }
            case DBF_CHAR:
            case DBF_INT:
            case DBF_LONG:
                g_string_append_printf(text, "HOPR: %g  LOPR: %g\n",
                                       pR->hopr, pR->lopr);
                break;
            case DBF_FLOAT:
            case DBF_DOUBLE:
                if(pR->precision >= 0 && pR->precision <= 17) {
                    g_string_append_printf(text, "PRECISION: %d\n",
                                           pR->precision);
                } else {
                    g_string_append_printf(text,
                        "PRECISION: %d [Bad Value]\n", pR->precision);
                }
                g_string_append_printf(text, "HOPR: %g  LOPR: %g\n",
                                       pR->hopr, pR->lopr);
                break;
            default:
                break;
            }
            g_string_append(text, "\n");
        }
    }

    pvaPvInfoEnsureWindow(pvInfoDisplay);
    if(pvInfoBuffer) {
        gtk_text_buffer_set_text(pvInfoBuffer,
                                 text->str ? text->str : "", -1);
    }
    g_string_free(text, TRUE);
    if(pvInfoWindow && globalDisplayListTraversalMode == DL_EXECUTE) {
        medmGtkRaiseWindow(pvInfoWindow);
    }
}

/* ------------------------------------------------------------------ */
/* Record/channel bookkeeping                                         */
/* ------------------------------------------------------------------ */

static Record pvaMakeNullRecord(void)
{
    Record r = {};
    r.pvId = -1;
    r.elementCount = -1;
    r.currentCount = -1;
    r.dataType = -1;
    r.value = 0.0;
    r.hopr = 0.0;
    r.lopr = 0.0;
    r.precision = -1;
    r.status = NO_ALARM;
    r.severity = NO_ALARM;
    r.connected = False;
    r.readAccess = False;
    r.writeAccess = False;
    for(int i = 0; i < MEDM_PV_MAX_STATES; ++i) r.stateStrings[i] = NULL;
    r.name = NULL;
    r.array = NULL;
    r.time.secPastEpoch = 0;
    r.time.nsec = 0;
    r.clientData = NULL;
    r.updateValueCb = NULL;
    r.updateGraphicalInfoCb = NULL;
    r.monitorValueChanged = True;
    r.monitorStatusChanged = False;
    r.monitorSeverityChanged = False;
    r.monitorZeroAndNoneZeroTransition = False;
    return r;
}

static int pvaAdd(const char *name, Record *pr)
{
    std::shared_ptr<PVAChannel> ch(new PVAChannel());
    ch->id = gNextChannelId++;
    ch->name = name ? name : "";
    ch->pr = pr;
    const int id = ch->id;
    gChannels[id] = ch;
    gChannelCount.fetch_add(1);
    if(pr) pr->name = const_cast<char *>(ch->name.c_str());

    if(!gContext || ch->name.empty()) {
        return id;
    }

    std::weak_ptr<PVAChannel> weak = ch;
    try {
        ch->sub = gContext->monitor(ch->name)
            .maskConnected(false)
            .maskDisconnected(false)
            .event([weak](pvxs::client::Subscription &sub) {
                pvaOnSubscriptionEvent(weak, sub);
            })
            .exec();
        if(gContext) gContext->hurryUp();
    } catch(const std::exception &err) {
        pvaPostMessage(0, "medmPVA: monitor %s failed: %s",
                       ch->name.c_str(), err.what());
    }
    return id;
}

static void pvaDelete(int id, Record *pr)
{
    auto it = gChannels.find(id);
    if(it == gChannels.end()) return;
    std::shared_ptr<PVAChannel> ch = it->second;
    gChannels.erase(it);
    if(ch) {
        ch->deleted.store(true);
        ch->pr = NULL;
        if(ch->sub) {
            ch->sub->cancel();
            ch->sub.reset();
        }
        if(ch->connected) {
            ch->connected = false;
            gChannelConnected.fetch_sub(1);
        }
    }
    gChannelCount.fetch_sub(1);
    (void)pr;
}

} /* anonymous namespace */

/* ------------------------------------------------------------------ */
/* Public backend API (C linkage via medm.h declarations)             */
/* ------------------------------------------------------------------ */

static bool gPvaInitialized = false;

int medmPVAPreInitialize(void)
{
    return 0;
}

const char *medmPVAMessage(int status)
{
    (void)status;
    return "pvxs initialization failed";
}

int medmPVAInitialize(void)
{
    if(gPvaInitialized) return 0;
    try {
        gContext.reset(new pvxs::client::Context(
                           pvxs::client::Context::fromEnv()));
        gPvaInitialized = true;
        return 0;
    } catch(const std::exception &err) {
        pvaPostMessage(1, "medmPVAInitialize: %s", err.what());
        return -1;
    }
}

void medmPVATerminate(void)
{
    /* Cancel monitor subscriptions before releasing the pvxs Context. */
    for(auto &entry : gChannels) {
        std::shared_ptr<PVAChannel> &ch = entry.second;
        if(!ch) continue;
        ch->deleted.store(true);
        ch->pr = NULL;
        if(ch->sub) {
            ch->sub->cancel();
            ch->sub.reset();
        }
    }
    gChannels.clear();
    gChannelCount.store(0);
    gChannelConnected.store(0);
    gEventCount.store(0);

    for(auto &pp : gPendingPuts) {
        if(pp.op) pp.op->cancel();
    }
    gPendingPuts.clear();

    {
        std::lock_guard<std::mutex> lock(gQueueMutex);
        gEventQueue.clear();
        gDrainScheduled.store(false);
    }
    if(gContext) {
        try {
            gContext->close();
        } catch(...) {
        }
        gContext.reset();
    }
    {
        std::lock_guard<std::mutex> lock(gQueueMutex);
        gEventQueue.clear();
        gDrainScheduled.store(false);
    }
    gPvaInitialized = false;
}

void medmPVAPoll(double timeout)
{
    (void)timeout;
}

void medmPVATaskGetInfo(int *channelCount, int *channelConnected,
                       int *pvEventCount)
{
    if(channelCount) *channelCount = gChannelCount.load();
    if(channelConnected) *channelConnected = gChannelConnected.load();
    if(pvEventCount) *pvEventCount = gEventCount.exchange(0);
}

void medmPVARetryConnections(void)
{
    if(gContext) {
        try {
            gContext->hurryUp();
        } catch(...) {
        }
    }
}

Record *medmPVAAllocateRecordDynamicArrays(char *name,
                                        void (*updateValueCb)(XtPointer),
                                        void (*updateGraphicalInfoCb)(XtPointer),
                                        XtPointer clientData)
{
    Record *pR;

    if(!name || strlen(name) <= (size_t)0) return NULL;
    pR = (Record *)malloc(sizeof(Record));
    if(pR) {
        *pR = pvaMakeNullRecord();
        pR->currentCount = -2;
        pR->updateValueCb = updateValueCb;
        pR->updateGraphicalInfoCb = updateGraphicalInfoCb;
        pR->clientData = clientData;
        pR->pvId = pvaAdd(name, pR);
    }
    return pR;
}

Record *medmPVAAllocateRecord(char *name, void (*updateValueCb)(XtPointer),
                           void (*updateGraphicalInfoCb)(XtPointer),
                           XtPointer clientData)
{
    Record *pR;

    if(!name || strlen(name) <= (size_t)0) return NULL;
    pR = (Record *)malloc(sizeof(Record));
    if(pR) {
        *pR = pvaMakeNullRecord();
        pR->updateValueCb = updateValueCb;
        pR->updateGraphicalInfoCb = updateGraphicalInfoCb;
        pR->clientData = clientData;
        pR->pvId = pvaAdd(name, pR);
    }
    return pR;
}

Record **medmPVAAllocateDynamicRecords(DlDynamicAttribute *attr,
                                    void (*updateValueCb)(XtPointer),
                                    void (*updateGraphicalInfoCb)(XtPointer),
                                    XtPointer clientData)
{
    Record **records;
    int i;

    records = (Record **)malloc(MAX_CALC_RECORDS * sizeof(Record *));
    if(!records) return records;
    for(i = 0; i < MAX_CALC_RECORDS; i++) {
        if(*attr->chan[i]) {
            records[i] = medmPVAAllocateRecord(attr->chan[i], updateValueCb,
                                            i ? NULL : updateGraphicalInfoCb,
                                            clientData);
        } else {
            records[i] = NULL;
        }
    }
    return records;
}

void medmPVADestroyRecord(Record *pr)
{
    if(pr) {
        if(pr->pvId >= 0) pvaDelete(pr->pvId, pr);
        *pr = pvaMakeNullRecord();
        free((char *)pr);
    }
}

void medmPVARecordAddUpdateValueCb(Record *pr, void (*updateValueCb)(XtPointer))
{
    if(pr) pr->updateValueCb = updateValueCb;
}

void medmPVARecordAddGraphicalInfoCb(Record *pr,
                                  void (*updateGraphicalInfoCb)(XtPointer))
{
    if(pr) pr->updateGraphicalInfoCb = updateGraphicalInfoCb;
}

void medmPVASendDouble(Record *pr, double data)
{
    std::shared_ptr<PVAChannel> ch = pvaFindChannelForRecord(pr);
    if(!ch || ch->deleted.load()) return;
    PVAPutValue pv;
    pv.kind = PVAPutValue::Double;
    pv.d = data;
    pv.pvName = ch->name;
    pv.opName = "medmPVASendDouble";
    if(ch->isEnum) {
        pv.isEnum = true;
        pv.enumIndex = static_cast<int>(data >= 0.0 ? data + 0.5 : data - 0.5);
    }
    pvaSubmitPut(pv);
}

void medmPVASendLong(Record *pr, long data)
{
    std::shared_ptr<PVAChannel> ch = pvaFindChannelForRecord(pr);
    if(!ch || ch->deleted.load()) return;
    PVAPutValue pv;
    pv.kind = PVAPutValue::Long;
    pv.l = data;
    pv.pvName = ch->name;
    pv.opName = "medmPVASendLong";
    if(ch->isEnum) {
        pv.isEnum = true;
        pv.enumIndex = static_cast<int>(data);
    }
    pvaSubmitPut(pv);
}

void medmPVASendCharacterArray(Record *pr, char *data, unsigned long size)
{
    std::shared_ptr<PVAChannel> ch = pvaFindChannelForRecord(pr);
    if(!ch || ch->deleted.load()) return;
    PVAPutValue pv;
    pv.kind = PVAPutValue::CharArray;
    if(data && size > 0) {
        pv.bytes.assign(reinterpret_cast<unsigned char *>(data),
                        reinterpret_cast<unsigned char *>(data) + size);
    }
    pv.pvName = ch->name;
    pv.opName = "medmPVASendCharacterArray";
    pvaSubmitPut(pv);
}

void medmPVASendString(Record *pr, char *data)
{
    std::shared_ptr<PVAChannel> ch = pvaFindChannelForRecord(pr);
    if(!ch || ch->deleted.load()) return;
    std::string str(data ? data : "");
    PVAPutValue pv;
    pv.pvName = ch->name;
    pv.opName = "medmPVASendString";
    if(ch->isEnum) {
        /* CA accepts a state string put to an enum record and converts it
           to the matching index.  Do that conversion before the PVA put. */
        int n = ch->enumCount;
        if(n > MEDM_PV_MAX_STATES) n = MEDM_PV_MAX_STATES;
        for(int i = 0; i < n; ++i) {
            if(str == ch->stateStrings[i]) {
                pv.kind = PVAPutValue::Long;
                pv.l = i;
                pv.isEnum = true;
                pv.enumIndex = i;
                pvaSubmitPut(pv);
                return;
            }
        }
        char *end = NULL;
        long v = strtol(str.c_str(), &end, 10);
        if(end != str.c_str() && *end == '\0') {
            pv.kind = PVAPutValue::Long;
            pv.l = v;
            pv.isEnum = true;
            pv.enumIndex = static_cast<int>(v);
            pvaSubmitPut(pv);
        } else {
            pvaPostMessage(1, "medmPVASendString: \"%s\" is not a valid state "
                           "for %s", str.c_str(), ch->name.c_str());
        }
        return;
    }
    pv.kind = PVAPutValue::String;
    pv.str = str;
    pvaSubmitPut(pv);
}

int medmPVACollectElementPvRecords(DlElement *el, Record **out, int maxOut)
{
    return pvaCollectPvRecords(el, out, maxOut);
}

void medmPVAShowPvInfoDialog(DisplayInfo *di, DlElement *el)
{
    if(!di || !el) return;
    pvInfoDisplay = di;
    pvaPvInfoWrite(di, el);
}

void medmPVAPopupPvInfo(DisplayInfo *displayInfo)
{
    DlElement *el = medmGtkGetSelectedElement(displayInfo);
    medmPVAShowPvInfoDialog(displayInfo, el);
}

void medmPVAHidePvInfoWindow(void)
{
    if(pvInfoWindow && GTK_IS_WINDOW(pvInfoWindow)) {
        gtk_widget_set_visible(pvInfoWindow, FALSE);
    }
}

const MedmPVBackendOps medmPVAPvBackendOps = {
    "pva",
    medmPVAPreInitialize,
    medmPVAInitialize,
    medmPVATerminate,
    medmPVAMessage,
    medmPVAPoll,
    medmPVATaskGetInfo,
    medmPVARetryConnections,
    medmPVAAllocateRecord,
    medmPVAAllocateRecordDynamicArrays,
    medmPVAAllocateDynamicRecords,
    medmPVADestroyRecord,
    medmPVARecordAddUpdateValueCb,
    medmPVARecordAddGraphicalInfoCb,
    medmPVASendDouble,
    medmPVASendLong,
    medmPVASendString,
    medmPVASendCharacterArray,
    medmPVACollectElementPvRecords,
    medmPVAPopupPvInfo,
    medmPVAShowPvInfoDialog,
    medmPVAHidePvInfoWindow
};
