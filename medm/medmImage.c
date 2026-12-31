/*************************************************************************\
* Copyright (c) 2002 The University of Chicago, as Operator of Argonne
* National Laboratory.
* Copyright (c) 2002 The Regents of the University of California, as
* Operator of Los Alamos National Laboratory.
* This file is distributed subject to a Software License Agreement found
* in the file LICENSE that is included with this distribution.
\*************************************************************************/
/*
 * GTK4/Cairo Image object.  Uses GdkPixbuf for image decoding instead of
 * the original xgif XImage code.
 */

#include "medm.h"
#include "cvtFast.h"
#include <postfix.h>

typedef struct _MedmImage {
    DlElement        *dlElement;
    Record           **records;
    DisplayInfo      *displayInfo;
    GdkPixbuf        **frames;
    int              *delays;
    int              frameCount;
    int              curFrame;
    guint            animSource;
    char             loadedName[MAX_TOKEN_LENGTH];
    Boolean          animate;
    Boolean          validCalc;
    char             post[MAX_TOKEN_LENGTH];
} MedmImage;

static void imageUpdateValueCb(XtPointer cd);
static void imageDestroy(DisplayInfo *displayInfo, DlElement *dlElement);
static void imageCleanup(DlElement *dlElement);
static void imageGetValues(ResourceBundle *pRCB, DlElement *pE);
static void imageInheritValues(ResourceBundle *pRCB, DlElement *pE);
static void imageScale(DlElement *dlElement, int xOffset, int yOffset);
static void imageDrawElement(DisplayInfo *displayInfo, DlElement *dlElement,
                             cairo_t *cr);

static DlDispatchTable imageDlDispatchTable = {
    createDlImage,
    imageDestroy,
    executeDlImage,
    hideDlImage,
    writeDlImage,
    NULL,
    imageGetValues,
    imageInheritValues,
    NULL,
    NULL,
    genericMove,
    imageScale,
    genericOrient,
    NULL,
    imageCleanup,
    imageDrawElement
};

static char *imageFindFile(const char *name, DisplayInfo *displayInfo)
{
    static char path[PATH_MAX];
    FILE *fp;

    if(!name || !*name) return NULL;
    if((fp = fopen(name, "rb")) != NULL) {
        fclose(fp);
        strncpy(path, name, PATH_MAX - 1);
        path[PATH_MAX - 1] = '\0';
        return path;
    }
    /* Original isPath() only treats a leading delimiter as an explicit
       full path; relative subdirectory names still search ADL dir and
       EPICS_DISPLAY_PATH. */
    if(name[0] == MEDM_DIR_DELIMITER_CHAR) return NULL;

    /* Relative to the ADL file directory, as original loadGIF does. */
    if(displayInfo && displayInfo->dlFile && displayInfo->dlFile->name[0]) {
        char *slash;
        strncpy(path, displayInfo->dlFile->name, PATH_MAX - 1);
        path[PATH_MAX - 1] = '\0';
        slash = strrchr(path, MEDM_DIR_DELIMITER_CHAR);
        if(slash) {
            size_t dirLen;
            *(++slash) = '\0';
            dirLen = strlen(path);
            if(dirLen + strlen(name) < sizeof(path)) {
                strcat(path, name);
                if((fp = fopen(path, "rb")) != NULL) {
                    fclose(fp);
                    return path;
                }
            }
        }
    }
    {
        char *dir = getenv("EPICS_DISPLAY_PATH");
        if(dir) {
            int startPos = 0;
            char dirName[PATH_MAX];
            while(extractStringBetweenColons(dir, dirName, startPos, &startPos)) {
                snprintf(path, sizeof(path), "%s/%s", dirName, name);
                if((fp = fopen(path, "rb")) != NULL) {
                    fclose(fp);
                    return path;
                }
            }
        }
    }
    return NULL;
}

static void imageStopAnimation(MedmImage *pi)
{
    if(pi && pi->animSource) {
        medmRemoveSource(pi->animSource);
        pi->animSource = 0;
    }
}

static void imageFreeFrames(MedmImage *pi)
{
    int i;

    if(!pi) return;
    imageStopAnimation(pi);
    if(pi->frames) {
        for(i = 0; i < pi->frameCount; i++) {
            if(pi->frames[i]) g_object_unref(pi->frames[i]);
        }
        free(pi->frames);
        pi->frames = NULL;
    }
    if(pi->delays) {
        free(pi->delays);
        pi->delays = NULL;
    }
    pi->frameCount = 0;
    pi->curFrame = 0;
}

static Boolean imagePixbufSame(GdkPixbuf *a, GdkPixbuf *b)
{
    int w, h, nc, rs, y, rowBytes;
    const guchar *pa, *pb;

    if(!a || !b) return False;
    if(gdk_pixbuf_get_width(a) != gdk_pixbuf_get_width(b) ||
       gdk_pixbuf_get_height(a) != gdk_pixbuf_get_height(b) ||
       gdk_pixbuf_get_n_channels(a) != gdk_pixbuf_get_n_channels(b) ||
       gdk_pixbuf_get_has_alpha(a) != gdk_pixbuf_get_has_alpha(b) ||
       gdk_pixbuf_get_bits_per_sample(a) != gdk_pixbuf_get_bits_per_sample(b)) {
        return False;
    }
    w = gdk_pixbuf_get_width(a);
    h = gdk_pixbuf_get_height(a);
    nc = gdk_pixbuf_get_n_channels(a);
    rs = gdk_pixbuf_get_rowstride(a);
    if(rs != gdk_pixbuf_get_rowstride(b)) return False;
    rowBytes = w * nc;
    pa = gdk_pixbuf_read_pixels(a);
    pb = gdk_pixbuf_read_pixels(b);
    if(!pa || !pb) return False;
    for(y = 0; y < h; y++) {
        if(memcmp(pa + (size_t)y * rs, pb + (size_t)y * rs,
                  (size_t)rowBytes) != 0) {
            return False;
        }
    }
    return True;
}

/* Parse the GIF block structure to count all image frames and their delays.
   GdkPixbufAnimation does not expose frame count and loops forever, so we
   need the original GIF frame count to preserve duplicate frames and to stop
   after the real end of the animation. */
static Boolean gifSkipSubBlocks(const guint8 *data, gsize len, gsize *pos)
{
    while(*pos < len) {
        guint8 n = data[(*pos)++];
        if(n == 0) return True;
        if(*pos + n > len) return False;
        *pos += n;
    }
    return False;
}

static int gifParseInfo(const guint8 *data, gsize len, int **delaysOut)
{
    gsize pos;
    int frames = 0, cap = 0, pendingDelay = 0;
    int *delays = NULL;

    if(delaysOut) *delaysOut = NULL;
    if(!data || len < 13) return -1;
    if(memcmp(data, "GIF87a", 6) != 0 && memcmp(data, "GIF89a", 6) != 0)
        return -1;
    {
        guint8 packed = data[10];
        pos = 13;
        if(packed & 0x80) {
            gsize gct = 3 * (gsize)(1u << ((packed & 0x07) + 1));
            if(pos + gct > len) return -1;
            pos += gct;
        }
    }
    while(pos < len) {
        guint8 b = data[pos++];
        if(b == 0x3B) break;              /* trailer */
        if(b == 0x21) {                   /* extension */
            guint8 label;
            if(pos >= len) break;
            label = data[pos++];
            if(label == 0xF9) {           /* graphic control */
                if(pos + 4 <= len && data[pos] == 4) {
                    /* GCE data: packed flags, delay lo, delay hi, trans idx */
                    pendingDelay = (int)data[pos + 2] |
                                   ((int)data[pos + 3] << 8);
                    pos += 5;
                    if(pos < len && data[pos] == 0) pos++;
                    else if(!gifSkipSubBlocks(data, len, &pos)) break;
                } else if(!gifSkipSubBlocks(data, len, &pos)) {
                    break;
                }
            } else {
                if(!gifSkipSubBlocks(data, len, &pos)) break;
            }
            continue;
        }
        if(b == 0x2C) {                   /* image descriptor */
            guint8 packed;
            gsize lct = 0;
            if(pos + 9 > len) break;
            packed = data[pos + 8];
            pos += 9;
            if(packed & 0x80) {
                lct = 3 * (gsize)(1u << ((packed & 0x07) + 1));
                if(pos + lct > len) break;
                pos += lct;
            }
            if(pos >= len) break;
            pos++;                        /* LZW minimum code size */
            if(!gifSkipSubBlocks(data, len, &pos)) break;
            if(delaysOut) {
                if(frames >= cap) {
                    int newCap = cap ? cap * 2 : 8;
                    int *nd = (int *)realloc(delays,
                        (size_t)newCap * sizeof(int));
                    if(!nd) {
                        free(delays);
                        *delaysOut = NULL;
                        return -1;
                    }
                    delays = nd;
                    cap = newCap;
                }
                delays[frames] = pendingDelay;
            }
            frames++;
            pendingDelay = 0;
            continue;
        }
        break;
    }
    if(delaysOut) *delaysOut = delays;
    return frames;
}

static Boolean imageReadStreamData(const char *path, const char *imageName,
                                   guint8 **dataOut, gsize *lenOut)
{
    *dataOut = NULL;
    *lenOut = 0;
    if(strcmp(imageName, "-") == 0) {
        GByteArray *ba = g_byte_array_new();
        guint8 buf[4096];
        size_t n;
        while((n = fread(buf, 1, sizeof(buf), stdin)) > 0) {
            g_byte_array_append(ba, buf, (guint)n);
        }
        *lenOut = ba->len;
        *dataOut = g_byte_array_free(ba, FALSE);
        return True;
    }
    {
        gchar *contents = NULL;
        GError *error = NULL;
        if(!g_file_get_contents(path, &contents, lenOut, &error)) {
            medmPostMsg(1, "executeDlImage: Cannot load image \"%s\": %s\n",
                        path, error ? error->message : "unknown error");
            if(error) g_error_free(error);
            return False;
        }
        *dataOut = (guint8 *)contents;
        return True;
    }
}

/* Decode a GIF animation into individual frame pixbufs and delays (ms),
 * using GdkPixbufAnimation from memory.  The GIF block parser supplies the
 * exact frame count/delays (preserving duplicate frames and stdin input). */
G_GNUC_BEGIN_IGNORE_DEPRECATIONS
static Boolean imageLoad(MedmImage *pi, DlImage *dlImage)
{
    char *path = NULL;
    char displayPath[PATH_MAX];
    GError *error = NULL;
    GdkPixbufAnimation *anim = NULL;
    GdkPixbufAnimationIter *iter = NULL;
    GdkPixbuf *firstRef = NULL;
    gint64 elapsedMs = 0;
    guint8 *gifData = NULL;
    gsize gifLen = 0;
    int *gifDelays = NULL;
    int gifFrames = 0;
    Boolean ok = False;

    if(!dlImage->imageName[0]) return False;
    if(pi->frames && !strcmp(pi->loadedName, dlImage->imageName)) return True;
    imageFreeFrames(pi);
    pi->loadedName[0] = '\0';

    if(strcmp(dlImage->imageName, "-") == 0) {
        snprintf(displayPath, sizeof(displayPath), "<stdin>");
    } else {
        path = imageFindFile(dlImage->imageName, pi->displayInfo);
        if(!path) {
            medmPostMsg(1, "executeDlImage: Cannot find image file \"%s\"\n",
                        dlImage->imageName);
            return False;
        }
        snprintf(displayPath, sizeof(displayPath), "%s", path);
    }
    if(!imageReadStreamData(path, dlImage->imageName, &gifData, &gifLen)) {
        return False;
    }
    /* GdkPixbuf supports additional image formats beyond GIF.  Use the GIF
       block parser only for GIF files (it provides exact frame count/delays
       while preserving duplicate frames); let GdkPixbuf decode anything else
       and report errors for unreadable data. */
    if(gifLen >= 6 && (memcmp(gifData, "GIF87a", 6) == 0 ||
                       memcmp(gifData, "GIF89a", 6) == 0)) {
        gifFrames = gifParseInfo(gifData, gifLen, &gifDelays);
        if(gifFrames < 1) gifFrames = 0;
    } else {
        gifFrames = 0;
    }
    if(!gifData || gifLen == 0) {
        medmPostMsg(1, "executeDlImage: Cannot load image \"%s\": empty file\n",
                    displayPath);
        free(gifDelays);
        g_free(gifData);
        return False;
    }
    {
        GInputStream *mem = g_memory_input_stream_new_from_data(gifData,
                                                               (gssize)gifLen,
                                                               NULL);
        if(mem) {
            anim = gdk_pixbuf_animation_new_from_stream(mem, NULL, &error);
            g_object_unref(mem);
        }
    }
    if(!anim) {
        medmPostMsg(1, "executeDlImage: Cannot load image \"%s\": %s\n",
                    displayPath, error ? error->message : "unknown error");
        if(error) g_error_free(error);
        free(gifDelays);
        g_free(gifData);
        return False;
    }

    if(gdk_pixbuf_animation_is_static_image(anim)) {
        GdkPixbuf *pb = gdk_pixbuf_animation_get_static_image(anim);
        if(pb) {
            pi->frames = (GdkPixbuf **)calloc(1, sizeof(GdkPixbuf *));
            pi->delays = (int *)calloc(1, sizeof(int));
            if(pi->frames && pi->delays) {
                pi->frames[0] = gdk_pixbuf_copy(pb);
                if(pi->frames[0]) {
                    pi->delays[0] = 1000;
                    pi->frameCount = 1;
                    ok = True;
                }
            }
        }
    } else {
        GTimeVal tv;
        tv.tv_sec = 0;
        tv.tv_usec = 0;
        iter = gdk_pixbuf_animation_get_iter(anim, &tv);
        if(iter) {
            int capacity = gifFrames > 8 ? gifFrames : 8;
            int maxFrames = gifFrames > 0 ? gifFrames : 1024;
            int i;
            pi->frames = (GdkPixbuf **)calloc((size_t)capacity,
                                              sizeof(GdkPixbuf *));
            pi->delays = (int *)calloc((size_t)capacity, sizeof(int));
            if(pi->frames && pi->delays) {
                for(i = 0; i < maxFrames; i++) {
                    GdkPixbuf *pb = gdk_pixbuf_animation_iter_get_pixbuf(iter);
                    GdkPixbuf *copy;
                    int delay;
                    GTimeVal next;
                    if(!pb) break;
                    copy = gdk_pixbuf_copy(pb);
                    if(!copy) break;
                    if(i == 0) {
                        firstRef = g_object_ref(copy);
                    } else if(gifFrames <= 0 && firstRef &&
                              imagePixbufSame(copy, firstRef)) {
                        g_object_unref(copy);
                        break;
                    }
                    if(i >= capacity) {
                        int newCap = capacity * 2;
                        GdkPixbuf **nf = (GdkPixbuf **)realloc(pi->frames,
                            (size_t)newCap * sizeof(GdkPixbuf *));
                        int *nd = (int *)realloc(pi->delays,
                            (size_t)newCap * sizeof(int));
                        if(!nf || !nd) {
                            if(nf) pi->frames = nf;
                            if(nd) pi->delays = nd;
                            g_object_unref(copy);
                            break;
                        }
                        pi->frames = nf;
                        pi->delays = nd;
                        capacity = newCap;
                    }
                    if(gifDelays && i < gifFrames && gifDelays[i] > 0)
                        delay = gifDelays[i] * 10;
                    else {
                        delay = gdk_pixbuf_animation_iter_get_delay_time(iter);
                        if(delay <= 0) delay = 1000; /* original default 1 sec */
                    }
                    pi->frames[pi->frameCount] = copy;
                    pi->delays[pi->frameCount] = delay;
                    pi->frameCount++;
                    elapsedMs += delay;
                    next.tv_sec = (glong)(elapsedMs / 1000);
                    next.tv_usec = (glong)((elapsedMs % 1000) * 1000);
                    gdk_pixbuf_animation_iter_advance(iter, &next);
                }
                if(pi->frameCount > 0) ok = True;
            }
            if(firstRef) g_object_unref(firstRef);
            g_object_unref(iter);
        }
    }
    g_object_unref(anim);
    free(gifDelays);
    g_free(gifData);
    if(ok) {
        strncpy(pi->loadedName, dlImage->imageName, MAX_TOKEN_LENGTH - 1);
        pi->loadedName[MAX_TOKEN_LENGTH - 1] = '\0';
        pi->curFrame = 0;
    } else {
        imageFreeFrames(pi);
    }
    return ok;
}
G_GNUC_END_IGNORE_DEPRECATIONS

static gboolean imageAnimationCb(gpointer data)
{
    MedmImage *pi = (MedmImage *)data;
    int delay;

    if(!pi) return G_SOURCE_REMOVE;
    pi->animSource = 0;
    if(!pi->dlElement || !pi->displayInfo ||
       pi->displayInfo->traversalMode != DL_EXECUTE || !pi->animate ||
       pi->frameCount <= 1) {
        return G_SOURCE_REMOVE;
    }
    pi->curFrame++;
    if(pi->curFrame >= pi->frameCount) pi->curFrame = 0;
    medmRequestRedraw(pi->displayInfo);
    delay = (pi->delays && pi->curFrame >= 0 &&
             pi->curFrame < pi->frameCount) ? pi->delays[pi->curFrame] : 1000;
    if(delay <= 0) delay = 1000;
    pi->animSource = medmAddTimeout((guint)delay, imageAnimationCb, pi);
    return G_SOURCE_REMOVE;
}

static void imageStartAnimation(MedmImage *pi)
{
    int delay;

    if(!pi || !pi->animate || pi->frameCount <= 1 || pi->animSource) return;
    delay = (pi->delays && pi->curFrame >= 0 &&
             pi->curFrame < pi->frameCount) ? pi->delays[pi->curFrame] : 1000;
    if(delay <= 0) delay = 1000;
    pi->animSource = medmAddTimeout((guint)delay, imageAnimationCb, pi);
}

static long calculateAndSetImageFrame(MedmImage *pi)
{
    Record *pR;
    DlImage *dlImage;
    int i;
    long status;
    double result = 0.0;

    if(!pi || !pi->dlElement) return 1;
    pR = pi->records ? pi->records[0] : NULL;
    dlImage = pi->dlElement->structure.image;

    if(!pi->animate) {
        if(!*dlImage->calc) {
            result = 0.0;
            status = 0;
        } else if(!pi->validCalc) {
            status = 1;
        } else {
            double valueArray[MAX_CALC_INPUTS];
            Record **records = pi->records;
            DlDynamicAttribute *attr = &dlImage->dynAttr;

            if(records) {
                for(i = 0; i < MAX_CALC_RECORDS; i++) {
                    if(*attr->chan[i] && records[i] &&
                       records[i]->connected) {
                        valueArray[i] = records[i]->value;
                    } else {
                        valueArray[i] = 0.0;
                    }
                }
                valueArray[4] = 0.0;
                valueArray[5] = 0.0;
                if(pR) {
                    valueArray[6] = pR->elementCount;
                    valueArray[7] = pR->hopr;
                    valueArray[8] = pR->status;
                    valueArray[9] = pR->severity;
                    valueArray[10] = pR->precision;
                    valueArray[11] = pR->lopr;
                } else {
                    for(i = 6; i < 12; i++) valueArray[i] = 0.0;
                }
            } else {
                for(i = 0; i < 12; i++) valueArray[i] = 0.0;
            }
            status = calcPerform(valueArray, &result, pi->post);
            if(!status && pi->frameCount > 0) {
                if(result < 0.0) pi->curFrame = 0;
                else if(result > pi->frameCount - 1)
                    pi->curFrame = pi->frameCount - 1;
                else {
                    int frame = (int)(result + 0.5);
                    if(frame < 0) frame = 0;
                    if(frame >= pi->frameCount) frame = pi->frameCount - 1;
                    pi->curFrame = frame;
                }
            }
        }
    } else {
        status = 0;
    }
    return status;
}

static void imageUpdateValueCb(XtPointer cd)
{
    Record *pR = (Record *)cd;
    MedmImage *pi = (MedmImage *)pR->clientData;
    if(pi && pi->displayInfo) medmRequestRedraw(pi->displayInfo);
}

void executeDlImage(DisplayInfo *displayInfo, DlElement *dlElement)
{
    DlImage *dlImage;
    MedmImage *pi;

    if(!displayInfo || !dlElement) return;
    dlImage = dlElement->structure.image;
    if(dlElement->hidden) return;

    if(dlElement->data) {
        pi = (MedmImage *)dlElement->data;
        pi->displayInfo = displayInfo;
    } else {
        pi = (MedmImage *)calloc(1, sizeof(MedmImage));
        if(!pi) {
            medmPrintf(1, "\nexecuteDlImage: Memory allocation error\n");
            return;
        }
        dlElement->data = (void *)pi;
        pi->dlElement = dlElement;
        pi->displayInfo = displayInfo;
    }

    imageStopAnimation(pi);
    pi->animate = False;
    pi->validCalc = False;
    pi->post[0] = '\0';
    pi->curFrame = 0;

    if(dlImage->imageType == GIF_IMAGE) {
        imageLoad(pi, dlImage);
    } else {
        imageFreeFrames(pi);
        pi->loadedName[0] = '\0';
    }

    if(displayInfo->traversalMode == DL_EXECUTE) {
        Boolean hasChan = (*dlImage->dynAttr.chan[0] != '\0') ? True : False;

        if(pi->frameCount <= 1 && !hasChan) {
            /* Unanimated, non-dynamic image: static. */
            dlElement->updateType = STATIC_GRAPHIC;
        } else {
            dlElement->updateType = DYNAMIC_GRAPHIC;
            if(!*dlImage->calc) {
                if(pi->frameCount > 1) pi->animate = True;
                pi->validCalc = False;
            } else {
                short errnum = 0;
                long status = postfix(dlImage->calc, pi->post, &errnum);
                if(status) {
                    medmPostMsg(1, "executeDlImage:\n"
                        "  Invalid calc expression [error %d]: %s\n"
                        "  for %s\n",
                        (int)errnum, dlImage->calc, dlImage->dynAttr.chan[0]);
                    pi->post[0] = '\0';
                    pi->validCalc = False;
                } else {
                    pi->validCalc = True;
                }
            }

            if(hasChan &&
               (!isStaticDynamic(&dlImage->dynAttr, False) || pi->validCalc)) {
                if(!pi->records) {
                    int i;
                    pi->records = medmAllocateDynamicRecords(
                        &dlImage->dynAttr, imageUpdateValueCb, NULL,
                        (XtPointer)pi);
                    calcPostfix(&dlImage->dynAttr);
                    setDynamicAttrMonitorFlags(&dlImage->dynAttr,
                                               pi->records);
                    if(pi->validCalc && pi->records) {
                        for(i = 0; i < MAX_CALC_RECORDS; i++) {
                            if(i == 0) {
                                if(calcUsesStatus(dlImage->calc) &&
                                   pi->records[i]) {
                                    pi->records[i]->monitorStatusChanged = True;
                                }
                                if(calcUsesSeverity(dlImage->calc) &&
                                   pi->records[i]) {
                                    pi->records[i]->monitorSeverityChanged = True;
                                }
                            }
                            if(pi->records[i]) {
                                pi->records[i]->monitorValueChanged = True;
                            }
                        }
                    }
                }
            }
            if(pi->animate) imageStartAnimation(pi);
        }
    } else {
        dlElement->updateType = STATIC_GRAPHIC;
    }
    medmRequestRedraw(displayInfo);
}

void hideDlImage(DisplayInfo *displayInfo, DlElement *dlElement)
{
    hideDrawnElement(displayInfo, dlElement);
}

static void imageFillRect(cairo_t *cr, DlObject *obj,
                          double r, double g, double b)
{
    cairo_save(cr);
    cairo_set_source_rgb(cr, r, g, b);
    cairo_rectangle(cr, obj->x, obj->y, obj->width, obj->height);
    cairo_fill(cr);
    cairo_restore(cr);
}

static void imageSetSourcePixbuf(cairo_t *cr, GdkPixbuf *pixbuf,
                                 double x, double y)
{
    cairo_format_t format;
    cairo_surface_t *surface;
    GdkTexture *texture;
    unsigned char *data;
    int pw, ph, stride;

    if(!cr || !pixbuf) return;
    pw = gdk_pixbuf_get_width(pixbuf);
    ph = gdk_pixbuf_get_height(pixbuf);
    if(pw <= 0 || ph <= 0) return;
    format = gdk_pixbuf_get_n_channels(pixbuf) == 3 ?
        CAIRO_FORMAT_RGB24 : CAIRO_FORMAT_ARGB32;
    surface = cairo_image_surface_create(format, pw, ph);
    if(cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy(surface);
        return;
    }
    texture = medmTextureNewForPixbuf(pixbuf);
    if(!texture) {
        cairo_surface_destroy(surface);
        return;
    }
    data = cairo_image_surface_get_data(surface);
    stride = cairo_image_surface_get_stride(surface);
    gdk_texture_download(texture, data, (gsize)stride);
    g_object_unref(texture);
    cairo_surface_mark_dirty(surface);
    cairo_set_source_surface(cr, surface, x, y);
    cairo_surface_destroy(surface);
}

static void imageDrawPixbuf(cairo_t *cr, DlObject *obj, GdkPixbuf *pixbuf)
{
    int pw, ph;

    if(!pixbuf) return;
    pw = gdk_pixbuf_get_width(pixbuf);
    ph = gdk_pixbuf_get_height(pixbuf);
    if(pw > 0 && ph > 0 && obj->width > 0 && obj->height > 0) {
        cairo_save(cr);
        cairo_rectangle(cr, obj->x, obj->y, obj->width, obj->height);
        cairo_clip(cr);
        cairo_translate(cr, obj->x, obj->y);
        cairo_scale(cr, (double)obj->width / (double)pw,
                        (double)obj->height / (double)ph);
        imageSetSourcePixbuf(cr, pixbuf, 0, 0);
        cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_BILINEAR);
        cairo_paint(cr);
        cairo_restore(cr);
    }
}

static void imageDrawElement(DisplayInfo *displayInfo, DlElement *dlElement,
                             cairo_t *cr)
{
    DlImage *dlImage;
    MedmImage *pi;
    DlObject *obj;
    DlDynamicAttribute *attr;
    GdkPixbuf *pixbuf = NULL;
    Boolean localPixbuf = False;

    if(!displayInfo || !dlElement || !cr || dlElement->hidden) return;
    dlImage = dlElement->structure.image;
    pi = (MedmImage *)dlElement->data;
    obj = &dlImage->object;
    attr = &dlImage->dynAttr;

    if(!pi) {
        /* Edit mode before execute data exists. */
        static MedmImage preview;
        char *path;
        memset(&preview, 0, sizeof(preview));
        preview.dlElement = dlElement;
        preview.displayInfo = displayInfo;
        pi = &preview;
        path = imageFindFile(dlImage->imageName, displayInfo);
        if(path) {
            pixbuf = gdk_pixbuf_new_from_file(path, NULL);
            localPixbuf = True;
        }
    } else {
        if(dlImage->imageType == GIF_IMAGE && !pi->frames) {
            imageLoad(pi, dlImage);
        }
        if(displayInfo->traversalMode == DL_EXECUTE) {
            Boolean hasChan = (*attr->chan[0] != '\0') ? True : False;

            if(hasChan) {
                if(isConnected(pi->records)) {
                    Record *pR = pi->records ? pi->records[0] : NULL;
                    if(pR && pR->readAccess) {
                        long status = calculateAndSetImageFrame(pi);
                        if(status == 0) {
                            if(!calcVisibility(attr, pi->records)) return;
                        } else {
                            imageFillRect(cr, obj, 0.0, 0.0, 0.0);
                            return;
                        }
                    } else {
                        imageFillRect(cr, obj, 0.0, 0.0, 0.0);
                        return;
                    }
                } else if(isStaticDynamic(attr, False) && !pi->validCalc) {
                    long status = calculateAndSetImageFrame(pi);
                    if(status != 0) {
                        imageFillRect(cr, obj, 0.0, 0.0, 0.0);
                        return;
                    }
                } else {
                    imageFillRect(cr, obj, 1.0, 1.0, 1.0);
                    return;
                }
            } else if(pi->validCalc) {
                long status = calculateAndSetImageFrame(pi);
                if(status != 0) {
                    imageFillRect(cr, obj, 0.0, 0.0, 0.0);
                    return;
                }
            }
        }
        if(pi->frames && pi->frameCount > 0) {
            int idx = pi->curFrame;
            if(idx < 0 || idx >= pi->frameCount) idx = 0;
            pixbuf = pi->frames[idx];
        }
    }
    if(!pixbuf) return;
    imageDrawPixbuf(cr, obj, pixbuf);
    if(localPixbuf) g_object_unref(pixbuf);
}

static void imageCleanup(DlElement *dlElement)
{
    MedmImage *pi;

    if(!dlElement) return;
    pi = (MedmImage *)dlElement->data;
    if(pi) {
        int i;
        imageFreeFrames(pi);
        if(pi->records) {
            for(i = 0; i < MAX_CALC_RECORDS; i++) {
                if(pi->records[i]) medmDestroyRecord(pi->records[i]);
            }
            free((char *)pi->records);
        }
        dlElement->data = NULL;
        free((char *)pi);
    }
    dlElement->widget = NULL;
}

static void imageDestroy(DisplayInfo *displayInfo, DlElement *dlElement)
{
    DlImage *dlImage;

    if(!dlElement) return;
    dlImage = dlElement->structure.image;
    imageCleanup(dlElement);
    if(dlImage->privateData) dlImage->privateData = NULL;
    free((char *)dlImage);
    destroyDlElement(displayInfo, dlElement);
}

static void imageScale(DlElement *dlElement, int xOffset, int yOffset)
{
    DlImage *dlImage = dlElement->structure.image;
    int width, height;

    width = MAX((int)dlImage->object.width + xOffset, 1);
    dlImage->object.width = width;
    height = MAX((int)dlImage->object.height + yOffset, 1);
    dlImage->object.height = height;
}

DlElement *createDlImage(DlElement *pE)
{
    DlImage *dlImage;
    DlElement *dlElement;

    dlImage = (DlImage *)malloc(sizeof(DlImage));
    if(!dlImage) return 0;
    if(pE) {
	*dlImage = *pE->structure.image;
        dlImage->privateData = NULL;
    } else {
	objectAttributeInit(&(dlImage->object));
	dynamicAttributeInit(&(dlImage->dynAttr));
	dlImage->calc[0] = '\0';
	dlImage->imageType = NO_IMAGE;
	dlImage->imageName[0] = '\0';
	dlImage->privateData = NULL;
    }

    if(!(dlElement = createDlElement(DL_Image, (XtPointer)dlImage,
      &imageDlDispatchTable))) {
	free(dlImage);
    }
    return(dlElement);
}

DlElement *parseImage(DisplayInfo *displayInfo)
{
    char token[MAX_TOKEN_LENGTH];
    TOKEN tokenType;
    int nestingLevel = 0;
    DlImage *dlImage = 0;
    DlElement *dlElement = createDlImage(NULL);

    if(!dlElement) return 0;
    dlImage = dlElement->structure.image;
    do {
        switch( (tokenType = getToken(displayInfo,token)) ) {
	case T_WORD:
	    if(!strcmp(token,"object")) {
		parseObject(displayInfo,&(dlImage->object));
	    } else if(!strcmp(token,"dynamic attribute")) {
		parseDynamicAttribute(displayInfo,&(dlImage->dynAttr));
	    } else if(!strcmp(token,"type")) {
		getToken(displayInfo,token);
		getToken(displayInfo,token);
		if(!strcmp(token,"none"))
		  dlImage->imageType = NO_IMAGE;
		else if(!strcmp(token,"gif"))
		  dlImage->imageType = GIF_IMAGE;
		else if(!strcmp(token,"tiff"))
		  dlImage->imageType = TIFF_IMAGE;
	    } else if(!strcmp(token,"image name")) {
		getToken(displayInfo,token);
		getToken(displayInfo,token);
		strcpy(dlImage->imageName,token);
	    } else if(!strcmp(token,"calc")) {
		getToken(displayInfo,token);
		getToken(displayInfo,token);
		strcpy(dlImage->calc,token);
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

    dlImage->privateData = NULL;
    return dlElement;
}

void writeDlImage(FILE *stream, DlElement *dlElement, int level)
{
    int i;
    char indent[16];
    DlImage *dlImage = dlElement->structure.image;

    for(i = 0; i < level; i++) indent[i] = '\t';
    indent[i] = '\0';

    fprintf(stream,"\n%simage {",indent);
    writeDlObject(stream,&(dlImage->object),level+1);
    fprintf(stream,"\n%s\ttype=\"%s\"",indent,
      stringValueTable[dlImage->imageType]);
    if(*dlImage->imageName)
      fprintf(stream,"\n%s\t\"image name\"=\"%s\"",indent,dlImage->imageName);
    if(*dlImage->calc)
      fprintf(stream,"\n%s\tcalc=\"%s\"",indent,dlImage->calc);
    writeDlDynamicAttribute(stream,&(dlImage->dynAttr),level+1);
    fprintf(stream,"\n%s}",indent);
}

static void imageInheritValues(ResourceBundle *pRCB, DlElement *pE)
{
    DlImage *dlImage = pE->structure.image;
    medmGetValues(pRCB,
      IMAGE_CALC_RC, &(dlImage->calc),
      VIS_RC,        &(dlImage->dynAttr.vis),
      VIS_CALC_RC,   &(dlImage->dynAttr.calc),
      CHAN_A_RC,     &(dlImage->dynAttr.chan[0]),
      CHAN_B_RC,     &(dlImage->dynAttr.chan[1]),
      CHAN_C_RC,     &(dlImage->dynAttr.chan[2]),
      CHAN_D_RC,     &(dlImage->dynAttr.chan[3]),
      -1);
}

static void imageGetValues(ResourceBundle *pRCB, DlElement *pE)
{
    DlImage *dlImage = pE->structure.image;
    medmGetValues(pRCB,
      X_RC,          &(dlImage->object.x),
      Y_RC,          &(dlImage->object.y),
      WIDTH_RC,      &(dlImage->object.width),
      HEIGHT_RC,     &(dlImage->object.height),
      IMAGE_TYPE_RC, &(dlImage->imageType),
      IMAGE_NAME_RC, &(dlImage->imageName),
      IMAGE_CALC_RC, &(dlImage->calc),
      VIS_RC,        &(dlImage->dynAttr.vis),
      VIS_CALC_RC,   &(dlImage->dynAttr.calc),
      CHAN_A_RC,     &(dlImage->dynAttr.chan[0]),
      CHAN_B_RC,     &(dlImage->dynAttr.chan[1]),
      CHAN_C_RC,     &(dlImage->dynAttr.chan[2]),
      CHAN_D_RC,     &(dlImage->dynAttr.chan[3]),
      -1);
}
