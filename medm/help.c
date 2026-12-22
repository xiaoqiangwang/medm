/* ==== merged from medmMessageGtk.c ==== */
/*************************************************************************\
* Copyright (c) 2002 The University of Chicago, as Operator of Argonne
* National Laboratory.
* Copyright (c) 2002 The Regents of the University of California, as
* Operator of Los Alamos National Laboratory.
* This file is distributed subject to a Software License Agreement found
* in the file LICENSE that is included with this distribution.
\*************************************************************************/
/*
 * GTK4 MEDM Message Window and message log buffer.
 *
 * medmPostMsg()/medmPrintf() messages are appended to an in-memory log and
 * displayed in a reusable Message Window, matching the original Motif
 * Message Window behavior (raise option, clear, print, close/hide).
 */

#include "medm.h"
#include <time.h>

static GtkWidget *messageWindow = NULL;
static GtkWidget *messageTextView = NULL;
static GtkTextBuffer *messageBuffer = NULL;
static GString *earlyMessageLog = NULL;
static Boolean messageViewReady = FALSE;
static Boolean messageInitialized = FALSE;

/* Mail dialog (singleton, modeled on errMsgSendS in legacy help.c). */
static GtkWidget *messageMailWindow = NULL;
static GtkWidget *messageMailToEntry = NULL;
static GtkWidget *messageMailSubjectEntry = NULL;
static GtkWidget *messageMailTextView = NULL;
static GtkTextBuffer *messageMailBuffer = NULL;

static char *medmMessageHeader(Boolean cleared)
{
    char timeStampStr[128];
    time_t now = time(NULL);
    struct tm *tblock = localtime(&now);

    timeStampStr[0] = '\0';
    if(tblock) {
        strftime(timeStampStr, sizeof(timeStampStr), STRFTIME_FORMAT, tblock);
    }
    return g_strdup_printf("%s at %s\nMEDM PID: %d\n",
        cleared ? "Message Log cleared" : "Message Log started",
        timeStampStr, (int)getpid());
}

static void medmMessageAppendToView(const char *text)
{
    GtkTextIter iter;
    GtkTextMark *mark;

    if(!messageBuffer || !text || !*text) return;
    gtk_text_buffer_get_end_iter(messageBuffer, &iter);
    gtk_text_buffer_insert(messageBuffer, &iter, text, -1);
    gtk_text_buffer_get_end_iter(messageBuffer, &iter);
    mark = gtk_text_buffer_create_mark(messageBuffer, NULL, &iter, FALSE);
    if(messageTextView && gtk_widget_get_visible(messageTextView)) {
        gtk_text_view_scroll_mark_onscreen(GTK_TEXT_VIEW(messageTextView),
                                          mark);
    }
    gtk_text_buffer_delete_mark(messageBuffer, mark);
}

void medmMessageLogAppend(const char *text)
{
    if(!text || !*text) return;
    if(messageViewReady && messageBuffer) {
        medmMessageAppendToView(text);
    } else {
        if(!earlyMessageLog) earlyMessageLog = g_string_new(NULL);
        g_string_append(earlyMessageLog, text);
    }
}

void medmMessageLogClear(void)
{
    char *header;

    if(earlyMessageLog) {
        g_string_free(earlyMessageLog, TRUE);
        earlyMessageLog = NULL;
    }
    messageInitialized = TRUE;
    if(!messageBuffer) return;
    gtk_text_buffer_set_text(messageBuffer, "", -1);
    header = medmMessageHeader(True);
    if(header) {
        medmMessageAppendToView(header);
        g_free(header);
    }
}

/* ------------------------------------------------------------------ */
/* Printing the message log                                           */
/* ------------------------------------------------------------------ */
typedef struct {
    char *text;
    GPtrArray *lines;
    int linesPerPage;
} MedmMessagePrintJob;

static void medmMessagePrintMetrics(GtkPrintContext *context,
                                    double *pageW, double *pageH,
                                    double *charW, double *lineH,
                                    cairo_font_extents_t *fe)
{
    cairo_t *cr = gtk_print_context_get_cairo_context(context);
    cairo_text_extents_t te;

    cairo_select_font_face(cr, "monospace", CAIRO_FONT_SLANT_NORMAL,
                           CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 9.0);
    cairo_font_extents(cr, fe);
    cairo_text_extents(cr, "M", &te);
    *charW = (te.x_advance > 0.0) ? te.x_advance : 5.4;
    *lineH = (fe->height > 0.0) ? fe->height + 1.5 : 11.0;
    *pageW = gtk_print_context_get_width(context);
    *pageH = gtk_print_context_get_height(context);
}

static void medmMessagePrintBegin(GtkPrintOperation *operation,
                                  GtkPrintContext *context,
                                  gpointer user_data)
{
    MedmMessagePrintJob *job = (MedmMessagePrintJob *)user_data;
    cairo_font_extents_t fe;
    double pageW, pageH, charW, lineH;
    int maxChars, linesPerPage, pages;
    char **raw;
    int i;

    UNREFERENCED(operation);
    if(!job) return;
    medmMessagePrintMetrics(context, &pageW, &pageH, &charW, &lineH, &fe);
    maxChars = MAX(10, (int)((pageW - 24.0) / charW));
    linesPerPage = MAX(1, (int)((pageH - 24.0) / lineH));
    job->linesPerPage = linesPerPage;
    job->lines = g_ptr_array_new_with_free_func(g_free);
    raw = g_strsplit(job->text ? job->text : "", "\n", -1);
    for(i = 0; raw[i]; i++) {
        int len = (int)strlen(raw[i]);
        if(len == 0) {
            g_ptr_array_add(job->lines, g_strdup(""));
            continue;
        }
        {
            const char *p = raw[i];
            int remaining = len;
            while(remaining > 0) {
                int n = MIN(remaining, maxChars);
                g_ptr_array_add(job->lines, g_strndup(p, (gsize)n));
                p += n;
                remaining -= n;
            }
        }
    }
    g_strfreev(raw);
    pages = ((int)job->lines->len + linesPerPage - 1) / linesPerPage;
    if(pages < 1) pages = 1;
    gtk_print_operation_set_n_pages(operation, pages);
}

static void medmMessagePrintDraw(GtkPrintOperation *operation,
                                 GtkPrintContext *context, int pageNr,
                                 gpointer user_data)
{
    MedmMessagePrintJob *job = (MedmMessagePrintJob *)user_data;
    cairo_t *cr;
    cairo_font_extents_t fe;
    double pageW, pageH, charW, lineH;
    int start, i;

    UNREFERENCED(operation);
    if(!job || !job->lines) return;
    cr = gtk_print_context_get_cairo_context(context);
    medmMessagePrintMetrics(context, &pageW, &pageH, &charW, &lineH, &fe);
    cairo_set_source_rgb(cr, 0.0, 0.0, 0.0);
    start = pageNr * job->linesPerPage;
    for(i = 0; i < job->linesPerPage; i++) {
        int index = start + i;
        const char *line;
        if(index >= (int)job->lines->len) break;
        line = (const char *)g_ptr_array_index(job->lines, index);
        if(!line) continue;
        cairo_move_to(cr, 12.0, 12.0 + fe.ascent + i * lineH);
        cairo_show_text(cr, line);
    }
}

static void medmMessagePrintClicked(GtkButton *button, gpointer user_data)
{
    MedmMessagePrintJob *job;
    GtkPrintOperation *op;
    GtkPrintOperationResult res;
    GError *error = NULL;
    GtkTextIter start, end;
    GtkWindow *parent = NULL;
    char *body;
    char stamp[128], header[256];
    time_t now;
    struct tm *tblock;

    UNREFERENCED(button);
    UNREFERENCED(user_data);
    if(!messageBuffer) return;
    job = (MedmMessagePrintJob *)calloc(1, sizeof(MedmMessagePrintJob));
    if(!job) return;
    /* Original Print uses selected text when there is a selection,
       otherwise the full log, and prepends a timestamp header. */
    if(!gtk_text_buffer_get_selection_bounds(messageBuffer, &start, &end)) {
        gtk_text_buffer_get_bounds(messageBuffer, &start, &end);
    }
    body = gtk_text_buffer_get_text(messageBuffer, &start, &end, FALSE);
    now = time(NULL);
    tblock = localtime(&now);
    stamp[0] = '\0';
    if(tblock) strftime(stamp, sizeof(stamp), STRFTIME_FORMAT, tblock);
    snprintf(header, sizeof(header), "Message printed at %s\n\n", stamp);
    job->text = g_strconcat(header, body ? body : "", NULL);
    g_free(body);
    op = gtk_print_operation_new();
    if(!op) {
        g_free(job->text);
        free(job);
        return;
    }
    gtk_print_operation_set_job_name(op, "MEDM Message Window");
    gtk_print_operation_set_unit(op, GTK_UNIT_POINTS);
    gtk_print_operation_set_use_full_page(op, FALSE);
    gtk_print_operation_set_allow_async(op, FALSE);
    g_signal_connect(op, "begin-print",
                     G_CALLBACK(medmMessagePrintBegin), job);
    g_signal_connect(op, "draw-page",
                     G_CALLBACK(medmMessagePrintDraw), job);
    if(messageWindow && GTK_IS_WINDOW(messageWindow)) {
        parent = GTK_WINDOW(messageWindow);
    }
    res = gtk_print_operation_run(op, GTK_PRINT_OPERATION_ACTION_PRINT_DIALOG,
                                  parent, &error);
    if(res == GTK_PRINT_OPERATION_RESULT_ERROR) {
        medmShowMessageDialog(NULL, "Print",
            error ? error->message : "Unable to print message log");
        if(error) g_error_free(error);
    }
    g_object_unref(op);
    if(job->lines) g_ptr_array_free(job->lines, TRUE);
    g_free(job->text);
    free(job);
}

/* ------------------------------------------------------------------ */
/* Mail dialog                                                        */
/* ------------------------------------------------------------------ */
static gboolean medmMessageMailCloseRequest(GtkWindow *window,
                                            gpointer user_data)
{
    UNREFERENCED(user_data);
    if(GTK_WIDGET(window) == messageMailWindow) {
        gtk_widget_set_visible(GTK_WIDGET(window), FALSE);
        return TRUE;
    }
    return FALSE;
}

static void medmMessageMailCloseClicked(GtkButton *button, gpointer user_data)
{
    UNREFERENCED(button);
    UNREFERENCED(user_data);
    if(messageMailWindow) {
        gtk_widget_set_visible(messageMailWindow, FALSE);
    }
}

static void medmMessageMailSendClicked(GtkButton *button, gpointer user_data)
{
    const char *to, *subject, *body;
    const char *mailCmd = getenv("MEDM_MAIL_CMD");
    char *cmd;
    FILE *pp;
#if !defined(_WIN32)
    GtkTextIter start, end;
#endif

    UNREFERENCED(button);
    UNREFERENCED(user_data);
    if(!messageMailToEntry || !messageMailSubjectEntry || !messageMailBuffer)
        return;
    to = gtk_editable_get_text(GTK_EDITABLE(messageMailToEntry));
    subject = gtk_editable_get_text(GTK_EDITABLE(messageMailSubjectEntry));
    gtk_text_buffer_get_bounds(messageMailBuffer, &start, &end);
#if defined(_WIN32)
    body = gtk_text_buffer_get_text(messageMailBuffer, &start, &end, FALSE);
    (void)body;
    return;
#else
    {
        char *bodyAlloc = gtk_text_buffer_get_text(messageMailBuffer,
                                                   &start, &end, FALSE);
        body = bodyAlloc ? bodyAlloc : "";
        if(!mailCmd || !*mailCmd) mailCmd = "mail";
        if(!to || !*to) {
            medmPostMsg(1,
                "errMsgSendDlgSendButtonCb: No recipient specified for mail\n");
            g_free(bodyAlloc);
            return;
        }
        cmd = g_strdup_printf("%s %s", mailCmd, to);
        pp = popen(cmd, "w");
        g_free(cmd);
        if(!pp) {
            medmPostMsg(1,
                "errMsgSendDlgSendButtonCb: Cannot execute mail command\n");
            g_free(bodyAlloc);
            return;
        }
        if(subject && *subject) {
            fputs("Subject: ", pp);
            fputs(subject, pp);
            fputs("\n\n", pp);
        }
        fputs(body, pp);
        fputc('\n', pp);
        pclose(pp);
        g_free(bodyAlloc);
    }
    if(messageMailWindow && gtk_widget_get_display(messageMailWindow)) {
        gdk_display_beep(gtk_widget_get_display(messageMailWindow));
    }
    if(messageMailWindow) gtk_widget_set_visible(messageMailWindow, FALSE);
#endif
}

static void medmMessageMailCreateWindow(void)
{
    GtkWidget *win, *box, *form, *label, *entry, *scroll, *buttons;
    GtkWidget *closeBtn, *sendBtn;

    if(messageMailWindow) return;
    win = medmGtkCreateUtilityWindow("MEDM Mail Message Window");
    messageMailWindow = win;
    g_object_add_weak_pointer(G_OBJECT(win), (gpointer *)&messageMailWindow);
    gtk_window_set_default_size(GTK_WINDOW(win), 527, 233);

    box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_margin_start(box, 8);
    gtk_widget_set_margin_end(box, 8);
    gtk_widget_set_margin_top(box, 8);
    gtk_widget_set_margin_bottom(box, 8);

    form = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(form), 4);
    gtk_grid_set_column_spacing(GTK_GRID(form), 5);
    label = gtk_label_new("To:");
    gtk_widget_set_halign(label, GTK_ALIGN_START);
    entry = gtk_entry_new();
    gtk_widget_set_hexpand(entry, TRUE);
    gtk_grid_attach(GTK_GRID(form), label, 0, 0, 1, 1);
    gtk_grid_attach(GTK_GRID(form), entry, 1, 0, 1, 1);
    messageMailToEntry = entry;

    label = gtk_label_new("Subject:");
    gtk_widget_set_halign(label, GTK_ALIGN_START);
    entry = gtk_entry_new();
    gtk_widget_set_hexpand(entry, TRUE);
    gtk_grid_attach(GTK_GRID(form), label, 0, 1, 1, 1);
    gtk_grid_attach(GTK_GRID(form), entry, 1, 1, 1, 1);
    messageMailSubjectEntry = entry;
    gtk_box_append(GTK_BOX(box), form);

    scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll),
        GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_vexpand(scroll, TRUE);
    messageMailTextView = gtk_text_view_new();
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(messageMailTextView),
                                GTK_WRAP_WORD_CHAR);
    gtk_text_view_set_monospace(GTK_TEXT_VIEW(messageMailTextView), TRUE);
    messageMailBuffer =
        gtk_text_view_get_buffer(GTK_TEXT_VIEW(messageMailTextView));
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll),
                                  messageMailTextView);
    gtk_box_append(GTK_BOX(box), scroll);

    buttons = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_halign(buttons, GTK_ALIGN_END);
    closeBtn = gtk_button_new_with_label("Close");
    sendBtn = gtk_button_new_with_label("Send");
    gtk_box_append(GTK_BOX(buttons), closeBtn);
    gtk_box_append(GTK_BOX(buttons), sendBtn);
    g_signal_connect(closeBtn, "clicked",
                     G_CALLBACK(medmMessageMailCloseClicked), NULL);
#if !defined(_WIN32)
    g_signal_connect(sendBtn, "clicked",
                     G_CALLBACK(medmMessageMailSendClicked), NULL);
#else
    gtk_widget_set_sensitive(sendBtn, FALSE);
#endif
    gtk_box_append(GTK_BOX(box), buttons);

    g_signal_connect(win, "close-request",
                     G_CALLBACK(medmMessageMailCloseRequest), NULL);
    gtk_window_set_child(GTK_WINDOW(win), box);
}

static void medmMessageMailClicked(GtkButton *button, gpointer user_data)
{
    GtkTextIter start, end;
    char *tmp;
    Boolean hasSelection;

    UNREFERENCED(button);
    UNREFERENCED(user_data);
    if(!messageBuffer) return;
    if(!messageMailWindow) medmMessageMailCreateWindow();
    if(!messageMailWindow) return;
    gtk_editable_set_text(GTK_EDITABLE(messageMailToEntry), "");
    gtk_editable_set_text(GTK_EDITABLE(messageMailSubjectEntry),
                          "MEDM Message Window Contents");
    hasSelection = gtk_text_buffer_get_selection_bounds(messageBuffer,
                                                        &start, &end);
    if(!hasSelection) gtk_text_buffer_get_bounds(messageBuffer, &start, &end);
    tmp = gtk_text_buffer_get_text(messageBuffer, &start, &end, FALSE);
    if(messageMailBuffer) {
        gtk_text_buffer_set_text(messageMailBuffer, tmp ? tmp : "", -1);
    }
    g_free(tmp);
    gtk_window_present(GTK_WINDOW(messageMailWindow));
}

/* ------------------------------------------------------------------ */
/* Message window UI                                                  */
/* ------------------------------------------------------------------ */
static void medmMessageCloseClicked(GtkButton *button, gpointer user_data)
{
    UNREFERENCED(button);
    UNREFERENCED(user_data);
    if(messageWindow) {
        gtk_widget_set_visible(GTK_WIDGET(messageWindow), FALSE);
    }
}

static void medmMessageClearClicked(GtkButton *button, gpointer user_data)
{
    UNREFERENCED(button);
    UNREFERENCED(user_data);
    medmMessageLogClear();
}

static void medmMessageRaiseToggled(GtkCheckButton *check, gpointer user_data)
{
    UNREFERENCED(user_data);
    medmRaiseMessageWindow = gtk_check_button_get_active(check) ? 1 : 0;
}

static gboolean medmMessageCloseRequest(GtkWindow *window, gpointer user_data)
{
    UNREFERENCED(user_data);
    if(GTK_WIDGET(window) == messageWindow) {
        gtk_widget_set_visible(GTK_WIDGET(window), FALSE);
        return TRUE;
    }
    return FALSE;
}

static void medmMessageCreateWindow(void)
{
    GtkWidget *win, *box, *scroll, *buttons, *closeBtn, *clearBtn, *printBtn;
    GtkWidget *mainBtn, *mailBtn, *helpBtn;
    GtkWidget *raiseCheck;
    char *header;

    if(messageWindow) return;
    win = medmGtkCreateUtilityWindow("MEDM Message Window");
    messageWindow = win;
    g_object_add_weak_pointer(G_OBJECT(win), (gpointer *)&messageWindow);
    gtk_window_set_default_size(GTK_WINDOW(win), 521, 201);

    box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_margin_start(box, 8);
    gtk_widget_set_margin_end(box, 8);
    gtk_widget_set_margin_top(box, 8);
    gtk_widget_set_margin_bottom(box, 8);

    scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll),
        GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_vexpand(scroll, TRUE);
    messageTextView = gtk_text_view_new();
    gtk_text_view_set_editable(GTK_TEXT_VIEW(messageTextView), FALSE);
    gtk_text_view_set_monospace(GTK_TEXT_VIEW(messageTextView), TRUE);
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(messageTextView),
                                GTK_WRAP_WORD_CHAR);
    gtk_text_view_set_left_margin(GTK_TEXT_VIEW(messageTextView), 4);
    gtk_text_view_set_right_margin(GTK_TEXT_VIEW(messageTextView), 4);
    messageBuffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(messageTextView));
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll),
                                  messageTextView);
    gtk_box_append(GTK_BOX(box), scroll);

    raiseCheck = gtk_check_button_new_with_label(
        "Raise Message Window When Important Message is Posted");
    gtk_check_button_set_active(GTK_CHECK_BUTTON(raiseCheck),
                                medmRaiseMessageWindow ? TRUE : FALSE);
    g_signal_connect(raiseCheck, "toggled",
                     G_CALLBACK(medmMessageRaiseToggled), NULL);
    gtk_widget_set_halign(raiseCheck, GTK_ALIGN_START);
    gtk_box_append(GTK_BOX(box), raiseCheck);

    buttons = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_halign(buttons, GTK_ALIGN_END);
    closeBtn = gtk_button_new_with_label("Close");
    clearBtn = gtk_button_new_with_label("Clear");
    mainBtn = gtk_button_new_with_label("Main Window");
    printBtn = gtk_button_new_with_label("Print");
    mailBtn = gtk_button_new_with_label("Mail");
    helpBtn = gtk_button_new_with_label("Help");
    gtk_box_append(GTK_BOX(buttons), closeBtn);
    gtk_box_append(GTK_BOX(buttons), clearBtn);
    gtk_box_append(GTK_BOX(buttons), mainBtn);
    gtk_box_append(GTK_BOX(buttons), printBtn);
    gtk_box_append(GTK_BOX(buttons), mailBtn);
    gtk_box_append(GTK_BOX(buttons), helpBtn);
#if defined(_WIN32)
    gtk_widget_set_sensitive(mailBtn, FALSE);
#else
    g_signal_connect(mailBtn, "clicked",
                     G_CALLBACK(medmMessageMailClicked), NULL);
#endif
    g_signal_connect(closeBtn, "clicked",
                     G_CALLBACK(medmMessageCloseClicked), NULL);
    g_signal_connect(clearBtn, "clicked",
                     G_CALLBACK(medmMessageClearClicked), NULL);
    g_signal_connect_swapped(mainBtn, "clicked",
                     G_CALLBACK(medmMainWindowPresent), NULL);
    g_signal_connect(printBtn, "clicked",
                     G_CALLBACK(medmMessagePrintClicked), NULL);
    g_signal_connect_swapped(helpBtn, "clicked",
                     G_CALLBACK(medmOpenHelpBookmark),
                     (gpointer)"#MessageWindow");
    gtk_box_append(GTK_BOX(box), buttons);

    g_signal_connect(win, "close-request",
                     G_CALLBACK(medmMessageCloseRequest), NULL);
    gtk_window_set_child(GTK_WINDOW(win), box);

    /* Populate header and any early messages. */
    messageViewReady = TRUE;
    if(!messageInitialized) {
        messageInitialized = TRUE;
    }
    header = medmMessageHeader(False);
    if(header) {
        medmMessageAppendToView(header);
        g_free(header);
    }
    if(earlyMessageLog && earlyMessageLog->len > 0) {
        medmMessageAppendToView(
            "\n*** Messages received before Message Window was started:\n");
        medmMessageAppendToView(earlyMessageLog->str);
        medmMessageAppendToView("\n*** End of early messages\n");
        g_string_free(earlyMessageLog, TRUE);
        earlyMessageLog = NULL;
    }
}

void medmShowMessageWindow(Boolean raise)
{
    if(!medmAppIsRunning()) return;
    if(!messageWindow) medmMessageCreateWindow();
    if(!messageWindow) return;
    if(raise) {
        gtk_window_present(GTK_WINDOW(messageWindow));
    }
}

void errMsgDlgCreateDlg(int raise)
{
    if(raise) medmShowMessageWindow(True);
}

void popupMessageWindow(void)
{
    medmShowMessageWindow(True);
}


/* ==== merged from medmStatusGtk.c ==== */
/*************************************************************************\
* Copyright (c) 2002 The University of Chicago, as Operator of Argonne
* National Laboratory.
* Copyright (c) 2002 The Regents of the University of California, as
* Operator of Los Alamos National Laboratory.
* This file is distributed subject to a Software License Agreement found
* in the file LICENSE that is included with this distribution.
\*************************************************************************/
/*
 * GTK4 MEDM Statistics Window (replacement for the original CA Study
 * status dialog).
 */

#include "medm.h"

#define MEDM_STATUS_REFRESH_MS 5000

static GtkWidget *statusWindow = NULL;
static GtkWidget *statusLabel = NULL;
static guint statusRefreshSource = 0;
static Boolean statusAverageMode = False;
static double statusTotalTimeElapsed = 0.0;
static double statusAveCAEventCount = 0.0;
static double statusAveScreenDraws = 0.0;
static double statusAveUpdateRequests = 0.0;
static long statusLastUpdateRequests = 0;
static long statusLastScreenUpdates = 0;
static gint64 statusLastRefreshTime = 0;

static void medmStatusCountList(DlList *list, int *dynamicCount)
{
    DlElement *pE;

    if(!list || !dynamicCount) return;
    pE = list->head ? list->head->next : NULL;
    while(pE) {
        if(pE->type == DL_Composite && pE->structure.composite &&
           pE->structure.composite->dlElementList) {
            medmStatusCountList(pE->structure.composite->dlElementList,
                                dynamicCount);
        } else if(pE->type != DL_Display &&
                  pE->updateType != STATIC_GRAPHIC) {
            (*dynamicCount)++;
        }
        pE = pE->next;
    }
}

static void medmStatusGetDisplayStats(int *displayCount, int *dynamicCount)
{
    DisplayInfo *di;

    *displayCount = 0;
    *dynamicCount = 0;
    if(!displayInfoListHead) return;
    for(di = displayInfoListHead->next; di; di = di->next) {
        (*displayCount)++;
        medmStatusCountList(di->dlElementList, dynamicCount);
    }
}

static void medmStatusUpdateLabel(void)
{
    int channelCount = 0, channelConnected = 0, caEventCount = 0;
    int displayCount = 0, dynamicCount = 0;
    int updateRequests = 0, screenDraws = 0;
    double interval = 0.0;
    gint64 now;
    char text[1024];

    if(!statusLabel) return;
    now = g_get_monotonic_time();
    if(statusLastRefreshTime > 0) {
        interval = (double)(now - statusLastRefreshTime) / 1000000.0;
        if(interval < 0.0) interval = 0.0;
    }
    statusLastRefreshTime = now;

    medmPVTaskGetInfo(&channelCount, &channelConnected, &caEventCount);
    medmStatusGetDisplayStats(&displayCount, &dynamicCount);
    {
        long curUpdates = medmUpdateRequestCount;
        long curDraws = medmScreenUpdateCount;
        if(curUpdates >= statusLastUpdateRequests) {
            updateRequests = (int)(curUpdates - statusLastUpdateRequests);
        }
        if(curDraws >= statusLastScreenUpdates) {
            screenDraws = (int)(curDraws - statusLastScreenUpdates);
        }
        statusLastUpdateRequests = curUpdates;
        statusLastScreenUpdates = curDraws;
    }

    {
        double prevElapsed = statusTotalTimeElapsed;
        statusTotalTimeElapsed += interval;
        if(statusAverageMode) {
            if(statusTotalTimeElapsed > 0.01) {
                statusAveCAEventCount =
                    (statusAveCAEventCount * prevElapsed + caEventCount) /
                    statusTotalTimeElapsed;
                statusAveScreenDraws =
                    (statusAveScreenDraws * prevElapsed + screenDraws) /
                    statusTotalTimeElapsed;
                statusAveUpdateRequests =
                    (statusAveUpdateRequests * prevElapsed + updateRequests) /
                    statusTotalTimeElapsed;
            } else {
                statusAveCAEventCount = 0.0;
                statusAveScreenDraws = 0.0;
                statusAveUpdateRequests = 0.0;
            }
        }
    }

    if(statusAverageMode) {
        snprintf(text, sizeof(text),
            "AVERAGES\n\n"
            "CA Incoming Events        = %8.1f\n"
            "MEDM Screen Draws         = %8.1f\n"
            "MEDM Update Requests      = %8.1f\n\n"
            "Total Time Elapsed        = %8.1f\n",
            statusAveCAEventCount,
            statusAveScreenDraws,
            statusAveUpdateRequests,
            statusTotalTimeElapsed);
    } else {
        snprintf(text, sizeof(text),
            "Time Interval (sec)       = %8.2f\n"
            "CA Channels               = %8d\n"
            "CA Channels Connected     = %8d\n"
            "CA Incoming Events        = %8d\n"
            "MEDM Displays             = %8d\n"
            "MEDM Dynamic Objects      = %8d\n"
            "MEDM Update Requests      = %8d\n"
            "MEDM Screen Draws         = %8d\n"
            "Total Time Elapsed        = %8.1f\n",
            interval,
            channelCount,
            channelConnected,
            caEventCount,
            displayCount,
            dynamicCount,
            updateRequests,
            screenDraws,
            statusTotalTimeElapsed);
    }
    gtk_label_set_text(GTK_LABEL(statusLabel), text);
}

static gboolean medmStatusTimerCb(gpointer user_data)
{
    UNREFERENCED(user_data);
    if(!statusWindow || !gtk_widget_get_visible(statusWindow)) {
        statusRefreshSource = 0;
        return G_SOURCE_REMOVE;
    }
    /* Original CA Study dialog freezes updates in Edit mode. */
    if(globalDisplayListTraversalMode == DL_EDIT) {
        return G_SOURCE_CONTINUE;
    }
    medmStatusUpdateLabel();
    return G_SOURCE_CONTINUE;
}

static void medmStatusStopTimer(void)
{
    if(statusRefreshSource) {
        medmRemoveSource(statusRefreshSource);
        statusRefreshSource = 0;
    }
}

static void medmStatusReset(void)
{
    int channelCount = 0, channelConnected = 0, caEventCount = 0;

    statusTotalTimeElapsed = 0.0;
    statusAveCAEventCount = 0.0;
    statusAveScreenDraws = 0.0;
    statusAveUpdateRequests = 0.0;
    statusLastUpdateRequests = medmUpdateRequestCount;
    statusLastScreenUpdates = medmScreenUpdateCount;
    statusLastRefreshTime = g_get_monotonic_time();
    /* Discard accumulated CA events since the last sample. */
    medmPVTaskGetInfo(&channelCount, &channelConnected, &caEventCount);
    medmStatusUpdateLabel();
}

static void medmStatusResetClicked(GtkButton *button, gpointer user_data)
{
    UNREFERENCED(button);
    UNREFERENCED(user_data);
    medmStatusReset();
}

static void medmStatusModeClicked(GtkButton *button, gpointer user_data)
{
    UNREFERENCED(button);
    UNREFERENCED(user_data);
    statusAverageMode = !statusAverageMode;
    medmStatusUpdateLabel();
}

static void medmStatusCloseClicked(GtkButton *button, gpointer user_data)
{
    UNREFERENCED(button);
    UNREFERENCED(user_data);
    if(statusWindow) {
        medmStatusStopTimer();
        gtk_widget_set_visible(GTK_WIDGET(statusWindow), FALSE);
    }
}

static gboolean medmStatusCloseRequest(GtkWindow *window, gpointer user_data)
{
    UNREFERENCED(user_data);
    if(GTK_WIDGET(window) == statusWindow) {
        medmStatusStopTimer();
        gtk_widget_set_visible(GTK_WIDGET(window), FALSE);
        return TRUE;
    }
    return FALSE;
}

static void medmStatusCreateWindow(void)
{
    GtkWidget *win, *box, *buttons, *closeBtn, *resetBtn, *modeBtn;
    PangoAttrList *attrs;

    if(statusWindow) return;
    win = medmGtkCreateUtilityWindow("MEDM Statistics Window");
    statusWindow = win;
    g_object_add_weak_pointer(G_OBJECT(win), (gpointer *)&statusWindow);
    gtk_window_set_default_size(GTK_WINDOW(win), 286, 144);

    box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 1);
    gtk_widget_set_margin_start(box, 2);
    gtk_widget_set_margin_end(box, 2);
    gtk_widget_set_margin_top(box, 2);
    gtk_widget_set_margin_bottom(box, 2);

    statusLabel = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(statusLabel), 0.0);
    gtk_label_set_yalign(GTK_LABEL(statusLabel), 0.0);
    gtk_label_set_selectable(GTK_LABEL(statusLabel), TRUE);
    attrs = pango_attr_list_new();
    pango_attr_list_insert(attrs, pango_attr_family_new("Monospace"));
    pango_attr_list_insert(attrs,
                           pango_attr_size_new_absolute(8 * PANGO_SCALE));
    gtk_label_set_attributes(GTK_LABEL(statusLabel), attrs);
    pango_attr_list_unref(attrs);
    gtk_widget_set_vexpand(statusLabel, TRUE);
    gtk_box_append(GTK_BOX(box), statusLabel);

    buttons = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_box_set_homogeneous(GTK_BOX(buttons), TRUE);
    gtk_widget_set_margin_start(buttons, 22);
    gtk_widget_set_margin_end(buttons, 22);
    closeBtn = gtk_button_new_with_label("Close");
    resetBtn = gtk_button_new_with_label("Reset");
    modeBtn = gtk_button_new_with_label("Mode");
    {
        GtkCssProvider *css = gtk_css_provider_new();
        gtk_css_provider_load_from_data(css,
            "button.medm-status-button { padding: 1px 4px; min-height: 0; }",
            -1);
        if(css) {
            GdkDisplay *display = gtk_widget_get_display(win);
            if(display) {
                gtk_style_context_add_provider_for_display(display,
                    GTK_STYLE_PROVIDER(css),
                    GTK_STYLE_PROVIDER_PRIORITY_USER);
            }
            g_object_unref(css);
        }
        gtk_widget_add_css_class(closeBtn, "medm-status-button");
        gtk_widget_add_css_class(resetBtn, "medm-status-button");
        gtk_widget_add_css_class(modeBtn, "medm-status-button");
    }
    gtk_box_append(GTK_BOX(buttons), closeBtn);
    gtk_box_append(GTK_BOX(buttons), resetBtn);
    gtk_box_append(GTK_BOX(buttons), modeBtn);
    g_signal_connect(closeBtn, "clicked",
                     G_CALLBACK(medmStatusCloseClicked), NULL);
    g_signal_connect(resetBtn, "clicked",
                     G_CALLBACK(medmStatusResetClicked), NULL);
    g_signal_connect(modeBtn, "clicked",
                     G_CALLBACK(medmStatusModeClicked), NULL);
    gtk_box_append(GTK_BOX(box), buttons);

    g_signal_connect(win, "close-request",
                     G_CALLBACK(medmStatusCloseRequest), NULL);
    gtk_window_set_child(GTK_WINDOW(win), box);
    medmStatusReset();
}

void medmShowStatisticsWindow(void)
{
    if(!medmAppIsRunning()) return;
    if(!statusWindow) medmStatusCreateWindow();
    if(!statusWindow) return;
    gtk_window_present(GTK_WINDOW(statusWindow));
    if(!statusRefreshSource) {
        statusLastUpdateRequests = medmUpdateRequestCount;
        statusLastScreenUpdates = medmScreenUpdateCount;
        statusLastRefreshTime = g_get_monotonic_time();
        medmStatusUpdateLabel();
        statusRefreshSource = g_timeout_add(MEDM_STATUS_REFRESH_MS,
                                            medmStatusTimerCb, NULL);
    }
}

void medmCreateCAStudyDlg(void)
{
    medmShowStatisticsWindow();
}
