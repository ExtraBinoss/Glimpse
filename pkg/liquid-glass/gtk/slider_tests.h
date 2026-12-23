#pragma once
#include "slider.h"

static void lg_slider_test(void) {
    // No persistent animation at rest. Reverse direction during the drag.
    GpSlider s = {.cap = {NULL, 21, 19, 0}};
    g_assert_false(lg_slider_step(&s, FALSE, .016f));
    g_assert_true(lg_slider_step(&s, TRUE, .016f));
    g_assert_true(s.cap.width > 21 && s.cap.width < 29);
    for (int i = 0; i < 60; i++) lg_slider_step(&s, TRUE, 1.f/60);
    g_assert_cmpfloat(s.cap.width, ==, 29);
    s.down = TRUE;
    s.target_lift = 1.5f;
    for (int i = 0; i < 12; i++) lg_slider_step(&s, TRUE, 1.f/60);
    g_assert_cmpfloat(s.cap.height, >, 27);
    s.dragging = TRUE;
    s.stretch = 10;
    s.target_lift = 4;
    for (int i = 0; i < 5; i++) lg_slider_step(&s, TRUE, 1.f/60);
    g_assert_cmpfloat(s.cap.width, >, 39);
    g_assert_cmpfloat(s.cap.height, <, 25);
    g_assert_cmpfloat(s.cap.lift, >, 3);
    s.down = s.dragging = FALSE;
    s.target_lift = s.stretch = 0;
    for (int i = 0; i < 120; i++) lg_slider_step(&s, FALSE, 1.f/120);
    g_assert_false(lg_slider_step(&s, FALSE, 1.f/120));
    g_assert_cmpfloat(s.cap.width, ==, 21);
    g_assert_cmpfloat(s.cap.height, ==, 19);
    g_assert_cmpfloat(s.cap.lift, ==, 0);

    // Independent lifetimes of the GL target, GTK panel and native scale.
    for (int i = 0; i < 2; i++) {
        GtkWidget *area = g_object_ref_sink(gtk_gl_area_new());
        GtkWidget *panel = g_object_ref_sink(gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0));
        GtkWidget *scale = g_object_ref_sink(gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, 0, 1, .1));
        lg_slider_bind(scale, panel, area);
        GpSlider *slider = g_object_get_data(G_OBJECT(scale), "gp-slider");
        g_assert_true(g_object_get_data(G_OBJECT(panel), "gp-thumb") == &slider->cap);
        g_assert_cmpint(gtk_widget_class_get_accessible_role(GTK_WIDGET_GET_CLASS(scale)), ==, GTK_ACCESSIBLE_ROLE_SLIDER);
        if (i == 0) {
            g_object_unref(scale);
            g_assert_null(g_object_get_data(G_OBJECT(panel), "gp-thumb"));
            g_object_unref(panel);
            g_object_unref(area);
        } else {
            g_object_unref(panel);
            g_object_unref(area);
            g_assert_null(slider->panel);
            g_assert_null(slider->area);
            lg_slider_redraw(slider);
            g_object_unref(scale);
        }
    }
}
