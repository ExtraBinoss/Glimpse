#pragma once
#include "choice.h"
#include "../gpu/panel.h"

// Keep interaction, focus and the shader in the same surface. All widgets and
// the host-owned LgChoicePanel live until the overlay root is disposed.
static void lg_popover_changed(GtkToggleButton *button, LgChoicePanel *p) {
    gboolean open = gtk_toggle_button_get_active(button);
    if (open) gtk_stack_set_visible_child_name(GTK_STACK(p->panel),"home");
    gp_panel_toggle(p->area,p->menu,p->panel,open);
    gtk_accessible_update_state(GTK_ACCESSIBLE(button),GTK_ACCESSIBLE_STATE_EXPANDED,open,-1);
    if (open) gtk_widget_child_focus(p->home,GTK_DIR_TAB_FORWARD);
    else if (gtk_widget_get_mapped(p->menu)) gtk_widget_grab_focus(p->menu);
}

static void lg_popover_outside(GtkGestureClick *click,int count,double x,double y,LgChoicePanel *p) {
    (void)count;
    if (!gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(p->menu))) return;
    GtkWidget *root = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(click));
    GtkWidget *target = gtk_widget_pick(root,x,y,GTK_PICK_DEFAULT);
    if (target && (target==p->panel || target==p->menu ||
         gtk_widget_is_ancestor(target,p->panel) || gtk_widget_is_ancestor(target,p->menu))) return;
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(p->menu),FALSE);
}

static inline GtkWidget *lg_popover_new(LgChoicePanel *p,GtkWidget *root,
                                        GtkWidget *area,GtkWidget *trigger) {
    g_return_val_if_fail(GTK_IS_OVERLAY(root) && GTK_IS_TOGGLE_BUTTON(trigger) &&
                         GTK_IS_GL_AREA(area),NULL);
    GdkDisplay *display = gtk_widget_get_display(root);
    if (!g_object_get_data(G_OBJECT(display),"lg-choice-theme")) {
        GtkCssProvider *css = gtk_css_provider_new();
        gtk_css_provider_load_from_string(css,
#include "choice.css.h"
        );
        gtk_style_context_add_provider_for_display(display,GTK_STYLE_PROVIDER(css),
                                                  GTK_STYLE_PROVIDER_PRIORITY_APPLICATION+2);
        g_object_set_data_full(G_OBJECT(display),"lg-choice-theme",css,g_object_unref);
    }
    GtkWidget *home = lg_choice_panel_init(p,root,area,trigger);
    g_signal_connect(trigger,"toggled",G_CALLBACK(lg_popover_changed),p);
    GtkGesture *outside = gtk_gesture_click_new();
    gtk_event_controller_set_propagation_phase(GTK_EVENT_CONTROLLER(outside),GTK_PHASE_CAPTURE);
    g_signal_connect(outside,"pressed",G_CALLBACK(lg_popover_outside),p);
    gtk_widget_add_controller(root,GTK_EVENT_CONTROLLER(outside));
    return home;
}
