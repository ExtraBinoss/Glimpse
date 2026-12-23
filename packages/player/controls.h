#pragma once
#include "../../pkg/liquid-glass/gtk/slider.h"

// Shared controls for the viewer and the standalone player. No shell actions.
static const double rates[] = {0.5, 0.75, 1, 1.25, 1.5, 2};

static void update_play(GpPlayer *p) {
    gboolean paused = p->paused || p->ended;
    gtk_button_set_icon_name(GTK_BUTTON(p->play), paused ? "media-playback-start-symbolic"
                                                         : "media-playback-pause-symbolic");
    gtk_widget_set_tooltip_text(p->play, paused ? "Play" : "Pause");
}

static void format_time(char *out, gsize length, double seconds) {
    int t = (int)CLAMP(seconds, 0, 35999999);
    if (t >= 3600)
        g_snprintf(out, length, "%d:%02d:%02d", t / 3600, t / 60 % 60, t % 60);
    else
        g_snprintf(out, length, "%d:%02d", t / 60, t % 60);
}

static void update_time(GpPlayer *p) {
    char current[24], total[24], line[56];
    format_time(current, sizeof current, p->position);
    format_time(total, sizeof total, p->duration);
    g_snprintf(line, sizeof line, "%s / %s", current, total);
    gtk_label_set_text(GTK_LABEL(p->elapsed), line);
    p->syncing = TRUE;
    gtk_widget_set_sensitive(p->seek, p->duration > 0);
    GpSlider *slider = g_object_get_data(G_OBJECT(p->seek), "gp-slider");
    if (!slider->down) gtk_range_set_value(GTK_RANGE(p->seek), p->duration > 0 ? p->position / p->duration : 0);
    p->syncing = FALSE;
}

static void change_value(GtkRange *range, gpointer data) {
    GpPlayer *p = data;
    // A moving video already invalidates the GL area on decoded frames.
    if (!p->syncing || p->paused || p->ended)
        lg_slider_redraw(g_object_get_data(G_OBJECT(range), "gp-slider"));
    if (p->syncing)
        return;
    double v = gtk_range_get_value(range);
    if (GTK_WIDGET(range) == p->seek)
        session_number(p->session, "time-pos", v * p->duration);
    else
        session_number(p->session, "volume", v);
}

static void choose(LgChoice *choice, guint index, gpointer data) {
    GpPlayer *p = data;
    if (!p->session || p->syncing) return;
    if (choice == &p->rate) {
        if (index < G_N_ELEMENTS(rates)) session_number(p->session, "speed", rates[index]);
        return;
    }
    g_autoptr(GObject) item = g_list_model_get_item(G_LIST_MODEL(choice->model), index);
    const char *id = item ? g_object_get_data(item, "track-id") : NULL;
    if (id) session_set(p->session, choice == &p->audio_tracks ? "aid" : "sid", id);
}

static const mpv_node *entry(const mpv_node *map, const char *name) {
    if (map->format != MPV_FORMAT_NODE_MAP)
        return NULL;
    mpv_node_list *l = map->u.list;
    for (int i = 0; i < l->num; i++)
        if (!strcmp(l->keys[i], name))
            return l->values + i;
    return NULL;
}

static void append_track(GtkStringList *model, const char *title, const char *id) {
    gtk_string_list_append(model, title);
    GListModel *all = G_LIST_MODEL(model);
    g_autoptr(GObject) item = g_list_model_get_item(all, g_list_model_get_n_items(all) - 1);
    g_object_set_data_full(item, "track-id", g_strdup(id), g_free);
}

static void update_tracks(GpPlayer *p, const mpv_node *tracks) {
    if (tracks->format != MPV_FORMAT_NODE_ARRAY)
        return;
    p->syncing = TRUE;
    for (int sub = 0; sub < 2; sub++) {
        LgChoice *list = sub ? &p->subtitles : &p->audio_tracks;
        g_autoptr(GtkStringList) model = gtk_string_list_new(NULL);
        append_track(model, "Off", "no");
        guint selected = 0;
        for (int i = 0; i < tracks->u.list->num && i < 128; i++) {
            mpv_node *node = tracks->u.list->values + i;
            const mpv_node *type = entry(node, "type"), *id = entry(node, "id");
            if (!type || type->format != MPV_FORMAT_STRING ||
                strcmp(type->u.string, sub ? "sub" : "audio") || !id ||
                id->format != MPV_FORMAT_INT64)
                continue;
            const mpv_node *lang = entry(node, "lang"), *active = entry(node, "selected");
            char key[24], name[96];
            g_snprintf(key, sizeof key, "%" G_GINT64_FORMAT, (gint64)id->u.int64);
            const char *language =
                lang && lang->format == MPV_FORMAT_STRING ? lang->u.string : NULL;
            const mpv_node *title = entry(node, "title");
            const char *label = title && title->format == MPV_FORMAT_STRING ? title->u.string : NULL;
            g_snprintf(name, sizeof name, "%s%s%s%s%s", label ? label : "Track",
                       label ? "" : " ", label ? "" : key, language ? " · " : "", language ? language : "");
            g_autofree char *safe = g_utf8_make_valid(name, -1);
            append_track(model, safe, key);
            if (active && active->format == MPV_FORMAT_FLAG && active->u.flag)
                selected = g_list_model_get_n_items(G_LIST_MODEL(model)) - 1;
        }
        lg_choice_model(list, model, selected);
    }
    p->syncing = FALSE;
}

static GtkWidget *slider(GpPlayer *p, const char *label, double maximum, double step) {
    GtkWidget *scale = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, 0, maximum, step);
    gtk_scale_set_draw_value(GTK_SCALE(scale), FALSE);
    gtk_widget_set_tooltip_text(scale, label);
    gtk_accessible_update_property(GTK_ACCESSIBLE(scale), GTK_ACCESSIBLE_PROPERTY_LABEL, label, -1);
    g_signal_connect(scale, "value-changed", G_CALLBACK(change_value), p);
    return scale;
}

#include "options.h"

static void create_controls(GpPlayer *p) {
    static GtkCssProvider *style;
    if (!style) {
        style = gtk_css_provider_new();
        gtk_css_provider_load_from_string(
            style,
#include "panel.css.h"
#include "../../pkg/liquid-glass/gtk/slider.css.h"
            ".gp-player {background:#0b0c10; color:#fff5ee;}"
            ".gp-player .gp-info {color:#fff5ee; font-weight:600;}"
            ".gp-player .gp-info image {color:#ff4258;}"
            ".gp-player .gp-transport {background:rgba(22,22,26,.88); color:white; padding:3px "
            "12px;"
            "border:1px solid rgba(255,255,255,.19); border-radius:28px;"
            "box-shadow:0 6px 20px rgba(0,0,0,.4), inset 0 1px rgba(255,255,255,.09);}"
            ".gp-player .gp-transport.gp-refracted {background:transparent;border-color:transparent;"
            "box-shadow:0 6px 20px rgba(0,0,0,.24);}"
            ".gp-player .gp-transport > button "
            "{background:linear-gradient(160deg,rgba(255,255,255,.16),rgba(255,255,255,.04));"
            "color:white;min-width:36px;min-height:36px;padding:0;box-shadow:inset 0 1px rgba(255,255,255,.23);border:0;border-radius:20px;}"
            ".gp-player .gp-transport > button:hover {background:rgba(255,255,255,.19);}"
            ".gp-player .gp-refracted > button.gp-glass-button {background:transparent;box-shadow:none;}"
            ".gp-player .gp-transport > button.gp-glass-button:checked {background:rgba(205,32,59,.55);}"
            ".gp-player .gp-transport > label {font:12px monospace;}"
            ".gp-player scale highlight {background:#ff4258;}"
            ".gp-player scale trough {background:rgba(156,156,166,.55);}");
        gtk_style_context_add_provider_for_display(gdk_display_get_default(),
                                                   GTK_STYLE_PROVIDER(style),
                                                   GTK_STYLE_PROVIDER_PRIORITY_APPLICATION + 1);
    }
    gtk_widget_add_css_class(p->root, "gp-player");
    p->info = gtk_box_new(GTK_ORIENTATION_VERTICAL, 14);
    gtk_widget_add_css_class(p->info, "gp-info");
    gtk_widget_set_valign(p->info, GTK_ALIGN_CENTER);
    p->icon = gtk_image_new();
    gtk_image_set_pixel_size(GTK_IMAGE(p->icon), 72);
    p->message = gtk_label_new(NULL);
    gtk_label_set_ellipsize(GTK_LABEL(p->message), PANGO_ELLIPSIZE_MIDDLE);
    gtk_box_append(GTK_BOX(p->info), p->icon);
    gtk_box_append(GTK_BOX(p->info), p->message);
    gtk_overlay_add_overlay(GTK_OVERLAY(p->root), p->info);

    p->controls = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_add_css_class(p->controls, "gp-transport");
    gtk_widget_set_valign(p->controls, GTK_ALIGN_END);
    gtk_widget_set_margin_bottom(p->controls, 24);
    gtk_widget_set_margin_start(p->controls, 24);
    gtk_widget_set_margin_end(p->controls, 24);
    p->play = gtk_button_new();
    gp_glass_button(p->area,p->play);
    g_signal_connect_swapped(p->play, "clicked", G_CALLBACK(gp_player_toggle), p->root);
    p->seek = slider(p, "Position", 1, .001);
    lg_slider_bind(p->seek,p->controls,p->area);
    gtk_widget_set_hexpand(p->seek, TRUE);
    p->elapsed = gtk_label_new(NULL);
    p->menu = gtk_toggle_button_new();
    gp_glass_button(p->area,p->menu);
    gtk_button_set_icon_name(GTK_BUTTON(p->menu), "view-more-horizontal-symbolic");
    gtk_widget_set_tooltip_text(p->menu, "Volume, playback speed and tracks");
    GtkWidget *options = settings_panel(p);
    p->volume = slider(p, "Volume", 100, 1);
    lg_slider_bind(p->volume,p->panel,p->area);
    add_sound_row(p, options);
    p->choices.bind = gp_glass_button;
    lg_choice_init(&p->rate, &p->choices, "speed", "Playback speed", "preferences-system-time-symbolic", choose, p);
    lg_choice_init(&p->audio_tracks, &p->choices, "audio", "Audio", "audio-x-generic-symbolic", choose, p);
    lg_choice_init(&p->subtitles, &p->choices, "subtitles", "Subtitles", "media-view-subtitles-symbolic", choose, p);
    const char *labels[] = {"0.5×", "0.75×", "1×", "1.25×", "1.5×", "2×", NULL};
    g_autoptr(GtkStringList) speeds = gtk_string_list_new(labels);
    lg_choice_model(&p->rate, speeds, 2);
    mpv_node_list empty = {0};
    update_tracks(p, &(mpv_node){.format=MPV_FORMAT_NODE_ARRAY,.u.list=&empty});
    gtk_box_append(GTK_BOX(p->controls), p->play);
    gtk_box_append(GTK_BOX(p->controls), p->seek);
    gtk_box_append(GTK_BOX(p->controls), p->elapsed);
    gtk_box_append(GTK_BOX(p->controls), p->menu);
    gtk_overlay_add_overlay(GTK_OVERLAY(p->root), p->controls);
    gtk_widget_set_visible(p->controls, FALSE);
    gtk_widget_set_visible(p->info, FALSE);
}
