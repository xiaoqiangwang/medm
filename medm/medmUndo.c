/*************************************************************************\
 * Command-based edit-mode undo/redo stack for MEDM.
\*************************************************************************/

#include "medm.h"
#include "medmUndo.h"

typedef struct _MedmUndoStack
{
    MedmUndoCommand **undo;
    int undoCount;
    int undoCap;
    MedmUndoCommand **redo;
    int redoCount;
    int redoCap;
    int cleanIndex;       /* undoCount at last clean/saved state; -1 = none */
    Boolean mergeBlocked;
} MedmUndoStack;

static MedmUndoStack *medmUndoStack(DisplayInfo *di, Boolean create)
{
    MedmUndoStack *stack;

    if(!di) return NULL;
    if(di->undoInfo) return (MedmUndoStack *)di->undoInfo;
    if(!create) return NULL;
    stack = (MedmUndoStack *)calloc(1, sizeof(MedmUndoStack));
    if(!stack) return NULL;
    /* If history was previously discarded while the display was dirty
       (e.g. mode-switch cleanup), there is no reachable clean state. */
    stack->cleanIndex = di->undoCleanUnknown ? -1 : 0;
    di->undoInfo = (UndoInfo *)stack;
    return stack;
}

static Boolean medmUndoStackIsClean(MedmUndoStack *stack)
{
    return (stack && stack->cleanIndex >= 0 &&
            stack->cleanIndex == stack->undoCount) ? True : False;
}

static void medmUndoUpdateEditedState(DisplayInfo *di)
{
    MedmUndoStack *stack;
    Boolean modified;

    if(!di || globalDisplayListTraversalMode != DL_EDIT) return;
    stack = medmUndoStack(di, False);
    modified = medmUndoStackIsClean(stack) ? False : True;
    if(di->hasBeenEditedButNotSaved != modified) {
        di->hasBeenEditedButNotSaved = modified;
        medmSetDisplayTitle(di);
    }
}

void medmUndoEnsure(DisplayInfo *di)
{
    medmUndoStack(di, True);
}

static void medmUndoFreeCommand(MedmUndoCommand *cmd)
{
    if(!cmd) return;
    if(cmd->freeCmd) cmd->freeCmd(cmd);
    else free(cmd);
}

static void medmUndoClearList(MedmUndoCommand **items, int *count)
{
    int i;

    if(!items) {
        *count = 0;
        return;
    }
    for(i = 0; i < *count; i++) medmUndoFreeCommand(items[i]);
    free(items);
    *count = 0;
}

static Boolean medmUndoStackPushRaw(MedmUndoCommand ***items, int *count,
                                    int *cap, MedmUndoCommand *cmd)
{
    if(!cmd) return False;
    if(*count >= *cap) {
        int newCap = *cap ? *cap * 2 : 16;
        MedmUndoCommand **grown = (MedmUndoCommand **)realloc(*items,
            (size_t)newCap * sizeof(MedmUndoCommand *));
        if(!grown) return False;
        *items = grown;
        *cap = newCap;
    }
    (*items)[(*count)++] = cmd;
    return True;
}

void medmUndoClear(DisplayInfo *di)
{
    MedmUndoStack *stack = medmUndoStack(di, False);

    if(stack) {
        medmUndoClearList(stack->undo, &stack->undoCount);
        stack->undoCap = 0;
        stack->undo = NULL;
        medmUndoClearList(stack->redo, &stack->redoCount);
        stack->redoCap = 0;
        stack->redo = NULL;
        stack->cleanIndex = 0;
        stack->mergeBlocked = False;
    }
    /* Clearing undo history resets the document's edited marker, matching
       the fact that no undoable edit remains. */
    if(di) {
        di->hasBeenEditedButNotSaved = False;
        di->undoCleanUnknown = False;
        medmSetDisplayTitle(di);
    }
}

void medmUndoPush(DisplayInfo *di, MedmUndoCommand *cmd)
{
    MedmUndoStack *stack;
    Boolean wasClean;

    if(!di || !cmd) {
        medmUndoFreeCommand(cmd);
        return;
    }
    stack = medmUndoStack(di, True);
    if(!stack) {
        medmUndoFreeCommand(cmd);
        return;
    }
    /* If the clean/saved point is in the redo branch that is about to be
       discarded, it is no longer reachable. */
    if(stack->cleanIndex > stack->undoCount) stack->cleanIndex = -1;
    wasClean = medmUndoStackIsClean(stack);
    /* A new edit discards the redo branch, like QUndoStack. */
    medmUndoClearList(stack->redo, &stack->redoCount);
    stack->redoCap = 0;
    stack->redo = NULL;
    if(stack->mergeBlocked) {
        /* A selection/UI/undo action separates this command from any
           previous mergeable command. */
        stack->mergeBlocked = False;
    } else if(stack->undoCount > 0) {
        MedmUndoCommand *top = stack->undo[stack->undoCount - 1];
        if(top && top->merge && top->merge(top, cmd)) {
            /* Merging rewrites the state after the top command.  If that
               command was the clean/saved point, the saved state is gone. */
            if(wasClean) stack->cleanIndex = -1;
            medmUndoFreeCommand(cmd);
            medmUndoUpdateEditedState(di);
            return;
        }
    }
    if(!medmUndoStackPushRaw(&stack->undo, &stack->undoCount,
                             &stack->undoCap, cmd)) {
        medmUndoFreeCommand(cmd);
    }
    medmUndoUpdateEditedState(di);
}

Boolean medmUndoCanUndo(DisplayInfo *di)
{
    MedmUndoStack *stack = medmUndoStack(di, False);
    return (stack && stack->undoCount > 0) ? True : False;
}

Boolean medmUndoCanRedo(DisplayInfo *di)
{
    MedmUndoStack *stack = medmUndoStack(di, False);
    return (stack && stack->redoCount > 0) ? True : False;
}

MedmUndoCommand *medmUndoTopCommand(DisplayInfo *di)
{
    MedmUndoStack *stack = medmUndoStack(di, False);
    if(!stack || stack->undoCount <= 0) return NULL;
    return stack->undo[stack->undoCount - 1];
}

Boolean medmUndoUndo(DisplayInfo *di)
{
    MedmUndoStack *stack = medmUndoStack(di, False);
    MedmUndoCommand *cmd;

    if(!stack || stack->undoCount <= 0) return False;
    cmd = stack->undo[--stack->undoCount];
    if(!cmd) return False;
    if(cmd->undo) cmd->undo(cmd);
    stack->mergeBlocked = True;
    if(!medmUndoStackPushRaw(&stack->redo, &stack->redoCount,
                             &stack->redoCap, cmd)) {
        medmUndoFreeCommand(cmd);
    }
    medmUndoUpdateEditedState(di);
    return True;
}

Boolean medmUndoRedo(DisplayInfo *di)
{
    MedmUndoStack *stack = medmUndoStack(di, False);
    MedmUndoCommand *cmd;

    if(!stack || stack->redoCount <= 0) return False;
    cmd = stack->redo[--stack->redoCount];
    if(!cmd) return False;
    if(cmd->redo) cmd->redo(cmd);
    stack->mergeBlocked = True;
    if(!medmUndoStackPushRaw(&stack->undo, &stack->undoCount,
                             &stack->undoCap, cmd)) {
        medmUndoFreeCommand(cmd);
    }
    medmUndoUpdateEditedState(di);
    return True;
}

void medmUndoDiscardLast(DisplayInfo *di)
{
    MedmUndoStack *stack = medmUndoStack(di, False);

    if(!stack || stack->undoCount <= 0) return;
    medmUndoFreeCommand(stack->undo[--stack->undoCount]);
    stack->mergeBlocked = True;
    medmUndoUpdateEditedState(di);
}

Boolean medmUndoDiscardCommand(DisplayInfo *di, MedmUndoCommand *cmd)
{
    MedmUndoStack *stack = medmUndoStack(di, False);

    if(!stack || !cmd || stack->undoCount <= 0) return False;
    if(stack->undo[stack->undoCount - 1] != cmd) return False;
    stack->undoCount--;
    medmUndoFreeCommand(cmd);
    stack->mergeBlocked = True;
    medmUndoUpdateEditedState(di);
    return True;
}

void medmUndoBreakMerge(DisplayInfo *di)
{
    MedmUndoStack *stack = medmUndoStack(di, False);

    if(stack) stack->mergeBlocked = True;
}

void medmUndoSetClean(DisplayInfo *di)
{
    MedmUndoStack *stack;

    if(!di) return;
    stack = medmUndoStack(di, False);
    if(stack) {
        stack->cleanIndex = stack->undoCount;
        /* A save ends the current merge grouping; the next edit is a
           separate undo step relative to the saved state. */
        stack->mergeBlocked = True;
    }
    di->hasBeenEditedButNotSaved = False;
    di->undoCleanUnknown = False;
    medmSetDisplayTitle(di);
}

/* ------------------------------------------------------------------ */
/* Generic byte-patch command                                         */
/* ------------------------------------------------------------------ */
typedef struct
{
    unsigned char *target;
    size_t size;
    unsigned char *oldData;
    unsigned char *newData;
} MedmUndoPatchEntry;

typedef struct
{
    MedmUndoCommand base;
    DisplayInfo *di;
    MedmUndoRefreshFunc refresh;
    void *refreshData;
    MedmUndoPatchEntry *patches;
    int count;
    int cap;
    char *mergeKey;
} MedmUndoPatchCommand;

struct _MedmUndoPatchBuilder
{
    DisplayInfo *di;
    MedmUndoRefreshFunc refresh;
    void *refreshData;
    MedmUndoPatchEntry *patches;
    int count;
    int cap;
    char *mergeKey;
    Boolean committed;
};

static void medmUndoPatchCommandFree(MedmUndoCommand *base)
{
    MedmUndoPatchCommand *cmd = (MedmUndoPatchCommand *)base;
    int i;

    if(!cmd) return;
    for(i = 0; i < cmd->count; i++) {
        free(cmd->patches[i].oldData);
        free(cmd->patches[i].newData);
        cmd->patches[i].oldData = NULL;
        cmd->patches[i].newData = NULL;
    }
    free(cmd->patches);
    free(cmd->mergeKey);
    free(cmd);
}

static void medmUndoPatchCommandApply(MedmUndoPatchCommand *cmd,
                                      Boolean redo)
{
    int i;

    if(!cmd) return;
    for(i = 0; i < cmd->count; i++) {
        unsigned char *src = redo ? cmd->patches[i].newData :
                                    cmd->patches[i].oldData;
        if(cmd->patches[i].target && src && cmd->patches[i].size > 0) {
            memcpy(cmd->patches[i].target, src, cmd->patches[i].size);
        }
    }
    if(cmd->refresh) cmd->refresh(cmd->di, cmd->refreshData);
}

static void medmUndoPatchCommandUndo(MedmUndoCommand *base)
{
    medmUndoPatchCommandApply((MedmUndoPatchCommand *)base, False);
}

static void medmUndoPatchCommandRedo(MedmUndoCommand *base)
{
    medmUndoPatchCommandApply((MedmUndoPatchCommand *)base, True);
}

static Boolean medmUndoPatchCommandMerge(MedmUndoCommand *prevBase,
                                         MedmUndoCommand *nextBase)
{
    MedmUndoPatchCommand *prev = (MedmUndoPatchCommand *)prevBase;
    MedmUndoPatchCommand *next = (MedmUndoPatchCommand *)nextBase;
    int i;

    if(!prev || !next || !prev->mergeKey || !next->mergeKey) return False;
    if(strcmp(prev->mergeKey, next->mergeKey) != 0) return False;
    if(prev->count != next->count) return False;
    for(i = 0; i < prev->count; i++) {
        if(prev->patches[i].target != next->patches[i].target ||
           prev->patches[i].size != next->patches[i].size) {
            return False;
        }
    }
    /* Keep the original old bytes, absorb the newest new bytes. */
    for(i = 0; i < prev->count; i++) {
        free(prev->patches[i].newData);
        prev->patches[i].newData = next->patches[i].newData;
        next->patches[i].newData = NULL;
    }
    return True;
}

MedmUndoPatchBuilder *medmUndoPatchBuilderNew(DisplayInfo *di,
                                              MedmUndoRefreshFunc refresh,
                                              void *userData)
{
    MedmUndoPatchBuilder *b;

    b = (MedmUndoPatchBuilder *)calloc(1, sizeof(MedmUndoPatchBuilder));
    if(!b) return NULL;
    b->di = di;
    b->refresh = refresh;
    b->refreshData = userData;
    return b;
}

void medmUndoPatchBuilderAdd(MedmUndoPatchBuilder *b, void *target,
                             const void *oldBytes, const void *newBytes,
                             size_t size)
{
    MedmUndoPatchEntry *entry;
    unsigned char *oldCopy;
    unsigned char *newCopy;

    if(!b || !target || !oldBytes || !newBytes || size == 0) return;
    if(b->count >= b->cap) {
        int newCap = b->cap ? b->cap * 2 : 8;
        MedmUndoPatchEntry *grown = (MedmUndoPatchEntry *)realloc(b->patches,
            (size_t)newCap * sizeof(MedmUndoPatchEntry));
        if(!grown) return;
        b->patches = grown;
        b->cap = newCap;
    }
    oldCopy = (unsigned char *)malloc(size);
    newCopy = (unsigned char *)malloc(size);
    if(!oldCopy || !newCopy) {
        free(oldCopy);
        free(newCopy);
        return;
    }
    memcpy(oldCopy, oldBytes, size);
    memcpy(newCopy, newBytes, size);
    entry = &b->patches[b->count++];
    entry->target = (unsigned char *)target;
    entry->size = size;
    entry->oldData = oldCopy;
    entry->newData = newCopy;
}

void medmUndoPatchBuilderSetMergeKey(MedmUndoPatchBuilder *b,
                                     const char *key)
{
    if(!b) return;
    free(b->mergeKey);
    b->mergeKey = (key && *key) ? strdup(key) : NULL;
}

void medmUndoPatchBuilderCommit(MedmUndoPatchBuilder *b)
{
    MedmUndoPatchCommand *cmd;

    if(!b || b->committed) return;
    b->committed = True;
    if(!b->di || b->count == 0) {
        medmUndoPatchBuilderFree(b);
        return;
    }
    cmd = (MedmUndoPatchCommand *)calloc(1, sizeof(MedmUndoPatchCommand));
    if(!cmd) {
        medmUndoPatchBuilderFree(b);
        return;
    }
    cmd->base.undo = medmUndoPatchCommandUndo;
    cmd->base.redo = medmUndoPatchCommandRedo;
    cmd->base.merge = medmUndoPatchCommandMerge;
    cmd->base.freeCmd = medmUndoPatchCommandFree;
    cmd->di = b->di;
    cmd->refresh = b->refresh;
    cmd->refreshData = b->refreshData;
    cmd->patches = b->patches;
    cmd->count = b->count;
    cmd->cap = b->cap;
    cmd->mergeKey = b->mergeKey;
    b->patches = NULL;
    b->count = b->cap = 0;
    b->mergeKey = NULL;
    medmUndoPush(b->di, (MedmUndoCommand *)cmd);
    medmUndoPatchBuilderFree(b);
}

void medmUndoPatchBuilderFree(MedmUndoPatchBuilder *b)
{
    int i;

    if(!b) return;
    for(i = 0; i < b->count; i++) {
        free(b->patches[i].oldData);
        free(b->patches[i].newData);
    }
    free(b->patches);
    free(b->mergeKey);
    free(b);
}

/* ------------------------------------------------------------------ */
/* Refresh helpers                                                    */
/* ------------------------------------------------------------------ */
void medmUndoRefreshElement(DisplayInfo *di, void *userData)
{
    DlElement *el = (DlElement *)userData;

    if(!di) return;
    if(el && el->run && el->run->execute) el->run->execute(di, el);
    medmMarkDisplayBeingEdited(di);
    medmRequestRedraw(di);
    medmResourcePaletteRefresh();
}

void medmUndoRefreshDisplay(DisplayInfo *di, void *userData)
{
    UNREFERENCED(userData);
    if(!di) return;
    medmMarkDisplayBeingEdited(di);
    medmRequestRedraw(di);
    medmResourcePaletteRefresh();
}
