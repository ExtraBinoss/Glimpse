#include "../panel.c"
#include "../../window/input.c"
GtkWindow *window;
GtkBuilder *builder;
static int editing;
int ge_key(guint symbol,GdkModifierType state) { return editing ? 0 : -1; }
static int last_action = -1;
void gp_emit(enum Action action) { last_action = action; }
static int toggles;
void gp_toggle_playback(void) { toggles++; }
void gp_request_close(void) {}
void gp_glass_dismiss(GtkWidget *button) {}

static gboolean contains(GtkWidget *widget,const char *name) {
    if (GTK_IS_LABEL(widget) && !strcmp(gtk_label_get_text(GTK_LABEL(widget)),name)) return TRUE;
    for (GtkWidget *child = gtk_widget_get_first_child(widget); child; child = gtk_widget_get_next_sibling(child))
        if (contains(child,name)) return TRUE;
    return FALSE;
}
int main(void) {
    gtk_init();
    builder = gtk_builder_new_from_file("packages/design/window.ui");
    window = GTK_WINDOW(W("window"));
    gp_info_init();
    g_assert_false(navigate_button(4));
    g_assert_false(navigate_button(5));
    g_assert_cmpint(last_action,==,-1);
    g_assert_true(navigate_button(8));
    g_assert_cmpint(last_action,==,PREV);
    g_assert_true(navigate_button(9));
    g_assert_cmpint(last_action,==,NEXT);
    gtk_window_present(window);
    gtk_widget_grab_focus(W("info_button"));
    g_assert_true(key(NULL,GDK_KEY_space,0,0,NULL));
    g_assert_cmpint(last_action,==,CLOSE);
    g_assert_false(gtk_toggle_button_get_active(trigger));
    GtkWidget *player = gtk_box_new(GTK_ORIENTATION_VERTICAL,0);
    gtk_stack_add_named(GTK_STACK(W("stack")),player,"player");
    gtk_stack_set_visible_child(GTK_STACK(W("stack")),player);
    g_assert_true(key(NULL,GDK_KEY_Return,0,0,NULL));
    g_assert_cmpint(toggles,==,1);
    gtk_stack_set_visible_child_name(GTK_STACK(W("stack")),"loading");
    g_autoptr(GFile) file = g_file_new_for_path("README.md");
    g_autofree char *uri = g_file_get_uri(file);
    GpResult first = {.uri=uri,.name="Previous",.mime="text/plain"};
    GpResult next = {.uri=uri,.name="Next",.mime="text/plain"};
    gp_info_file(&first);
    g_assert_null(pending);
    g_assert_true(key(NULL,GDK_KEY_i,0,0,NULL));
    g_assert_true(contains(content,"Previous"));
    gp_info_file(NULL);
    gp_info_file(&next);
    g_assert_true(gtk_revealer_get_reveal_child(GTK_REVEALER(drawer)));
    while (pending) g_main_context_iteration(NULL,TRUE);
    g_assert_false(contains(content,"Previous"));
    g_assert_true(contains(content,"Next"));
    g_assert_true(contains(content,"Text"));
    g_assert_true(contains(content,"Dates"));
    GtkWidget *summary = gtk_widget_get_first_child(content);
    g_assert_true(key(NULL,GDK_KEY_Escape,0,0,NULL));
    g_assert_false(gtk_toggle_button_get_active(trigger));
    editing=1;
    g_assert_false(key(NULL,GDK_KEY_space,0,0,NULL));
    g_assert_false(key(NULL,GDK_KEY_i,0,0,NULL));
    g_assert_false(gtk_toggle_button_get_active(trigger));
    g_signal_emit_by_name(trigger,"clicked");
    g_assert_true(gtk_toggle_button_get_active(trigger));
    g_assert_null(pending);
    g_assert_true(gtk_widget_get_first_child(content) == summary);
    gp_info_file(&first);
    g_assert_nonnull(pending);
    g_assert_false(contains(content,"Next"));
    gp_info_reset();
    g_assert_cmpuint(fill_source,==,0);
    g_assert_cmpuint(spinner_source,==,0);
    g_assert_null(pending);
    g_assert_null(gtk_widget_get_first_child(content));
    gtk_window_destroy(window);
    g_object_unref(builder);
    g_print("Panel OK\n");
}
gboolean gp_pdf_step(int direction) { return FALSE; }
