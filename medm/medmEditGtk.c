/*************************************************************************\
* Copyright (c) 2002 The University of Chicago, as Operator of Argonne
* National Laboratory.
* Copyright (c) 2002 The Regents of the University of California, as
* Operator of Los Alamos National Laboratory.
* This file is distributed subject to a Software License Agreement found
* in the file LICENSE that is included with this distribution.
\*************************************************************************/
/*
 * GTK4/Cairo edit-mode interaction:
 *   selection, rubberband selection, move, resize (handles/Ctrl-Btn2),
 *   keyboard move/resize, delete, select-all, grid overlay and saving.
 */

#include "medm.h"
#include <math.h>
#include <errno.h>
#include <sys/stat.h>
#include <unistd.h>
#include <glib/gstdio.h>

static const char *templateSuffix = ".template";

#define EDIT_HANDLE_COUNT 8

#define HANDLE_LEFT   1
#define HANDLE_RIGHT  2
#define HANDLE_TOP    4
#define HANDLE_BOTTOM 8

enum {
    EDIT_HANDLE_NW = 0,
    EDIT_HANDLE_N,
    EDIT_HANDLE_NE,
    EDIT_HANDLE_E,
    EDIT_HANDLE_SE,
    EDIT_HANDLE_S,
    EDIT_HANDLE_SW,
    EDIT_HANDLE_W
};

static const int editHandleFlags[EDIT_HANDLE_COUNT] = {
    HANDLE_LEFT | HANDLE_TOP,
    HANDLE_TOP,
    HANDLE_RIGHT | HANDLE_TOP,
    HANDLE_RIGHT,
    HANDLE_RIGHT | HANDLE_BOTTOM,
    HANDLE_BOTTOM,
    HANDLE_LEFT | HANDLE_BOTTOM,
    HANDLE_LEFT
};

static const char *editHandleCursorNames[EDIT_HANDLE_COUNT] = {
    "nw-resize",
    "n-resize",
    "ne-resize",
    "e-resize",
    "se-resize",
    "s-resize",
    "sw-resize",
    "w-resize"
};

static void editDiscardResizeGeom(MedmEditState *es);
static void editRestoreResizeGeom(MedmEditState *es);
static void editDiscardKbdResizeGeom(MedmEditState *es);
static void editRestoreVertexPoint(MedmEditState *es);
static void editDisplayResizeResetBaseline(MedmEditState *es);
static void editActiveGuidePositions(MedmEditState *es,
                                     double bx0, double by0,
                                     double bx1, double by1,
                                     double ax[3], int *nax,
                                     double ay[3], int *nay);
static Boolean editFindAxisSnap(DisplayInfo *di, MedmEditState *es,
                                const double *active, int nActive,
                                Boolean vertical,
                                double bx0, double by0,
                                double bx1, double by1,
                                double *corrOut);
static void editSnapMoveBounds(DisplayInfo *di, MedmEditState *es,
                               double bx0, double by0,
                               double bx1, double by1,
                               int *moveDX, int *moveDY);

static void editDraftReset(MedmEditState *es)
{
    if(!es) return;
    if(es->draftPoints) {
        free(es->draftPoints);
        es->draftPoints = NULL;
    }
    es->draftCount = 0;
    es->draftCapacity = 0;
    es->draftSimpleLine = False;
    es->draftPolygon = False;
}

void medmEditStateInit(MedmEditState *es)
{
    if(!es) return;
    memset(es, 0, sizeof(*es));
    es->action = MEDM_EDIT_NONE;
    es->selection = g_ptr_array_new();
}

void medmEditStateFree(MedmEditState *es)
{
    if(!es) return;
    editDraftReset(es);
    editDiscardResizeGeom(es);
    editDiscardKbdResizeGeom(es);
    editDisplayResizeResetBaseline(es);
    if(es->selection) {
        g_ptr_array_free(es->selection, TRUE);
        es->selection = NULL;
    }
}

/* ------------------------------------------------------------------ */
/* Helpers                                                            */
/* ------------------------------------------------------------------ */
static DlObject *editObject(DlElement *el)
{
    if(!el) return NULL;
    return &(el->structure.composite->object);
}

static void editCanvasSize(DisplayInfo *di, int *width, int *height)
{
    DlElement *pD;

    if(width && *width <= 0) {
        pD = di && di->dlElementList ? FirstDlElement(di->dlElementList) : NULL;
        if(pD && pD->type == DL_Display) {
            *width = (int)pD->structure.display->object.width;
        } else {
            *width = 1;
        }
    }
    if(height && *height <= 0) {
        pD = di && di->dlElementList ? FirstDlElement(di->dlElementList) : NULL;
        if(pD && pD->type == DL_Display) {
            *height = (int)pD->structure.display->object.height;
        } else {
            *height = 1;
        }
    }
}

static Boolean editSelected(MedmEditState *es, DlElement *el)
{
    guint i;

    if(!es || !es->selection || !el) return False;
    for(i = 0; i < es->selection->len; i++) {
        if(g_ptr_array_index(es->selection, i) == el) return True;
    }
    return False;
}

static void editSelectionAdd(MedmEditState *es, DlElement *el)
{
    if(!es || !es->selection || !el) return;
    if(!editSelected(es, el)) g_ptr_array_add(es->selection, el);
}

static void editSelectionRemove(MedmEditState *es, DlElement *el)
{
    guint i;

    if(!es || !es->selection || !el) return;
    for(i = 0; i < es->selection->len; i++) {
        if(g_ptr_array_index(es->selection, i) == el) {
            g_ptr_array_remove_index(es->selection, i);
            return;
        }
    }
}

static void editSelectionClear(MedmEditState *es)
{
    if(es && es->selection) g_ptr_array_set_size(es->selection, 0);
}

static void editChanged(DisplayInfo *di)
{
    if(!di) return;
    medmMarkDisplayBeingEdited(di);
    medmRequestRedraw(di);
}

static void editGeometryChanged(DisplayInfo *di)
{
    editChanged(di);
    medmResourcePaletteRefresh();
}

/* ------------------------------------------------------------------ */
/* Geometry snapshots for stable live resizing                        */
/* ------------------------------------------------------------------ */
typedef struct _EditGeomNode {
    DlElement *el;
    int x, y;
    unsigned int width, height;
    XPoint *points;
    int nPoints;
    struct _EditGeomNode **children;
    int nChildren;
} EditGeomNode;

typedef struct {
    EditGeomNode **nodes;
    int count;
} EditGeomSet;

static EditGeomNode *editCaptureGeomNode(DlElement *el)
{
    EditGeomNode *node;
    DlObject *po;

    if(!el || el->type == DL_Display || el->type == DL_Element) return NULL;
    node = (EditGeomNode *)calloc(1, sizeof(EditGeomNode));
    if(!node) return NULL;
    po = editObject(el);
    if(!po) {
        free(node);
        return NULL;
    }
    node->el = el;
    node->x = po->x;
    node->y = po->y;
    node->width = po->width;
    node->height = po->height;
    if(el->type == DL_Polyline) {
        DlPolyline *pl = el->structure.polyline;
        node->nPoints = pl->nPoints;
        if(pl->nPoints > 0 && pl->points) {
            node->points = (XPoint *)malloc((size_t)pl->nPoints * sizeof(XPoint));
            if(node->points) {
                memcpy(node->points, pl->points,
                       (size_t)pl->nPoints * sizeof(XPoint));
            }
        }
    } else if(el->type == DL_Polygon) {
        DlPolygon *pg = el->structure.polygon;
        node->nPoints = pg->nPoints;
        if(pg->nPoints > 0 && pg->points) {
            node->points = (XPoint *)malloc((size_t)pg->nPoints * sizeof(XPoint));
            if(node->points) {
                memcpy(node->points, pg->points,
                       (size_t)pg->nPoints * sizeof(XPoint));
            }
        }
    } else if(el->type == DL_Composite) {
        DlComposite *dc = el->structure.composite;
        DlElement *child;
        int n = 0, i = 0;
        if(dc->dlElementList) {
            child = FirstDlElement(dc->dlElementList);
            while(child) { if(child->type != DL_Display) n++; child = child->next; }
        }
        if(n > 0) {
            node->children = (EditGeomNode **)calloc((size_t)n,
                                                     sizeof(EditGeomNode *));
            if(node->children) {
                child = FirstDlElement(dc->dlElementList);
                while(child && i < n) {
                    if(child->type != DL_Display) {
                        node->children[i] = editCaptureGeomNode(child);
                        if(node->children[i]) i++;
                    }
                    child = child->next;
                }
                node->nChildren = i;
            }
        }
    }
    return node;
}

static void editFreeGeomNode(EditGeomNode *node)
{
    int i;

    if(!node) return;
    if(node->points) free(node->points);
    for(i = 0; i < node->nChildren; i++) editFreeGeomNode(node->children[i]);
    if(node->children) free(node->children);
    free(node);
}

static void editRestoreGeomNode(EditGeomNode *node)
{
    DlObject *po;
    int i;

    if(!node || !node->el) return;
    po = editObject(node->el);
    if(po) {
        po->x = node->x;
        po->y = node->y;
        po->width = node->width;
        po->height = node->height;
    }
    if(node->el->type == DL_Polyline) {
        DlPolyline *pl = node->el->structure.polyline;
        if(node->points && pl->points && pl->nPoints == node->nPoints &&
           node->nPoints > 0) {
            memcpy(pl->points, node->points,
                   (size_t)node->nPoints * sizeof(XPoint));
        }
    } else if(node->el->type == DL_Polygon) {
        DlPolygon *pg = node->el->structure.polygon;
        if(node->points && pg->points && pg->nPoints == node->nPoints &&
           node->nPoints > 0) {
            memcpy(pg->points, node->points,
                   (size_t)node->nPoints * sizeof(XPoint));
        }
    }
    for(i = 0; i < node->nChildren; i++) editRestoreGeomNode(node->children[i]);
}

static EditGeomSet *editCaptureGeomSet(MedmEditState *es)
{
    EditGeomSet *set;
    guint i;
    int n = 0, k = 0;

    if(!es || !es->selection) return NULL;
    for(i = 0; i < es->selection->len; i++) {
        DlElement *el = (DlElement *)g_ptr_array_index(es->selection, i);
        if(el && el->type != DL_Display && el->type != DL_Element) n++;
    }
    if(n < 1) return NULL;
    set = (EditGeomSet *)calloc(1, sizeof(EditGeomSet));
    if(!set) return NULL;
    set->nodes = (EditGeomNode **)calloc((size_t)n, sizeof(EditGeomNode *));
    if(!set->nodes) {
        free(set);
        return NULL;
    }
    for(i = 0; i < es->selection->len && k < n; i++) {
        DlElement *el = (DlElement *)g_ptr_array_index(es->selection, i);
        if(el && el->type != DL_Display && el->type != DL_Element) {
            set->nodes[k] = editCaptureGeomNode(el);
            if(set->nodes[k]) k++;
        }
    }
    set->count = k;
    if(k < 1) {
        free(set->nodes);
        free(set);
        return NULL;
    }
    return set;
}

static void editRestoreGeomSet(EditGeomSet *set)
{
    int i;
    if(!set) return;
    for(i = 0; i < set->count; i++) editRestoreGeomNode(set->nodes[i]);
}

static void editFreeGeomSet(EditGeomSet *set)
{
    int i;
    if(!set) return;
    for(i = 0; i < set->count; i++) editFreeGeomNode(set->nodes[i]);
    free(set->nodes);
    free(set);
}

/* ------------------------------------------------------------------ */
/* Command-based edit undo primitives                                 */
/* ------------------------------------------------------------------ */
static Boolean editElementInList(DlList *list, DlElement *el)
{
    DlElement *pE;

    if(!list || !el) return False;
    pE = FirstDlElement(list);
    while(pE) {
        if(pE == el) return True;
        pE = pE->next;
    }
    return False;
}

static DlElement **editCaptureTopOrder(DisplayInfo *di, int *countOut)
{
    DlElement **arr;
    DlElement *pE;
    int n, i = 0;

    if(countOut) *countOut = 0;
    if(!di || !di->dlElementList) return NULL;
    n = (int)di->dlElementList->count;
    if(n <= 0) return NULL;
    arr = (DlElement **)malloc((size_t)n * sizeof(DlElement *));
    if(!arr) return NULL;
    pE = FirstDlElement(di->dlElementList);
    while(pE && i < n) {
        arr[i++] = pE;
        pE = pE->next;
    }
    if(i == 0) {
        free(arr);
        return NULL;
    }
    if(countOut) *countOut = i;
    return arr;
}

static void editApplyTopOrder(DisplayInfo *di, DlElement **order, int count)
{
    DlElement *pE;
    int i;

    if(!di || !di->dlElementList) return;
    while((pE = FirstDlElement(di->dlElementList)) != NULL) {
        removeDlElement(di->dlElementList, pE);
    }
    for(i = 0; i < count; i++) {
        if(order && order[i]) appendDlElement(di->dlElementList, order[i]);
    }
}

static void editDetachChildrenNoDestroy(DlList *list)
{
    DlElement *pE;

    if(!list) return;
    while((pE = FirstDlElement(list)) != NULL) {
        removeDlElement(list, pE);
    }
}

static void editDestroyDetachedElement(DisplayInfo *di, DlElement *el)
{
    if(!el) return;
    if(el->run && el->run->destroy) el->run->destroy(di, el);
    else genericDestroy(di, el);
}

static Boolean editGeomNodeEqual(const EditGeomNode *a, const EditGeomNode *b)
{
    int i;

    if(a == b) return True;
    if(!a || !b) return False;
    if(a->el != b->el || a->x != b->x || a->y != b->y ||
       a->width != b->width || a->height != b->height ||
       a->nPoints != b->nPoints || a->nChildren != b->nChildren) {
        return False;
    }
    if(a->nPoints > 0) {
        if(!a->points || !b->points) return False;
        if(memcmp(a->points, b->points,
                  (size_t)a->nPoints * sizeof(XPoint)) != 0) return False;
    }
    for(i = 0; i < a->nChildren; i++) {
        if(!editGeomNodeEqual(a->children[i], b->children[i])) return False;
    }
    return True;
}

static Boolean editGeomSetsEqual(const EditGeomSet *a, const EditGeomSet *b)
{
    int i;

    if(a == b) return True;
    if(!a || !b || a->count != b->count) return False;
    for(i = 0; i < a->count; i++) {
        if(!editGeomNodeEqual(a->nodes[i], b->nodes[i])) return False;
    }
    return True;
}

#define EDIT_GEOM_MERGE_NONE 0
#define EDIT_GEOM_MERGE_MOVE 1

typedef struct {
    MedmUndoCommand base;
    DisplayInfo *di;
    EditGeomSet *before;
    EditGeomSet *after;
    int mergeTag;
} EditGeomUndoCommand;

static void editGeomUndoRefresh(EditGeomUndoCommand *cmd)
{
    if(!cmd || !cmd->di) return;
    medmMarkDisplayBeingEdited(cmd->di);
    medmRequestRedraw(cmd->di);
    medmResourcePaletteRefresh();
}

static void editGeomCommandUndo(MedmUndoCommand *base)
{
    EditGeomUndoCommand *cmd = (EditGeomUndoCommand *)base;

    if(!cmd) return;
    editRestoreGeomSet(cmd->before);
    editGeomUndoRefresh(cmd);
}

static void editGeomCommandRedo(MedmUndoCommand *base)
{
    EditGeomUndoCommand *cmd = (EditGeomUndoCommand *)base;

    if(!cmd) return;
    editRestoreGeomSet(cmd->after);
    editGeomUndoRefresh(cmd);
}

static void editGeomCommandFree(MedmUndoCommand *base)
{
    EditGeomUndoCommand *cmd = (EditGeomUndoCommand *)base;

    if(!cmd) return;
    editFreeGeomSet(cmd->before);
    editFreeGeomSet(cmd->after);
    free(cmd);
}

/* Merge a newly pushed geometry command into the immediately preceding one
   when it continues from that command's resulting geometry on the same
   elements (e.g. repeated arrow-key moves).  The merged command keeps the
   original before-state and the newest after-state. */
static Boolean editGeomCommandMerge(MedmUndoCommand *prevBase,
                                    MedmUndoCommand *nextBase)
{
    EditGeomUndoCommand *prev = (EditGeomUndoCommand *)prevBase;
    EditGeomUndoCommand *next = (EditGeomUndoCommand *)nextBase;

    if(!prev || !next) return False;
    if(nextBase->undo != editGeomCommandUndo) return False;
    if(prev->mergeTag == EDIT_GEOM_MERGE_NONE ||
       prev->mergeTag != next->mergeTag) return False;
    if(prev->di != next->di) return False;
    if(!editGeomSetsEqual(prev->after, next->before)) return False;
    /* Do not collapse a complete reversal into a no-op undo step. */
    if(editGeomSetsEqual(prev->before, next->after)) return False;
    editFreeGeomSet(prev->after);
    prev->after = next->after;
    next->after = NULL;
    return True;
}

static EditGeomUndoCommand *editPushGeomCommandTag(DisplayInfo *di,
                                                   EditGeomSet *before,
                                                   EditGeomSet *after,
                                                   int mergeTag)
{
    EditGeomUndoCommand *cmd;

    if(!di || !before || !after || editGeomSetsEqual(before, after)) {
        editFreeGeomSet(before);
        editFreeGeomSet(after);
        return NULL;
    }
    cmd = (EditGeomUndoCommand *)calloc(1, sizeof(EditGeomUndoCommand));
    if(!cmd) {
        editFreeGeomSet(before);
        editFreeGeomSet(after);
        return NULL;
    }
    cmd->base.undo = editGeomCommandUndo;
    cmd->base.redo = editGeomCommandRedo;
    cmd->base.freeCmd = editGeomCommandFree;
    cmd->di = di;
    cmd->before = before;
    cmd->after = after;
    cmd->mergeTag = mergeTag;
    if(mergeTag != EDIT_GEOM_MERGE_NONE) {
        cmd->base.merge = editGeomCommandMerge;
    }
    medmUndoPush(di, (MedmUndoCommand *)cmd);
    return cmd;
}

static EditGeomUndoCommand *editPushGeomCommand(DisplayInfo *di,
                                                EditGeomSet *before,
                                                EditGeomSet *after)
{
    return editPushGeomCommandTag(di, before, after, EDIT_GEOM_MERGE_NONE);
}

/* Window-manager resize undo command: restores display dimensions, the
   scaled geometry of selected elements, and the window size itself. */
typedef struct {
    MedmUndoCommand base;
    DisplayInfo *di;
    EditGeomSet *before;
    EditGeomSet *after;
    int beforeW, beforeH;
    int afterW, afterH;
} EditDisplayResizeCommand;

static void editDisplayResizeApply(EditDisplayResizeCommand *cmd,
                                   Boolean redo)
{
    DlElement *pD;
    int w, h;

    if(!cmd || !cmd->di || !cmd->di->dlElementList) return;
    pD = FirstDlElement(cmd->di->dlElementList);
    if(!pD || pD->type != DL_Display || !pD->structure.display) return;
    w = redo ? cmd->afterW : cmd->beforeW;
    h = redo ? cmd->afterH : cmd->beforeH;
    pD->structure.display->object.width = (unsigned int)w;
    pD->structure.display->object.height = (unsigned int)h;
    globalResourceBundle.width = (unsigned int)w;
    globalResourceBundle.height = (unsigned int)h;
    editRestoreGeomSet(redo ? cmd->after : cmd->before);
    medmGtkSetWindowSize(cmd->di, w, h);
    medmMarkDisplayBeingEdited(cmd->di);
    medmRequestRedraw(cmd->di);
    medmResourcePaletteRefresh();
}

static void editDisplayResizeCommandUndo(MedmUndoCommand *base)
{
    editDisplayResizeApply((EditDisplayResizeCommand *)base, False);
}

static void editDisplayResizeCommandRedo(MedmUndoCommand *base)
{
    editDisplayResizeApply((EditDisplayResizeCommand *)base, True);
}

static void editDisplayResizeCommandFree(MedmUndoCommand *base)
{
    EditDisplayResizeCommand *cmd = (EditDisplayResizeCommand *)base;

    if(!cmd) return;
    editFreeGeomSet(cmd->before);
    editFreeGeomSet(cmd->after);
    free(cmd);
}

static Boolean editDisplayResizeMerge(MedmUndoCommand *prevBase,
                                      MedmUndoCommand *nextBase)
{
    EditDisplayResizeCommand *prev =
        (EditDisplayResizeCommand *)prevBase;
    EditDisplayResizeCommand *next =
        (EditDisplayResizeCommand *)nextBase;

    if(!prev || !next) return False;
    if(nextBase->undo != editDisplayResizeCommandUndo) return False;
    if(prev->di != next->di) return False;
    if(prev->afterW != next->beforeW ||
       prev->afterH != next->beforeH) return False;
    if(!editGeomSetsEqual(prev->after, next->before)) return False;
    /* Do not collapse a complete reversal into a no-op command. */
    if(prev->beforeW == next->afterW && prev->beforeH == next->afterH &&
       editGeomSetsEqual(prev->before, next->after)) return False;
    editFreeGeomSet(prev->after);
    prev->after = next->after;
    next->after = NULL;
    prev->afterW = next->afterW;
    prev->afterH = next->afterH;
    return True;
}

static void editPushDisplayResizeCommand(DisplayInfo *di,
        EditGeomSet *before, EditGeomSet *after,
        int oldW, int oldH, int newW, int newH)
{
    EditDisplayResizeCommand *cmd;

    if(!di) {
        editFreeGeomSet(before);
        editFreeGeomSet(after);
        return;
    }
    if(oldW == newW && oldH == newH &&
       editGeomSetsEqual(before, after)) {
        editFreeGeomSet(before);
        editFreeGeomSet(after);
        return;
    }
    cmd = (EditDisplayResizeCommand *)calloc(1, sizeof(*cmd));
    if(!cmd) {
        editFreeGeomSet(before);
        editFreeGeomSet(after);
        return;
    }
    cmd->base.undo = editDisplayResizeCommandUndo;
    cmd->base.redo = editDisplayResizeCommandRedo;
    cmd->base.merge = editDisplayResizeMerge;
    cmd->base.freeCmd = editDisplayResizeCommandFree;
    cmd->di = di;
    cmd->before = before;
    cmd->after = after;
    cmd->beforeW = oldW;
    cmd->beforeH = oldH;
    cmd->afterW = newW;
    cmd->afterH = newH;
    medmUndoPush(di, (MedmUndoCommand *)cmd);
}

static EditGeomSet *editCaptureDisplayElements(DisplayInfo *di)
{
    EditGeomSet *set;
    DlElement *pE;
    int n = 0, k = 0;

    if(!di || !di->dlElementList) return NULL;
    pE = FirstDlElement(di->dlElementList);
    while(pE) {
        if(pE->type != DL_Display && pE->type != DL_Element) n++;
        pE = pE->next;
    }
    if(n < 1) return NULL;
    set = (EditGeomSet *)calloc(1, sizeof(EditGeomSet));
    if(!set) return NULL;
    set->nodes = (EditGeomNode **)calloc((size_t)n, sizeof(EditGeomNode *));
    if(!set->nodes) {
        free(set);
        return NULL;
    }
    pE = FirstDlElement(di->dlElementList);
    while(pE && k < n) {
        if(pE->type != DL_Display && pE->type != DL_Element) {
            set->nodes[k] = editCaptureGeomNode(pE);
            if(set->nodes[k]) k++;
        }
        pE = pE->next;
    }
    set->count = k;
    if(k < 1) {
        free(set->nodes);
        free(set);
        return NULL;
    }
    return set;
}

Boolean medmDisplayResizeBaseValid(DisplayInfo *di, void *basePtr)
{
    EditGeomSet *set = (EditGeomSet *)basePtr;
    DlElement *pE;
    int k = 0;

    if(!di || !di->dlElementList || !set) return False;
    pE = FirstDlElement(di->dlElementList);
    while(pE) {
        if(pE->type != DL_Display && pE->type != DL_Element) {
            if(k >= set->count || set->nodes[k]->el != pE) return False;
            k++;
        }
        pE = pE->next;
    }
    return k == set->count ? True : False;
}

void *medmDisplayResizeCapture(DisplayInfo *di)
{
    return (void *)editCaptureDisplayElements(di);
}

void medmDisplayResizeFree(void *base)
{
    editFreeGeomSet((EditGeomSet *)base);
}

void medmDisplayResizeInvalidate(DisplayInfo *di)
{
    if(!di) return;
    medmDisplayResizeFree(di->executeResizeBase);
    di->executeResizeBase = NULL;
    di->executeResizeBaseW = 0;
    di->executeResizeBaseH = 0;
    di->executeResizeLastW = 0;
    di->executeResizeLastH = 0;
}

void medmDisplayResizeApplyScale(DisplayInfo *di, void *basePtr,
                                 int baseW, int baseH,
                                 int newW, int newH)
{
    EditGeomSet *base = (EditGeomSet *)basePtr;
    DlElement *pE;
    float sX, sY;

    if(!di || !di->dlElementList || !base || baseW < 1 || baseH < 1)
        return;
    if(!medmDisplayResizeBaseValid(di, basePtr)) return;
    sX = (float)newW / (float)baseW;
    sY = (float)newH / (float)baseH;
    editRestoreGeomSet(base);
    pE = FirstDlElement(di->dlElementList);
    while(pE) {
        if(pE->type != DL_Display && pE->type != DL_Element) {
            DlObject *po = editObject(pE);
            if(po) {
                int w0 = (int)po->width;
                int h0 = (int)po->height;
                int xo = (int)(sX * (float)w0 + 0.5) - w0;
                int yo = (int)(sY * (float)h0 + 0.5) - h0;
                if(pE->run && pE->run->scale && (xo || yo)) {
                    pE->run->scale(pE, xo, yo);
                }
                w0 = (int)po->x;
                h0 = (int)po->y;
                xo = (int)(sX * (float)w0 + 0.5) - w0;
                yo = (int)(sY * (float)h0 + 0.5) - h0;
                if(pE->run && pE->run->move && (xo || yo)) {
                    pE->run->move(pE, xo, yo);
                }
            }
        }
        pE = pE->next;
    }
}

static Boolean editSelectionMatchesGeomSet(MedmEditState *es,
                                           EditGeomSet *set)
{
    guint i;
    int k = 0;

    if(!es || !es->selection) return set == NULL ? True : False;
    for(i = 0; i < es->selection->len; i++) {
        DlElement *el = (DlElement *)g_ptr_array_index(es->selection, i);
        if(el && el->type != DL_Display && el->type != DL_Element) {
            if(!set || k >= set->count || set->nodes[k]->el != el) {
                return False;
            }
            k++;
        }
    }
    return set ? (k == set->count) : (k == 0);
}

static void editDisplayResizeResetBaseline(MedmEditState *es)
{
    if(!es) return;
    editFreeGeomSet((EditGeomSet *)es->displayResizeBase);
    es->displayResizeBase = NULL;
    es->displayResizeBaseW = 0;
    es->displayResizeBaseH = 0;
    es->displayResizeLastW = 0;
    es->displayResizeLastH = 0;
    es->displayResizeCmd = NULL;
}

static Boolean editDisplayResizeBaselineValid(DisplayInfo *di,
                                              MedmEditState *es,
                                              int oldW, int oldH)
{
    if(!es || !es->displayResizeCmd) return False;
    if(es->displayResizeLastW != oldW ||
       es->displayResizeLastH != oldH) return False;
    if(medmUndoTopCommand(di) != (MedmUndoCommand *)es->displayResizeCmd)
        return False;
    return editSelectionMatchesGeomSet(es,
                                       (EditGeomSet *)es->displayResizeBase);
}

void *medmEditBeginDisplayResize(DisplayInfo *di, int oldW, int oldH)
{
    MedmEditState *es = di ? medmGtkGetEditState(di) : NULL;

    if(!es) return NULL;
    if(!editDisplayResizeBaselineValid(di, es, oldW, oldH)) {
        editDisplayResizeResetBaseline(es);
        es->displayResizeBase = (void *)editCaptureGeomSet(es);
        es->displayResizeBaseW = oldW;
        es->displayResizeBaseH = oldH;
        es->displayResizeLastW = oldW;
        es->displayResizeLastH = oldH;
    }
    return (void *)editCaptureGeomSet(es);
}

void medmEditScaleDisplayResize(DisplayInfo *di, int newW, int newH)
{
    MedmEditState *es = di ? medmGtkGetEditState(di) : NULL;
    EditGeomSet *base;
    float sX, sY;
    int baseW, baseH;
    guint i;

    if(!es) return;
    base = (EditGeomSet *)es->displayResizeBase;
    baseW = es->displayResizeBaseW;
    baseH = es->displayResizeBaseH;
    if(!base || baseW < 1 || baseH < 1) return;
    if(!editSelectionMatchesGeomSet(es, base)) return;
    sX = (float)newW / (float)baseW;
    sY = (float)newH / (float)baseH;
    editRestoreGeomSet(base);
    for(i = 0; i < es->selection->len; i++) {
        DlElement *el = (DlElement *)g_ptr_array_index(es->selection, i);
        DlObject *po;
        int w0, h0, xo, yo;
        if(!el || el->type == DL_Display || el->type == DL_Element)
            continue;
        po = editObject(el);
        if(!po) continue;
        w0 = (int)po->width;
        h0 = (int)po->height;
        xo = (int)(sX * (float)w0 + 0.5) - w0;
        yo = (int)(sY * (float)h0 + 0.5) - h0;
        if(el->run && el->run->scale && (xo || yo)) {
            el->run->scale(el, xo, yo);
        }
        w0 = (int)po->x;
        h0 = (int)po->y;
        xo = (int)(sX * (float)w0 + 0.5) - w0;
        yo = (int)(sY * (float)h0 + 0.5) - h0;
        if(el->run && el->run->move && (xo || yo)) {
            el->run->move(el, xo, yo);
        }
    }
}

void medmEditCommitDisplayResize(DisplayInfo *di, void *token,
                                 int oldW, int oldH, int newW, int newH)
{
    MedmEditState *es;
    EditGeomSet *before = (EditGeomSet *)token;
    EditGeomSet *after = NULL;

    if(!di) {
        editFreeGeomSet(before);
        return;
    }
    es = medmGtkGetEditState(di);
    if(es) after = editCaptureGeomSet(es);
    editPushDisplayResizeCommand(di, before, after,
                                 oldW, oldH, newW, newH);
    if(es) {
        es->displayResizeLastW = newW;
        es->displayResizeLastH = newH;
        es->displayResizeCmd = (void *)medmUndoTopCommand(di);
    }
}

/* Commit a completed mouse move/resize/vertex gesture.  The baseline
   EditGeomSet was captured in es->resizeGeom when the gesture began. */
static void editCommitGeomGesture(DisplayInfo *di, MedmEditState *es)
{
    EditGeomSet *before, *after;

    if(!es) return;
    if(!es->undoCaptured) {
        editDiscardResizeGeom(es);
        return;
    }
    before = (EditGeomSet *)es->resizeGeom;
    es->resizeGeom = NULL;
    after = editCaptureGeomSet(es);
    editPushGeomCommand(di, before, after);
    es->undoCaptured = False;
}

typedef struct {
    MedmUndoCommand base;
    DisplayInfo *di;
    DlElement **before;
    int beforeCount;
    DlElement **after;
    int afterCount;
    DlElement **owned;
    int ownedCount;
} EditTopologyUndoCommand;

static void editTopologyCommandUndo(MedmUndoCommand *base)
{
    EditTopologyUndoCommand *cmd = (EditTopologyUndoCommand *)base;

    if(!cmd) return;
    editApplyTopOrder(cmd->di, cmd->before, cmd->beforeCount);
    medmUndoRefreshDisplay(cmd->di, NULL);
}

static void editTopologyCommandRedo(MedmUndoCommand *base)
{
    EditTopologyUndoCommand *cmd = (EditTopologyUndoCommand *)base;

    if(!cmd) return;
    editApplyTopOrder(cmd->di, cmd->after, cmd->afterCount);
    medmUndoRefreshDisplay(cmd->di, NULL);
}

static void editTopologyCommandFree(MedmUndoCommand *base)
{
    EditTopologyUndoCommand *cmd = (EditTopologyUndoCommand *)base;
    int i;

    if(!cmd) return;
    for(i = 0; i < cmd->ownedCount; i++) {
        DlElement *el = cmd->owned[i];
        if(!el) continue;
        if(!cmd->di || !cmd->di->dlElementList ||
           !editElementInList(cmd->di->dlElementList, el)) {
            editDestroyDetachedElement(cmd->di, el);
        }
    }
    free(cmd->owned);
    free(cmd->before);
    free(cmd->after);
    free(cmd);
}

static void editPushTopologyCommand(DisplayInfo *di,
                                   DlElement **before, int beforeCount,
                                   DlElement **after, int afterCount,
                                   DlElement **owned, int ownedCount)
{
    EditTopologyUndoCommand *cmd;

    if(!di) {
        free(before);
        free(after);
        free(owned);
        return;
    }
    cmd = (EditTopologyUndoCommand *)calloc(1, sizeof(EditTopologyUndoCommand));
    if(!cmd) {
        free(before);
        free(after);
        free(owned);
        return;
    }
    cmd->base.undo = editTopologyCommandUndo;
    cmd->base.redo = editTopologyCommandRedo;
    cmd->base.freeCmd = editTopologyCommandFree;
    cmd->di = di;
    cmd->before = before;
    cmd->beforeCount = beforeCount;
    cmd->after = after;
    cmd->afterCount = afterCount;
    cmd->owned = owned;
    cmd->ownedCount = ownedCount;
    medmUndoPush(di, (MedmUndoCommand *)cmd);
}

static Boolean editTopOrdersEqual(DlElement **a, int an,
                                  DlElement **b, int bn)
{
    int i;

    if(an != bn) return False;
    for(i = 0; i < an; i++) {
        if(a[i] != b[i]) return False;
    }
    return True;
}

static void editPushOrderChange(DisplayInfo *di, DlElement **before,
                                int beforeCount)
{
    DlElement **after;
    int afterCount = 0;

    after = editCaptureTopOrder(di, &afterCount);
    if(editTopOrdersEqual(before, beforeCount, after, afterCount)) {
        free(before);
        free(after);
        return;
    }
    editPushTopologyCommand(di, before, beforeCount, after, afterCount,
                            NULL, 0);
}

typedef struct {
    MedmUndoCommand base;
    DisplayInfo *di;
    DlElement **before;
    int beforeCount;
    DlElement **after;
    int afterCount;
    DlElement **composites;
    int compositeCount;
    DlElement ***children;
    int *childCounts;
    Boolean isGroup;
} EditCompositeUndoCommand;

static void editCompositeEmptyChildren(EditCompositeUndoCommand *cmd)
{
    int i;

    if(!cmd) return;
    for(i = 0; i < cmd->compositeCount; i++) {
        DlElement *comp = cmd->composites[i];
        DlComposite *dc;
        if(!comp || comp->type != DL_Composite) continue;
        dc = comp->structure.composite;
        if(dc && dc->dlElementList) {
            editDetachChildrenNoDestroy(dc->dlElementList);
        }
    }
}

static void editCompositeAttachChildren(EditCompositeUndoCommand *cmd)
{
    int i, j;

    if(!cmd) return;
    for(i = 0; i < cmd->compositeCount; i++) {
        DlElement *comp = cmd->composites[i];
        DlComposite *dc;
        if(!comp || comp->type != DL_Composite) continue;
        dc = comp->structure.composite;
        if(!dc || !dc->dlElementList) continue;
        for(j = 0; j < cmd->childCounts[i]; j++) {
            DlElement *child = cmd->children[i][j];
            if(child) appendDlElement(dc->dlElementList, child);
        }
    }
}

static void editCompositeUndo(MedmUndoCommand *base)
{
    EditCompositeUndoCommand *cmd = (EditCompositeUndoCommand *)base;

    if(!cmd) return;
    if(cmd->isGroup) editCompositeEmptyChildren(cmd);
    editApplyTopOrder(cmd->di, cmd->before, cmd->beforeCount);
    if(!cmd->isGroup) editCompositeAttachChildren(cmd);
    medmUndoRefreshDisplay(cmd->di, NULL);
}

static void editCompositeRedo(MedmUndoCommand *base)
{
    EditCompositeUndoCommand *cmd = (EditCompositeUndoCommand *)base;

    if(!cmd) return;
    if(!cmd->isGroup) editCompositeEmptyChildren(cmd);
    editApplyTopOrder(cmd->di, cmd->after, cmd->afterCount);
    if(cmd->isGroup) editCompositeAttachChildren(cmd);
    medmUndoRefreshDisplay(cmd->di, NULL);
}

static void editCompositeFree(MedmUndoCommand *base)
{
    EditCompositeUndoCommand *cmd = (EditCompositeUndoCommand *)base;
    int i;

    if(!cmd) return;
    for(i = 0; i < cmd->compositeCount; i++) {
        DlElement *comp = cmd->composites[i];
        DlComposite *dc;
        if(!cmd->di || !cmd->di->dlElementList ||
           !editElementInList(cmd->di->dlElementList, comp)) {
            if(comp && comp->type == DL_Composite) {
                dc = comp->structure.composite;
                if(dc && dc->dlElementList) {
                    editDetachChildrenNoDestroy(dc->dlElementList);
                }
            }
            editDestroyDetachedElement(cmd->di, comp);
        }
    }
    if(cmd->children) {
        for(i = 0; i < cmd->compositeCount; i++) free(cmd->children[i]);
    }
    free(cmd->children);
    free(cmd->childCounts);
    free(cmd->composites);
    free(cmd->before);
    free(cmd->after);
    free(cmd);
}

static EditCompositeUndoCommand *editPushCompositeCommand(DisplayInfo *di,
        Boolean isGroup,
        DlElement **before, int beforeCount,
        DlElement **after, int afterCount,
        DlElement **composites, int compositeCount,
        DlElement ***children, int *childCounts)
{
    EditCompositeUndoCommand *cmd;

    if(!di) return NULL;
    cmd = (EditCompositeUndoCommand *)calloc(1,
                                               sizeof(EditCompositeUndoCommand));
    if(!cmd) return NULL;
    cmd->base.undo = editCompositeUndo;
    cmd->base.redo = editCompositeRedo;
    cmd->base.freeCmd = editCompositeFree;
    cmd->di = di;
    cmd->isGroup = isGroup;
    cmd->before = before;
    cmd->beforeCount = beforeCount;
    cmd->after = after;
    cmd->afterCount = afterCount;
    cmd->composites = composites;
    cmd->compositeCount = compositeCount;
    cmd->children = children;
    cmd->childCounts = childCounts;
    medmUndoPush(di, (MedmUndoCommand *)cmd);
    return cmd;
}

static void editDiscardResizeGeom(MedmEditState *es)
{
    if(!es || !es->resizeGeom) return;
    editFreeGeomSet((EditGeomSet *)es->resizeGeom);
    es->resizeGeom = NULL;
}

static void editRestoreResizeGeom(MedmEditState *es)
{
    if(!es || !es->resizeGeom) return;
    editRestoreGeomSet((EditGeomSet *)es->resizeGeom);
}

static void editDiscardKbdResizeGeom(MedmEditState *es)
{
    if(!es) return;
    if(es->kbdResizeGeom) {
        editFreeGeomSet((EditGeomSet *)es->kbdResizeGeom);
        es->kbdResizeGeom = NULL;
    }
    es->kbdUndoCommand = NULL;
    es->kbdResizeDX = 0;
    es->kbdResizeDY = 0;
}

void medmEditDiscardKeyboardResize(MedmEditState *es)
{
    editDiscardKbdResizeGeom(es);
}

static Boolean editKbdResizeMatches(MedmEditState *es)
{
    EditGeomSet *set;
    guint i;
    int n = 0, k;

    if(!es || !es->selection) return False;
    set = (EditGeomSet *)es->kbdResizeGeom;
    if(!set) return False;
    for(i = 0; i < es->selection->len; i++) {
        DlElement *el = (DlElement *)g_ptr_array_index(es->selection, i);
        if(el && el->type != DL_Display && el->type != DL_Element) n++;
    }
    if(n != set->count) return False;
    for(k = 0; k < set->count; k++) {
        if(!editSelected(es, set->nodes[k]->el)) return False;
    }
    return True;
}

/* ------------------------------------------------------------------ */
/* Cloning / undo / clipboard helpers                                 */
/* ------------------------------------------------------------------ */
static DlList *editClipboard = NULL;

static DlElement *editCloneElement(DlElement *el)
{
    if(!el || el->type == DL_Display || el->type == DL_Element) return NULL;
    if(el->run && el->run->create) return el->run->create(el);
    return NULL;
}

static void editDestroyList(DlList *list)
{
    DlElement *pE, *next;

    if(!list) return;
    pE = list->head ? list->head->next : NULL;
    while(pE) {
        next = pE->next;
        removeDlElement(list, pE);
        if(pE->run && pE->run->destroy) pE->run->destroy(NULL, pE);
        else genericDestroy(NULL, pE);
        pE = next;
    }
}

void createUndoInfo(DisplayInfo *displayInfo)
{
    medmUndoEnsure(displayInfo);
}

void clearUndoInfo(DisplayInfo *displayInfo)
{
    medmUndoClear(displayInfo);
}

/* Legacy entry point retained for ABI compatibility; active operations push
   command objects through the medmUndo API instead of snapshots. */
void saveUndoInfo(DisplayInfo *displayInfo)
{
    medmUndoEnsure(displayInfo);
}

void restoreUndoInfo(DisplayInfo *displayInfo)
{
    if(!displayInfo || !displayInfo->dlElementList) return;
    medmUndoUndo(displayInfo);
    medmRequestRedraw(displayInfo);
}

void redoUndoInfo(DisplayInfo *displayInfo)
{
    if(!displayInfo || !displayInfo->dlElementList) return;
    medmUndoRedo(displayInfo);
    medmRequestRedraw(displayInfo);
}

static void editResetGestureState(MedmEditState *es)
{
    if(!es) return;
    if((es->action == MEDM_EDIT_RESIZE || es->action == MEDM_EDIT_MOVE) &&
       es->resizeGeom) {
        editRestoreResizeGeom(es);
    }
    editDiscardResizeGeom(es);
    editDiscardKbdResizeGeom(es);
    editDraftReset(es);
    es->action = MEDM_EDIT_NONE;
    es->target = NULL;
    es->moveCandidate = NULL;
    es->resizeGroup = False;
    es->undoCaptured = False;
    es->pressMods = 0;
    es->appliedDX = 0;
    es->appliedDY = 0;
}

void medmEditClearSelection(DisplayInfo *di, MedmEditState *es)
{
    if(!es) return;
    medmUndoBreakMerge(di);
    editDiscardKbdResizeGeom(es);
    editSelectionClear(es);
    if(di) medmRequestRedraw(di);
}

void medmEditCancelAction(DisplayInfo *di, MedmEditState *es)
{
    if(!es) return;
    if(es->action == MEDM_EDIT_CREATE_TEXT && es->target) {
        DlElement *el = es->target;
        if(di && di->dlElementList) removeDlElement(di->dlElementList, el);
        if(el->run && el->run->destroy) el->run->destroy(di, el);
        else genericDestroy(di, el);
        editSelectionRemove(es, el);
    }
    if(es->action == MEDM_EDIT_RESIZE && es->resizeGeom) {
        editRestoreResizeGeom(es);
    }
    if(es->action == MEDM_EDIT_MOVE && es->resizeGeom) {
        editRestoreResizeGeom(es);
    }
    if(es->action == MEDM_EDIT_VERTEX) {
        editRestoreVertexPoint(es);
    }
    editDiscardResizeGeom(es);
    editDiscardKbdResizeGeom(es);
    editDraftReset(es);
    es->action = MEDM_EDIT_NONE;
    es->target = NULL;
    es->moveCandidate = NULL;
    es->resizeGroup = False;
    es->undoCaptured = False;
    es->pressMods = 0;
    es->appliedDX = 0;
    es->appliedDY = 0;
    if(di) medmRequestRedraw(di);
}

/* ------------------------------------------------------------------ */
/* Element creation                                                   */
/* ------------------------------------------------------------------ */
static DlElement *editCreateElement(int type, int x, int y,
                                   unsigned int width, unsigned int height)
{
    DlElement *pE = NULL;

    switch(type) {
    case DL_Rectangle:      pE = createDlRectangle(NULL); break;
    case DL_Oval:           pE = createDlOval(NULL); break;
    case DL_Arc:            pE = createDlArc(NULL); break;
    case DL_Text:           pE = createDlText(NULL); break;
    case DL_Image:          pE = createDlImage(NULL); break;
    case DL_Meter:          pE = createDlMeter(NULL); break;
    case DL_Bar:            pE = createDlBar(NULL); break;
    case DL_StripChart:     pE = createDlStripChart(NULL); break;
    case DL_TextUpdate:     pE = createDlTextUpdate(NULL); break;
    case DL_Indicator:      pE = createDlIndicator(NULL); break;
    case DL_CartesianPlot:  pE = createDlCartesianPlot(NULL); break;
    case DL_Byte:           pE = createDlByte(NULL); break;
    case DL_ChoiceButton:   pE = createDlChoiceButton(NULL); break;
    case DL_TextEntry:      pE = createDlTextEntry(NULL); break;
    case DL_MessageButton:  pE = createDlMessageButton(NULL); break;
    case DL_Menu:           pE = createDlMenu(NULL); break;
    case DL_Valuator:       pE = createDlValuator(NULL); break;
    case DL_RelatedDisplay: pE = createDlRelatedDisplay(NULL); break;
    case DL_ShellCommand:   pE = createDlShellCommand(NULL); break;
    case DL_WheelSwitch:    pE = createDlWheelSwitch(NULL); break;
    case DL_Composite:      pE = createDlComposite(NULL); break;
    default:                pE = NULL; break;
    }
    if(!pE) return NULL;
    if(pE->run && pE->run->inheritValues) {
        pE->run->inheritValues(&globalResourceBundle, pE);
    }
    objectAttributeSet(&(pE->structure.rectangle->object),
                       x, y, width, height);
    return pE;
}

static void editFinishCreatedElement(DisplayInfo *di, MedmEditState *es,
                                     DlElement *pE)
{
    DlElement **before, **after, **owned;
    int beforeCount = 0, afterCount = 0;

    if(!di || !es || !pE) return;
    before = editCaptureTopOrder(di, &beforeCount);
    appendDlElement(di->dlElementList, pE);
    if(pE->run && pE->run->execute) pE->run->execute(di, pE);
    after = editCaptureTopOrder(di, &afterCount);
    owned = (DlElement **)malloc(sizeof(DlElement *));
    if(owned) {
        owned[0] = pE;
        editPushTopologyCommand(di, before, beforeCount, after, afterCount,
                                owned, 1);
    } else {
        free(before);
        free(after);
    }
    editSelectionClear(es);
    editSelectionAdd(es, pE);
    es->action = MEDM_EDIT_NONE;
    es->target = NULL;
    es->pressMods = 0;
    currentElementType = pE->type;
    currentActionType = SELECT_ACTION;
    medmPaletteSync();
    editChanged(di);
}

typedef struct {
    DisplayInfo *di;
    int x, y;
    int width, height;
} EditImageCreatePending;

static Boolean editDisplayStillOpen(DisplayInfo *di)
{
    DisplayInfo *p;

    if(!di || !displayInfoListHead) return False;
    for(p = displayInfoListHead->next; p; p = p->next) {
        if(p == di) return True;
    }
    return False;
}

static void editImageCreateResponse(GObject *source, GAsyncResult *result,
                                    gpointer user_data)
{
    EditImageCreatePending *pending = (EditImageCreatePending *)user_data;
    GFile *file;
    GError *error = NULL;

    if(!pending) return;
    file = gtk_file_dialog_open_finish(GTK_FILE_DIALOG(source), result, &error);
    if(file) {
        char *path = g_file_get_path(file);
        g_object_unref(file);
        if(path && editDisplayStillOpen(pending->di)) {
            DlElement *pE = editCreateElement(DL_Image, pending->x, pending->y,
                                              (unsigned int)pending->width,
                                              (unsigned int)pending->height);
            if(pE) {
                DlImage *dlImage = pE->structure.image;
                char *base = g_path_get_basename(path);
                dlImage->imageType = GIF_IMAGE;
                g_strlcpy(dlImage->imageName, base ? base : "",
                          MAX_TOKEN_LENGTH);
                g_free(base);
                {
                    MedmEditState *es = medmGtkGetEditState(pending->di);
                    if(es) {
                        editFinishCreatedElement(pending->di, es, pE);
                    } else {
                        appendDlElement(pending->di->dlElementList, pE);
                        if(pE->run && pE->run->execute) {
                            pE->run->execute(pending->di, pE);
                        }
                        editChanged(pending->di);
                    }
                }
            }
        }
        g_free(path);
    } else if(error) {
        if(!g_error_matches(error, GTK_DIALOG_ERROR,
                            GTK_DIALOG_ERROR_CANCELLED)) {
            medmPostMsg(1, "editImageCreateResponse: %s\n", error->message);
        }
        g_error_free(error);
    }
    g_free(pending);
}

/* Original medmImage.c handleImageCreate opens a modal "*.gif" file
 * selection dialog before adding the Image element; cancelled creation
 * adds nothing. */
static void editRequestImageCreate(DisplayInfo *di, int x, int y,
                                   int width, int height)
{
    EditImageCreatePending *pending;
    GtkFileDialog *dialog;
    GtkFileFilter *gifFilter;
    GListStore *filters;
    GtkWindow *parent = NULL;

    if(!di) return;
    pending = (EditImageCreatePending *)calloc(1,
                                               sizeof(EditImageCreatePending));
    if(!pending) return;
    pending->di = di;
    pending->x = x;
    pending->y = y;
    pending->width = width;
    pending->height = height;

    dialog = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dialog, "Image File Name");
    gifFilter = gtk_file_filter_new();
    gtk_file_filter_set_name(gifFilter, "GIF Images (*.gif)");
    gtk_file_filter_add_pattern(gifFilter, "*.gif");
    gtk_file_filter_add_suffix(gifFilter, "gif");
    filters = g_list_store_new(GTK_TYPE_FILE_FILTER);
    g_list_store_append(filters, gifFilter);
    gtk_file_dialog_set_filters(dialog, G_LIST_MODEL(filters));
    gtk_file_dialog_set_default_filter(dialog, gifFilter);
    g_object_unref(filters);
    g_object_unref(gifFilter);
    if(di->shell && GTK_IS_WINDOW(di->shell)) {
        parent = GTK_WINDOW(di->shell);
    }
    gtk_file_dialog_open(dialog, parent, NULL, editImageCreateResponse,
                         pending);
    g_object_unref(dialog);
}

static void editDraftAddPoint(MedmEditState *es, double x, double y)
{
    if(!es) return;
    if(es->draftCount >= es->draftCapacity) {
        int newCap = es->draftCapacity ? es->draftCapacity * 4 : 16;
        XPoint *np = (XPoint *)realloc(es->draftPoints,
                                       (size_t)newCap * sizeof(XPoint));
        if(!np) return;
        es->draftPoints = np;
        es->draftCapacity = newCap;
    }
    es->draftPoints[es->draftCount].x = (short)medmRound(x);
    es->draftPoints[es->draftCount].y = (short)medmRound(y);
    es->draftCount++;
}

static void editDraftConstrainPoint(MedmEditState *es, double *px, double *py,
                                    GdkModifierType mods)
{
    XPoint last;
    double dx, dy, len, angle, step;

    if(!es || es->draftCount < 1 || !(mods & GDK_SHIFT_MASK)) return;
    last = es->draftPoints[es->draftCount - 1];
    dx = *px - last.x;
    dy = *py - last.y;
    len = hypot(dx, dy);
    if(len < 0.5) return;
    angle = atan2(dy, dx);
    step = M_PI / 4.0;
    angle = floor(angle / step + 0.5) * step;
    *px = last.x + cos(angle) * len;
    *py = last.y + sin(angle) * len;
}

static void editComputePolylineBounds(DlPolyline *p)
{
    int minX = INT_MAX, maxX = INT_MIN, minY = INT_MAX, maxY = INT_MIN;
    int i;

    if(!p || p->nPoints < 1) return;
    for(i = 0; i < p->nPoints; i++) {
        minX = MIN(minX, p->points[i].x);
        maxX = MAX(maxX, p->points[i].x);
        minY = MIN(minY, p->points[i].y);
        maxY = MAX(maxY, p->points[i].y);
    }
    p->object.x = minX - p->attr.width / 2;
    p->object.y = minY - p->attr.width / 2;
    p->object.width = MAX(1u, (unsigned)(maxX - minX + p->attr.width));
    p->object.height = MAX(1u, (unsigned)(maxY - minY + p->attr.width));
}

static void editComputePolygonBounds(DlPolygon *p)
{
    int minX = INT_MAX, maxX = INT_MIN, minY = INT_MAX, maxY = INT_MIN;
    int i;

    if(!p || p->nPoints < 1) return;
    for(i = 0; i < p->nPoints; i++) {
        minX = MIN(minX, p->points[i].x);
        maxX = MAX(maxX, p->points[i].x);
        minY = MIN(minY, p->points[i].y);
        maxY = MAX(maxY, p->points[i].y);
    }
    if(p->attr.fill == F_SOLID) {
        p->object.x = minX;
        p->object.y = minY;
        p->object.width = MAX(1u, (unsigned)(maxX - minX));
        p->object.height = MAX(1u, (unsigned)(maxY - minY));
    } else {
        p->object.x = minX - p->attr.width / 2;
        p->object.y = minY - p->attr.width / 2;
        p->object.width = MAX(1u, (unsigned)(maxX - minX + p->attr.width));
        p->object.height = MAX(1u, (unsigned)(maxY - minY + p->attr.width));
    }
}

/* ------------------------------------------------------------------ */
/* Polyline / Polygon vertex editing (original editVertex callbacks)  */
/* ------------------------------------------------------------------ */
#define EDIT_VERTEX_TOR 6

/* Same 45-degree snap table as original medmPolyline.c/medmPolygon.c. */
static const double editVertexSnapTable[16] = {
    0.0,
    1.0 * M_PI / 4.0, 1.0 * M_PI / 4.0,
    2.0 * M_PI / 4.0, 2.0 * M_PI / 4.0,
    3.0 * M_PI / 4.0, 3.0 * M_PI / 4.0,
    4.0 * M_PI / 4.0, 4.0 * M_PI / 4.0,
    5.0 * M_PI / 4.0, 5.0 * M_PI / 4.0,
    6.0 * M_PI / 4.0, 6.0 * M_PI / 4.0,
    7.0 * M_PI / 4.0, 7.0 * M_PI / 4.0,
    0.0
};

static XPoint *editVertexPoints(DlElement *el, int *n)
{
    if(n) *n = 0;
    if(!el) return NULL;
    if(el->type == DL_Polyline) {
        if(n) *n = el->structure.polyline->nPoints;
        return el->structure.polyline->points;
    }
    if(el->type == DL_Polygon) {
        if(n) *n = el->structure.polygon->nPoints;
        return el->structure.polygon->points;
    }
    return NULL;
}

static void editVertexRecomputeBounds(DlElement *el)
{
    if(!el) return;
    if(el->type == DL_Polyline) {
        editComputePolylineBounds(el->structure.polyline);
    } else if(el->type == DL_Polygon) {
        editComputePolygonBounds(el->structure.polygon);
    }
}

static int editVertexIndexAt(DlElement *el, double x, double y)
{
    XPoint *pts;
    int n, i;

    pts = editVertexPoints(el, &n);
    if(!pts) return -1;
    for(i = 0; i < n; i++) {
        if(pts[i].x + EDIT_VERTEX_TOR > x &&
           pts[i].x - EDIT_VERTEX_TOR < x &&
           pts[i].y + EDIT_VERTEX_TOR > y &&
           pts[i].y - EDIT_VERTEX_TOR < y) {
            return i;
        }
    }
    return -1;
}

Boolean medmEditStartVertexDrag(DlElement *el, int pointIndex,
                                int x0, int y0)
{
    DisplayInfo *di = currentDisplayInfo;
    MedmEditState *es = di ? medmGtkGetEditState(di) : NULL;
    XPoint *pts;
    int n;

    if(!di || !es || !el || es->action != MEDM_EDIT_NONE) return False;
    if(!es->selection || es->selection->len != 1 ||
       g_ptr_array_index(es->selection, 0) != el) return False;
    if(el->type != DL_Polyline && el->type != DL_Polygon) return False;
    pts = editVertexPoints(el, &n);
    if(!pts || pointIndex < 0 || pointIndex >= n) return False;

    es->action = MEDM_EDIT_VERTEX;
    es->target = el;
    es->vertexIndex = pointIndex;
    es->vertexOrigPoint = pts[pointIndex];
    es->vertexPairIndex = -1;
    if(el->type == DL_Polygon && n > 1) {
        if(pointIndex == 0) es->vertexPairIndex = n - 1;
        else if(pointIndex == n - 1) es->vertexPairIndex = 0;
        if(es->vertexPairIndex >= 0) {
            es->vertexOrigPair = pts[es->vertexPairIndex];
        }
    }
    es->vertexPrevOrig = pts[pointIndex > 0 ? pointIndex - 1 : n - 1];
    es->pressX = x0;
    es->pressY = y0;
    es->curX = x0;
    es->curY = y0;
    es->pressMods = 0;
    es->undoCaptured = False;
    editDiscardResizeGeom(es);
    es->resizeGeom = editCaptureGeomSet(es);
    return True;
}

static void editRestoreVertexPoint(MedmEditState *es)
{
    XPoint *pts;
    int n;

    if(!es || !es->target) return;
    pts = editVertexPoints(es->target, &n);
    if(!pts || es->vertexIndex < 0 || es->vertexIndex >= n) return;
    pts[es->vertexIndex] = es->vertexOrigPoint;
    if(es->vertexPairIndex >= 0 && es->vertexPairIndex < n) {
        pts[es->vertexPairIndex] = es->vertexOrigPair;
    }
    editVertexRecomputeBounds(es->target);
}

static void editApplyVertexDrag(DisplayInfo *di, MedmEditState *es,
                                double x, double y, GdkModifierType mods)
{
    DlElement *el;
    XPoint *pts;
    int n, nx, ny;

    if(!di || !es || !es->target) return;
    el = es->target;
    pts = editVertexPoints(el, &n);
    if(!pts || es->vertexIndex < 0 || es->vertexIndex >= n) return;

    if(mods & GDK_SHIFT_MASK) {
        double deltaX = x - (double)es->vertexPrevOrig.x;
        double deltaY = y - (double)es->vertexPrevOrig.y;
        double length = sqrt(deltaX * deltaX + deltaY * deltaY);
        double radians = atan2(deltaY, deltaX);
        double okRadians;
        int okIndex;

        if(radians < 0.0) radians = 2.0 * M_PI + radians;
        okIndex = (int)((radians * 8.0) / M_PI);
        if(okIndex < 0) okIndex = 0;
        if(okIndex > 15) okIndex = 15;
        okRadians = editVertexSnapTable[okIndex];
        nx = (int)(cos(okRadians) * length) + es->vertexPrevOrig.x;
        ny = (int)(sin(okRadians) * length) + es->vertexPrevOrig.y;
    } else {
        nx = medmRound(x);
        ny = medmRound(y);
    }
    if((short)nx == pts[es->vertexIndex].x &&
       (short)ny == pts[es->vertexIndex].y) {
        return;
    }
    if(!es->undoCaptured) {
        es->undoCaptured = True;
    }
    pts[es->vertexIndex].x = (short)nx;
    pts[es->vertexIndex].y = (short)ny;
    if(es->vertexPairIndex >= 0 && es->vertexPairIndex < n) {
        pts[es->vertexPairIndex] = pts[es->vertexIndex];
    }
    editVertexRecomputeBounds(el);
    editChanged(di);
}

static void editFinishVertexDrag(DisplayInfo *di, MedmEditState *es)
{
    DlElement *el = es ? es->target : NULL;

    if(!es) return;
    if(el) {
        editVertexRecomputeBounds(el);
        if(el->type == DL_Polyline) {
            DlPolyline *pl = el->structure.polyline;
            globalResourceBundle.x = pl->object.x;
            globalResourceBundle.y = pl->object.y;
            globalResourceBundle.width = pl->object.width;
            globalResourceBundle.height = pl->object.height;
        } else if(el->type == DL_Polygon) {
            DlPolygon *pg = el->structure.polygon;
            globalResourceBundle.x = pg->object.x;
            globalResourceBundle.y = pg->object.y;
            globalResourceBundle.width = pg->object.width;
            globalResourceBundle.height = pg->object.height;
        }
    }
    editCommitGeomGesture(di, es);
    es->action = MEDM_EDIT_NONE;
    es->target = NULL;
    es->vertexIndex = -1;
    es->vertexPairIndex = -1;
    es->undoCaptured = False;
    es->pressMods = 0;
    if(di) {
        medmResourcePaletteRefresh();
        medmRequestRedraw(di);
    }
}

static void editFinishPolyCreate(DisplayInfo *di, MedmEditState *es)
{
    DlElement *pE = NULL;
    int i, n;

    if(!di || !es) return;
    n = es->draftCount;
    if(n < 2) {
        editDraftReset(es);
        es->action = MEDM_EDIT_NONE;
        medmRequestRedraw(di);
        return;
    }
    if(es->draftPolygon) {
        /* Close the polygon if the last point isn't already the first. */
        if(es->draftPoints[n - 1].x != es->draftPoints[0].x ||
           es->draftPoints[n - 1].y != es->draftPoints[0].y) {
            editDraftAddPoint(es, es->draftPoints[0].x,
                              es->draftPoints[0].y);
            n = es->draftCount;
        }
        pE = createDlPolygon(NULL);
        if(!pE) { editDraftReset(es); es->action = MEDM_EDIT_NONE; return; }
        if(pE->run && pE->run->inheritValues)
            pE->run->inheritValues(&globalResourceBundle, pE);
        {
            DlPolygon *poly = pE->structure.polygon;
            poly->points = (XPoint *)malloc((size_t)n * sizeof(XPoint));
            if(!poly->points) { genericDestroy(di, pE); editDraftReset(es);
                                es->action = MEDM_EDIT_NONE; return; }
            for(i = 0; i < n; i++) poly->points[i] = es->draftPoints[i];
            poly->nPoints = n;
            editComputePolygonBounds(poly);
        }
    } else {
        pE = createDlPolyline(NULL);
        if(!pE) { editDraftReset(es); es->action = MEDM_EDIT_NONE; return; }
        if(pE->run && pE->run->inheritValues)
            pE->run->inheritValues(&globalResourceBundle, pE);
        {
            DlPolyline *pl = pE->structure.polyline;
            pl->points = (XPoint *)malloc((size_t)n * sizeof(XPoint));
            if(!pl->points) { genericDestroy(di, pE); editDraftReset(es);
                              es->action = MEDM_EDIT_NONE; return; }
            for(i = 0; i < n; i++) pl->points[i] = es->draftPoints[i];
            pl->nPoints = n;
            pl->isFallingOrRisingLine = False;
            editComputePolylineBounds(pl);
        }
    }
    editDraftReset(es);
    editFinishCreatedElement(di, es, pE);
}

static void editTextCreateUpdate(DlElement *el, MedmEditState *es)
{
    DlText *dt;
    int usedHeight = 0, usedWidth = 0;
    int fontIdx, width, x;

    if(!el || !es || el->type != DL_Text) return;
    dt = el->structure.text;
    fontIdx = dmGetBestFontWithInfo(fontTable, MAX_FONTS, dt->textix,
        dt->object.height, dt->object.width, &usedHeight, &usedWidth, FALSE);
    width = medmTextWidth(fontIdx, dt->textix);
    if(width < 1) width = 1;
    dt->object.width = (unsigned int)width;
    dt->object.y = medmRound(es->pressY);
    switch(dt->align) {
    case HORIZ_CENTER:
        x = medmRound(es->pressX) - width / 2;
        break;
    case HORIZ_RIGHT:
        x = medmRound(es->pressX) - width;
        break;
    case HORIZ_LEFT:
    default:
        x = medmRound(es->pressX);
        break;
    }
    dt->object.x = x;
}

static void editStartTextCreate(DisplayInfo *di, MedmEditState *es,
                                double x, double y)
{
    DlElement *pE;
    DlText *dt;
    int height;

    if(!di || !es) return;
    pE = createDlText(NULL);
    if(!pE) { es->action = MEDM_EDIT_NONE; return; }
    if(pE->run && pE->run->inheritValues)
        pE->run->inheritValues(&globalResourceBundle, pE);
    dt = pE->structure.text;
    height = (int)globalResourceBundle.height;
    if(height < 6) height = 12;
    dt->object.x = medmRound(x);
    dt->object.y = medmRound(y);
    dt->object.width = 10;
    dt->object.height = (unsigned int)height;
    dt->textix[0] = '\0';
    appendDlElement(di->dlElementList, pE);
    if(pE->run && pE->run->execute) pE->run->execute(di, pE);
    es->textCreateBuf[0] = '\0';
    es->pressX = x;
    es->pressY = y;
    es->target = pE;
    es->action = MEDM_EDIT_CREATE_TEXT;
    medmMarkDisplayBeingEdited(di);
    medmRequestRedraw(di);
}

static void editFinishTextCreate(DisplayInfo *di, MedmEditState *es,
                                 Boolean keep)
{
    DlElement *el = es ? es->target : NULL;

    if(!es) return;
    if(el) {
        if(keep) {
            int afterCount = 0, beforeCount = 0, i, k = 0;
            DlElement **after = editCaptureTopOrder(di, &afterCount);
            DlElement **before = NULL;
            DlElement **owned = NULL;

            if(after && afterCount > 0) {
                before = (DlElement **)malloc((size_t)afterCount *
                                              sizeof(DlElement *));
                if(before) {
                    for(i = 0; i < afterCount; i++) {
                        if(after[i] != el) before[k++] = after[i];
                    }
                    beforeCount = k;
                }
            }
            owned = (DlElement **)malloc(sizeof(DlElement *));
            if(owned) {
                owned[0] = el;
                editPushTopologyCommand(di, before, beforeCount,
                                        after, afterCount, owned, 1);
            } else {
                free(before);
                free(after);
            }
            editSelectionClear(es);
            editSelectionAdd(es, el);
        } else {
            if(di && di->dlElementList) removeDlElement(di->dlElementList, el);
            editSelectionRemove(es, el);
            if(el->run && el->run->destroy) el->run->destroy(di, el);
            else genericDestroy(di, el);
        }
    }
    es->action = MEDM_EDIT_NONE;
    es->target = NULL;
    es->textCreateBuf[0] = '\0';
    currentElementType = DL_Text;
    currentActionType = SELECT_ACTION;
    medmPaletteSync();
    if(di) {
        if(keep) editChanged(di);
        else medmRequestRedraw(di);
    }
}

static double editPointSegmentDistance(double px, double py,
                                       double ax, double ay,
                                       double bx, double by)
{
    double vx = bx - ax, vy = by - ay;
    double wx = px - ax, wy = py - ay;
    double len2 = vx * vx + vy * vy;
    double t = 0.0;
    double dx, dy;

    if(len2 > 1e-9) {
        t = (wx * vx + wy * vy) / len2;
        if(t < 0.0) t = 0.0;
        else if(t > 1.0) t = 1.0;
    }
    dx = px - (ax + t * vx);
    dy = py - (ay + t * vy);
    return sqrt(dx * dx + dy * dy);
}

/* For left-drag move initiation: transparent interiors of outline shapes
   behave like background, so a drag started inside an outline rectangle /
   oval / polygon performs the original rubberband selection instead of
   grabbing the outline shape.  Click selection still uses the original
   bounding-box smallest-touched logic. */
static Boolean editElementDragHit(DlElement *el, double x, double y)
{
    DlObject *po;

    if(!el) return False;
    po = editObject(el);
    if(!po) return False;

    if(el->type == DL_Rectangle) {
        DlRectangle *r = el->structure.rectangle;
        if(r && r->attr.fill == F_OUTLINE) {
            double tol = 4.0 + (double)r->attr.width * 0.5;
            double left = (double)po->x;
            double top = (double)po->y;
            double right = left + (double)po->width;
            double bottom = top + (double)po->height;
            return (x - left <= tol || right - x <= tol ||
                    y - top <= tol || bottom - y <= tol) ? True : False;
        }
        return True;
    }
    if(el->type == DL_Oval) {
        DlOval *o = el->structure.oval;
        if(o && o->attr.fill == F_OUTLINE) {
            double tol = 4.0 + (double)o->attr.width * 0.5;
            double rx = (double)po->width / 2.0;
            double ry = (double)po->height / 2.0;
            double cx = (double)po->x + rx;
            double cy = (double)po->y + ry;
            double nx, ny, d, gx, gy, grad, dist;
            if(rx < 1.0 || ry < 1.0) return True;
            if(rx <= tol || ry <= tol) return True;
            nx = (x - cx) / rx;
            ny = (y - cy) / ry;
            d = nx * nx + ny * ny;
            gx = 2.0 * nx / rx;
            gy = 2.0 * ny / ry;
            grad = sqrt(gx * gx + gy * gy);
            if(grad < 1e-9) return False;
            dist = fabs(d - 1.0) / grad;
            return (dist <= tol) ? True : False;
        }
        return True;
    }
    if(el->type == DL_Polygon) {
        DlPolygon *pg = el->structure.polygon;
        int i, n;
        double tol;
        if(pg && pg->attr.fill == F_OUTLINE) {
            if(!pg->points || pg->nPoints < 2) return False;
            tol = 4.0 + (double)pg->attr.width * 0.5;
            n = pg->nPoints;
            for(i = 0; i < n; i++) {
                XPoint a = pg->points[i];
                XPoint b = pg->points[(i + 1) % n];
                if(editPointSegmentDistance(x, y, a.x, a.y, b.x, b.y) <= tol)
                    return True;
            }
            return False;
        }
        return True;
    }
    return True;
}

static Boolean editElementContainsOther(DisplayInfo *di, DlElement *shape)
{
    DlObject *so = editObject(shape);
    DlElement *pE;

    if(!di || !so) return False;
    pE = di->dlElementList ? FirstDlElement(di->dlElementList) : NULL;
    while(pE) {
        if(pE != shape && pE->type != DL_Display &&
           pE->type != DL_Element && ELEMENT_IS_RENDERABLE(pE->type) &&
           !pE->hidden) {
            DlObject *po = editObject(pE);
            if(po) {
                double cx = (double)po->x + (double)po->width / 2.0;
                double cy = (double)po->y + (double)po->height / 2.0;
                if(cx >= (double)so->x &&
                   cx <= (double)so->x + (double)so->width &&
                   cy >= (double)so->y &&
                   cy <= (double)so->y + (double)so->height) {
                    return True;
                }
            }
        }
        pE = pE->next;
    }
    return False;
}

static DlElement *editFindMoveCandidateAt(DisplayInfo *di,
                                          MedmEditState *es,
                                          double x, double y)
{
    DlElement *pE, *best = NULL;
    long bestArea = 0;
    Boolean haveBest = False;

    if(!di || !di->dlElementList) return NULL;
    pE = FirstDlElement(di->dlElementList);
    while(pE) {
        if(!pE->hidden && pE->type != DL_Display &&
           pE->type != DL_Element && ELEMENT_IS_RENDERABLE(pE->type)) {
            DlObject *po = editObject(pE);
            if(po &&
               x >= po->x && x <= po->x + (double)po->width &&
               y >= po->y && y <= po->y + (double)po->height) {
                Boolean hit = editElementDragHit(pE, x, y);
                /* Outline interiors are transparent to rubberband selection
                   when they surround other items, but remain draggable once
                   selected, or immediately when the outline shape is empty. */
                if(!hit && es && editSelected(es, pE)) hit = True;
                if(!hit && !editElementContainsOther(di, pE)) hit = True;
                if(hit) {
                    long area = (long)po->width * (long)po->height;
                    if(!haveBest || area <= bestArea) {
                        best = pE;
                        bestArea = area;
                        haveBest = True;
                    }
                }
            }
        }
        pE = pE->next;
    }
    return best;
}

/* Find the smallest (last wins on ties) element touched at x,y. */
static DlElement *editFindElementAt(DisplayInfo *di, double x, double y)
{
    DlElement *pE, *best = NULL;
    long bestArea = 0;
    Boolean haveBest = False;

    if(!di || !di->dlElementList) return NULL;
    pE = di->dlElementList->head ? di->dlElementList->head->next : NULL;
    while(pE) {
        if(!pE->hidden && pE->type != DL_Display &&
           pE->type != DL_Element && ELEMENT_IS_RENDERABLE(pE->type)) {
            DlObject *po = editObject(pE);
            if(po &&
               x >= po->x && x <= po->x + (double)po->width &&
               y >= po->y && y <= po->y + (double)po->height) {
                long area = (long)po->width * (long)po->height;
                if(!haveBest || area <= bestArea) {
                    best = pE;
                    bestArea = area;
                    haveBest = True;
                }
            }
        }
        pE = pE->next;
    }
    if(!haveBest && di->dlElementList) {
        /* Original findSmallestTouchedElement falls back to the DL_Display
           unconditionally (its object.x/y are window coordinates, not
           canvas coordinates), so any blank click selects the Display. */
        pE = FirstDlElement(di->dlElementList);
        if(pE && pE->type == DL_Display) return pE;
    }
    return best;
}

static Boolean editElementEnclosed(DlElement *el, double x0, double y0,
                                   double x1, double y1)
{
    DlObject *po;

    if(!el || el->hidden || el->type == DL_Display ||
       el->type == DL_Element || !ELEMENT_IS_RENDERABLE(el->type)) return False;
    po = editObject(el);
    if(!po) return False;
    return (po->x >= x0 && po->x + (double)po->width <= x1 &&
            po->y >= y0 && po->y + (double)po->height <= y1);
}

static void editHandleCenters(DlObject *po, double cx[EDIT_HANDLE_COUNT],
                              double cy[EDIT_HANDLE_COUNT])
{
    double x0, y0, x1, y1, mx, my;

    x0 = (double)po->x;
    y0 = (double)po->y;
    x1 = x0 + (double)po->width;
    y1 = y0 + (double)po->height;
    mx = x0 + (double)po->width / 2.0;
    my = y0 + (double)po->height / 2.0;

    cx[EDIT_HANDLE_NW] = x0; cy[EDIT_HANDLE_NW] = y0;
    cx[EDIT_HANDLE_N]  = mx; cy[EDIT_HANDLE_N]  = y0;
    cx[EDIT_HANDLE_NE] = x1; cy[EDIT_HANDLE_NE] = y0;
    cx[EDIT_HANDLE_E]  = x1; cy[EDIT_HANDLE_E]  = my;
    cx[EDIT_HANDLE_SE] = x1; cy[EDIT_HANDLE_SE] = y1;
    cx[EDIT_HANDLE_S]  = mx; cy[EDIT_HANDLE_S]  = y1;
    cx[EDIT_HANDLE_SW] = x0; cy[EDIT_HANDLE_SW] = y1;
    cx[EDIT_HANDLE_W]  = x0; cy[EDIT_HANDLE_W]  = my;
}

static int editHandleAt(MedmEditState *es, DlElement *el, double x, double y)
{
    DlObject *po = editObject(el);
    double cx[EDIT_HANDLE_COUNT], cy[EDIT_HANDLE_COUNT];
    int i;

    if(!po) return -1;
    editHandleCenters(po, cx, cy);
    for(i = 0; i < EDIT_HANDLE_COUNT; i++) {
        if(fabs(x - cx[i]) <= 4.5 && fabs(y - cy[i]) <= 4.5) return i;
    }
    return -1;
}

static void editBeginResize(DisplayInfo *di, MedmEditState *es,
                            DlElement *el, int flags, double pressX,
                            double pressY, GdkModifierType mods,
                            Boolean group)
{
    DlObject *po = editObject(el);

    if(!po) return;
    es->action = MEDM_EDIT_RESIZE;
    es->target = el;
    es->resizeFlags = flags;
    es->pressX = pressX;
    es->pressY = pressY;
    es->curX = pressX;
    es->curY = pressY;
    es->origX = po->x;
    es->origY = po->y;
    es->origW = po->width;
    es->origH = po->height;
    es->pressMods = mods;
    es->resizeGroup = group;
    es->undoCaptured = False;
    es->appliedDX = 0;
    es->appliedDY = 0;
    editDiscardResizeGeom(es);
    es->resizeGeom = editCaptureGeomSet(es);
}

static double editSnap(double v, int spacing)
{
    if(spacing <= 0) return v;
    return floor(v / (double)spacing + 0.5) * (double)spacing;
}

static void editApplyResize(DisplayInfo *di, MedmEditState *es,
                            double x, double y, int canvasW, int canvasH)
{
    DlElement *el = es->target;
    DlObject *po;
    double mdx, mdy;
    double newX, newY, newW, newH;
    int flags = es->resizeFlags;
    int dx, dy, dw, dh;
    int spacing;

    if(!el || el->type == DL_Display) return;
    po = editObject(el);
    if(!po) return;

    if(es->resizeGroup) {
        int totalDX = medmRound(x - es->pressX);
        int totalDY = medmRound(y - es->pressY);
        int minNegDX = 0, minNegDY = 0;
        double gx0 = DBL_MAX, gy0 = DBL_MAX;
        double gx1 = -DBL_MAX, gy1 = -DBL_MAX;
        Boolean any = False;
        guint i;

        /* Restore the original geometry before applying one cumulative
         * scale, avoiding cumulative rounding of integer point arrays. */
        editRestoreResizeGeom(es);
        for(i = 0; i < es->selection->len; i++) {
            DlElement *s = (DlElement *)g_ptr_array_index(es->selection, i);
            DlObject *so = editObject(s);
            if(!s || !so || s->type == DL_Display) continue;
            if((int)so->width - 4 > minNegDX) minNegDX = (int)so->width - 4;
            if((int)so->height - 4 > minNegDY) minNegDY = (int)so->height - 4;
            gx0 = MIN(gx0, (double)so->x);
            gy0 = MIN(gy0, (double)so->y);
            gx1 = MAX(gx1, (double)so->x + (double)so->width);
            gy1 = MAX(gy1, (double)so->y + (double)so->height);
        }
        if(totalDX < 0 && -totalDX > minNegDX) totalDX = -minNegDX;
        if(totalDY < 0 && -totalDY > minNegDY) totalDY = -minNegDY;
        if(gx0 <= gx1 && gy0 <= gy1) {
            double ax[3], ay[3], corr;
            int nax, nay;
            double bx0 = gx0 + totalDX, by0 = gy0 + totalDY;
            double bx1 = gx1 + totalDX, by1 = gy1 + totalDY;
            editActiveGuidePositions(es, bx0, by0, bx1, by1,
                                     ax, &nax, ay, &nay);
            if(nax > 0 && editFindAxisSnap(di, es, ax, nax, True,
                                           bx0, by0, bx1, by1, &corr)) {
                totalDX += medmRound(corr);
            }
            if(nay > 0 && editFindAxisSnap(di, es, ay, nay, False,
                                           bx0, by0, bx1, by1, &corr)) {
                totalDY += medmRound(corr);
            }
            if(totalDX < 0 && -totalDX > minNegDX) totalDX = -minNegDX;
            if(totalDY < 0 && -totalDY > minNegDY) totalDY = -minNegDY;
        }
        if(totalDX != 0 || totalDY != 0) {
            if(!es->undoCaptured) {
                es->undoCaptured = True;
            }
            for(i = 0; i < es->selection->len; i++) {
                DlElement *s = (DlElement *)g_ptr_array_index(es->selection, i);
                if(!s || s->type == DL_Display) continue;
                if(s->run && s->run->scale) {
                    s->run->scale(s, totalDX, totalDY);
                    any = True;
                }
            }
        }
        es->appliedDX = totalDX;
        es->appliedDY = totalDY;
        if(any || es->undoCaptured) editChanged(di);
        return;
    }

    mdx = x - es->pressX;
    mdy = y - es->pressY;
    newX = es->origX;
    newY = es->origY;
    newW = es->origW;
    newH = es->origH;

    if(flags & HANDLE_LEFT) {
        newX = es->origX + mdx;
        newW = es->origW - mdx;
    }
    if(flags & HANDLE_RIGHT) {
        newW = es->origW + mdx;
    }
    if(flags & HANDLE_TOP) {
        newY = es->origY + mdy;
        newH = es->origH - mdy;
    }
    if(flags & HANDLE_BOTTOM) {
        newH = es->origH + mdy;
    }

    if(di->grid && di->grid->snapToGrid && di->grid->gridSpacing > 0) {
        spacing = di->grid->gridSpacing;
        if(flags & HANDLE_LEFT) {
            newX = editSnap(newX, spacing);
            newW = (es->origX + es->origW) - newX;
        }
        if(flags & HANDLE_RIGHT) {
            double right = editSnap(es->origX + newW, spacing);
            newW = right - es->origX;
        }
        if(flags & HANDLE_TOP) {
            newY = editSnap(newY, spacing);
            newH = (es->origY + es->origH) - newY;
        }
        if(flags & HANDLE_BOTTOM) {
            double bottom = editSnap(es->origY + newH, spacing);
            newH = bottom - es->origY;
        }
    }

    /* Enforce a small minimum size, anchoring the opposite edge. */
    {
        double minSize = 4.0;
        if(newW < minSize) {
            if(flags & HANDLE_LEFT) newX -= (minSize - newW);
            newW = minSize;
        }
        if(newH < minSize) {
            if(flags & HANDLE_TOP) newY -= (minSize - newH);
            newH = minSize;
        }
    }

    /* Keep resized element inside the display. */
    if(newX < 0.0) {
        if(flags & HANDLE_LEFT) newW += newX;
        newX = 0.0;
    }
    if(newY < 0.0) {
        if(flags & HANDLE_TOP) newH += newY;
        newY = 0.0;
    }
    if(newX + newW > canvasW) {
        if(flags & HANDLE_LEFT) newX = canvasW - newW;
        else newW = canvasW - newX;
    }
    if(newY + newH > canvasH) {
        if(flags & HANDLE_TOP) newY = canvasH - newH;
        else newH = canvasH - newY;
    }

    newX = medmRound(newX);
    newY = medmRound(newY);
    newW = medmRound(newW);
    newH = medmRound(newH);
    if(newW < 4) newW = 4;
    if(newH < 4) newH = 4;
    if(newX < 0) newX = 0;
    if(newY < 0) newY = 0;

    /* Snap the moving edge(s) to the nearest alignment target. */
    {
        double ax[3], ay[3], corr;
        double bx0 = newX, by0 = newY;
        double bx1 = newX + newW, by1 = newY + newH;
        int nax, nay;

        editActiveGuidePositions(es, bx0, by0, bx1, by1,
                                 ax, &nax, ay, &nay);
        if(nax > 0 && editFindAxisSnap(di, es, ax, nax, True,
                                       bx0, by0, bx1, by1, &corr)) {
            int c = medmRound(corr);
            if(flags & HANDLE_LEFT) {
                if(newX + c >= 0.0 && newW - c >= 4.0) {
                    newX += c;
                    newW -= c;
                }
            } else if(flags & HANDLE_RIGHT) {
                if(newX + newW + c <= canvasW && newW + c >= 4.0) {
                    newW += c;
                }
            }
        }
        bx0 = newX; by0 = newY;
        bx1 = newX + newW; by1 = newY + newH;
        if(nay > 0 && editFindAxisSnap(di, es, ay, nay, False,
                                       bx0, by0, bx1, by1, &corr)) {
            int c = medmRound(corr);
            if(flags & HANDLE_TOP) {
                if(newY + c >= 0.0 && newH - c >= 4.0) {
                    newY += c;
                    newH -= c;
                }
            } else if(flags & HANDLE_BOTTOM) {
                if(newY + newH + c <= canvasH && newH + c >= 4.0) {
                    newH += c;
                }
            }
        }
    }

    /* Restore original geometry and apply one cumulative transform each
     * motion so polyline/polygon points do not drift or collapse. */
    editRestoreResizeGeom(es);
    dx = medmRound(newX - es->origX);
    dy = medmRound(newY - es->origY);
    dw = medmRound(newW - es->origW);
    dh = medmRound(newH - es->origH);
    if(dx || dy || dw || dh) {
        if(!es->undoCaptured) {
            es->undoCaptured = True;
        }
        if(el->run && el->run->move && (dx || dy)) {
            el->run->move(el, dx, dy);
        }
        if(el->run && el->run->scale && (dw || dh)) {
            el->run->scale(el, dw, dh);
        }
        editChanged(di);
    } else if(es->undoCaptured) {
        editChanged(di);
    }
}

static void editDeleteSelectionInternal(DisplayInfo *di, MedmEditState *es,
                                        Boolean saveUndo)
{
    guint i;

    if(!di || !es || !es->selection || es->selection->len == 0) return;
    editDiscardKbdResizeGeom(es);
    if(saveUndo) {
        DlElement **before = NULL, **after = NULL, **owned = NULL;
        int beforeCount = 0, afterCount = 0, ownedCount = 0;

        before = editCaptureTopOrder(di, &beforeCount);
        owned = (DlElement **)calloc(es->selection->len, sizeof(DlElement *));
        if(owned) {
            for(i = 0; i < es->selection->len; i++) {
                DlElement *el = (DlElement *)g_ptr_array_index(es->selection, i);
                if(!el || el->type == DL_Display) continue;
                if(!editElementInList(di->dlElementList, el)) continue;
                removeDlElement(di->dlElementList, el);
                owned[ownedCount++] = el;
            }
        }
        if(ownedCount > 0) {
            after = editCaptureTopOrder(di, &afterCount);
            editPushTopologyCommand(di, before, beforeCount,
                                    after, afterCount, owned, ownedCount);
        } else {
            free(before);
            free(after);
            free(owned);
        }
    } else {
        for(i = 0; i < es->selection->len; i++) {
            DlElement *el = (DlElement *)g_ptr_array_index(es->selection, i);
            if(!el || el->type == DL_Display) continue;
            if(!editElementInList(di->dlElementList, el)) continue;
            removeDlElement(di->dlElementList, el);
            editDestroyDetachedElement(di, el);
        }
    }
    editSelectionClear(es);
    es->target = NULL;
    es->action = MEDM_EDIT_NONE;
    editChanged(di);
}

static void editDeleteSelection(DisplayInfo *di, MedmEditState *es)
{
    editDeleteSelectionInternal(di, es, True);
}

void medmEditSelectAll(DisplayInfo *di, MedmEditState *es)
{
    DlElement *pE;

    if(!di || !es) return;
    medmUndoBreakMerge(di);
    editDiscardKbdResizeGeom(es);
    editSelectionClear(es);
    pE = di->dlElementList ? FirstDlElement(di->dlElementList) : NULL;
    while(pE) {
        if(pE->type != DL_Display && pE->type != DL_Element &&
           ELEMENT_IS_RENDERABLE(pE->type) && !pE->hidden) {
            editSelectionAdd(es, pE);
        }
        pE = pE->next;
    }
    medmRequestRedraw(di);
}

void medmEditUndo(DisplayInfo *di, MedmEditState *es)
{
    if(!medmUndoCanUndo(di)) return;
    if(es) {
        editSelectionClear(es);
        editResetGestureState(es);
    }
    medmUndoUndo(di);
    if(es && di->drawingArea) {
        medmEditUpdateCursor(di, es, di->drawingArea, -10000.0, -10000.0);
    }
    medmRequestRedraw(di);
}

void medmEditRedo(DisplayInfo *di, MedmEditState *es)
{
    if(!medmUndoCanRedo(di)) return;
    if(es) {
        editSelectionClear(es);
        editResetGestureState(es);
    }
    medmUndoRedo(di);
    if(es && di->drawingArea) {
        medmEditUpdateCursor(di, es, di->drawingArea, -10000.0, -10000.0);
    }
    medmRequestRedraw(di);
}

void medmEditCopy(DisplayInfo *di, MedmEditState *es)
{
    guint i;

    if(!di || !es || !es->selection) return;
    if(es->selection->len == 0) return;
    if(!editClipboard) editClipboard = createDlList();
    if(!editClipboard) return;
    editDestroyList(editClipboard);
    for(i = 0; i < es->selection->len; i++) {
        DlElement *el = (DlElement *)g_ptr_array_index(es->selection, i);
        DlElement *copy = editCloneElement(el);
        if(copy) appendDlElement(editClipboard, copy);
    }
}

void medmEditCut(DisplayInfo *di, MedmEditState *es)
{
    if(!di || !es || !es->selection || es->selection->len == 0) return;
    medmEditCopy(di, es);
    editDeleteSelectionInternal(di, es, True);
}

static Boolean editPasteBounds(int *x0, int *y0, int *x1, int *y1)
{
    DlElement *pE;
    int minX = INT_MAX, minY = INT_MAX;
    int maxX = INT_MIN, maxY = INT_MIN;
    Boolean any = False;

    if(!editClipboard || IsEmpty(editClipboard)) return False;
    pE = FirstDlElement(editClipboard);
    while(pE) {
        if(pE->type != DL_Display) {
            DlObject *po = editObject(pE);
            if(po) {
                minX = MIN(minX, po->x);
                minY = MIN(minY, po->y);
                maxX = MAX(maxX, po->x + (int)po->width);
                maxY = MAX(maxY, po->y + (int)po->height);
                any = True;
            }
        }
        pE = pE->next;
    }
    if(!any) return False;
    *x0 = minX;
    *y0 = minY;
    *x1 = maxX;
    *y1 = maxY;
    return True;
}

static void editPasteConstrain(DisplayInfo *di, MedmEditState *es,
                               int canvasW, int canvasH)
{
    int gs = (di && di->grid && di->grid->gridSpacing > 0) ?
             di->grid->gridSpacing : 1;
    Boolean snap = (di && di->grid && di->grid->snapToGrid) ? True : False;
    int daLeft, daRight, daTop, daBottom;

    if(!es) return;
    daLeft = es->pasteDX - es->pasteX0;
    daRight = es->pasteDX + canvasW - es->pasteX1;
    daTop = es->pasteDY - es->pasteY0;
    daBottom = es->pasteDY + canvasH - es->pasteY1;

    if(snap) {
        int x0New, y0New;
        x0New = ((es->pasteX - es->pasteDX + es->pasteX0 + gs / 2) / gs) * gs;
        es->pasteX = x0New - es->pasteX0 + es->pasteDX;
        y0New = ((es->pasteY - es->pasteDY + es->pasteY0 + gs / 2) / gs) * gs;
        es->pasteY = y0New - es->pasteY0 + es->pasteDY;
        if(daLeft <= daRight) {
            int guard = 0;
            while(es->pasteX < daLeft && guard++ < 100000) es->pasteX += gs;
            guard = 0;
            while(es->pasteX > daRight && guard++ < 100000) es->pasteX -= gs;
        } else {
            es->pasteX = daLeft;
        }
        if(daTop <= daBottom) {
            int guard = 0;
            while(es->pasteY < daTop && guard++ < 100000) es->pasteY += gs;
            guard = 0;
            while(es->pasteY > daBottom && guard++ < 100000) es->pasteY -= gs;
        } else {
            es->pasteY = daTop;
        }
    } else {
        if(daLeft <= daRight) {
            if(es->pasteX < daLeft) es->pasteX = daLeft;
            if(es->pasteX > daRight) es->pasteX = daRight;
        } else {
            es->pasteX = daLeft;
        }
        if(daTop <= daBottom) {
            if(es->pasteY < daTop) es->pasteY = daTop;
            if(es->pasteY > daBottom) es->pasteY = daBottom;
        } else {
            es->pasteY = daTop;
        }
    }
}

static void editPasteFinish(DisplayInfo *di, MedmEditState *es,
                            Boolean commit)
{
    if(!es) return;
    if(commit && di && editClipboard && !IsEmpty(editClipboard)) {
        int deltaX = es->pasteX - es->pasteDX;
        int deltaY = es->pasteY - es->pasteDY;
        DlElement *pE;
        DlElement **before, **after = NULL, **owned;
        int beforeCount = 0, afterCount = 0, ownedCount = 0;
        Boolean any = False;

        editDiscardKbdResizeGeom(es);
        before = editCaptureTopOrder(di, &beforeCount);
        owned = (DlElement **)calloc((size_t)editClipboard->count + 1,
                                     sizeof(DlElement *));
        editSelectionClear(es);
        pE = FirstDlElement(editClipboard);
        while(pE) {
            DlElement *copy = editCloneElement(pE);
            if(copy) {
                appendDlElement(di->dlElementList, copy);
                if(copy->run && copy->run->move) {
                    copy->run->move(copy, deltaX, deltaY);
                }
                if(copy->run && copy->run->execute) {
                    copy->run->execute(di, copy);
                }
                editSelectionAdd(es, copy);
                if(owned && ownedCount < (int)editClipboard->count + 1) {
                    owned[ownedCount++] = copy;
                }
                any = True;
            }
            pE = pE->next;
        }
        if(ownedCount > 0) {
            after = editCaptureTopOrder(di, &afterCount);
            editPushTopologyCommand(di, before, beforeCount,
                                    after, afterCount, owned, ownedCount);
        } else {
            free(before);
            free(owned);
        }
        es->action = MEDM_EDIT_NONE;
        es->target = NULL;
        es->pressMods = 0;
        es->appliedDX = 0;
        es->appliedDY = 0;
        if(any) {
            if(es->selection && es->selection->len == 1) {
                DlElement *sel = (DlElement *)g_ptr_array_index(es->selection, 0);
                currentElementType = sel->type;
                currentActionType = SELECT_ACTION;
                medmPaletteSync();
            }
            editChanged(di);
            medmResourcePaletteRefresh();
        } else {
            medmRequestRedraw(di);
        }
        return;
    }
    es->action = MEDM_EDIT_NONE;
    es->target = NULL;
    es->pressMods = 0;
    if(di) medmRequestRedraw(di);
}

void medmEditPaste(DisplayInfo *di, MedmEditState *es)
{
    int x0, y0, x1, y1;
    int canvasW = 0, canvasH = 0;

    if(!di || !es || !editClipboard || IsEmpty(editClipboard)) return;
    if(!editPasteBounds(&x0, &y0, &x1, &y1)) return;
    editDiscardKbdResizeGeom(es);
    editCanvasSize(di, &canvasW, &canvasH);

    es->pasteX0 = x0;
    es->pasteY0 = y0;
    es->pasteX1 = x1;
    es->pasteY1 = y1;
    es->pasteDX = (x0 + x1) / 2;
    es->pasteDY = (y0 + y1) / 2;
    /* Original doPasting warps the pointer to the drawing-area center
       before starting the drag. GTK4 has no portable pointer warp, so
       start at the same logical center position. */
    es->pasteX = canvasW / 2;
    es->pasteY = canvasH / 2;
    es->curX = es->pasteX;
    es->curY = es->pasteY;
    es->action = MEDM_EDIT_PASTE;
    es->target = NULL;
    es->pressMods = 0;
    es->appliedDX = 0;
    es->appliedDY = 0;
    editPasteConstrain(di, es, canvasW, canvasH);
    es->curX = es->pasteX;
    es->curY = es->pasteY;
    medmRequestRedraw(di);
}

void medmEditRaise(DisplayInfo *di, MedmEditState *es)
{
    GPtrArray *moved;
    guint i;
    DlElement **before;
    int beforeCount = 0;

    if(!di || !es || !es->selection || es->selection->len == 0 ||
       !di->dlElementList) return;
    before = editCaptureTopOrder(di, &beforeCount);
    moved = g_ptr_array_new();
    /* Original walks the selection list, not display order, so relative
       stacking of selected elements follows selection order. */
    for(i = 0; i < es->selection->len; i++) {
        DlElement *el = (DlElement *)g_ptr_array_index(es->selection, i);
        if(el && el->type != DL_Display) {
            removeDlElement(di->dlElementList, el);
            g_ptr_array_add(moved, el);
        }
    }
    for(i = 0; i < moved->len; i++) {
        appendDlElement(di->dlElementList,
                        (DlElement *)g_ptr_array_index(moved, i));
    }
    g_ptr_array_free(moved, TRUE);
    editPushOrderChange(di, before, beforeCount);
    editChanged(di);
}

void medmEditLower(DisplayInfo *di, MedmEditState *es)
{
    GPtrArray *moved;
    DlElement *prev;
    guint i;
    DlElement **before;
    int beforeCount = 0;

    if(!di || !es || !es->selection || es->selection->len == 0 ||
       !di->dlElementList) return;
    before = editCaptureTopOrder(di, &beforeCount);
    moved = g_ptr_array_new();
    for(i = 0; i < es->selection->len; i++) {
        DlElement *el = (DlElement *)g_ptr_array_index(es->selection, i);
        if(el && el->type != DL_Display) {
            removeDlElement(di->dlElementList, el);
            g_ptr_array_add(moved, el);
        }
    }
    prev = di->dlElementList->head;
    for(i = 0; i < moved->len; i++) {
        DlElement *el = (DlElement *)g_ptr_array_index(moved, i);
        insertAfter(di->dlElementList, prev, el);
        prev = el;
    }
    g_ptr_array_free(moved, TRUE);
    editPushOrderChange(di, before, beforeCount);
    editChanged(di);
}

/* ------------------------------------------------------------------ */
/* Alignment / spacing / sizing / grouping                            */
/* ------------------------------------------------------------------ */
static int editSelectionCount(DisplayInfo *di, MedmEditState *es)
{
    guint i;
    int n = 0;

    UNREFERENCED(di);
    if(!es || !es->selection) return 0;
    for(i = 0; i < es->selection->len; i++) {
        DlElement *el = (DlElement *)g_ptr_array_index(es->selection, i);
        if(el && el->type != DL_Display) n++;
    }
    return n;
}

static Boolean editSelectionBounds(DisplayInfo *di, MedmEditState *es,
                                   int *minX, int *minY,
                                   int *maxX, int *maxY, int *count)
{
    guint i;
    Boolean first = True;
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0, n = 0;

    if(!es || !es->selection) return False;
    for(i = 0; i < es->selection->len; i++) {
        DlElement *el = (DlElement *)g_ptr_array_index(es->selection, i);
        DlObject *po = editObject(el);
        /* Original align/center/orient bounds include a selected
           DL_Display (though moving the Display itself is skipped). */
        if(!el || !po) continue;
        if(first) {
            x0 = po->x; y0 = po->y;
            x1 = po->x + (int)po->width;
            y1 = po->y + (int)po->height;
            first = False;
        } else {
            x0 = MIN(x0, po->x);
            y0 = MIN(y0, po->y);
            x1 = MAX(x1, po->x + (int)po->width);
            y1 = MAX(y1, po->y + (int)po->height);
        }
        n++;
    }
    if(first) return False;
    if(minX) *minX = x0;
    if(minY) *minY = y0;
    if(maxX) *maxX = x1;
    if(maxY) *maxY = y1;
    if(count) *count = n;
    return True;
}

void medmEditAlign(DisplayInfo *di, MedmEditState *es, int alignment)
{
    int minX, minY, maxX, maxY, count;
    int deltaX, deltaY;
    guint i;
    EditGeomSet *undoBefore;

    if(!di || !es) return;
    if(!editSelectionBounds(di, es, &minX, &minY, &maxX, &maxY, &count))
        return;
    if(count < 2) return;
    editDiscardKbdResizeGeom(es);
    undoBefore = editCaptureGeomSet(es);
    deltaX = (minX + maxX) / 2;
    deltaY = (minY + maxY) / 2;
    for(i = 0; i < es->selection->len; i++) {
        DlElement *el = (DlElement *)g_ptr_array_index(es->selection, i);
        DlObject *po = editObject(el);
        int dx = 0, dy = 0;
        if(!el || !po || el->type == DL_Display) continue;
        switch(alignment) {
        case ALIGN_HORIZ_LEFT:
            dx = minX - po->x;
            break;
        case ALIGN_HORIZ_CENTER:
            dx = (deltaX - (int)po->width / 2) - po->x;
            break;
        case ALIGN_HORIZ_RIGHT:
            dx = (maxX - (int)po->width) - po->x;
            break;
        case ALIGN_VERT_TOP:
            dy = minY - po->y;
            break;
        case ALIGN_VERT_CENTER:
            dy = (deltaY - (int)po->height / 2) - po->y;
            break;
        case ALIGN_VERT_BOTTOM:
            dy = (maxY - (int)po->height) - po->y;
            break;
        default:
            break;
        }
        if((dx || dy) && el->run && el->run->move) {
            el->run->move(el, dx, dy);
        }
    }
    editPushGeomCommand(di, undoBefore, editCaptureGeomSet(es));
    editGeometryChanged(di);
}

void medmEditAlignToGrid(DisplayInfo *di, MedmEditState *es, Boolean edges)
{
    int gridSpacing;
    guint i;
    EditGeomSet *undoBefore;

    if(!di || !es || !di->grid) return;
    gridSpacing = di->grid->gridSpacing;
    if(gridSpacing <= 0) return;
    if(editSelectionCount(di, es) < 1) return;
    editDiscardKbdResizeGeom(es);
    undoBefore = editCaptureGeomSet(es);
    for(i = 0; i < es->selection->len; i++) {
        DlElement *el = (DlElement *)g_ptr_array_index(es->selection, i);
        DlObject *po = editObject(el);
        int x, y, x0, y0, xoff, yoff;

        if(!el || !po || el->type == DL_Display) continue;
        x = po->x;
        x0 = (x / gridSpacing) * gridSpacing;
        xoff = x - x0;
        if(xoff > gridSpacing / 2) xoff -= gridSpacing;
        y = po->y;
        y0 = (y / gridSpacing) * gridSpacing;
        yoff = y - y0;
        if(yoff > gridSpacing / 2) yoff -= gridSpacing;
        if((xoff || yoff) && el->run && el->run->move) {
            el->run->move(el, -xoff, -yoff);
        }
        if(edges) {
            int xoffe, yoffe;
            x = po->x + (int)po->width;
            x0 = (x / gridSpacing) * gridSpacing;
            xoffe = x - x0;
            if(xoffe > gridSpacing / 2) xoffe -= gridSpacing;
            y = po->y + (int)po->height;
            y0 = (y / gridSpacing) * gridSpacing;
            yoffe = y - y0;
            if(yoffe > gridSpacing / 2) yoffe -= gridSpacing;
            if((xoffe || yoffe) && el->run && el->run->scale) {
                el->run->scale(el, -xoffe, -yoffe);
            }
        }
    }
    editPushGeomCommand(di, undoBefore, editCaptureGeomSet(es));
    editGeometryChanged(di);
}

typedef struct {
    DlElement *el;
    int pos;
} EditSpacedElement;

static int editCompareSpaced(const void *a, const void *b)
{
    const EditSpacedElement *sa = (const EditSpacedElement *)a;
    const EditSpacedElement *sb = (const EditSpacedElement *)b;
    if(sa->pos < sb->pos) return -1;
    if(sa->pos > sb->pos) return 1;
    return 0;
}

void medmEditSpace(DisplayInfo *di, MedmEditState *es, int plane)
{
    EditSpacedElement *arr;
    int n = 0, i, z = -1, gridSpacing;
    guint k;
    EditGeomSet *undoBefore;

    if(!di || !es || !es->selection) return;
    if(editSelectionCount(di, es) < 2) return;
    arr = (EditSpacedElement *)calloc(es->selection->len,
                                      sizeof(EditSpacedElement));
    if(!arr) return;
    for(k = 0; k < es->selection->len; k++) {
        DlElement *el = (DlElement *)g_ptr_array_index(es->selection, k);
        DlObject *po = editObject(el);
        if(!el || !po || el->type == DL_Display) continue;
        arr[n].el = el;
        arr[n].pos = (plane == SPACE_HORIZ) ? po->x : po->y;
        n++;
    }
    if(n < 2) {
        free(arr);
        return;
    }
    editDiscardKbdResizeGeom(es);
    undoBefore = editCaptureGeomSet(es);
    qsort(arr, (size_t)n, sizeof(EditSpacedElement), editCompareSpaced);
    gridSpacing = (di->grid && di->grid->gridSpacing > 0) ?
        di->grid->gridSpacing : 0;
    for(i = 0; i < n; i++) {
        DlElement *el = arr[i].el;
        DlObject *po = editObject(el);
        if(!po) continue;
        if(z < 0) {
            z = (plane == SPACE_HORIZ) ? po->x : po->y;
        } else {
            int delta = z - ((plane == SPACE_HORIZ) ? po->x : po->y);
            if(delta && el->run && el->run->move) {
                el->run->move(el, plane == SPACE_HORIZ ? delta : 0,
                              plane == SPACE_VERT ? delta : 0);
            }
        }
        z += (plane == SPACE_HORIZ) ? (int)po->width : (int)po->height;
        z += gridSpacing;
    }
    free(arr);
    editPushGeomCommand(di, undoBefore, editCaptureGeomSet(es));
    editGeometryChanged(di);
}

typedef struct {
    EditSpacedElement *items;
    int count;
} EditSpacedRow;

void medmEditSpace2D(DisplayInfo *di, MedmEditState *es)
{
    int minX = INT_MAX, minY = INT_MAX, maxX = INT_MIN, maxY = INT_MIN;
    int avgH = 0, n = 0, nrows = 1, deltaY, gridSpacing;
    EditSpacedRow *rows = NULL;
    guint k;
    int i, r;
    EditGeomSet *undoBefore;

    if(!di || !es || !es->selection) return;
    if(editSelectionCount(di, es) < 2) return;

    /* Determine row bands from vertical centers, using the legacy
     * clipping-rectangle heuristic to estimate the number of rows. */
    for(k = 0; k < es->selection->len; k++) {
        DlElement *el = (DlElement *)g_ptr_array_index(es->selection, k);
        DlObject *po = editObject(el);
        int xleft, xright, nrows1;
        guint k2;
        if(!el || !po || el->type == DL_Display) continue;
        avgH += (int)po->height;
        minY = MIN(minY, po->y);
        maxY = MAX(maxY, po->y + (int)po->height);
        minX = MIN(minX, po->x);
        maxX = MAX(maxX, po->x + (int)po->width);
        n++;
        xleft = po->x;
        xright = xleft + (int)po->width;
        nrows1 = 0;
        for(k2 = 0; k2 < es->selection->len; k2++) {
            DlElement *el2 = (DlElement *)g_ptr_array_index(es->selection, k2);
            DlObject *po2 = editObject(el2);
            int xcen1;
            if(!el2 || !po2 || el2->type == DL_Display) continue;
            xcen1 = (int)(po2->x + 0.5 * (double)po2->width + 0.5);
            if(xcen1 >= xleft && xcen1 <= xright) nrows1++;
        }
        if(nrows1 > nrows) nrows = nrows1;
    }
    UNREFERENCED(maxX);
    if(n < 2) return;
    avgH = (int)((double)avgH / (double)n + 0.5);
    deltaY = (int)((double)(maxY - minY) / (double)nrows + 0.99999);
    if(deltaY < 1) deltaY = 1;
    gridSpacing = (di->grid && di->grid->gridSpacing > 0) ?
        di->grid->gridSpacing : 0;

    rows = (EditSpacedRow *)calloc((size_t)nrows, sizeof(EditSpacedRow));
    if(!rows) return;
    for(i = 0; i < nrows; i++) {
        rows[i].items = (EditSpacedElement *)calloc(es->selection->len,
            sizeof(EditSpacedElement));
        if(!rows[i].items) {
            for(r = 0; r <= i; r++) free(rows[r].items);
            free(rows);
            return;
        }
    }
    for(k = 0; k < es->selection->len; k++) {
        DlElement *el = (DlElement *)g_ptr_array_index(es->selection, k);
        DlObject *po = editObject(el);
        int ycen, irow;
        if(!el || !po || el->type == DL_Display) continue;
        ycen = (int)(po->y + 0.5 * (double)po->height + 0.5);
        irow = (ycen - minY) / deltaY;
        if(irow < 0) irow = 0;
        else if(irow >= nrows) irow = nrows - 1;
        rows[irow].items[rows[irow].count].el = el;
        rows[irow].items[rows[irow].count].pos = po->x;
        rows[irow].count++;
    }
    editDiscardKbdResizeGeom(es);
    undoBefore = editCaptureGeomSet(es);
    for(i = 0; i < nrows; i++) {
        int x = -1;
        int y = minY + i * (avgH + gridSpacing);
        if(rows[i].count > 0) {
            qsort(rows[i].items, (size_t)rows[i].count,
                  sizeof(EditSpacedElement), editCompareSpaced);
        }
        for(r = 0; r < rows[i].count; r++) {
            DlElement *el = rows[i].items[r].el;
            DlObject *po = editObject(el);
            if(!po) continue;
            if(x < 0) x = minX;
            if(el->run && el->run->move) {
                int dx = x - po->x;
                int dy = y - po->y;
                if(dx || dy) el->run->move(el, dx, dy);
            }
            x += (int)po->width + gridSpacing;
        }
        free(rows[i].items);
    }
    free(rows);
    editPushGeomCommand(di, undoBefore, editCaptureGeomSet(es));
    editGeometryChanged(di);
}

/* Simple info dialog used by Find Outliers and Edit Summary. */
static void medmShowInfoDialog(DisplayInfo *di, const char *title,
                               const char *text)
{
    GtkWidget *win, *box, *label, *ok;

    win = medmGtkCreateUtilityWindow(title ? title : "MEDM");
    gtk_window_set_modal(GTK_WINDOW(win), FALSE);
    if(di && di->shell && GTK_IS_WINDOW(di->shell)) {
        gtk_window_set_transient_for(GTK_WINDOW(win), GTK_WINDOW(di->shell));
    }
    box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_margin_start(box, 10);
    gtk_widget_set_margin_end(box, 10);
    gtk_widget_set_margin_top(box, 10);
    gtk_widget_set_margin_bottom(box, 10);
    label = gtk_label_new(text ? text : "");
    gtk_label_set_xalign(GTK_LABEL(label), 0.0);
    gtk_label_set_selectable(GTK_LABEL(label), TRUE);
    gtk_box_append(GTK_BOX(box), label);
    ok = gtk_button_new_with_label("OK");
    gtk_widget_set_halign(ok, GTK_ALIGN_END);
    g_signal_connect_swapped(ok, "clicked",
                             G_CALLBACK(gtk_window_destroy), win);
    gtk_box_append(GTK_BOX(box), ok);
    gtk_window_set_child(GTK_WINDOW(win), box);
    gtk_window_present(GTK_WINDOW(win));
}

void medmEditFindOutliers(DisplayInfo *di, MedmEditState *es)
{
    DlElement *pD, *pE;
    int displayW, displayH;
    int partial = 0, total = 0;
    char msg[512];

    if(!di || !es || !di->dlElementList) return;
    pD = FirstDlElement(di->dlElementList);
    if(!pD || pD->type != DL_Display) return;
    displayW = (int)pD->structure.display->object.width;
    displayH = (int)pD->structure.display->object.height;
    editSelectionClear(es);
    pE = pD->next;
    while(pE) {
        if(pE->type != DL_Display && pE->type != DL_Element) {
            DlObject *po = editObject(pE);
            if(po) {
                if(po->x > displayW ||
                   po->x + (int)po->width < 0 ||
                   po->y > displayH ||
                   po->y + (int)po->height < 0) {
                    total++;
                    editSelectionAdd(es, pE);
                } else if(po->x < 0 ||
                          po->x + (int)po->width > displayW ||
                          po->y < 0 ||
                          po->y + (int)po->height > displayH) {
                    partial++;
                    editSelectionAdd(es, pE);
                }
            }
        }
        pE = pE->next;
    }
    medmRequestRedraw(di);
    snprintf(msg, sizeof(msg),
        "There are %d objects partially out of the visible display area.\n"
        "There are %d objects totally out of the visible display area.\n\n"
        "Display width=%d  Display height=%d\n"
        "These %d objects are currently selected.",
        partial, total, displayW, displayH, partial + total);
    {
        int answer = medmGtkQuestionDialog(di, msg, "OK", "List Them", NULL);
        if(answer == 2) {
            guint i;
            medmPostMsg(1, "\nFind Outliers:\n"
                        "  Display width=%d  Display height=%d\n",
                        displayW, displayH);
            for(i = 0; es->selection && i < es->selection->len; i++) {
                DlElement *el = (DlElement *)g_ptr_array_index(es->selection, i);
                DlObject *po = editObject(el);
                if(el && po) {
                    medmPostMsg(1, "  %-16s x=%d y=%d width=%d height=%d\n",
                                elementType(el->type), po->x, po->y,
                                po->width, po->height);
                }
            }
        }
    }
}

void medmEditSummary(DisplayInfo *di)
{
    static const char *summary =
        "Edit Operations Summary\n\n"
        "Create mode (crosshair cursor):\n"
        "  Btn1: Drag to create object.\n"
        "  Btn3: Popup edit menu.\n\n"
        "Select mode:\n"
        "  Btn1: Select / rubberband select objects.\n"
        "  Shift-Btn1: Add or remove from selection.\n"
        "  Btn2: Move objects.\n"
        "  Ctrl-Btn2: Resize selected objects.\n"
        "  Btn1 on handle: Resize object.\n"
        "  Btn3: Popup edit menu.\n"
        "  Arrows: Move selected objects.\n"
        "  Ctrl+Arrows: Resize selected objects.\n"
        "  Delete: Delete selected objects.\n"
        "  Ctrl+Z: Undo; Ctrl+Shift+Z / Ctrl+Y: Redo.\n";
    medmShowInfoDialog(di, "Edit Summary", summary);
}

void medmEditSelectDisplay(DisplayInfo *di, MedmEditState *es)
{
    DlElement *pD;

    if(!di || !es || !di->dlElementList) return;
    medmUndoBreakMerge(di);
    pD = FirstDlElement(di->dlElementList);
    if(!pD || pD->type != DL_Display) return;
    editSelectionClear(es);
    editSelectionAdd(es, pD);
    medmRequestRedraw(di);
    medmResourcePaletteRefresh();
}

void medmEditCenter(DisplayInfo *di, MedmEditState *es, int mode)
{
    int minX, minY, maxX, maxY, count;
    DlElement *pD;
    int displayW, displayH, deltaX, deltaY;
    int dx, dy;
    guint i;
    EditGeomSet *undoBefore;

    if(!di || !es || !di->dlElementList) return;
    if(!editSelectionBounds(di, es, &minX, &minY, &maxX, &maxY, &count))
        return;
    pD = FirstDlElement(di->dlElementList);
    if(!pD || pD->type != DL_Display) return;
    displayW = (int)pD->structure.display->object.width;
    displayH = (int)pD->structure.display->object.height;
    deltaX = (minX + maxX) / 2;
    deltaY = (minY + maxY) / 2;
    dx = 0;
    dy = 0;
    if(mode == 0 || mode == 2) dx = displayW / 2 - deltaX;
    if(mode == 1 || mode == 2) dy = displayH / 2 - deltaY;
    if(!dx && !dy) return;
    editDiscardKbdResizeGeom(es);
    undoBefore = editCaptureGeomSet(es);
    for(i = 0; i < es->selection->len; i++) {
        DlElement *el = (DlElement *)g_ptr_array_index(es->selection, i);
        if(!el || el->type == DL_Display) continue;
        if(el->run && el->run->move) el->run->move(el, dx, dy);
    }
    editPushGeomCommand(di, undoBefore, editCaptureGeomSet(es));
    editGeometryChanged(di);
}

void medmEditOrient(DisplayInfo *di, MedmEditState *es, int type)
{
    int minX, minY, maxX, maxY, count;
    int centerX, centerY;
    guint i;
    EditGeomSet *undoBefore;

    if(!di || !es) return;
    if(!editSelectionBounds(di, es, &minX, &minY, &maxX, &maxY, &count))
        return;
    editDiscardKbdResizeGeom(es);
    undoBefore = editCaptureGeomSet(es);
    centerX = (minX + maxX) / 2;
    centerY = (minY + maxY) / 2;
    for(i = 0; i < es->selection->len; i++) {
        DlElement *el = (DlElement *)g_ptr_array_index(es->selection, i);
        if(!el || el->type == DL_Display) continue;
        if(el->run && el->run->orient) {
            el->run->orient(el, type, centerX, centerY);
        }
    }
    editPushGeomCommand(di, undoBefore, editCaptureGeomSet(es));
    editGeometryChanged(di);
}

void medmEditEqualSize(DisplayInfo *di, MedmEditState *es)
{
    int n = 0, sumW = 0, sumH = 0, avgW, avgH;
    guint i;
    EditGeomSet *undoBefore;

    if(!di || !es || !es->selection) return;
    for(i = 0; i < es->selection->len; i++) {
        DlElement *el = (DlElement *)g_ptr_array_index(es->selection, i);
        DlObject *po = editObject(el);
        if(!el || !po || el->type == DL_Display) continue;
        sumW += (int)po->width;
        sumH += (int)po->height;
        n++;
    }
    if(n < 1) return;
    avgW = (int)((double)sumW / (double)n + 0.5);
    avgH = (int)((double)sumH / (double)n + 0.5);
    if(avgW < 1) avgW = 1;
    if(avgH < 1) avgH = 1;
    editDiscardKbdResizeGeom(es);
    undoBefore = editCaptureGeomSet(es);
    for(i = 0; i < es->selection->len; i++) {
        DlElement *el = (DlElement *)g_ptr_array_index(es->selection, i);
        DlObject *po = editObject(el);
        if(!el || !po || el->type == DL_Display) continue;
        if(el->run && el->run->scale) {
            int dw = avgW - (int)po->width;
            int dh = avgH - (int)po->height;
            if(dw || dh) el->run->scale(el, dw, dh);
        }
    }
    editPushGeomCommand(di, undoBefore, editCaptureGeomSet(es));
    editGeometryChanged(di);
}

void medmEditSizeText(DisplayInfo *di, MedmEditState *es)
{
    guint i;
    Boolean any = False;
    EditGeomSet *undoBefore;

    if(!di || !es || !es->selection) return;
    for(i = 0; i < es->selection->len; i++) {
        DlElement *el = (DlElement *)g_ptr_array_index(es->selection, i);
        if(el && el->type == DL_Text) { any = True; break; }
    }
    if(!any) return;
    editDiscardKbdResizeGeom(es);
    undoBefore = editCaptureGeomSet(es);
    for(i = 0; i < es->selection->len; i++) {
        DlElement *el = (DlElement *)g_ptr_array_index(es->selection, i);
        DlText *dlText;
        int usedH = 0, usedW = 0, fontIdx, usedWidth, dWidth, xOffset = 0;

        if(!el || el->type != DL_Text) continue;
        dlText = el->structure.text;
        fontIdx = dmGetBestFontWithInfo(fontTable, MAX_FONTS, dlText->textix,
            dlText->object.height, dlText->object.width,
            &usedH, &usedW, FALSE);
        usedWidth = medmTextWidth(fontIdx, dlText->textix);
        dWidth = usedWidth - (int)dlText->object.width;
        switch(dlText->align) {
        case HORIZ_CENTER:
            xOffset = ((int)dlText->object.width - usedWidth) / 2;
            break;
        case HORIZ_RIGHT:
            xOffset = (int)dlText->object.width - usedWidth;
            break;
        case HORIZ_LEFT:
        default:
            xOffset = 0;
            break;
        }
        if(el->run && el->run->scale && dWidth) {
            el->run->scale(el, dWidth, 0);
        }
        if(el->run && el->run->move && xOffset) {
            el->run->move(el, xOffset, 0);
        }
    }
    editPushGeomCommand(di, undoBefore, editCaptureGeomSet(es));
    editGeometryChanged(di);
}

void medmEditGroup(DisplayInfo *di, MedmEditState *es)
{
    DlElement *comp, *pE;
    DlComposite *dc;
    GPtrArray *members;
    int minX = INT_MAX, minY = INT_MAX;
    int maxX = INT_MIN, maxY = INT_MIN;
    int i, childN = 0;
    DlElement **before = NULL, **after = NULL;
    int beforeCount = 0, afterCount = 0;
    DlElement **composites = NULL, **children = NULL;
    DlElement ***childLists = NULL;
    int *childCounts = NULL;

    if(!di || !es || !es->selection || !di->dlElementList) return;
    if(editSelectionCount(di, es) < 1) return;
    members = g_ptr_array_new();
    for(i = 0; i < (int)es->selection->len; i++) {
        pE = (DlElement *)g_ptr_array_index(es->selection, i);
        if(pE && pE->type != DL_Display && pE->type != DL_Element) {
            DlObject *po = editObject(pE);
            if(po) {
                g_ptr_array_add(members, pE);
                minX = MIN(minX, po->x);
                minY = MIN(minY, po->y);
                maxX = MAX(maxX, po->x + (int)po->width);
                maxY = MAX(maxY, po->y + (int)po->height);
            }
        }
    }
    if(members->len < 1) {
        g_ptr_array_free(members, TRUE);
        return;
    }
    editDiscardKbdResizeGeom(es);
    before = editCaptureTopOrder(di, &beforeCount);
    comp = createDlComposite(NULL);
    if(!comp) {
        free(before);
        g_ptr_array_free(members, TRUE);
        return;
    }
    dc = comp->structure.composite;
    dc->object.x = minX;
    dc->object.y = minY;
    dc->object.width = (unsigned int)MAX(1, maxX - minX);
    dc->object.height = (unsigned int)MAX(1, maxY - minY);
    for(i = 0; i < (int)members->len; i++) {
        DlElement *el = (DlElement *)g_ptr_array_index(members, i);
        removeDlElement(di->dlElementList, el);
        appendDlElement(dc->dlElementList, el);
    }
    g_ptr_array_free(members, TRUE);
    appendDlElement(di->dlElementList, comp);
    after = editCaptureTopOrder(di, &afterCount);

    /* Record the members in composite child-list order for undo/redo. */
    pE = FirstDlElement(dc->dlElementList);
    while(pE) { childN++; pE = pE->next; }
    composites = (DlElement **)calloc(1, sizeof(DlElement *));
    childLists = (DlElement ***)calloc(1, sizeof(DlElement **));
    childCounts = (int *)calloc(1, sizeof(int));
    if(childN > 0) children = (DlElement **)calloc((size_t)childN,
                                                   sizeof(DlElement *));
    if(composites && childLists && childCounts) {
        int k = 0;
        composites[0] = comp;
        pE = FirstDlElement(dc->dlElementList);
        while(pE && k < childN) {
            if(children) children[k++] = pE;
            pE = pE->next;
        }
        childCounts[0] = k;
        childLists[0] = children;
        editPushCompositeCommand(di, True, before, beforeCount,
                                 after, afterCount, composites, 1,
                                 childLists, childCounts);
    } else {
        free(before);
        free(after);
        free(composites);
        free(childLists);
        free(childCounts);
        free(children);
    }
    editSelectionClear(es);
    editSelectionAdd(es, comp);
    currentElementType = DL_Composite;
    currentActionType = SELECT_ACTION;
    medmPaletteSync();
    editGeometryChanged(di);
}

void medmEditUngroup(DisplayInfo *di, MedmEditState *es)
{
    guint i;
    Boolean any = False;
    int compCount = 0, k;
    DlElement **before = NULL, **after = NULL;
    int beforeCount = 0, afterCount = 0;
    DlElement **composites = NULL;
    DlElement ***childLists = NULL;
    int *childCounts = NULL;

    if(!di || !es || !es->selection || !di->dlElementList) return;
    for(i = 0; i < es->selection->len; i++) {
        DlElement *el = (DlElement *)g_ptr_array_index(es->selection, i);
        if(el && el->type == DL_Composite) { any = True; compCount++; }
    }
    if(!any) return;
    editDiscardKbdResizeGeom(es);
    before = editCaptureTopOrder(di, &beforeCount);
    composites = (DlElement **)calloc((size_t)compCount, sizeof(DlElement *));
    childLists = (DlElement ***)calloc((size_t)compCount,
                                        sizeof(DlElement **));
    childCounts = (int *)calloc((size_t)compCount, sizeof(int));
    k = 0;
    for(i = 0; i < es->selection->len; i++) {
        DlElement *comp = (DlElement *)g_ptr_array_index(es->selection, i);
        DlComposite *dc;
        if(!comp || comp->type != DL_Composite) continue;
        if(k >= compCount) break;
        dc = comp->structure.composite;
        if(dc && dc->dlElementList) {
            int n = (int)dc->dlElementList->count;
            DlElement **children = NULL;
            DlElement *pE;
            int j = 0;
            if(n > 0) {
                children = (DlElement **)calloc((size_t)n,
                                                sizeof(DlElement *));
                pE = FirstDlElement(dc->dlElementList);
                while(pE && j < n) {
                    if(children) children[j++] = pE;
                    pE = pE->next;
                }
            }
            childCounts[k] = j;
            childLists[k] = children;
            composites[k] = comp;
            if(dc->dlElementList->count > 0) {
                insertDlListAfter(di->dlElementList, comp->prev,
                                  dc->dlElementList);
            }
        } else {
            childCounts[k] = 0;
            childLists[k] = NULL;
            composites[k] = comp;
        }
        removeDlElement(di->dlElementList, comp);
        k++;
    }
    compCount = k;
    after = editCaptureTopOrder(di, &afterCount);
    editPushCompositeCommand(di, False, before, beforeCount,
                             after, afterCount, composites, compCount,
                             childLists, childCounts);
    editSelectionClear(es);
    editChanged(di);
    medmPaletteSync();
    medmResourcePaletteRefresh();
}

/* ------------------------------------------------------------------ */
/* Button handling                                                    */
/* ------------------------------------------------------------------ */
static Boolean editBeginMoveGesture(DisplayInfo *di, MedmEditState *es,
                                    DlElement *el, double pressX,
                                    double pressY, GdkModifierType mods)
{
    double minX = 0, minY = 0, maxX = 0, maxY = 0;
    Boolean first = True;
    guint i;

    if(!di || !es || !el) return False;
    if(!editSelected(es, el)) {
        editSelectionClear(es);
        editSelectionAdd(es, el);
    }
    for(i = 0; i < es->selection->len; i++) {
        DlElement *s = (DlElement *)g_ptr_array_index(es->selection, i);
        DlObject *po = editObject(s);
        if(!po || s->type == DL_Display) continue;
        if(first) {
            minX = po->x;
            minY = po->y;
            maxX = po->x + (double)po->width;
            maxY = po->y + (double)po->height;
            first = False;
        } else {
            minX = MIN(minX, (double)po->x);
            minY = MIN(minY, (double)po->y);
            maxX = MAX(maxX, (double)po->x + po->width);
            maxY = MAX(maxY, (double)po->y + po->height);
        }
    }
    if(first) return False;
    editDiscardResizeGeom(es);
    es->resizeGeom = editCaptureGeomSet(es);
    es->undoCaptured = False;
    es->action = MEDM_EDIT_MOVE;
    es->target = el;
    es->pressX = pressX;
    es->pressY = pressY;
    es->curX = pressX;
    es->curY = pressY;
    es->pressMods = mods;
    es->groupMinX = minX;
    es->groupMinY = minY;
    es->groupMaxX = maxX;
    es->groupMaxY = maxY;
    es->appliedDX = 0;
    es->appliedDY = 0;
    medmRequestRedraw(di);
    return True;
}

void medmEditButtonPress(DisplayInfo *di, MedmEditState *es,
                         double x, double y, int button, int clickCount,
                         GdkModifierType mods, int canvasW, int canvasH)
{
    DlElement *el;

    if(!di || !es || di->traversalMode != DL_EDIT) return;
    editCanvasSize(di, &canvasW, &canvasH);
    currentDisplayInfo = di;
    medmUndoBreakMerge(di);
    editDiscardKbdResizeGeom(es);
    es->moveCandidate = NULL;

    /* Paste drag mode commits on button release. */
    if(es->action == MEDM_EDIT_PASTE) {
        return;
    }

    /* Active multi-point creation */
    if(es->action == MEDM_EDIT_CREATE_POLY) {
        double px, py;
        if(button != 1) return;
        if(clickCount >= 2 && es->draftCount > 0) {
            XPoint last = es->draftPoints[es->draftCount - 1];
            if(fabs(x - last.x) <= 2.0 && fabs(y - last.y) <= 2.0) {
                editFinishPolyCreate(di, es);
                return;
            }
        }
        px = x;
        py = y;
        editDraftConstrainPoint(es, &px, &py, mods);
        editDraftAddPoint(es, px, py);
        if((es->draftSimpleLine && es->draftCount >= 2) || clickCount >= 2) {
            editFinishPolyCreate(di, es);
            return;
        }
        es->curX = px;
        es->curY = py;
        medmRequestRedraw(di);
        return;
    }
    if(es->action == MEDM_EDIT_CREATE_TEXT) {
        if(button == 1) editFinishTextCreate(di, es, True);
        return;
    }

    if(es->action != MEDM_EDIT_NONE) return;

    /* Creation mode: left button starts whatever the palette selected */
    if(currentActionType == CREATE_ACTION) {
        if(button != 1) return;
        if(es->selection) editSelectionClear(es);
        if(currentElementType == DL_Polyline ||
           currentElementType == DL_Line ||
           currentElementType == DL_Polygon) {
            editDraftReset(es);
            es->action = MEDM_EDIT_CREATE_POLY;
            es->createType = (int)currentElementType;
            es->draftSimpleLine = (currentElementType == DL_Line);
            es->draftPolygon = (currentElementType == DL_Polygon);
            es->pressX = x;
            es->pressY = y;
            es->curX = x;
            es->curY = y;
            es->pressMods = mods;
            editDraftAddPoint(es, x, y);
            medmRequestRedraw(di);
            return;
        }
        es->action = MEDM_EDIT_CREATE;
        es->createType = (int)currentElementType;
        es->target = NULL;
        es->pressX = x;
        es->pressY = y;
        es->curX = x;
        es->curY = y;
        es->pressMods = mods;
        medmRequestRedraw(di);
        return;
    }

    if(button == 1) {
        /* Selected polyline/polygon vertex drag takes priority, like
           original handleEditButtonPress checking editVertex first. */
        if(es->selection && es->selection->len == 1) {
            DlElement *sel = (DlElement *)g_ptr_array_index(es->selection, 0);
            if(sel && sel->run && sel->run->editVertex &&
               sel->run->editVertex(sel, medmRound(x), medmRound(y))) {
                medmRequestRedraw(di);
                return;
            }
        }
        /* Resize handles on a single selected element take priority. */
        if(es->selection && es->selection->len == 1) {
            DlElement *sel = (DlElement *)g_ptr_array_index(es->selection, 0);
            int handle = editHandleAt(es, sel, x, y);
            if(handle >= 0) {
                editBeginResize(di, es, sel, editHandleFlags[handle],
                                x, y, mods, False);
                medmRequestRedraw(di);
                return;
            }
        }
        es->action = MEDM_EDIT_RUBBERBAND;
        es->target = NULL;
        /* Remember an element under the press point so a left-button drag
           converts the pending rubberband into a move gesture; a plain
           click still uses the existing RUBBERBAND selection logic.
           Outline shape interiors are transparent for drag initiation. */
        es->moveCandidate = editFindMoveCandidateAt(di, es, x, y);
        es->pressX = x;
        es->pressY = y;
        es->curX = x;
        es->curY = y;
        es->pressMods = mods;
        return;
    }

    if(button == 2) {
        el = editFindElementAt(di, x, y);
        if(!el) return;

        if(mods & GDK_CONTROL_MASK) {
            /* Ctrl-middle-drag resizes all selected elements anchored at
             * their top-left by the pointer offset. */
            if(!editSelected(es, el)) {
                editSelectionClear(es);
                editSelectionAdd(es, el);
            }
            editBeginResize(di, es, el, HANDLE_RIGHT | HANDLE_BOTTOM,
                            x, y, mods, True);
            medmRequestRedraw(di);
            return;
        }

        /* Middle-drag moves the current selection. */
        editBeginMoveGesture(di, es, el, x, y, mods);
        return;
    }
}

void medmEditButtonMotion(DisplayInfo *di, MedmEditState *es,
                          double x, double y, GdkModifierType mods,
                          int canvasW, int canvasH)
{
    if(!di || !es || di->traversalMode != DL_EDIT) return;
    editCanvasSize(di, &canvasW, &canvasH);
    es->curX = x;
    es->curY = y;

    if(es->action == MEDM_EDIT_PASTE) {
        es->pasteX = medmRound(x);
        es->pasteY = medmRound(y);
        editPasteConstrain(di, es, canvasW, canvasH);
        es->curX = es->pasteX;
        es->curY = es->pasteY;
        medmRequestRedraw(di);
        return;
    }

    if(es->action == MEDM_EDIT_RUBBERBAND && es->moveCandidate) {
        double dx = fabs(x - es->pressX);
        double dy = fabs(y - es->pressY);
        if(dx > 4.0 || dy > 4.0) {
            DlElement *el = es->moveCandidate;
            Boolean groupResize =
                (es->pressMods & GDK_CONTROL_MASK) ? True : False;
            es->moveCandidate = NULL;
            if(groupResize) {
                if(!editSelected(es, el)) {
                    editSelectionClear(es);
                    editSelectionAdd(es, el);
                }
                editBeginResize(di, es, el, HANDLE_RIGHT | HANDLE_BOTTOM,
                                es->pressX, es->pressY, es->pressMods, True);
                editApplyResize(di, es, x, y, canvasW, canvasH);
                return;
            }
            if(!editBeginMoveGesture(di, es, el, es->pressX, es->pressY,
                                     es->pressMods)) {
                return;
            }
            es->curX = x;
            es->curY = y;
            /* Fall through to the MEDM_EDIT_MOVE handler below. */
        } else {
            medmRequestRedraw(di);
            return;
        }
    }

    if(es->action == MEDM_EDIT_RUBBERBAND ||
       es->action == MEDM_EDIT_CREATE ||
       es->action == MEDM_EDIT_CREATE_POLY) {
        if(es->action == MEDM_EDIT_CREATE_POLY) {
            es->curX = x;
            es->curY = y;
        }
        medmRequestRedraw(di);
        return;
    }

    if(es->action == MEDM_EDIT_VERTEX) {
        editApplyVertexDrag(di, es, x, y, mods);
        return;
    }

    if(es->action == MEDM_EDIT_MOVE) {
        double dx = x - es->pressX;
        double dy = y - es->pressY;
        double newDX, newDY;
        int stepX, stepY;
        guint i;
        Boolean any = False;

        if(di->grid && di->grid->snapToGrid && di->grid->gridSpacing > 0) {
            int gs = di->grid->gridSpacing;
            double sx = editSnap(es->groupMinX + dx, gs);
            double sy = editSnap(es->groupMinY + dy, gs);
            dx = sx - es->groupMinX;
            dy = sy - es->groupMinY;
        }
        if(es->groupMinX + dx < 0) dx = -es->groupMinX;
        if(es->groupMinY + dy < 0) dy = -es->groupMinY;
        if(es->groupMaxX + dx > canvasW) dx = canvasW - es->groupMaxX;
        if(es->groupMaxY + dy > canvasH) dy = canvasH - es->groupMaxY;

        newDX = es->appliedDX + medmRound(dx - es->appliedDX);
        newDY = es->appliedDY + medmRound(dy - es->appliedDY);
        {
            int ix = medmRound(newDX);
            int iy = medmRound(newDY);
            editSnapMoveBounds(di, es,
                               es->groupMinX + ix, es->groupMinY + iy,
                               es->groupMaxX + ix, es->groupMaxY + iy,
                               &ix, &iy);
            /* Keep the snapped group inside the canvas. */
            if(es->groupMinX + ix < 0.0) ix = -medmRound(es->groupMinX);
            if(es->groupMinY + iy < 0.0) iy = -medmRound(es->groupMinY);
            if(es->groupMaxX + ix > canvasW) {
                ix = medmRound(canvasW - es->groupMaxX);
            }
            if(es->groupMaxY + iy > canvasH) {
                iy = medmRound(canvasH - es->groupMaxY);
            }
            stepX = ix - medmRound(es->appliedDX);
            stepY = iy - medmRound(es->appliedDY);
        }
        if(!stepX && !stepY) return;
        if(!es->undoCaptured) {
            es->undoCaptured = True;
        }

        for(i = 0; i < es->selection->len; i++) {
            DlElement *s = (DlElement *)g_ptr_array_index(es->selection, i);
            if(!s || s->type == DL_Display) continue;
            if(s->run && s->run->move) {
                s->run->move(s, stepX, stepY);
                any = True;
            }
        }
        es->appliedDX += stepX;
        es->appliedDY += stepY;
        if(any) editChanged(di);
        return;
    }

    if(es->action == MEDM_EDIT_RESIZE) {
        editApplyResize(di, es, x, y, canvasW, canvasH);
        return;
    }
}

void medmEditButtonRelease(DisplayInfo *di, MedmEditState *es,
                           double x, double y, int button,
                           GdkModifierType mods, int canvasW, int canvasH)
{
    if(!di || !es || di->traversalMode != DL_EDIT) return;
    editCanvasSize(di, &canvasW, &canvasH);
    es->curX = x;
    es->curY = y;

    if(es->action == MEDM_EDIT_PASTE) {
        if(button == 1) {
            es->pasteX = medmRound(x);
            es->pasteY = medmRound(y);
            editPasteConstrain(di, es, canvasW, canvasH);
            editPasteFinish(di, es, True);
        }
        return;
    }

    if(es->action == MEDM_EDIT_VERTEX) {
        if(button == 1) {
            editApplyVertexDrag(di, es, x, y, mods);
            editFinishVertexDrag(di, es);
        }
        return;
    }

    if(es->action == MEDM_EDIT_CREATE_POLY ||
       es->action == MEDM_EDIT_CREATE_TEXT) {
        return;
    }

    if(es->action == MEDM_EDIT_CREATE) {
        double xa, ya, xb, yb, w, h;
        int type, ix, iy, iw, ih, minSize;

        if(button != 1) return;
        type = es->createType;
        if(fabs(x - es->pressX) <= 4.0 && fabs(y - es->pressY) <= 4.0 &&
           type == DL_Text) {
            editStartTextCreate(di, es, es->pressX, es->pressY);
            return;
        }
        xa = MIN(es->pressX, x);
        ya = MIN(es->pressY, y);
        xb = MAX(es->pressX, x);
        yb = MAX(es->pressY, y);
        if(di->grid && di->grid->snapToGrid && di->grid->gridSpacing > 0) {
            int gs = di->grid->gridSpacing;
            xa = editSnap(xa, gs);
            ya = editSnap(ya, gs);
            xb = editSnap(xb, gs);
            yb = editSnap(yb, gs);
            if(xb < xa) { double t = xa; xa = xb; xb = t; }
            if(yb < ya) { double t = ya; ya = yb; yb = t; }
        }
        w = xb - xa;
        h = yb - ya;
        minSize = ELEMENT_HAS_WIDGET(type) ? 12 : 2;
        ix = medmRound(xa);
        iy = medmRound(ya);
        iw = medmRound(w);
        ih = medmRound(h);
        if(iw < minSize) iw = minSize;
        if(ih < minSize) ih = minSize;
        if(ix < 0) ix = 0;
        if(iy < 0) iy = 0;
        if(ix + iw > canvasW) iw = MAX(minSize, canvasW - ix);
        if(iy + ih > canvasH) ih = MAX(minSize, canvasH - iy);
        es->action = MEDM_EDIT_NONE;
        es->target = NULL;
        es->pressMods = 0;
        if(type == DL_Image) {
            medmRequestRedraw(di);
            editRequestImageCreate(di, ix, iy, iw, ih);
            return;
        }
        {
            DlElement *pE = editCreateElement(type, ix, iy,
                                              (unsigned int)iw,
                                              (unsigned int)ih);
            if(pE) editFinishCreatedElement(di, es, pE);
            else medmRequestRedraw(di);
        }
        return;
    }

    if(es->action == MEDM_EDIT_RUBBERBAND) {
        double dx = fabs(x - es->pressX);
        double dy = fabs(y - es->pressY);
        GdkModifierType modsUsed = es->pressMods;
        Boolean shift = (modsUsed & GDK_SHIFT_MASK) != 0;

        if(dx <= 4.0 && dy <= 4.0) {
            DlElement *el = editFindElementAt(di, es->pressX, es->pressY);
            Boolean ctrl = (modsUsed & GDK_CONTROL_MASK) != 0;
            if(ctrl) {
                /* Original Ctrl-Btn1 cycles through overlapping objects
                   touched at the pointer. */
                DlElement *cands[1024];
                int nCand = 0, current = -1, next;
                DlElement *pE = di->dlElementList ?
                    FirstDlElement(di->dlElementList) : NULL;
                while(pE && nCand < 1024) {
                    DlObject *po = editObject(pE);
                    if(pE->type != DL_Element && !pE->hidden &&
                       ELEMENT_IS_RENDERABLE(pE->type) && po &&
                       es->pressX >= po->x &&
                       es->pressX <= po->x + (double)po->width &&
                       es->pressY >= po->y &&
                       es->pressY <= po->y + (double)po->height) {
                        cands[nCand++] = pE;
                    }
                    pE = pE->next;
                }
                if(nCand > 0) {
                    if(es->selection && es->selection->len == 1) {
                        DlElement *cur = (DlElement *)
                            g_ptr_array_index(es->selection, 0);
                        for(next = 0; next < nCand; next++) {
                            if(cands[next] == cur) { current = next; break; }
                        }
                    }
                    next = (current >= 0) ? ((current + 1) % nCand) : 0;
                    editSelectionClear(es);
                    editSelectionAdd(es, cands[next]);
                }
            } else if(!el) {
                if(!shift) editSelectionClear(es);
            } else if(shift) {
                if(editSelected(es, el)) editSelectionRemove(es, el);
                else editSelectionAdd(es, el);
            } else {
                if(es->selection->len == 1 &&
                   g_ptr_array_index(es->selection, 0) == el) {
                    editSelectionClear(es);
                } else {
                    editSelectionClear(es);
                    editSelectionAdd(es, el);
                }
            }
        } else {
            double x0 = MIN(es->pressX, x);
            double y0 = MIN(es->pressY, y);
            double x1 = MAX(es->pressX, x);
            double y1 = MAX(es->pressY, y);
            DlElement *pE;
            int enclosed = 0;

            pE = di->dlElementList ? FirstDlElement(di->dlElementList) : NULL;
            while(pE) {
                if(editElementEnclosed(pE, x0, y0, x1, y1)) enclosed++;
                pE = pE->next;
            }
            /* Original keeps the previous selection if the rubberband
               encloses no elements. */
            if(enclosed > 0) {
                if(!shift) editSelectionClear(es);
                pE = di->dlElementList ? FirstDlElement(di->dlElementList) : NULL;
                while(pE) {
                    if(editElementEnclosed(pE, x0, y0, x1, y1)) {
                        if(shift) {
                            if(editSelected(es, pE)) editSelectionRemove(es, pE);
                            else editSelectionAdd(es, pE);
                        } else {
                            editSelectionAdd(es, pE);
                        }
                    }
                    pE = pE->next;
                }
            }
        }
        es->action = MEDM_EDIT_NONE;
        es->target = NULL;
        es->moveCandidate = NULL;
        es->pressMods = 0;
        medmRequestRedraw(di);
        return;
    }

    if(es->action == MEDM_EDIT_MOVE) {
        editCommitGeomGesture(di, es);
        es->action = MEDM_EDIT_NONE;
        es->target = NULL;
        es->undoCaptured = False;
        es->appliedDX = 0;
        es->appliedDY = 0;
        medmRequestRedraw(di);
        return;
    }

    if(es->action == MEDM_EDIT_RESIZE) {
        editCommitGeomGesture(di, es);
        es->action = MEDM_EDIT_NONE;
        es->target = NULL;
        es->resizeGroup = False;
        es->undoCaptured = False;
        es->appliedDX = 0;
        es->appliedDY = 0;
        medmRequestRedraw(di);
        return;
    }
}

/* ------------------------------------------------------------------ */
/* Keyboard handling                                                  */
/* ------------------------------------------------------------------ */
Boolean medmEditKeyPress(DisplayInfo *di, MedmEditState *es,
                         guint keyval, GdkModifierType mods)
{
    int dx = 0, dy = 0;
    Boolean ctrl;

    if(!di || !es || di->traversalMode != DL_EDIT) return False;
    currentDisplayInfo = di;
    ctrl = (mods & GDK_CONTROL_MASK) != 0;

    if(es->action == MEDM_EDIT_CREATE_TEXT) {
        DlElement *el = es->target;
        DlText *dt = (el && el->type == DL_Text) ? el->structure.text : NULL;
        if(keyval == GDK_KEY_Return || keyval == GDK_KEY_KP_Enter) {
            editFinishTextCreate(di, es, True);
            return True;
        }
        if(keyval == GDK_KEY_Escape) {
            editFinishTextCreate(di, es, False);
            return True;
        }
        if(keyval == GDK_KEY_BackSpace) {
            if(dt && es->textCreateBuf[0]) {
                char *last = g_utf8_find_prev_char(es->textCreateBuf,
                    es->textCreateBuf + strlen(es->textCreateBuf));
                if(last) *last = '\0';
                strcpy(dt->textix, es->textCreateBuf);
                editTextCreateUpdate(el, es);
                editChanged(di);
            }
            return True;
        }
        if(!(mods & (GDK_CONTROL_MASK | GDK_ALT_MASK))) {
            gunichar uc = gdk_keyval_to_unicode(keyval);
            if(uc && g_unichar_isprint(uc)) {
                char tmp[8];
                int n = g_unichar_to_utf8(uc, tmp);
                size_t curLen;
                tmp[n] = '\0';
                curLen = strlen(es->textCreateBuf);
                if(curLen + (size_t)n < sizeof(es->textCreateBuf)) {
                    strcat(es->textCreateBuf, tmp);
                    if(dt) {
                        strcpy(dt->textix, es->textCreateBuf);
                        editTextCreateUpdate(el, es);
                        editChanged(di);
                    }
                }
                return True;
            }
        }
        return True;
    }

    if(es->action == MEDM_EDIT_CREATE_POLY) {
        if(keyval == GDK_KEY_Return || keyval == GDK_KEY_KP_Enter) {
            editFinishPolyCreate(di, es);
            return True;
        }
        if(keyval == GDK_KEY_Escape) {
            editDraftReset(es);
            es->action = MEDM_EDIT_NONE;
            es->pressMods = 0;
            medmRequestRedraw(di);
            return True;
        }
        if(keyval == GDK_KEY_BackSpace || keyval == GDK_KEY_Delete) {
            if(es->draftCount > 0) es->draftCount--;
            if(es->draftCount == 0) es->action = MEDM_EDIT_NONE;
            medmRequestRedraw(di);
            return True;
        }
        return True;
    }

    if(es->action == MEDM_EDIT_PASTE) {
        int canvasW = 0, canvasH = 0;
        int ddx = 0, ddy = 0, mult = 1;
        int gs = (di->grid && di->grid->gridSpacing > 0) ?
                 di->grid->gridSpacing : 1;
        Boolean snap = (di->grid && di->grid->snapToGrid) ? True : False;

        if(keyval == GDK_KEY_Escape) {
            editPasteFinish(di, es, False);
            return True;
        }
        if(keyval == GDK_KEY_Return || keyval == GDK_KEY_KP_Enter) {
            editPasteFinish(di, es, True);
            return True;
        }
        if(mods & GDK_CONTROL_MASK) mult = 5;
        else if(mods & GDK_SHIFT_MASK) mult = 25;
        switch(keyval) {
        case GDK_KEY_Left:  ddx = -mult; break;
        case GDK_KEY_Right: ddx =  mult; break;
        case GDK_KEY_Up:    ddy = -mult; break;
        case GDK_KEY_Down:  ddy =  mult; break;
        default:
            return True;
        }
        if(ddx != 0 || ddy != 0) {
            editCanvasSize(di, &canvasW, &canvasH);
            if(snap) {
                es->pasteX += gs * ddx;
                es->pasteY += gs * ddy;
            } else {
                es->pasteX += ddx;
                es->pasteY += ddy;
            }
            editPasteConstrain(di, es, canvasW, canvasH);
            es->curX = es->pasteX;
            es->curY = es->pasteY;
            medmRequestRedraw(di);
        }
        return True;
    }

    if(keyval == GDK_KEY_Escape) {
        if(es->action != MEDM_EDIT_NONE) {
            if((es->action == MEDM_EDIT_RESIZE ||
                es->action == MEDM_EDIT_MOVE) && es->resizeGeom) {
                editRestoreResizeGeom(es);
            }
            if(es->action == MEDM_EDIT_VERTEX) {
                editRestoreVertexPoint(es);
            }
            editDiscardResizeGeom(es);
            editDiscardKbdResizeGeom(es);
            es->action = MEDM_EDIT_NONE;
            es->target = NULL;
            es->moveCandidate = NULL;
            es->undoCaptured = False;
            es->pressMods = 0;
        } else if(es->kbdResizeGeom) {
            if(es->kbdUndoCommand) {
                medmUndoDiscardCommand(di, (MedmUndoCommand *)es->kbdUndoCommand);
            }
            editRestoreGeomSet((EditGeomSet *)es->kbdResizeGeom);
            editDiscardKbdResizeGeom(es);
            editChanged(di);
            return True;
        } else if(es->selection && es->selection->len > 0) {
            editDiscardKbdResizeGeom(es);
            editSelectionClear(es);
        }
        medmRequestRedraw(di);
        return True;
    }

    if(keyval == GDK_KEY_Delete || keyval == GDK_KEY_BackSpace) {
        if(keyval == GDK_KEY_Delete && (mods & GDK_SHIFT_MASK) &&
           es->selection && es->selection->len > 0) {
            medmEditCut(di, es);
            return True;
        }
        if(es->selection && es->selection->len > 0) {
            editDeleteSelection(di, es);
            return True;
        }
        return False;
    }

    if(ctrl && (keyval == GDK_KEY_a || keyval == GDK_KEY_A)) {
        medmEditSelectAll(di, es);
        return True;
    }

    if(ctrl && (keyval == GDK_KEY_y || keyval == GDK_KEY_Y)) {
        medmEditRedo(di, es);
        return True;
    }
    if(ctrl && (keyval == GDK_KEY_z || keyval == GDK_KEY_Z)) {
        if(mods & GDK_SHIFT_MASK) medmEditRedo(di, es);
        else medmEditUndo(di, es);
        return True;
    }
    if(ctrl && (keyval == GDK_KEY_c || keyval == GDK_KEY_C)) {
        medmEditCopy(di, es);
        return True;
    }
    if(ctrl && (keyval == GDK_KEY_x || keyval == GDK_KEY_X)) {
        medmEditCut(di, es);
        return True;
    }
    if(ctrl && (keyval == GDK_KEY_v || keyval == GDK_KEY_V)) {
        medmEditPaste(di, es);
        return True;
    }
    if(keyval == GDK_KEY_Insert) {
        if(ctrl) medmEditCopy(di, es);
        else if(mods & GDK_SHIFT_MASK) medmEditPaste(di, es);
        return True;
    }

    if(ctrl && (keyval == GDK_KEY_s || keyval == GDK_KEY_S)) {
        if(mods & GDK_SHIFT_MASK) {
            medmEditSaveAs(di);
        } else if(di->dlFile) {
            medmSaveDisplay(di, di->dlFile->name, True);
        }
        return True;
    }

    switch(keyval) {
    case GDK_KEY_Left:  dx = -1; break;
    case GDK_KEY_Right: dx =  1; break;
    case GDK_KEY_Up:    dy = -1; break;
    case GDK_KEY_Down:  dy =  1; break;
    default:
        return False;
    }

    if(!es->selection || es->selection->len == 0) return False;
    if(ctrl) {
        EditGeomSet *set;
        EditGeomSet *beforeSet = NULL;
        int newDX, newDY;
        int allowedNegX = INT_MAX, allowedNegY = INT_MAX;
        Boolean any = False;
        Boolean firstCmd = (es->kbdUndoCommand == NULL) ? True : False;
        int i;

        if(!es->kbdResizeGeom || !editKbdResizeMatches(es)) {
            editDiscardKbdResizeGeom(es);
            es->kbdResizeGeom = editCaptureGeomSet(es);
            firstCmd = True;
        }
        set = (EditGeomSet *)es->kbdResizeGeom;
        if(!set) return True;
        newDX = es->kbdResizeDX + dx;
        newDY = es->kbdResizeDY + dy;
        for(i = 0; i < set->count; i++) {
            EditGeomNode *node = set->nodes[i];
            int maxNegX = MAX(0, (int)node->width - 4);
            int maxNegY = MAX(0, (int)node->height - 4);
            if(maxNegX < allowedNegX) allowedNegX = maxNegX;
            if(maxNegY < allowedNegY) allowedNegY = maxNegY;
        }
        if(newDX < -allowedNegX) newDX = -allowedNegX;
        if(newDY < -allowedNegY) newDY = -allowedNegY;
        if(newDX == es->kbdResizeDX && newDY == es->kbdResizeDY) {
            return True;
        }
        if(firstCmd) beforeSet = editCaptureGeomSet(es);
        /* Restore the original geometry and apply one cumulative scale. */
        editRestoreGeomSet(set);
        for(i = 0; i < set->count; i++) {
            DlElement *el = set->nodes[i]->el;
            if(el && el->type != DL_Display && el->run && el->run->scale) {
                el->run->scale(el, newDX, newDY);
                any = True;
            }
        }
        es->kbdResizeDX = newDX;
        es->kbdResizeDY = newDY;
        if(any) {
            EditGeomSet *afterSet = editCaptureGeomSet(es);
            if(firstCmd) {
                EditGeomUndoCommand *cmd = editPushGeomCommand(di, beforeSet,
                                                               afterSet);
                es->kbdUndoCommand = (void *)cmd;
            } else {
                EditGeomUndoCommand *cmd =
                    (EditGeomUndoCommand *)es->kbdUndoCommand;
                if(cmd) {
                    editFreeGeomSet(cmd->after);
                    cmd->after = afterSet;
                } else {
                    editFreeGeomSet(afterSet);
                }
            }
            editChanged(di);
        } else {
            editFreeGeomSet(beforeSet);
        }
        medmResourcePaletteRefresh();
    } else {
        Boolean any = False;
        guint i;
        EditGeomSet *before = NULL;
        editDiscardKbdResizeGeom(es);
        before = editCaptureGeomSet(es);
        for(i = 0; i < es->selection->len; i++) {
            DlElement *el = (DlElement *)g_ptr_array_index(es->selection, i);
            if(!el || el->type == DL_Display) continue;
            if(el->run && el->run->move) {
                el->run->move(el, dx, dy);
                any = True;
            }
        }
        if(any) {
            editPushGeomCommandTag(di, before, editCaptureGeomSet(es),
                                   EDIT_GEOM_MERGE_MOVE);
            editChanged(di);
        } else {
            editFreeGeomSet(before);
        }
    }
    return True;
}

/* ------------------------------------------------------------------ */
/* Hover cursor                                                       */
/* ------------------------------------------------------------------ */
static const char *editResizeFlagsCursor(int flags)
{
    int horiz = flags & (HANDLE_LEFT | HANDLE_RIGHT);
    int vert = flags & (HANDLE_TOP | HANDLE_BOTTOM);

    if(horiz == HANDLE_LEFT && vert == HANDLE_TOP) return "nw-resize";
    if(horiz == HANDLE_RIGHT && vert == HANDLE_TOP) return "ne-resize";
    if(horiz == HANDLE_RIGHT && vert == HANDLE_BOTTOM) return "se-resize";
    if(horiz == HANDLE_LEFT && vert == HANDLE_BOTTOM) return "sw-resize";
    if(horiz == HANDLE_LEFT) return "w-resize";
    if(horiz == HANDLE_RIGHT) return "e-resize";
    if(vert == HANDLE_TOP) return "n-resize";
    if(vert == HANDLE_BOTTOM) return "s-resize";
    return NULL;
}

void medmEditUpdateCursor(DisplayInfo *di, MedmEditState *es,
                          GtkWidget *widget, double x, double y)
{
    const char *name = NULL;

    if(!widget) return;
    if(di && es && di->traversalMode == DL_EDIT) {
        if(es->action == MEDM_EDIT_RESIZE) {
            name = editResizeFlagsCursor(es->resizeFlags);
        } else if(es->action == MEDM_EDIT_VERTEX) {
            name = "hand2";
        } else if(currentActionType == CREATE_ACTION) {
            name = "crosshair";
        } else if(es->action == MEDM_EDIT_NONE &&
                  es->selection && es->selection->len == 1) {
            DlElement *sel = (DlElement *)g_ptr_array_index(es->selection, 0);
            if((sel->type == DL_Polyline || sel->type == DL_Polygon) &&
               editVertexIndexAt(sel, x, y) >= 0) {
                name = "hand2";
            } else {
                int handle = editHandleAt(es, sel, x, y);
                if(handle >= 0) name = editHandleCursorNames[handle];
            }
        }
    }
    if(es) {
        if(es->cursorName == name) return;
        es->cursorName = name;
    }
    medmGtkSetCursor(widget, name);
}

/* ------------------------------------------------------------------ */
/* Overlay drawing                                                    */
/* ------------------------------------------------------------------ */
static void editDrawDashedRect(cairo_t *cr, double x, double y,
                               double w, double h)
{
    double dash[2] = {4.0, 4.0};

    cairo_save(cr);
    cairo_set_line_width(cr, 1.0);
    cairo_set_dash(cr, NULL, 0, 0.0);
    cairo_set_source_rgb(cr, 0.0, 0.0, 0.0);
    cairo_rectangle(cr, x + 0.5, y + 0.5, w, h);
    cairo_stroke(cr);
    cairo_set_dash(cr, dash, 2, 0.0);
    cairo_set_source_rgb(cr, 1.0, 1.0, 1.0);
    cairo_rectangle(cr, x + 0.5, y + 0.5, w, h);
    cairo_stroke(cr);
    cairo_restore(cr);
}

static void editDrawPreviewLine(cairo_t *cr, double x0, double y0,
                                double x1, double y1)
{
    double dash[2] = {4.0, 4.0};

    cairo_save(cr);
    cairo_set_line_width(cr, 1.0);
    cairo_set_dash(cr, NULL, 0, 0.0);
    cairo_set_source_rgb(cr, 0.0, 0.0, 0.0);
    cairo_move_to(cr, x0 + 0.5, y0 + 0.5);
    cairo_line_to(cr, x1 + 0.5, y1 + 0.5);
    cairo_stroke(cr);
    cairo_set_dash(cr, dash, 2, 0.0);
    cairo_set_source_rgb(cr, 1.0, 1.0, 1.0);
    cairo_move_to(cr, x0 + 0.5, y0 + 0.5);
    cairo_line_to(cr, x1 + 0.5, y1 + 0.5);
    cairo_stroke(cr);
    cairo_restore(cr);
}

static void editDrawHandle(cairo_t *cr, double cx, double cy)
{
    double x = floor(cx) - 3.0;
    double y = floor(cy) - 3.0;
    cairo_save(cr);
    cairo_set_line_width(cr, 1.0);
    cairo_rectangle(cr, x + 0.5, y + 0.5, 6.0, 6.0);
    cairo_set_source_rgb(cr, 1.0, 1.0, 1.0);
    cairo_fill_preserve(cr);
    cairo_set_source_rgb(cr, 0.0, 0.0, 0.0);
    cairo_stroke(cr);
    cairo_restore(cr);
}

static void editDrawVertexHandle(cairo_t *cr, double cx, double cy)
{
    double x = floor(cx) - 2.0;
    double y = floor(cy) - 2.0;
    cairo_save(cr);
    cairo_set_line_width(cr, 1.0);
    cairo_rectangle(cr, x + 0.5, y + 0.5, 4.0, 4.0);
    cairo_set_source_rgb(cr, 1.0, 1.0, 1.0);
    cairo_fill_preserve(cr);
    cairo_set_source_rgb(cr, 0.0, 0.0, 0.0);
    cairo_stroke(cr);
    cairo_restore(cr);
}

/* ------------------------------------------------------------------ */
/* Alignment guides and drag/resize HUD                               */
/* ------------------------------------------------------------------ */
#define EDIT_ALIGN_THRESHOLD 4.0
#define EDIT_MAX_GUIDES_PER_AXIS 2
#define EDIT_GUIDE_PAD 4.0

typedef struct {
    double pos;      /* guide line position */
    double lo, hi;   /* visible segment extent along the other axis */
    double score;    /* lower is better: snap delta + perpendicular gap */
} EditGuide;

typedef struct {
    EditGuide vx[EDIT_MAX_GUIDES_PER_AXIS];
    int nvx;
    EditGuide hy[EDIT_MAX_GUIDES_PER_AXIS];
    int nhy;
} EditGuideSet;

static void editGuideConsider(EditGuide *arr, int *n, double pos,
                              double lo, double hi, double score)
{
    int i, worst = -1;
    double worstScore = -1.0;

    if(fabs(pos) < 0.01) pos = 0.0;
    for(i = 0; i < *n; i++) {
        if(fabs(arr[i].pos - pos) < 0.5) {
            if(score < arr[i].score) {
                arr[i].score = score;
                arr[i].lo = lo;
                arr[i].hi = hi;
            } else {
                if(lo < arr[i].lo) arr[i].lo = lo;
                if(hi > arr[i].hi) arr[i].hi = hi;
            }
            return;
        }
    }
    if(*n < EDIT_MAX_GUIDES_PER_AXIS) {
        i = (*n)++;
        arr[i].pos = pos;
        arr[i].lo = lo;
        arr[i].hi = hi;
        arr[i].score = score;
        return;
    }
    for(i = 0; i < *n; i++) {
        if(arr[i].score > worstScore) {
            worstScore = arr[i].score;
            worst = i;
        }
    }
    if(worst >= 0 && score < worstScore) {
        arr[worst].pos = pos;
        arr[worst].lo = lo;
        arr[worst].hi = hi;
        arr[worst].score = score;
    }
}

static double editGuideIntervalGap(double a0, double a1, double b0, double b1)
{
    if(a1 < b0) return b0 - a1;
    if(b1 < a0) return a0 - b1;
    return 0.0;
}

static void editActiveGuidePositions(MedmEditState *es,
                                     double bx0, double by0,
                                     double bx1, double by1,
                                     double ax[3], int *nax,
                                     double ay[3], int *nay)
{
    *nax = 0;
    *nay = 0;
    if(!es) return;
    if(es->action == MEDM_EDIT_MOVE) {
        ax[0] = bx0;
        ax[1] = (bx0 + bx1) / 2.0;
        ax[2] = bx1;
        *nax = 3;
        ay[0] = by0;
        ay[1] = (by0 + by1) / 2.0;
        ay[2] = by1;
        *nay = 3;
    } else if(es->action == MEDM_EDIT_RESIZE) {
        if(es->resizeFlags & HANDLE_LEFT) ax[(*nax)++] = bx0;
        else if(es->resizeFlags & HANDLE_RIGHT) ax[(*nax)++] = bx1;
        if(es->resizeFlags & HANDLE_TOP) ay[(*nay)++] = by0;
        else if(es->resizeFlags & HANDLE_BOTTOM) ay[(*nay)++] = by1;
    }
}

/* Find the nearest alignable target for the active guide positions on one
   axis.  The returned correction is in document pixels and must be an
   integer so the resulting integer element geometry is exactly aligned. */
static Boolean editFindAxisSnap(DisplayInfo *di, MedmEditState *es,
                                const double *active, int nActive,
                                Boolean vertical,
                                double bx0, double by0,
                                double bx1, double by1,
                                double *corrOut)
{
    DlElement *pD, *pE;
    double canvasW = 0.0, canvasH = 0.0;
    double bestScore = DBL_MAX, bestCorr = 0.0;
    Boolean found = False;
    double dx[3], dy[3];
    int i, j;

    if(!di || !di->dlElementList || nActive <= 0) return False;
    pD = FirstDlElement(di->dlElementList);
    if(!pD || pD->type != DL_Display || !pD->structure.display)
        return False;
    canvasW = (double)pD->structure.display->object.width;
    canvasH = (double)pD->structure.display->object.height;
    dx[0] = 0.0; dx[1] = canvasW / 2.0; dx[2] = canvasW;
    dy[0] = 0.0; dy[1] = canvasH / 2.0; dy[2] = canvasH;

    for(i = 0; i < nActive; i++) {
        for(j = 0; j < 3; j++) {
            double target = vertical ? dx[j] : dy[j];
            double corr = target - active[i];
            double score;
            if(fabs(corr) > EDIT_ALIGN_THRESHOLD) continue;
            if(fabs(corr - (double)medmRound(corr)) > 0.01) continue;
            score = fabs(corr) * 1000.0 + 100.0;
            if(score < bestScore) {
                bestScore = score;
                bestCorr = corr;
                found = True;
            }
        }
    }

    pE = FirstDlElement(di->dlElementList);
    while(pE) {
        if(pE->type != DL_Display && pE->type != DL_Element &&
           ELEMENT_IS_RENDERABLE(pE->type) && !pE->hidden &&
           !editSelected(es, pE) && pE != es->target) {
            DlObject *po = editObject(pE);
            if(po &&
               po->x < canvasW && po->x + (double)po->width > 0.0 &&
               po->y < canvasH && po->y + (double)po->height > 0.0) {
                double tx[3], ty[3];
                double gap;
                tx[0] = po->x;
                tx[1] = po->x + (double)po->width / 2.0;
                tx[2] = po->x + (double)po->width;
                ty[0] = po->y;
                ty[1] = po->y + (double)po->height / 2.0;
                ty[2] = po->y + (double)po->height;
                gap = vertical ?
                    editGuideIntervalGap(by0, by1, ty[0], ty[2]) :
                    editGuideIntervalGap(bx0, bx1, tx[0], tx[2]);
                for(i = 0; i < nActive; i++) {
                    for(j = 0; j < 3; j++) {
                        double target = vertical ? tx[j] : ty[j];
                        double corr = target - active[i];
                        double score;
                        if(fabs(corr) > EDIT_ALIGN_THRESHOLD) continue;
                        if(fabs(corr - (double)medmRound(corr)) > 0.01)
                            continue;
                        score = fabs(corr) * 1000.0 + gap;
                        if(score < bestScore) {
                            bestScore = score;
                            bestCorr = corr;
                            found = True;
                        }
                    }
                }
            }
        }
        pE = pE->next;
    }
    if(found && corrOut) *corrOut = bestCorr;
    return found;
}

static void editSnapMoveBounds(DisplayInfo *di, MedmEditState *es,
                               double bx0, double by0,
                               double bx1, double by1,
                               int *moveDX, int *moveDY)
{
    double ax[3], ay[3], corr;
    int nax, nay;

    editActiveGuidePositions(es, bx0, by0, bx1, by1, ax, &nax, ay, &nay);
    if(nax > 0 &&
       editFindAxisSnap(di, es, ax, nax, True, bx0, by0, bx1, by1, &corr)) {
        *moveDX += medmRound(corr);
    }
    if(nay > 0 &&
       editFindAxisSnap(di, es, ay, nay, False, bx0, by0, bx1, by1, &corr)) {
        *moveDY += medmRound(corr);
    }
}

static Boolean editActiveBounds(DisplayInfo *di, MedmEditState *es,
                                double *bx0, double *by0,
                                double *bx1, double *by1)
{
    Boolean first = True;
    double minX = 0, minY = 0, maxX = 0, maxY = 0;

    if(!di || !es) return False;
    if(es->action == MEDM_EDIT_RESIZE && !es->resizeGroup &&
       es->target && es->target->type != DL_Display) {
        DlObject *po = editObject(es->target);
        if(!po) return False;
        *bx0 = po->x;
        *by0 = po->y;
        *bx1 = po->x + (double)po->width;
        *by1 = po->y + (double)po->height;
        return True;
    }
    if(es->action == MEDM_EDIT_MOVE || es->action == MEDM_EDIT_RESIZE) {
        guint i;
        if(!es->selection || es->selection->len == 0) return False;
        for(i = 0; i < es->selection->len; i++) {
            DlElement *el = (DlElement *)g_ptr_array_index(es->selection, i);
            DlObject *po = editObject(el);
            if(!el || !po || el->type == DL_Display) continue;
            if(first) {
                minX = po->x;
                minY = po->y;
                maxX = po->x + (double)po->width;
                maxY = po->y + (double)po->height;
                first = False;
            } else {
                minX = MIN(minX, (double)po->x);
                minY = MIN(minY, (double)po->y);
                maxX = MAX(maxX, po->x + (double)po->width);
                maxY = MAX(maxY, po->y + (double)po->height);
            }
        }
        if(first) return False;
        *bx0 = minX;
        *by0 = minY;
        *bx1 = maxX;
        *by1 = maxY;
        return True;
    }
    return False;
}

static void editCollectGuides(DisplayInfo *di, MedmEditState *es,
                              double bx0, double by0,
                              double bx1, double by1,
                              EditGuideSet *guides)
{
    double ax[3], ay[3];
    double canvasW = 0.0, canvasH = 0.0;
    DlElement *pE, *pD;
    int i, j, nax = 0, nay = 0;

    memset(guides, 0, sizeof(*guides));
    if(!di || !es) return;
    pD = di->dlElementList ? FirstDlElement(di->dlElementList) : NULL;
    if(!pD || pD->type != DL_Display || !pD->structure.display) return;
    canvasW = (double)pD->structure.display->object.width;
    canvasH = (double)pD->structure.display->object.height;
    editActiveGuidePositions(es, bx0, by0, bx1, by1,
                             ax, &nax, ay, &nay);
    /* Guides are drawn only for exact alignments achieved by snapping,
       so what looks aligned always lands on exact integer coordinates. */
    {
        double dx[3], dy[3];
        dx[0] = 0.0; dx[1] = canvasW / 2.0; dx[2] = canvasW;
        dy[0] = 0.0; dy[1] = canvasH / 2.0; dy[2] = canvasH;
        for(i = 0; i < nax; i++) {
            for(j = 0; j < 3; j++) {
                if(fabs(ax[i] - dx[j]) < 0.5) {
                    editGuideConsider(guides->vx, &guides->nvx, dx[j],
                                      0.0, canvasH, 100.0);
                }
            }
        }
        for(i = 0; i < nay; i++) {
            for(j = 0; j < 3; j++) {
                if(fabs(ay[i] - dy[j]) < 0.5) {
                    editGuideConsider(guides->hy, &guides->nhy, dy[j],
                                      0.0, canvasW, 100.0);
                }
            }
        }
    }

    pE = FirstDlElement(di->dlElementList);
    while(pE) {
        if(pE->type != DL_Display && pE->type != DL_Element &&
           ELEMENT_IS_RENDERABLE(pE->type) && !pE->hidden &&
           !editSelected(es, pE) && pE != es->target) {
            DlObject *po = editObject(pE);
            if(po &&
               po->x < canvasW && po->x + (double)po->width > 0.0 &&
               po->y < canvasH && po->y + (double)po->height > 0.0) {
                double tx[3], ty[3];
                double gapX, gapY;
                tx[0] = po->x;
                tx[1] = po->x + (double)po->width / 2.0;
                tx[2] = po->x + (double)po->width;
                ty[0] = po->y;
                ty[1] = po->y + (double)po->height / 2.0;
                ty[2] = po->y + (double)po->height;
                gapX = editGuideIntervalGap(bx0, bx1, tx[0], tx[2]);
                gapY = editGuideIntervalGap(by0, by1, ty[0], ty[2]);
                for(i = 0; i < nax; i++) {
                    for(j = 0; j < 3; j++) {
                        if(fabs(ax[i] - tx[j]) < 0.5) {
                            double lo = MIN(by0, ty[0]) - EDIT_GUIDE_PAD;
                            double hi = MAX(by1, ty[2]) + EDIT_GUIDE_PAD;
                            if(lo < 0.0) lo = 0.0;
                            if(hi > canvasH) hi = canvasH;
                            editGuideConsider(guides->vx, &guides->nvx,
                                tx[j], lo, hi, gapY);
                        }
                    }
                }
                for(i = 0; i < nay; i++) {
                    for(j = 0; j < 3; j++) {
                        if(fabs(ay[i] - ty[j]) < 0.5) {
                            double lo = MIN(bx0, tx[0]) - EDIT_GUIDE_PAD;
                            double hi = MAX(bx1, tx[2]) + EDIT_GUIDE_PAD;
                            if(lo < 0.0) lo = 0.0;
                            if(hi > canvasW) hi = canvasW;
                            editGuideConsider(guides->hy, &guides->nhy,
                                ty[j], lo, hi, gapX);
                        }
                    }
                }
            }
        }
        pE = pE->next;
    }
}

static void editDrawGuideSet(EditGuideSet *guides, cairo_t *cr,
                             double canvasW, double canvasH)
{
    int i;

    if(!guides) return;
    cairo_save(cr);
    cairo_set_line_width(cr, 1.0);
    cairo_set_source_rgba(cr, 0.0, 0.55, 1.0, 0.9);
    for(i = 0; i < guides->nvx; i++) {
        double x = floor(guides->vx[i].pos) + 0.5;
        double lo = MAX(0.0, guides->vx[i].lo);
        double hi = MIN(canvasH, guides->vx[i].hi);
        if(hi - lo < 1.0) continue;
        cairo_move_to(cr, x, lo);
        cairo_line_to(cr, x, hi);
        cairo_stroke(cr);
    }
    for(i = 0; i < guides->nhy; i++) {
        double y = floor(guides->hy[i].pos) + 0.5;
        double lo = MAX(0.0, guides->hy[i].lo);
        double hi = MIN(canvasW, guides->hy[i].hi);
        if(hi - lo < 1.0) continue;
        cairo_move_to(cr, lo, y);
        cairo_line_to(cr, hi, y);
        cairo_stroke(cr);
    }
    cairo_restore(cr);
}

static void editDrawHud(cairo_t *cr, double px, double py,
                        const char *text, double canvasW, double canvasH)
{
    cairo_text_extents_t ext;
    double pad = 4.0, w, h, tx, ty;

    if(!text || !*text) return;
    cairo_save(cr);
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL,
                           CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 11.0);
    cairo_text_extents(cr, text, &ext);
    w = ext.width + 2.0 * pad;
    h = ext.height + 2.0 * pad;
    tx = px + 12.0;
    ty = py + 12.0;
    if(tx + w > canvasW - 2.0) tx = px - w - 12.0;
    if(ty + h > canvasH - 2.0) ty = py - h - 12.0;
    if(tx < 2.0) tx = 2.0;
    if(ty < 2.0) ty = 2.0;
    if(tx + w > canvasW - 2.0) tx = MAX(2.0, canvasW - 2.0 - w);
    if(ty + h > canvasH - 2.0) ty = MAX(2.0, canvasH - 2.0 - h);
    cairo_set_source_rgba(cr, 0.0, 0.0, 0.0, 0.78);
    cairo_rectangle(cr, tx, ty, w, h);
    cairo_fill(cr);
    cairo_set_source_rgb(cr, 1.0, 1.0, 1.0);
    cairo_move_to(cr, tx + pad - ext.x_bearing,
                  ty + pad - ext.y_bearing);
    cairo_show_text(cr, text);
    cairo_restore(cr);
}

void medmEditDrawOverlay(DisplayInfo *di, MedmEditState *es, cairo_t *cr)
{
    DlElement *pD;
    int i;

    if(!di || !cr || di->traversalMode != DL_EDIT) return;
    pD = di->dlElementList ? FirstDlElement(di->dlElementList) : NULL;

    /* Alignment guides and move/resize HUD */
    if(es && (es->action == MEDM_EDIT_MOVE ||
              es->action == MEDM_EDIT_RESIZE) &&
       pD && pD->type == DL_Display) {
        double bx0, by0, bx1, by1;
        double canvasW = (double)pD->structure.display->object.width;
        double canvasH = (double)pD->structure.display->object.height;
        if(editActiveBounds(di, es, &bx0, &by0, &bx1, &by1)) {
            EditGuideSet guides;
            char hud[64];
            editCollectGuides(di, es, bx0, by0, bx1, by1, &guides);
            editDrawGuideSet(&guides, cr, canvasW, canvasH);
            if(es->action == MEDM_EDIT_MOVE) {
                snprintf(hud, sizeof(hud), "X: %d  Y: %d",
                         medmRound(bx0), medmRound(by0));
            } else {
                snprintf(hud, sizeof(hud), "W: %d  H: %d",
                         medmRound(bx1 - bx0), medmRound(by1 - by0));
            }
            editDrawHud(cr, es->curX, es->curY, hud, canvasW, canvasH);
        }
    }

    /* Selection highlight and resize handles */
    if(es && es->selection && es->action != MEDM_EDIT_PASTE) {
        for(i = 0; i < (int)es->selection->len; i++) {
            DlElement *el = (DlElement *)g_ptr_array_index(es->selection, i);
            DlObject *po;
            if(!el) continue;
            po = editObject(el);
            if(!po) continue;
            if(el->type == DL_Display) {
                /* Display object.x/y is the window position, not a canvas
                   coordinate; highlight the full drawing area. */
                editDrawDashedRect(cr, 0.0, 0.0,
                                   (double)po->width, (double)po->height);
                continue;
            }
            editDrawDashedRect(cr, (double)po->x, (double)po->y,
                               (double)po->width, (double)po->height);
            if(es->selection->len == 1) {
                double cx[EDIT_HANDLE_COUNT], cy[EDIT_HANDLE_COUNT];
                int h;
                if(es->action != MEDM_EDIT_VERTEX) {
                    editHandleCenters(po, cx, cy);
                    for(h = 0; h < EDIT_HANDLE_COUNT; h++) {
                        editDrawHandle(cr, cx[h], cy[h]);
                    }
                }
                if(el->type == DL_Polyline || el->type == DL_Polygon) {
                    XPoint *pts;
                    int n, k;
                    pts = editVertexPoints(el, &n);
                    for(k = 0; pts && k < n; k++) {
                        if(k == n - 1 && n > 1 &&
                           pts[k].x == pts[0].x && pts[k].y == pts[0].y) {
                            continue;
                        }
                        editDrawVertexHandle(cr, pts[k].x, pts[k].y);
                    }
                }
            }
        }
    }

    /* Paste drag outline preview (original XOR rectangles in doPasting). */
    if(es && es->action == MEDM_EDIT_PASTE &&
       editClipboard && !IsEmpty(editClipboard)) {
        DlElement *pE = FirstDlElement(editClipboard);
        while(pE) {
            if(pE->type != DL_Display) {
                DlObject *po = editObject(pE);
                if(po) {
                    double px = es->pasteX - es->pasteDX + po->x;
                    double py = es->pasteY - es->pasteDY + po->y;
                    editDrawDashedRect(cr, px, py, (double)po->width,
                                       (double)po->height);
                }
            }
            pE = pE->next;
        }
    }

    /* Rubberband selection/create rectangle */
    if(es && ((es->action == MEDM_EDIT_RUBBERBAND &&
               !es->moveCandidate) ||
              es->action == MEDM_EDIT_CREATE)) {
        double x0 = MIN(es->pressX, es->curX);
        double y0 = MIN(es->pressY, es->curY);
        double x1 = MAX(es->pressX, es->curX);
        double y1 = MAX(es->pressY, es->curY);
        if(x1 - x0 > 0.5 || y1 - y0 > 0.5) {
            editDrawDashedRect(cr, x0, y0, x1 - x0, y1 - y0);
        }
    }

    /* Multi-point shape preview */
    if(es && es->action == MEDM_EDIT_CREATE_POLY && es->draftCount > 0) {
        int k;
        for(k = 1; k < es->draftCount; k++) {
            editDrawPreviewLine(cr,
                es->draftPoints[k-1].x, es->draftPoints[k-1].y,
                es->draftPoints[k].x, es->draftPoints[k].y);
        }
        {
            XPoint last = es->draftPoints[es->draftCount - 1];
            editDrawPreviewLine(cr, last.x, last.y, es->curX, es->curY);
            if(es->draftPolygon) {
                editDrawPreviewLine(cr, es->draftPoints[0].x,
                                    es->draftPoints[0].y,
                                    es->curX, es->curY);
            }
        }
    }

    /* Inline text creation caret */
    if(es && es->action == MEDM_EDIT_CREATE_TEXT && es->target &&
       es->target->type == DL_Text) {
        DlText *dt = es->target->structure.text;
        DlObject *po = &dt->object;
        Pixel color = (di->colormap ?
            di->colormap[dt->attr.clr] : MEDM_RGB(0, 0, 0));
        cairo_save(cr);
        medmSetSourcePixel(cr, color);
        cairo_rectangle(cr, po->x + po->width + 1, po->y,
                        1.0, (double)po->height);
        cairo_fill(cr);
        cairo_restore(cr);
    }
}

/* ------------------------------------------------------------------ */
/* Saving                                                             */
/* ------------------------------------------------------------------ */
static void editSaveAsResponse(GObject *source, GAsyncResult *result,
                               gpointer user_data)
{
    DisplayInfo *di = (DisplayInfo *)user_data;
    GFile *file;
    GError *error = NULL;
    char *path;

    file = gtk_file_dialog_save_finish(GTK_FILE_DIALOG(source), result, &error);
    if(file) {
        path = g_file_get_path(file);
        g_object_unref(file);
        if(path && di) medmSaveDisplay(di, path, False);
        g_free(path);
    } else if(error) {
        if(!g_error_matches(error, GTK_DIALOG_ERROR,
                            GTK_DIALOG_ERROR_CANCELLED)) {
            medmPostMsg(1, "medmEditSaveAs: %s\n", error->message);
        }
        g_error_free(error);
    }
}

typedef struct {
    DisplayInfo *di;
    GtkWidget *win;
    GtkWidget *defaultRadio;
    GtkWidget *oldRadio;
} EditSaveFormatCtx;

static void editSaveAsFileDialog(DisplayInfo *di);

static void editSaveFormatCancel(GtkButton *button, gpointer user_data)
{
    EditSaveFormatCtx *ctx = (EditSaveFormatCtx *)user_data;
    UNREFERENCED(button);
    if(ctx && ctx->win) gtk_window_destroy(GTK_WINDOW(ctx->win));
}

static void editSaveFormatOk(GtkButton *button, gpointer user_data)
{
    EditSaveFormatCtx *ctx = (EditSaveFormatCtx *)user_data;
    DisplayInfo *di;
    UNREFERENCED(button);
    if(!ctx) return;
    di = ctx->di;
    MedmUseNewFileFormat = gtk_check_button_get_active(
        GTK_CHECK_BUTTON(ctx->defaultRadio)) ? True : False;
    if(ctx->win) gtk_window_destroy(GTK_WINDOW(ctx->win));
    if(di) editSaveAsFileDialog(di);
}

static gboolean editSaveFormatCloseRequest(GtkWindow *window, gpointer data)
{
    UNREFERENCED(data);
    gtk_window_destroy(window);
    return TRUE;
}

void medmEditSaveAs(DisplayInfo *di)
{
    EditSaveFormatCtx *ctx;
    GtkWidget *win, *box, *row, *label, *defaultRadio, *oldRadio, *buttons;
    GtkWidget *cancelBtn, *saveBtn;
    GtkWindow *parent = NULL;

    if(!di) return;
    ctx = (EditSaveFormatCtx *)calloc(1, sizeof(EditSaveFormatCtx));
    if(!ctx) {
        editSaveAsFileDialog(di);
        return;
    }
    ctx->di = di;
    win = medmGtkCreateUtilityWindow("Save As...");
    ctx->win = win;
    g_object_set_data_full(G_OBJECT(win), "medm-save-format", ctx, free);
    if(di->shell && GTK_IS_WINDOW(di->shell)) {
        parent = GTK_WINDOW(di->shell);
        gtk_window_set_transient_for(GTK_WINDOW(win), parent);
    }
    gtk_window_set_modal(GTK_WINDOW(win), TRUE);

    box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_margin_start(box, 12);
    gtk_widget_set_margin_end(box, 12);
    gtk_widget_set_margin_top(box, 12);
    gtk_widget_set_margin_bottom(box, 12);
    label = gtk_label_new("File Format:");
    gtk_label_set_xalign(GTK_LABEL(label), 0.0);
    gtk_box_append(GTK_BOX(box), label);
    row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    defaultRadio = gtk_check_button_new_with_label("Default");
    oldRadio = gtk_check_button_new_with_label("2.1.x");
    gtk_check_button_set_group(GTK_CHECK_BUTTON(oldRadio),
                               GTK_CHECK_BUTTON(defaultRadio));
    /* Original Save As dialog resets to Default each time it is opened. */
    gtk_check_button_set_active(GTK_CHECK_BUTTON(defaultRadio), TRUE);
    MedmUseNewFileFormat = True;
    gtk_box_append(GTK_BOX(row), defaultRadio);
    gtk_box_append(GTK_BOX(row), oldRadio);
    gtk_box_append(GTK_BOX(box), row);
    ctx->defaultRadio = defaultRadio;
    ctx->oldRadio = oldRadio;

    buttons = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_halign(buttons, GTK_ALIGN_END);
    cancelBtn = gtk_button_new_with_label("Cancel");
    saveBtn = gtk_button_new_with_label("Save");
    gtk_box_append(GTK_BOX(buttons), cancelBtn);
    gtk_box_append(GTK_BOX(buttons), saveBtn);
    g_signal_connect(cancelBtn, "clicked",
                     G_CALLBACK(editSaveFormatCancel), ctx);
    g_signal_connect(saveBtn, "clicked",
                     G_CALLBACK(editSaveFormatOk), ctx);
    gtk_box_append(GTK_BOX(box), buttons);
    g_signal_connect(win, "close-request",
                     G_CALLBACK(editSaveFormatCloseRequest), NULL);
    gtk_window_set_child(GTK_WINDOW(win), box);
    gtk_window_present(GTK_WINDOW(win));
}

static void editSaveAsFileDialog(DisplayInfo *di)
{
    GtkFileDialog *dialog;
    GtkWindow *parent = NULL;
    const char *base;

    if(!di) return;
    dialog = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dialog, "Save MEDM Display As");
    if(di->dlFile && di->dlFile->name[0]) {
        base = strrchr(di->dlFile->name, MEDM_DIR_DELIMITER_CHAR);
        gtk_file_dialog_set_initial_name(dialog,
            base ? base + 1 : di->dlFile->name);
    }
    if(di->shell && GTK_IS_WINDOW(di->shell)) {
        parent = GTK_WINDOW(di->shell);
    }
    gtk_file_dialog_save(dialog, parent, NULL, editSaveAsResponse, di);
    g_object_unref(dialog);
}

Boolean medmSaveDisplay(DisplayInfo *displayInfo, char *filename,
                        Boolean overwrite)
{
    char base[MAX_FILE_CHARS];
    char target[MAX_FILE_CHARS + 8];
    char backup[MAX_FILE_CHARS + 16];
    char warningString[2 * MAX_FILE_CHARS + 64];
    FILE *fp;
    struct stat statBuf;
    Boolean brandNewFile = False;
    Boolean templateException = False;
    size_t len;

    if(!displayInfo || !filename || !*filename) return False;
    if(strlen(filename) >= MAX_FILE_CHARS) {
        medmPrintf(1, "\nPath too Long: %s\n", filename);
        return False;
    }
    strncpy(base, filename, sizeof(base) - 1);
    base[sizeof(base) - 1] = '\0';
    len = strlen(base);
    if(len >= strlen(DISPLAY_FILE_ASCII_SUFFIX) &&
       strcmp(base + len - strlen(DISPLAY_FILE_ASCII_SUFFIX),
              DISPLAY_FILE_ASCII_SUFFIX) == 0) {
        base[len - strlen(DISPLAY_FILE_ASCII_SUFFIX)] = '\0';
    } else if(len >= strlen(templateSuffix) &&
              strcmp(base + len - strlen(templateSuffix),
                     templateSuffix) == 0) {
        templateException = True;
    }
    snprintf(backup, sizeof(backup), "%s%s%s", base,
             DISPLAY_FILE_BACKUP_SUFFIX, DISPLAY_FILE_ASCII_SUFFIX);
    if(templateException) {
        snprintf(target, sizeof(target), "%s", base);
    } else {
        snprintf(target, sizeof(target), "%s%s", base,
                 DISPLAY_FILE_ASCII_SUFFIX);
    }

    errno = 0;
    if(access(target, W_OK) == -1) {
        if(errno == ENOENT) {
            brandNewFile = True;
        } else {
            medmPostMsg(1, "Error accessing file:\n%s\n%s\n",
                        target, strerror(errno));
            return False;
        }
    } else {
        if(!overwrite) {
            snprintf(warningString, sizeof(warningString),
                     "Do you want to overwrite file:\n%s", target);
            if(medmGtkQuestionDialog(displayInfo, warningString,
                                     "Yes", "No", NULL) != 1) {
                return False;
            }
        }
        if(stat(target, &statBuf) != 0) {
            medmPrintf(1, "\nFailed to get status of file %s\n", target);
            return False;
        }
        errno = 0;
        /* g_rename maps to MoveFileEx() on Windows so an existing backup
           file is replaced (POSIX rename semantics), matching original
           MEDM behavior. */
        if(g_rename(target, backup) != 0) {
            medmPrintf(1, "\nCannot rename file: %s\n  To: %s\n  %s\n",
                       target, backup, strerror(errno));
            return False;
        }
    }

    fp = fopen(target, "w+");
    if(!fp) {
        medmPostMsg(1, "Failed to create/write file:\n%s\n%s\n",
                    target, strerror(errno));
        return False;
    }
    if(displayInfo->dlFile) {
        strncpy(displayInfo->dlFile->name, target,
                MAX_TOKEN_LENGTH - 1);
        displayInfo->dlFile->name[MAX_TOKEN_LENGTH - 1] = '\0';
    }
    medmGtkSyncDisplayPosition(displayInfo);
    dmWriteDisplayList(displayInfo, fp);
    fclose(fp);
    medmUndoSetClean(displayInfo);
    displayInfo->hasBeenEditedButNotSaved = False;
    displayInfo->newDisplay = False;
    medmSetDisplayTitle(displayInfo);
    if(!brandNewFile) {
        chmod(target, statBuf.st_mode);
    }
    return True;
}
