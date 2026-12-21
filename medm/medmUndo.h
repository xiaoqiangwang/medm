/*************************************************************************\
 * Command-based edit-mode undo/redo stack for MEDM.
 *
 * Replaces full-display snapshot history with QUndoStack-style commands.
 * Each command records only the state it changed and knows how to undo/redo it.
\*************************************************************************/

#ifndef __MEDM_UNDO_H__
#define __MEDM_UNDO_H__

typedef struct _MedmUndoCommand MedmUndoCommand;

struct _MedmUndoCommand
{
    void (*undo)(MedmUndoCommand *cmd);
    void (*redo)(MedmUndoCommand *cmd);
    /* Optional: merge a newly pushed command into this one. If it returns
       True, the new command is freed by the stack and not stored separately. */
    Boolean (*merge)(MedmUndoCommand *prev, MedmUndoCommand *next);
    void (*freeCmd)(MedmUndoCommand *cmd);
};

typedef void (*MedmUndoRefreshFunc)(DisplayInfo *di, void *userData);

/* Stack operations. */
void medmUndoEnsure(DisplayInfo *di);
void medmUndoPush(DisplayInfo *di, MedmUndoCommand *cmd);
Boolean medmUndoUndo(DisplayInfo *di);
Boolean medmUndoRedo(DisplayInfo *di);
Boolean medmUndoCanUndo(DisplayInfo *di);
Boolean medmUndoCanRedo(DisplayInfo *di);
MedmUndoCommand *medmUndoTopCommand(DisplayInfo *di);
void medmUndoDiscardLast(DisplayInfo *di);
Boolean medmUndoDiscardCommand(DisplayInfo *di, MedmUndoCommand *cmd);
void medmUndoBreakMerge(DisplayInfo *di);
void medmUndoSetClean(DisplayInfo *di);
void medmUndoClear(DisplayInfo *di);

/* Generic byte-patch command builder (for property changes and dialogs):
   records old/new bytes for one or more memory locations, restores them via
   memcpy on undo/redo, then invokes the refresh callback. */
typedef struct _MedmUndoPatchBuilder MedmUndoPatchBuilder;

MedmUndoPatchBuilder *medmUndoPatchBuilderNew(DisplayInfo *di,
                                              MedmUndoRefreshFunc refresh,
                                              void *userData);
void medmUndoPatchBuilderAdd(MedmUndoPatchBuilder *b, void *target,
                             const void *oldBytes, const void *newBytes,
                             size_t size);
void medmUndoPatchBuilderSetMergeKey(MedmUndoPatchBuilder *b,
                                     const char *key);
void medmUndoPatchBuilderCommit(MedmUndoPatchBuilder *b);
void medmUndoPatchBuilderFree(MedmUndoPatchBuilder *b);

/* Refresh helpers for commands. */
void medmUndoRefreshElement(DisplayInfo *di, void *userData);
void medmUndoRefreshDisplay(DisplayInfo *di, void *userData);

#endif /* __MEDM_UNDO_H__ */
