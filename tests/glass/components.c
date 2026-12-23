// A host independent of Glimpse, libmpv, GtkBuilder and the media fixtures.
#include "../../pkg/liquid-glass/gtk/surface.h"
#include "../../pkg/liquid-glass/gtk/popover.h"
#include "../../pkg/liquid-glass/gpu/panel.h"

static int paints, clicks;
static void paint(unsigned char *dst,size_t n,const unsigned char *src,size_t len,
                  guint64 w,guint64 h,int red) {
    g_assert_false(red);
    g_assert_null(src);
    g_assert_cmpuint(len,==,0);
    g_assert_cmpuint(n,==,w*h*4);
    memset(dst,0xff,n);
    paints++;
}
static void clicked(GtkButton *button,gpointer data) {
    (void)button;
    (void)data;
    clicks++;
}
static void picked(LgChoice *choice,guint n,gpointer data) {
    g_assert_cmpuint(choice->selected,==,n);
    *(guint*)data = n;
}
static void spin(int ms) {
    gint64 end = g_get_monotonic_time() + ms*1000;
    while (g_get_monotonic_time()<end) {
        while (g_main_context_iteration(NULL,FALSE)) {}
        g_usleep(1000);
    }
}

int main(void) {
    gtk_init();
    GtkWidget *win = gtk_window_new(), *root = gtk_overlay_new(), *area = gtk_gl_area_new();
    GtkWidget *trigger = gtk_toggle_button_new();
    gtk_button_set_icon_name(GTK_BUTTON(trigger),"view-more-horizontal-symbolic");
    LgChoicePanel settings = {0};
    gtk_window_set_default_size(GTK_WINDOW(win),480,360);
    gtk_window_set_child(GTK_WINDOW(win),root);
    gtk_overlay_set_child(GTK_OVERLAY(root),area);
    gtk_overlay_add_overlay(GTK_OVERLAY(root),trigger);
    gtk_widget_set_halign(trigger,GTK_ALIGN_END);
    gtk_widget_set_valign(trigger,GTK_ALIGN_END);
    g_signal_connect(trigger,"clicked",G_CALLBACK(clicked),NULL);
    GtkWidget *lens = lg_surface_attach(trigger,36,FALSE,paint,NULL);
    lg_popover_new(&settings,root,area,trigger);
    GtkWidget *panel = settings.panel;
    guint selected = 0;
    LgChoice choice = {0};
    lg_choice_init(&choice,&settings,"format","Format","folder-symbolic",picked,&selected);
    const char *names[] = {"PNG","JPEG","WebP",NULL};
    g_autoptr(GtkStringList) model = gtk_string_list_new(names);
    lg_choice_model(&choice,model,0);
    gtk_window_present(GTK_WINDOW(win));
    spin(500);
    g_assert_cmpint(paints,>,0);
    lg_surface_invalidate(lens);
    g_signal_emit_by_name(trigger,"clicked");
    g_assert_cmpint(clicks,==,1);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(trigger),TRUE);
    spin(70);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(trigger),FALSE);
    spin(45);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(trigger),TRUE);
    LgPanel *state = g_object_get_data(G_OBJECT(panel),"lg-morph");
    for (int i=0;i<200 && state->tick;i++) spin(10);
    g_assert_cmpuint(state->tick,==,0);
    g_assert_cmpfloat(state->progress,==,1.f);
    graphene_rect_t bounds;
    g_assert_true(gtk_widget_compute_bounds(panel,area,&bounds));
    g_assert_cmpfloat(lg_panel_bounds(state,area,&bounds),==,1.f);
    g_signal_emit_by_name(choice.link,"clicked");
    g_assert_true(gtk_stack_get_visible_child(choice.stack)==choice.page);
    g_signal_emit_by_name(lg_choice_item(&choice,2),"clicked");
    g_assert_cmpuint(selected,==,2);
    g_assert_true(!g_strcmp0(gtk_stack_get_visible_child_name(choice.stack),"home"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(trigger),FALSE);
    for (int i=0;i<200 && state->tick;i++) spin(10);
    g_assert_false(gtk_widget_get_visible(panel));
    g_assert_cmpuint(state->tick,==,0);
    g_object_set(gtk_widget_get_settings(win),"gtk-enable-animations",FALSE,NULL);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(trigger),TRUE);
    g_assert_true(gtk_widget_get_visible(panel));
    g_assert_cmpuint(state->tick,==,0);
    spin(100); // allow a layout after reopening without animation
    GtkWidget *outside = gtk_widget_pick(root,2.,2.,GTK_PICK_DEFAULT);
    g_assert_true(outside == area || outside == root);
    // Route the same outside hit test used by the capture-phase gesture.
    g_autoptr(GListModel) controllers = gtk_widget_observe_controllers(root);
    for (guint i=0; i<g_list_model_get_n_items(controllers); i++) {
        g_autoptr(GtkEventController) ctl = g_list_model_get_item(controllers,i);
        if (GTK_IS_GESTURE_CLICK(ctl)) g_signal_emit_by_name(ctl,"pressed",1,2.,2.);
    }
    g_assert_false(gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(trigger)));
    g_assert_false(gtk_widget_get_visible(panel));
    gtk_window_destroy(GTK_WINDOW(win));
    g_print("Glass button, panel reversal, choice, focus, outside click and reduced motion OK\n");
    return 0;
}
