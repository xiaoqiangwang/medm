/*************************************************************************\
* Copyright (c) 2002 The University of Chicago, as Operator of Argonne
* National Laboratory.
* Copyright (c) 2002 The Regents of the University of California, as
* Operator of Los Alamos National Laboratory.
* This file is distributed subject to a Software License Agreement found
* in the file LICENSE that is included with this distribution.
\*************************************************************************/
/*
 * GTK4/Cairo Shell Command controller (original medmShellCommand.c filename).
 */

#include "medm.h"
#include "cvtFast.h"
#include <gio/gio.h>
#include <ctype.h>

/* ================================================================== */
/* Shell Command                                                      */
/* ================================================================== */
static void shellCommandGetValues(ResourceBundle *pRCB, DlElement *p);
static void shellCommandInheritValues(ResourceBundle *pRCB, DlElement *p);
static void shellCommandSetBackgroundColor(ResourceBundle *pRCB, DlElement *p);
static void shellCommandSetForegroundColor(ResourceBundle *pRCB, DlElement *p);
static void shellCommandDrawElement(DisplayInfo *displayInfo,
                                    DlElement *dlElement, cairo_t *cr);
void shellCommandPress(DisplayInfo *di, DlElement *el);
void shellCommandRelease(DisplayInfo *di, DlElement *el,
                                double x, double y);
static void shellCommandActionActivated(GSimpleAction *action,
                                        GVariant *parameter,
                                        gpointer user_data);

static DlDispatchTable shellCommandDlDispatchTable = {
    createDlShellCommand,
    controllerDestroy,
    executeDlShellCommand,
    hideDlShellCommand,
    writeDlShellCommand,
    NULL,
    shellCommandGetValues,
    shellCommandInheritValues,
    shellCommandSetBackgroundColor,
    shellCommandSetForegroundColor,
    genericMove,
    genericScale,
    genericOrient,
    NULL,
    controllerCleanup,
    shellCommandDrawElement
};

static void drawShellCommandIcon(cairo_t *cr, double x, double y,
                                 double size, Pixel fg, Pixel bg)
{
    double rx = x + (12.0 / 25.0) * size;
    double ry = y + (4.0 / 25.0) * size;
    double rw = (3.0 / 25.0) * size;
    double rh = (14.0 / 25.0) * size;
    double dx = x + (12.0 / 25.0) * size;
    double dy = y + (20.0 / 25.0) * size;
    double dw = (3.0 / 25.0) * size;
    double dh = (3.0 / 25.0) * size;

    if(size < 4.0) return;
    medmSetSourcePixel(cr, bg);
    cairo_rectangle(cr, x, y, size, size);
    cairo_fill(cr);
    medmSetSourcePixel(cr, fg);
    if(rw < 1.0) rw = 1.0;
    if(rh < 1.0) rh = 1.0;
    if(dw < 1.0) dw = 1.0;
    if(dh < 1.0) dh = 1.0;
    cairo_rectangle(cr, rx, ry, rw, rh);
    cairo_fill(cr);
    cairo_rectangle(cr, dx, dy, dw, dh);
    cairo_fill(cr);
}

static void shellCommandDrawElement(DisplayInfo *displayInfo,
                                    DlElement *dlElement, cairo_t *cr)
{
    DlShellCommand *sc = dlElement->structure.shellCommand;
    MedmController *pc = controllerGet(dlElement);
    DlObject *obj = &sc->object;
    Pixel fg = displayInfo->colormap ? displayInfo->colormap[sc->clr] :
        MEDM_RGB(0,0,0);
    Pixel bg = displayInfo->colormap ? displayInfo->colormap[sc->bclr] :
        MEDM_RGB(187,187,187);
    Boolean pressed = pc ? pc->pressed : False;
    Boolean icon = True;
    const char *text = NULL;
    int fontIdx, labelCount = 0, i;
    double innerH, iconSize, tw, total, startX, centerY;

    if(!displayInfo || !dlElement || !cr || dlElement->hidden) return;
    for(i = 0; i < MAX_SHELL_COMMANDS; i++) {
        if(sc->command[i].label[0]) labelCount++;
    }
    medmDrawBevel(cr, obj->x, obj->y, obj->width, obj->height,
                  !pressed, bg);

    if(sc->label[0] == '\0') {
        icon = True;
        text = NULL;
    } else if(sc->label[0] == '-') {
        icon = False;
        text = sc->label + 1;
    } else {
        icon = True;
        text = sc->label;
    }
    fontIdx = controllerFontIndex(obj->height, 0.90);
    innerH = MIN(obj->width - 8.0, obj->height - 8.0);
    if(innerH < 4.0) innerH = MAX(2.0, MIN(obj->width, obj->height) - 4.0);
    iconSize = icon ? innerH : 0.0;
    tw = (text && *text) ? medmTextWidth(fontIdx, text) : 0.0;
    total = iconSize + (((text && *text) && icon) ? 3.0 : 0.0) + tw;
    centerY = obj->y + obj->height / 2.0;
    if(labelCount > 1) {
        startX = obj->x + 3.0;
    } else {
        startX = obj->x + (obj->width - total) / 2.0;
    }
    if(startX < obj->x + 2.0) startX = obj->x + 2.0;
    if(icon && iconSize >= 4.0) {
        drawShellCommandIcon(cr, startX, centerY - iconSize / 2.0,
                             iconSize, fg, bg);
        startX += iconSize;
        if(text && *text) startX += 3.0;
    }
    if(text && *text) {
        medmDrawTextClipped(cr, fontIdx, startX,
            centerY + (medmFontAscent(fontIdx) -
                       medmFontDescent(fontIdx)) / 2.0,
            text, fg, obj->x + 2.0, obj->y + 2.0,
            obj->width - 4.0, obj->height - 4.0);
    }
}

void executeDlShellCommand(DisplayInfo *displayInfo, DlElement *dlElement)
{
    if(!displayInfo || !dlElement) return;
    if(dlElement->hidden) return;
    if(displayInfo->traversalMode == DL_EXECUTE) {
        controllerCreate(displayInfo, dlElement, "", False);
        dlElement->updateType = WIDGET;
    } else {
        dlElement->updateType = STATIC_GRAPHIC;
    }
    medmRequestRedraw(displayInfo);
}

void hideDlShellCommand(DisplayInfo *displayInfo, DlElement *dlElement)
{
    hideWidgetElement(displayInfo, dlElement);
}

static int shellCommandCountCommands(DlShellCommand *sc)
{
    int i, n = 0;
    for(i = 0; i < MAX_SHELL_COMMANDS; i++) {
        if(sc->command[i].label[0]) n++;
    }
    return n;
}

typedef struct {
    DisplayInfo *di;
    GtkWidget   *win;
    GtkWidget   *entry;
} ShellCommandPrompt;

static void shellCommandParseAndExec(DisplayInfo *di, const char *cmd);

static void shellCommandPromptOk(GtkButton *button, gpointer user_data)
{
    ShellCommandPrompt *ctx = (ShellCommandPrompt *)user_data;
    DisplayInfo *di;
    GtkWidget *win;
    char *text;

    UNREFERENCED(button);
    if(!ctx) return;
    di = ctx->di;
    win = ctx->win;
    text = g_strdup(gtk_editable_get_text(GTK_EDITABLE(ctx->entry)));
    gtk_window_destroy(GTK_WINDOW(win));
    if(di && text && *text) shellCommandParseAndExec(di, text);
    g_free(text);
}

static void shellCommandPromptCancel(GtkButton *button, gpointer user_data)
{
    ShellCommandPrompt *ctx = (ShellCommandPrompt *)user_data;
    UNREFERENCED(button);
    if(ctx && ctx->win) gtk_window_destroy(GTK_WINDOW(ctx->win));
}

static void shellCommandShowPrompt(DisplayInfo *di, const char *command)
{
    ShellCommandPrompt *ctx;
    GtkWidget *win, *box, *label, *entry, *btnBox, *cancel, *ok;

    if(!di) return;
    ctx = (ShellCommandPrompt *)calloc(1, sizeof(*ctx));
    if(!ctx) return;
    win = medmGtkCreateUtilityWindow("Command");
    ctx->di = di;
    ctx->win = win;
    g_object_set_data_full(G_OBJECT(win), "medm-shell-command-prompt",
                           ctx, free);
    if(di->shell && GTK_IS_WINDOW(di->shell)) {
        gtk_window_set_transient_for(GTK_WINDOW(win), GTK_WINDOW(di->shell));
    }
    gtk_window_set_modal(GTK_WINDOW(win), TRUE);

    box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_margin_start(box, 10);
    gtk_widget_set_margin_end(box, 10);
    gtk_widget_set_margin_top(box, 10);
    gtk_widget_set_margin_bottom(box, 10);
    label = gtk_label_new("Command:");
    gtk_label_set_xalign(GTK_LABEL(label), 0.0);
    gtk_box_append(GTK_BOX(box), label);
    entry = gtk_entry_new();
    gtk_editable_set_text(GTK_EDITABLE(entry), command ? command : "");
    gtk_widget_set_hexpand(entry, TRUE);
    gtk_box_append(GTK_BOX(box), entry);
    ctx->entry = entry;
    btnBox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_halign(btnBox, GTK_ALIGN_END);
    cancel = gtk_button_new_with_label("Cancel");
    ok = gtk_button_new_with_label("OK");
    gtk_box_append(GTK_BOX(btnBox), cancel);
    gtk_box_append(GTK_BOX(btnBox), ok);
    gtk_box_append(GTK_BOX(box), btnBox);
    g_signal_connect(cancel, "clicked",
                     G_CALLBACK(shellCommandPromptCancel), ctx);
    g_signal_connect(ok, "clicked",
                     G_CALLBACK(shellCommandPromptOk), ctx);
    g_signal_connect(entry, "activate",
                     G_CALLBACK(shellCommandPromptOk), ctx);
    gtk_window_set_child(GTK_WINDOW(win), box);
    gtk_window_present(GTK_WINDOW(win));
}

typedef struct {
    DisplayInfo *di;
    char cmd[1024];
    int clen;
    int pos;
    char command[1024];
    int ic;
} ShellExecCtx;

static void shellExecResume(ShellExecCtx *ctx);

static void shellPvPickCallback(DisplayInfo *di, DlElement *el,
                                const char *pvNames, void *user)
{
    ShellExecCtx *ctx = (ShellExecCtx *)user;
    int len;

    UNREFERENCED(di);
    if(!ctx) return;
    if(!el || !pvNames || !*pvNames) {
        /* Original getPvInfoFromDisplay returns NULL and parseAndExecCommand
           aborts without executing the command. */
        free(ctx);
        return;
    }
    len = (int)strlen(pvNames);
    if(ctx->ic + len >= 1023) {
        medmPostMsg(1, "parseAndExecCommand: Command is too long\n");
        free(ctx);
        return;
    }
    memcpy(ctx->command + ctx->ic, pvNames, (size_t)len);
    ctx->ic += len;
    ctx->pos += 2; /* skip &P */
    shellExecResume(ctx);
}

static void shellExecResume(ShellExecCtx *ctx)
{
    DisplayInfo *di;
    const char *cmd;
    char temp[80];

    if(!ctx) return;
    di = ctx->di;
    if(!di) {
        free(ctx);
        return;
    }
    cmd = ctx->cmd;
    while(ctx->pos < ctx->clen) {
        int i = ctx->pos;
        char next;
        if(ctx->ic >= 1023) {
            medmPostMsg(1, "parseAndExecCommand: Command is too long\n");
            free(ctx);
            return;
        }
        if(cmd[i] != '&') {
            ctx->command[ctx->ic++] = cmd[i];
            ctx->pos++;
            continue;
        }
        next = (i + 1 < ctx->clen) ? cmd[i + 1] : '\0';
        switch(next) {
        case 'P':
            if(!medmGtkStartPvPickEx(di, shellPvPickCallback, ctx)) {
                free(ctx);
            }
            return;
        case 'A': {
            const char *name = (di->dlFile && di->dlFile->name[0]) ?
                di->dlFile->name : "";
            int len = (int)strlen(name);
            if(ctx->ic + len >= 1023) {
                medmPostMsg(1, "parseAndExecCommand: Command is too long\n");
                free(ctx);
                return;
            }
            memcpy(ctx->command + ctx->ic, name, (size_t)len);
            ctx->ic += len;
            ctx->pos += 2;
            break;
        }
        case 'T': {
            const char *name = (di->dlFile && di->dlFile->name[0]) ?
                di->dlFile->name : "";
            const char *title = name;
            int len;
            while(*name) {
                if(*name == MEDM_DIR_DELIMITER_CHAR) title = name + 1;
                name++;
            }
            len = (int)strlen(title);
            if(ctx->ic + len >= 1023) {
                medmPostMsg(1, "parseAndExecCommand: Command is too long\n");
                free(ctx);
                return;
            }
            memcpy(ctx->command + ctx->ic, title, (size_t)len);
            ctx->ic += len;
            ctx->pos += 2;
            break;
        }
        case 'X': {
            unsigned long xid = medmGtkGetWindowXid(di);
            int len;
            if(!xid) {
                medmPostMsg(1,
                    "parseAndExecCommand: Cannot find window id\n");
                free(ctx);
                return;
            }
            snprintf(temp, sizeof(temp), "%lu", xid);
            len = (int)strlen(temp);
            if(ctx->ic + len >= 1023) {
                medmPostMsg(1, "parseAndExecCommand: Command is too long\n");
                free(ctx);
                return;
            }
            memcpy(ctx->command + ctx->ic, temp, (size_t)len);
            ctx->ic += len;
            ctx->pos += 2;
            break;
        }
        case '?':
            ctx->command[ctx->ic++] = '&';
            ctx->command[ctx->ic] = '\0';
            shellCommandShowPrompt(di, ctx->command);
            free(ctx);
            return;
        default:
            ctx->command[ctx->ic++] = '&';
            ctx->pos++;
            break;
        }
    }
    ctx->command[ctx->ic] = '\0';
    if(*ctx->command && system(ctx->command) == -1) {
        medmPostMsg(1, "shellCommand: Failed to execute \"%s\"\n",
                    ctx->command);
    }
    free(ctx);
}

static void shellCommandParseAndExec(DisplayInfo *di, const char *cmd)
{
    ShellExecCtx *ctx;

    if(!di || !cmd) return;
    ctx = (ShellExecCtx *)calloc(1, sizeof(ShellExecCtx));
    if(!ctx) return;
    ctx->di = di;
    g_strlcpy(ctx->cmd, cmd, sizeof(ctx->cmd));
    ctx->clen = (int)strlen(ctx->cmd);
    ctx->pos = 0;
    ctx->ic = 0;
    shellExecResume(ctx);
}

/* Exposed command runner used by the MEDM_EXEC_LIST execute submenu. */
void parseAndExecCommand(DisplayInfo *displayInfo, char *cmd)
{
    shellCommandParseAndExec(displayInfo, cmd);
}

static void shellCommandRunIndex(DisplayInfo *di, DlElement *el, int index)
{
    DlShellCommand *sc;
    char cmd[1024];
    char *prompt;

    if(!di || !el || el->type != DL_ShellCommand) return;
    if(index < 0 || index >= MAX_SHELL_COMMANDS) return;
    sc = el->structure.shellCommand;
    if(!sc->command[index].command[0]) return;
    if(sc->command[index].args[0]) {
        snprintf(cmd, sizeof(cmd), "%s %s",
                 sc->command[index].command, sc->command[index].args);
    } else {
        snprintf(cmd, sizeof(cmd), "%s", sc->command[index].command);
    }
    prompt = strchr(cmd, SHELL_CMD_PROMPT_CHAR);
    if(prompt) {
        *prompt = '\0';
        if(strlen(cmd) + 1 < sizeof(cmd)) strcat(cmd, "&");
        shellCommandShowPrompt(di, cmd);
        return;
    }
    shellCommandParseAndExec(di, cmd);
}

void shellCommandRelease(DisplayInfo *di, DlElement *el,
                                double x, double y)
{
    DlShellCommand *sc = el->structure.shellCommand;
    MedmController *pc = controllerGet(el);
    DlObject *obj = &sc->object;

    if(pc) pc->pressed = False;
    if(di) medmRequestRedraw(di);
    if(shellCommandCountCommands(sc) > 1) return;
    if(x < obj->x || x >= obj->x + (double)obj->width ||
       y < obj->y || y >= obj->y + (double)obj->height) {
        return;
    }
    for(int i = 0; i < MAX_SHELL_COMMANDS; i++) {
        if(sc->command[i].label[0]) {
            shellCommandRunIndex(di, el, i);
            return;
        }
    }
}

static void shellCommandActionActivated(GSimpleAction *action,
                                        GVariant *parameter,
                                        gpointer user_data)
{
    DlElement *el = (DlElement *)user_data;
    MedmController *pc = controllerGet(el);
    int index = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(action),
                                                  "medm-index"));
    DisplayInfo *di = (pc && pc->displayInfo) ? pc->displayInfo : currentDisplayInfo;

    UNREFERENCED(parameter);
    if(di) shellCommandRunIndex(di, el, index);
}

void shellCommandPress(DisplayInfo *di, DlElement *el)
{
    DlShellCommand *sc = el->structure.shellCommand;
    MedmController *pc = controllerGet(el);
    int n = shellCommandCountCommands(sc);

    if(pc) pc->pressed = True;
    if(di) medmRequestRedraw(di);
    if(n > 1 && di && di->drawingArea) {
        const char *labels[MAX_SHELL_COMMANDS];
        int indices[MAX_SHELL_COMMANDS];
        int i, k = 0;
        for(i = 0; i < MAX_SHELL_COMMANDS; i++) {
            if(sc->command[i].command[0]) {
                indices[k] = i;
                labels[k] = sc->command[i].label;
                k++;
            }
        }
        if(k > 0) {
            createNativeMenuPopover(di, el, labels, indices, k,
                sc->object.x, sc->object.y,
                sc->object.width, sc->object.height,
                G_CALLBACK(shellCommandActionActivated));
        }
    }
}

static void shellCommandGetValues(ResourceBundle *pRCB, DlElement *p)
{
    DlShellCommand *dlSC = p->structure.shellCommand;
    medmGetValues(pRCB,
      X_RC,          &(dlSC->object.x),
      Y_RC,          &(dlSC->object.y),
      WIDTH_RC,      &(dlSC->object.width),
      HEIGHT_RC,     &(dlSC->object.height),
      CLR_RC,        &(dlSC->clr),
      BCLR_RC,       &(dlSC->bclr),
      RD_LABEL_RC,   &(dlSC->label),
      SHELLDATA_RC,  dlSC->command,
      -1);
}

static void shellCommandInheritValues(ResourceBundle *pRCB, DlElement *p)
{
    DlShellCommand *dlSC = p->structure.shellCommand;
    medmGetValues(pRCB,
      CLR_RC,        &(dlSC->clr),
      BCLR_RC,       &(dlSC->bclr),
      RD_LABEL_RC,   &(dlSC->label),
      SHELLDATA_RC,  dlSC->command,
      -1);
}

static void shellCommandSetBackgroundColor(ResourceBundle *pRCB, DlElement *p)
{
    DlShellCommand *dlSC = p->structure.shellCommand;
    medmGetValues(pRCB, BCLR_RC, &(dlSC->bclr), -1);
}

static void shellCommandSetForegroundColor(ResourceBundle *pRCB, DlElement *p)
{
    DlShellCommand *dlSC = p->structure.shellCommand;
    medmGetValues(pRCB, CLR_RC, &(dlSC->clr), -1);
}

DlElement *createDlShellCommand(DlElement *p)
{
    DlShellCommand *dlSC;
    DlElement *dlElement;

    dlSC = (DlShellCommand *)malloc(sizeof(DlShellCommand));
    if(!dlSC) return 0;
    if(p) {
	*dlSC = *(p->structure.shellCommand);
    } else {
	int i;
	objectAttributeInit(&(dlSC->object));
	dlSC->clr = 14;
	dlSC->bclr = 3;
	dlSC->label[0] = '\0';
	for(i = 0; i < MAX_SHELL_COMMANDS; i++) {
	    dlSC->command[i].label[0] = '\0';
	    dlSC->command[i].command[0] = '\0';
	    dlSC->command[i].args[0] = '\0';
	}
    }
    if(!(dlElement = createDlElement(DL_ShellCommand,
      (XtPointer)dlSC, &shellCommandDlDispatchTable))) {
	free(dlSC);
    }
    return(dlElement);
}

void writeDlShellCommandEntry(FILE *stream, DlShellCommandEntry *entry,
                              int index, int level)
{
    int i;
    char indent[16];
    for(i = 0; i < level; i++) indent[i] = '\t';
    indent[i] = '\0';
    fprintf(stream,"\n%scommand[%d] {",indent,index);
    if(entry->label[0])
      fprintf(stream,"\n%s\tlabel=\"%s\"",indent,entry->label);
    if(entry->command[0])
      fprintf(stream,"\n%s\tname=\"%s\"",indent,entry->command);
    if(entry->args[0])
      fprintf(stream,"\n%s\targs=\"%s\"",indent,entry->args);
    fprintf(stream,"\n%s}",indent);
}

void writeDlShellCommand(FILE *stream, DlElement *dlElement, int level)
{
    int i;
    char indent[16];
    DlShellCommand *dlSC = dlElement->structure.shellCommand;
    for(i = 0; i < level; i++) indent[i] = '\t';
    indent[i] = '\0';
    fprintf(stream,"\n%sshell command {",indent);
    writeDlObject(stream,&(dlSC->object),level+1);
    fprintf(stream,"\n%s\tclr=%d",indent,dlSC->clr);
    fprintf(stream,"\n%s\tbclr=%d",indent,dlSC->bclr);
    if(dlSC->label[0])
      fprintf(stream,"\n%s\tlabel=\"%s\"",indent,dlSC->label);
    for(i = 0; i < MAX_SHELL_COMMANDS; i++) {
        if(dlSC->command[i].command[0] || dlSC->command[i].label[0]) {
            writeDlShellCommandEntry(stream,&dlSC->command[i],i,level+1);
        }
    }
    fprintf(stream,"\n%s}",indent);
}

DlElement *parseShellCommand(DisplayInfo *displayInfo)
{
    char token[MAX_TOKEN_LENGTH];
    TOKEN tokenType;
    int nestingLevel = 0;
    DlShellCommand *dlSC;
    DlElement *dlElement = createDlShellCommand(NULL);

    if(!dlElement) return 0;
    dlSC = dlElement->structure.shellCommand;
    do {
	switch( (tokenType=getToken(displayInfo,token)) ) {
	case T_WORD:
	    if(!strcmp(token,"object"))
	      parseObject(displayInfo,&(dlSC->object));
	    else if(!strcmp(token,"clr")) {
		getToken(displayInfo,token); getToken(displayInfo,token);
		dlSC->clr = atoi(token) % DL_MAX_COLORS;
	    } else if(!strcmp(token,"bclr")) {
		getToken(displayInfo,token); getToken(displayInfo,token);
		dlSC->bclr = atoi(token) % DL_MAX_COLORS;
	    } else if(!strcmp(token,"label")) {
		getToken(displayInfo,token); getToken(displayInfo,token);
		strcpy(dlSC->label, token);
	    } else {
		int idx = -1;
		if(sscanf(token, "command[%d]", &idx) == 1 &&
		   idx >= 0 && idx < MAX_SHELL_COMMANDS) {
		    int nlevel = 0;
		    do {
			tokenType = getToken(displayInfo, token);
			if(tokenType == T_WORD) {
			    if(!strcmp(token,"label")) {
				getToken(displayInfo,token);
				getToken(displayInfo,token);
				strcpy(dlSC->command[idx].label, token);
			    } else if(!strcmp(token,"command") ||
                                      !strcmp(token,"name")) {
				getToken(displayInfo,token);
				getToken(displayInfo,token);
				strcpy(dlSC->command[idx].command, token);
			    } else if(!strcmp(token,"args")) {
				getToken(displayInfo,token);
				getToken(displayInfo,token);
				strcpy(dlSC->command[idx].args, token);
			    }
			} else if(tokenType == T_LEFT_BRACE) {
			    nlevel++;
			} else if(tokenType == T_RIGHT_BRACE) {
			    nlevel--;
			}
		    } while(nlevel > 0 && tokenType != T_EOF);
                    if(tokenType == T_RIGHT_BRACE) tokenType = T_WORD;
		}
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
    return dlElement;
}



/* ==== Shell Command Data dialog (from medmDataDialogsGtk.c) ==== */
#include "medm.h"

typedef struct {
    DisplayInfo *di;
    DlElement *el;
    GtkWidget *win;
    GtkWidget *entries[MAX_SHELL_COMMANDS][3];
} MedmShellDataDialog;

static void medmDataDialogDestroy(GtkButton *button, gpointer user_data)
{
    UNREFERENCED(button);
    if(user_data) gtk_window_destroy(GTK_WINDOW(user_data));
}

static gboolean medmDataDialogCloseRequest(GtkWindow *window, gpointer data)
{
    UNREFERENCED(data);
    gtk_window_destroy(window);
    return TRUE;
}

static GtkWidget *medmDataDialogMakeWindow(const char *title,
                                           DisplayInfo *di,
                                           GtkWidget **scrolled_out,
                                           GtkWidget **footer_out,
                                           int defaultW, int defaultH)
{
    GtkWidget *win, *outer, *scroll, *footer;

    win = medmGtkCreateUtilityWindow(title);
    gtk_window_set_transient_for(GTK_WINDOW(win),
        (di && di->shell && GTK_IS_WINDOW(di->shell)) ?
            GTK_WINDOW(di->shell) : NULL);
    gtk_window_set_modal(GTK_WINDOW(win), TRUE);
    gtk_window_set_default_size(GTK_WINDOW(win), defaultW, defaultH);
    gtk_window_set_resizable(GTK_WINDOW(win), TRUE);
    outer = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_margin_start(outer, 8);
    gtk_widget_set_margin_end(outer, 8);
    gtk_widget_set_margin_top(outer, 8);
    gtk_widget_set_margin_bottom(outer, 8);
    scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll),
        GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_vexpand(scroll, TRUE);
    gtk_box_append(GTK_BOX(outer), scroll);
    footer = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_halign(footer, GTK_ALIGN_END);
    gtk_box_append(GTK_BOX(outer), footer);
    gtk_window_set_child(GTK_WINDOW(win), outer);
    *scrolled_out = scroll;
    *footer_out = footer;
    return win;
}

static void dataDialogUndoRefresh(DisplayInfo *di, void *userData)
{
    medmUndoRefreshElement(di, userData);
}

/* ------------------------------------------------------------------ */
/* Shell Command Data                                                 */
/* ------------------------------------------------------------------ */
static void medmShellDataApply(GtkButton *button, gpointer user_data)
{
    MedmShellDataDialog *ctx = (MedmShellDataDialog *)user_data;
    DlShellCommandEntry updated[MAX_SHELL_COMMANDS];
    DlShellCommandEntry oldMain[MAX_SHELL_COMMANDS];
    DlShellCommandEntry oldBundle[MAX_SHELL_COMMANDS];
    DlShellCommand *sc;
    MedmUndoPatchBuilder *undo = NULL;
    int i;
    Boolean changed = False;

    UNREFERENCED(button);
    if(!ctx || !ctx->di || !ctx->el) return;
    sc = ctx->el->structure.shellCommand;
    memcpy(updated, sc->command, sizeof(updated));
    for(i = 0; i < MAX_SHELL_COMMANDS; i++) {
        const char *text;
        text = gtk_editable_get_text(GTK_EDITABLE(ctx->entries[i][0]));
        g_strlcpy(updated[i].label, text ? text : "",
                  sizeof(updated[i].label));
        text = gtk_editable_get_text(GTK_EDITABLE(ctx->entries[i][1]));
        g_strlcpy(updated[i].command, text ? text : "",
                  sizeof(updated[i].command));
        text = gtk_editable_get_text(GTK_EDITABLE(ctx->entries[i][2]));
        g_strlcpy(updated[i].args, text ? text : "",
                  sizeof(updated[i].args));
    }
    for(i = 0; i < MAX_SHELL_COMMANDS; i++) {
        if(strcmp(updated[i].label, sc->command[i].label) ||
           strcmp(updated[i].command, sc->command[i].command) ||
           strcmp(updated[i].args, sc->command[i].args)) {
            changed = True;
            break;
        }
    }
    if(!changed) {
        gtk_window_destroy(GTK_WINDOW(ctx->win));
        return;
    }
    memcpy(oldMain, sc->command, sizeof(oldMain));
    memcpy(oldBundle, globalResourceBundle.cmdData, sizeof(oldBundle));
    undo = medmUndoPatchBuilderNew(ctx->di, dataDialogUndoRefresh, ctx->el);
    if(undo) {
        guint nSel = medmGtkGetSelectionCount(ctx->di);
        guint j;
        medmUndoPatchBuilderAdd(undo, sc->command, oldMain, updated,
                                sizeof(updated));
        medmUndoPatchBuilderAdd(undo, globalResourceBundle.cmdData,
                                oldBundle, updated, sizeof(updated));
        for(j = 0; j < nSel; j++) {
            DlElement *sel = medmGtkGetSelectionElement(ctx->di, j);
            if(sel && sel != ctx->el && sel->type == DL_ShellCommand) {
                DlShellCommand *sc2 = sel->structure.shellCommand;
                DlShellCommandEntry oldSel[MAX_SHELL_COMMANDS];
                memcpy(oldSel, sc2->command, sizeof(oldSel));
                medmUndoPatchBuilderAdd(undo, sc2->command, oldSel, updated,
                                        sizeof(updated));
            }
        }
    }
    memcpy(sc->command, updated, sizeof(updated));
    for(i = 0; i < MAX_SHELL_COMMANDS; i++) {
        globalResourceBundle.cmdData[i] = updated[i];
    }
    {
        guint nSel = medmGtkGetSelectionCount(ctx->di);
        guint j;
        for(j = 0; j < nSel; j++) {
            DlElement *sel = medmGtkGetSelectionElement(ctx->di, j);
            if(sel && sel != ctx->el && sel->type == DL_ShellCommand) {
                DlShellCommand *sc2 = sel->structure.shellCommand;
                memcpy(sc2->command, updated, sizeof(updated));
                if(sel->run && sel->run->execute) {
                    sel->run->execute(ctx->di, sel);
                }
            }
        }
    }
    if(undo) medmUndoPatchBuilderCommit(undo);
    medmMarkDisplayBeingEdited(ctx->di);
    if(ctx->el->run && ctx->el->run->execute) {
        ctx->el->run->execute(ctx->di, ctx->el);
    }
    medmRequestRedraw(ctx->di);
    medmResourcePaletteRefresh();
    gtk_window_destroy(GTK_WINDOW(ctx->win));
}

void medmShowShellCommandDataDialog(DisplayInfo *di, DlElement *el)
{
    MedmShellDataDialog *ctx;
    GtkWidget *win, *scroll, *footer, *grid, *cancel, *apply;
    static const char *headers[3] = { "Label", "Command", "Arguments" };
    DlShellCommand *sc;
    int i, c;

    if(!di || !el || el->type != DL_ShellCommand) return;
    sc = el->structure.shellCommand;
    ctx = (MedmShellDataDialog *)calloc(1, sizeof(MedmShellDataDialog));
    if(!ctx) return;
    ctx->di = di;
    ctx->el = el;
    win = medmDataDialogMakeWindow("Shell Command Data", di,
                                   &scroll, &footer, 722, 544);
    ctx->win = win;
    g_object_set_data_full(G_OBJECT(win), "medm-shell-data", ctx, free);

    grid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(grid), 2);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 4);
    gtk_widget_set_hexpand(grid, TRUE);

    for(c = 0; c < 3; c++) {
        GtkWidget *label = gtk_label_new(headers[c]);
        gtk_label_set_xalign(GTK_LABEL(label), 0.0);
        gtk_grid_attach(GTK_GRID(grid), label, c + 1, 0, 1, 1);
    }
    for(i = 0; i < MAX_SHELL_COMMANDS; i++) {
        char rowLabel[16];
        GtkWidget *row;
        GtkWidget *entry;

        snprintf(rowLabel, sizeof(rowLabel), "%d", i + 1);
        row = gtk_label_new(rowLabel);
        gtk_widget_set_halign(row, GTK_ALIGN_END);
        gtk_grid_attach(GTK_GRID(grid), row, 0, i + 1, 1, 1);
        for(c = 0; c < 3; c++) {
            entry = gtk_entry_new();
            gtk_widget_set_hexpand(entry, TRUE);
            gtk_editable_set_width_chars(GTK_EDITABLE(entry), 10);
            gtk_widget_set_size_request(entry, 150, -1);
            if(c == 0) gtk_editable_set_text(GTK_EDITABLE(entry),
                                             sc->command[i].label);
            else if(c == 1) gtk_editable_set_text(GTK_EDITABLE(entry),
                                                  sc->command[i].command);
            else gtk_editable_set_text(GTK_EDITABLE(entry),
                                       sc->command[i].args);
            gtk_grid_attach(GTK_GRID(grid), entry, c + 1, i + 1, 1, 1);
            ctx->entries[i][c] = entry;
        }
    }
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), grid);

    cancel = gtk_button_new_with_label("Cancel");
    apply = gtk_button_new_with_label("Apply");
    gtk_box_append(GTK_BOX(footer), cancel);
    gtk_box_append(GTK_BOX(footer), apply);

    g_signal_connect(cancel, "clicked",
                     G_CALLBACK(medmDataDialogDestroy), win);
    g_signal_connect(apply, "clicked",
                     G_CALLBACK(medmShellDataApply), ctx);
    g_signal_connect(win, "close-request",
                     G_CALLBACK(medmDataDialogCloseRequest), NULL);
    gtk_window_present(GTK_WINDOW(win));
}
