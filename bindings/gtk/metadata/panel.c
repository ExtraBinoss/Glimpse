#define _GNU_SOURCE
#include "panel.h"
#include "../../../pkg/liquid-glass/gtk/underlay.h"
#include "../window/host.h"
#include "collect.h"

static GtkWidget *layer, *drawer, *content, *progress, *scroll;
static GCancellable *pending;
static const GpResult *current;
static GtkToggleButton *trigger;
// Keep the completed view for the current selection only. A quick reversal
// of the revealer must not destroy labels or restart external probes.
static gint64 complete_at;
static guint fill_source, spinner_source, next_row;
static GHashTable *cards;

static GtkWidget *append(GtkWidget *box, GtkWidget *child, const char *style) {
    gtk_box_append(GTK_BOX(box),child);
    if (style) gtk_widget_add_css_class(child,style);
    return child;
}

static GtkWidget *label(GtkWidget *box,const char *text,const char *style) {
    GtkWidget *w = append(box,gtk_label_new(text),style);
    gtk_label_set_xalign(GTK_LABEL(w),0);
    gtk_label_set_wrap(GTK_LABEL(w),TRUE);
    gtk_label_set_wrap_mode(GTK_LABEL(w),PANGO_WRAP_WORD_CHAR);
    gtk_label_set_max_width_chars(GTK_LABEL(w),18);
    gtk_widget_set_valign(w,GTK_ALIGN_START);
    return w;
}

static GtkWidget *section(const char *title) {
    label(content,title,"info-section");
    return append(content,gtk_box_new(GTK_ORIENTATION_VERTICAL,0),"info-card");
}

static void row(GtkWidget *card,const char *name,const char *value) {
    GtkWidget *line = append(card,gtk_box_new(GTK_ORIENTATION_HORIZONTAL,10),"info-row");
    GtkWidget *key = label(line,name,"info-key");
    gtk_label_set_max_width_chars(GTK_LABEL(key),10);
    gtk_widget_set_size_request(key,96,-1);
    GtkWidget *field = label(line,value,"info-value");
    gtk_widget_set_hexpand(field,TRUE);
    gtk_label_set_selectable(GTK_LABEL(field),TRUE);
    gtk_label_set_xalign(GTK_LABEL(field),1);
    gtk_label_set_justify(GTK_LABEL(field),GTK_JUSTIFY_RIGHT);
}

static void worker(GTask *task,gpointer source,gpointer data,GCancellable *cancel) {
    collect(data);
    g_task_return_boolean(task,TRUE);
}

static void stop_loading(void) {
    g_clear_handle_id(&spinner_source, g_source_remove);
    g_clear_handle_id(&fill_source, g_source_remove);
    g_clear_pointer(&cards, g_hash_table_unref);
    g_clear_object(&pending);
    gtk_spinner_stop(GTK_SPINNER(progress));
    gtk_widget_set_visible(progress,FALSE);
}

static gboolean show_progress(gpointer data) {
    spinner_source = 0;
    gtk_widget_set_visible(progress,TRUE);
    gtk_spinner_start(GTK_SPINNER(progress));
    return G_SOURCE_REMOVE;
}

// GTK measures selectable labels and lays out wrapped text on the main
// thread. Limit the number of new labels per layout, even on a fast probe.
static gboolean fill_rows(gpointer data) {
    Meta *m = g_task_get_task_data(G_TASK(data));
    if (gtk_widget_get_mapped(drawer) && gtk_revealer_get_reveal_child(GTK_REVEALER(drawer)) !=
        gtk_revealer_get_child_revealed(GTK_REVEALER(drawer)))
        return G_SOURCE_CONTINUE;
    guint limit = MIN(next_row + (next_row < 32 ? 3 : 12), m->rows->len);
    for (; next_row < limit; next_row++) {
        Field *f = g_ptr_array_index(m->rows,next_row);
        GtkWidget *card = g_hash_table_lookup(cards,f->section);
        if (!card) {
            card = section(f->section);
            g_hash_table_insert(cards,f->section,card);
        }
        row(card,f->key,f->value);
    }
    if (next_row < m->rows->len) return G_SOURCE_CONTINUE;
    complete_at = g_get_monotonic_time();
    fill_source = 0;
    stop_loading();
    return G_SOURCE_REMOVE;
}

static void ready(GObject *source,GAsyncResult *result,gpointer data) {
    GTask *task = G_TASK(result);
    if (g_task_get_cancellable(task) != pending) return;
    if (!g_task_propagate_boolean(task,NULL)) {
        stop_loading();
        return;
    }
    next_row = 0;
    cards = g_hash_table_new(g_str_hash,g_str_equal);
    fill_source = g_timeout_add_full(G_PRIORITY_DEFAULT_IDLE,16,fill_rows,
                                     g_object_ref(task),g_object_unref);
}

static void clear_content(void) {
    GtkWidget *child;
    while ((child = gtk_widget_get_first_child(content)))
        gtk_box_remove(GTK_BOX(content),child);
}

// A pointer approaching the info control gives GTK an opportunity to
// measure the summary without running any file or metadata I/O.
static void prepare_summary(void) {
    if (!current || gtk_widget_get_first_child(content)) return;
    GtkWidget *card = section("File");
    row(card,"Name",current->name);
    row(card,"Type",current->mime);
    if (current->size >= 0) {
        g_autofree char *size = g_format_size_full(current->size,G_FORMAT_SIZE_LONG_FORMAT);
        row(card,"Size",size);
    }
    g_autofree char *path = g_filename_from_uri(current->uri,NULL,NULL);
    if (path) {
        g_autofree char *folder = g_path_get_dirname(path);
        g_autofree char *display = g_filename_display_name(folder);
        row(card,"Folder",display);
    }
    GtkWidget *box = gtk_revealer_get_child(GTK_REVEALER(drawer));
    gtk_widget_measure(box,GTK_ORIENTATION_VERTICAL,326,NULL,NULL,NULL,NULL);
}

static void warm_summary(GtkWidget *button, GtkStateFlags previous, gpointer data) {
    if (gtk_widget_get_state_flags(button) & (GTK_STATE_FLAG_PRELIGHT | GTK_STATE_FLAG_FOCUS_VISIBLE))
        prepare_summary();
}

static void update(void) {
    gboolean open = gtk_toggle_button_get_active(trigger);
    gtk_revealer_set_reveal_child(GTK_REVEALER(drawer),open);
    gtk_widget_set_can_target(layer,open);
    if (!open || !current || pending) return;
    if (complete_at) {
        if (g_get_monotonic_time() - complete_at < 5 * G_USEC_PER_SEC) return;
        clear_content();
        complete_at = 0;
    }
    gtk_adjustment_set_value(gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(scroll)),0);
    spinner_source = g_timeout_add(230,show_progress,NULL);
    prepare_summary();
    pending = g_cancellable_new();
    Meta *m = g_new0(Meta,1);
    m->uri = g_strdup(current->uri);
    m->mime = g_strdup(current->mime);
    m->rows = g_ptr_array_new_with_free_func(field_free);
    m->cancel = pending;
    g_autoptr(GTask) task = g_task_new(NULL,pending,ready,NULL);
    g_task_set_task_data(task,m,meta_free);
    g_task_run_in_thread(task,worker);
}

static void toggled(GtkToggleButton *button,gpointer unused) { update(); }

void gp_info_file(const GpResult *file) {
    GtkWidget *page = gtk_stack_get_visible_child(GTK_STACK(W("stack")));
    lg_underlay_mount(layer,file && page && gtk_widget_has_css_class(page,"gp-player") ? page : W("viewport"));
    if (pending) {
        g_cancellable_cancel(pending);
        stop_loading();
    }
    complete_at = 0;
    current = file;
    clear_content();
    update();
}

gboolean gp_info_close(void) {
    if (!gtk_toggle_button_get_active(trigger)) return FALSE;
    gtk_toggle_button_set_active(trigger,FALSE);
    return TRUE;
}

void gp_info_reset(void) {
    gp_info_close();
    gp_info_file(NULL);
}

gboolean gp_info_contains(GtkWidget *w) { return gtk_widget_is_ancestor(w,drawer); }

static void close_clicked(GtkButton *button,gpointer unused) { gp_info_close(); }

void gp_info_init(void) {
    trigger = GTK_TOGGLE_BUTTON(W("info_button"));
    drawer = gtk_revealer_new();
    gtk_widget_set_name(drawer,"file-inspector");
    gtk_revealer_set_transition_type(GTK_REVEALER(drawer),GTK_REVEALER_TRANSITION_TYPE_SLIDE_LEFT);
    gtk_revealer_set_transition_duration(GTK_REVEALER(drawer),210);
    layer = g_object_new(lg_underlay_get_type(),NULL);
    gtk_box_append(GTK_BOX(layer),drawer);
    gtk_widget_set_halign(layer,GTK_ALIGN_END);
    gtk_widget_set_margin_top(layer,68);
    gtk_widget_set_margin_end(layer,14);
    gtk_widget_set_margin_bottom(layer,70);
    lg_underlay_mount(layer,W("viewport"));
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL,4);
    gtk_revealer_set_child(GTK_REVEALER(drawer),box);
    gtk_widget_set_size_request(box,326,-1);
    gtk_widget_add_css_class(box,"inspector");
    GtkWidget *header = append(box,gtk_box_new(GTK_ORIENTATION_HORIZONTAL,8),NULL);
    gtk_widget_set_margin_end(header,8);
    GtkWidget *heading = label(header,"File information","info-heading");
    gtk_widget_set_valign(heading,GTK_ALIGN_CENTER);
    gtk_widget_set_hexpand(heading,TRUE);
    progress = append(header,gtk_spinner_new(),NULL);
    gtk_widget_set_visible(progress,FALSE);
    GtkWidget *close = append(header,gtk_button_new_from_icon_name("window-close-symbolic"),"circular");
    gp_glass_dismiss(close);
    gtk_widget_set_tooltip_text(close,"Close file information (Esc)");
    scroll = append(box,gtk_scrolled_window_new(),NULL);
    gtk_widget_set_vexpand(scroll,TRUE);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll),GTK_POLICY_NEVER,GTK_POLICY_AUTOMATIC);
    content = gtk_box_new(GTK_ORIENTATION_VERTICAL,0);
    gtk_widget_set_margin_end(content,10);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll),content);
    g_signal_connect(trigger,"state-flags-changed",G_CALLBACK(warm_summary),NULL);
    g_signal_connect(trigger,"toggled",G_CALLBACK(toggled),NULL);
    g_signal_connect(close,"clicked",G_CALLBACK(close_clicked),NULL);
}
