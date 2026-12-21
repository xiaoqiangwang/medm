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
 * GTK4 port of medmPixmap.c.
 * Uses the original medmPix25.xpm bitmap icon definitions and XImage
 * structure layout; the palette icon lookup converts an XImage into a
 * GdkPixbuf for the GTK object palette.
 */

#include "medm.h"

#include "medmPix25.xpm"

#ifndef XYBitmap
#  define XYBitmap 0
#endif
#ifndef LSBFirst
#  define LSBFirst 0
#endif
#ifndef MSBFirst
#  define MSBFirst 1
#endif

static XImage arc25, bar25, byte25, bezierCurve25, cartesianPlot25, choiceButton25,
  image25, indicator25, line25, menu25, messageButton25, meter25,
  oval25, polygon25, polyline25, rectangle25, relatedDisplay25,
  select25, shellCommand25, wheelSwitch25, stripChart25, surfacePlot25, text25,
  textEntry25, textUpdate25, valuator25;

static Boolean medmPixmapImagesInitialized = False;

#define MEDM_INIT_PALETTE_IMAGE(img, prefix) \
    do { \
        img.width = prefix##_width; \
        img.height = prefix##_height; \
        img.data = (char *)prefix##_bits; \
        img.xoffset = 0; \
        img.format = XYBitmap; \
        img.byte_order = MSBFirst; \
        img.bitmap_pad = 8; \
        img.bitmap_bit_order = LSBFirst; \
        img.bitmap_unit = 8; \
        img.depth = 1; \
        img.bytes_per_line = 4; \
        img.obdata = NULL; \
    } while(0)

/*
 * initialize the image cache with the bitmap images used in the
 *	generation of pixmaps
 *	(should probably throw these away on exit too)
 */
void medmInitializeImageCache()
{
    MEDM_INIT_PALETTE_IMAGE(arc25, arc25);
    MEDM_INIT_PALETTE_IMAGE(bar25, bar25);
    MEDM_INIT_PALETTE_IMAGE(byte25, byte25);
    MEDM_INIT_PALETTE_IMAGE(bezierCurve25, bezierCurve25);
    MEDM_INIT_PALETTE_IMAGE(cartesianPlot25, cartesianPlot25);
    MEDM_INIT_PALETTE_IMAGE(choiceButton25, choiceButton25);
    MEDM_INIT_PALETTE_IMAGE(image25, image25);
    MEDM_INIT_PALETTE_IMAGE(indicator25, indicator25);
    MEDM_INIT_PALETTE_IMAGE(line25, line25);
    MEDM_INIT_PALETTE_IMAGE(menu25, menu25);
    MEDM_INIT_PALETTE_IMAGE(messageButton25, messageButton25);
    MEDM_INIT_PALETTE_IMAGE(meter25, meter25);
    MEDM_INIT_PALETTE_IMAGE(oval25, oval25);
    MEDM_INIT_PALETTE_IMAGE(polygon25, polygon25);
    MEDM_INIT_PALETTE_IMAGE(polyline25, polyline25);
    MEDM_INIT_PALETTE_IMAGE(rectangle25, rectangle25);
    MEDM_INIT_PALETTE_IMAGE(relatedDisplay25, relatedDisplay25);
    MEDM_INIT_PALETTE_IMAGE(select25, select25);
    MEDM_INIT_PALETTE_IMAGE(shellCommand25, shellCommand25);
    MEDM_INIT_PALETTE_IMAGE(wheelSwitch25, wheelSwitch25);
    MEDM_INIT_PALETTE_IMAGE(stripChart25, stripChart25);
    MEDM_INIT_PALETTE_IMAGE(surfacePlot25, surfacePlot25);
    MEDM_INIT_PALETTE_IMAGE(text25, text25);
    MEDM_INIT_PALETTE_IMAGE(textEntry25, textEntry25);
    MEDM_INIT_PALETTE_IMAGE(textUpdate25, textUpdate25);
    MEDM_INIT_PALETTE_IMAGE(valuator25, valuator25);
    medmPixmapImagesInitialized = True;
}

/*
 * clean out the image cache
 */
void medmClearImageCache()
{
    medmPixmapImagesInitialized = False;
}

typedef struct {
    const char *name;
    XImage *image;
} MedmPaletteImageEntry;

static const MedmPaletteImageEntry medmPaletteImages[] = {
    {"rectangle", &rectangle25},
    {"oval", &oval25},
    {"arc", &arc25},
    {"text", &text25},
    {"polyline", &polyline25},
    {"line", &line25},
    {"polygon", &polygon25},
    {"image", &image25},
    {"meter", &meter25},
    {"bar", &bar25},
    {"stripChart", &stripChart25},
    {"textUpdate", &textUpdate25},
    {"indicator", &indicator25},
    {"cartesianPlot", &cartesianPlot25},
    {"byte", &byte25},
    {"choiceButton", &choiceButton25},
    {"textEntry", &textEntry25},
    {"messageButton", &messageButton25},
    {"menu", &menu25},
    {"slider", &valuator25},
    {"relatedDisplay", &relatedDisplay25},
    {"shellCommand", &shellCommand25},
    {"wheelSwitch", &wheelSwitch25},
    {"select", &select25},
    {"bezierCurve", &bezierCurve25},
    {"surfacePlot", &surfacePlot25},
    {NULL, NULL}
};

static XImage *medmPaletteImageFind(const char *name)
{
    const MedmPaletteImageEntry *p;

    if(!name) return NULL;
    for(p = medmPaletteImages; p->name; p++) {
        if(strcmp(p->name, name) == 0) return p->image;
    }
    return NULL;
}

static GdkPixbuf *medmPaletteImageToPixbuf(const XImage *image)
{
    GdkPixbuf *pb;
    guchar *pixels;
    int stride, x, y, shift;

    if(!image || !image->data || image->width <= 0 || image->height <= 0)
        return NULL;
    pb = gdk_pixbuf_new(GDK_COLORSPACE_RGB, TRUE, 8,
                        image->width, image->height);
    if(!pb) return NULL;
    pixels = gdk_pixbuf_get_pixels(pb);
    stride = gdk_pixbuf_get_rowstride(pb);
    for(y = 0; y < image->height; y++) {
        const unsigned char *src =
            (const unsigned char *)image->data + y * image->bytes_per_line;
        guchar *dst = pixels + y * stride;
        for(x = 0; x < image->width; x++) {
            int set;
            if(image->bitmap_bit_order == MSBFirst) shift = 7 - (x % 8);
            else shift = x % 8;
            set = (src[x / 8] >> shift) & 1;
            dst[x * 4 + 0] = 0;
            dst[x * 4 + 1] = 0;
            dst[x * 4 + 2] = 0;
            dst[x * 4 + 3] = (guchar)(set ? 255 : 0);
        }
    }
    return pb;
}

GdkPixbuf *medmPalettePixbufNew(const char *name)
{
    XImage *image;

    if(!medmPixmapImagesInitialized) medmInitializeImageCache();
    image = medmPaletteImageFind(name);
    if(!image) return NULL;
    return medmPaletteImageToPixbuf(image);
}
