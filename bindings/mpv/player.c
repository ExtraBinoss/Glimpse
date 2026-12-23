#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "player.h"
#include <epoxy/egl.h>
#include <epoxy/gl.h>
#include <glib-unix.h>
#ifdef GDK_WINDOWING_WAYLAND
#include <gdk/wayland/gdkwayland.h>
#endif
#include "session.h"
#include "viewport.h"
#include "../../pkg/liquid-glass/gpu/lens.h"
#include "../../pkg/liquid-glass/gtk/choice.h"

typedef struct {
    GtkWidget *root, *area, *controls, *message, *play, *elapsed, *seek, *volume;
    GtkWidget *icon, *info, *menu, *panel;
    LgChoice audio_tracks, subtitles, rate;
    GpSession *session, *idle;
    GpGlass glass;
    GpViewport viewport;
    GCancellable *loading;
    char *path;
    guint watch, expiry;
    LgChoicePanel choices;
    gboolean audio, paused, ended, drawing, syncing, loaded;
    double duration, position;
} GpPlayer;

typedef struct {
    GWeakRef widget;
    char *path;
    gboolean audio, can_reuse;
    gpointer wayland;
} GpLoad;

static void start(GpPlayer *p);
static void update_play(GpPlayer *p);
static void update_time(GpPlayer *p);
static void update_tracks(GpPlayer *p, const mpv_node *tracks);
static void create_controls(GpPlayer *p);

static void release_idle(GpPlayer *p) {
    g_clear_handle_id(&p->expiry, g_source_remove);
    if (!p->idle) return;
    gtk_gl_area_make_current(GTK_GL_AREA(p->area));
    session_destroy(g_steal_pointer(&p->idle));
}

static gboolean expire_idle(gpointer data) {
    GpPlayer *p = data;
    p->expiry = 0;
    release_idle(p);
    return G_SOURCE_REMOVE;
}

static void clear_session(GpPlayer *p) {
    if (p->loading) {
        release_idle(p);
        g_cancellable_cancel(p->loading);
        g_clear_object(&p->loading);
    }
    if (p->watch) {
        g_source_remove(p->watch);
        p->watch = 0;
    }
    if (p->session && p->session->render)
        gtk_gl_area_make_current(GTK_GL_AREA(p->area));
    viewport_release(&p->viewport);
    if (p->glass.program) {
        gp_glass_release(&p->glass);
        gtk_widget_remove_css_class(p->controls, "gp-refracted");
        GtkWidget *panel = g_object_get_data(G_OBJECT(p->area), "gp-panel");
        if (panel) gtk_widget_remove_css_class(panel, "gp-refracted");
    }
    // Keep at most one stopped MP4 renderer for rapid navigation. Its
    // shaders belong to this GL area and cannot survive unrealization.
    if (p->drawing && p->session && session_park(p->session)) {
        p->idle = g_steal_pointer(&p->session);
        p->expiry = g_timeout_add(2500, expire_idle, p);
    }
    session_destroy(g_steal_pointer(&p->session));
    p->loaded = p->ended = p->paused = p->drawing = FALSE;
    p->duration = p->position = 0;
}

static void show_message(GpPlayer *p, const char *text, const char *icon) {
    gtk_label_set_text(GTK_LABEL(p->message), text);
    gtk_image_set_from_icon_name(GTK_IMAGE(p->icon), icon);
    gtk_widget_set_visible(p->info, TRUE);
}

static void failed(GpPlayer *p, const char *message) {
    clear_session(p);
    release_idle(p);
    gtk_widget_set_visible(p->controls, FALSE);
    gtk_widget_set_visible(p->area, FALSE);
    show_message(p, message, "dialog-warning-symbolic");
    if (g_getenv("GLIMPSE_MPV_TRACE"))
        g_printerr("mpv: error: %s\n", message);
}

static void *gl_lookup(void *ctx, const char *name) {
    (void)ctx;
    return (void *)eglGetProcAddress(name);
}

static gboolean draw_frame(GtkGLArea *area, GdkGLContext *context, gpointer data) {
    (void)context;
    GpPlayer *p = data;
    GpSession *s = p->session;
    GLint target, viewport[4];
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &target);
    glGetIntegerv(GL_VIEWPORT, viewport);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    if (!s || !s->render || !p->loaded || !viewport[2] || !viewport[3])
        return TRUE;
    // FILE_LOADED can precede decoding by several display cycles. Avoid
    // building the full rendering pipeline for an empty initial redraw.
    if (!p->drawing) {
        mpv_render_frame_info info = {0};
        mpv_render_param next = {MPV_RENDER_PARAM_NEXT_FRAME_INFO, &info};
        if (mpv_render_context_get_info(s->render, next) >= 0 &&
            !(info.flags & MPV_RENDER_FRAME_INFO_PRESENT))
            return TRUE;
    }
    GpViewport *v = &p->viewport;
    gboolean cached = viewport_prepare(v, target);
    if (!cached || v->dirty) {
        mpv_opengl_fbo fbo = {.fbo = cached ? (int)v->frame : target,
                              .w = cached ? v->width : viewport[2],
                              .h = cached ? v->height : viewport[3]};
        int flip = 1, block = 0;
        mpv_render_param params[] = {{MPV_RENDER_PARAM_OPENGL_FBO, &fbo},
                                     {MPV_RENDER_PARAM_FLIP_Y, &flip},
                                     {MPV_RENDER_PARAM_BLOCK_FOR_TARGET_TIME, &block},
                                     {0}};
        int result = mpv_render_context_render(s->render, params);
        glBindFramebuffer(GL_FRAMEBUFFER, target);
        if (result < 0) {
            g_warning("mpv: %s", mpv_error_string(result));
            return FALSE;
        }
        if (!p->drawing && s->trace)
            g_printerr("mpv: frame %dx%d\n", fbo.w, fbo.h);
        p->drawing = TRUE;
        v->dirty = !cached;
    }
    if (cached) viewport_blit(v, viewport[2], viewport[3], target);
    glViewport(viewport[0],viewport[1],viewport[2],viewport[3]);
    gp_glass_draw(&p->glass,GTK_WIDGET(area),p->controls);
    return TRUE;
}

static void changed(GpPlayer *p, mpv_event_property *prop) {
    if (!prop->data)
        return;
    if (prop->format == MPV_FORMAT_INT64) {
        int n = CLAMP(*(int64_t *)prop->data, 0, G_MAXINT);
        if (!strcmp(prop->name, "dwidth")) p->viewport.source_w = n;
        if (!strcmp(prop->name, "dheight")) p->viewport.source_h = n;
        if (p->viewport.zoom > 1) gtk_gl_area_queue_render(GTK_GL_AREA(p->area));
    }
    if (prop->format == MPV_FORMAT_DOUBLE) {
        double n = *(double *)prop->data;
        if (!strcmp(prop->name, "duration"))
            p->duration = n;
        if (!strcmp(prop->name, "time-pos"))
            p->position = n;
        update_time(p);
    }
    if (prop->format == MPV_FORMAT_FLAG) {
        gboolean set = *(int *)prop->data;
        if (!strcmp(prop->name, "pause"))
            p->paused = set;
        if (!strcmp(prop->name, "eof-reached"))
            p->ended = set;
        if (p->session->trace)
            g_printerr("mpv: %s=%d\n", prop->name, set);
        update_play(p);
    }
    if (prop->format == MPV_FORMAT_NODE)
        update_tracks(p, prop->data);
    if (prop->format == MPV_FORMAT_STRING && p->session->trace)
        g_printerr("mpv: %s=%s\n", prop->name, *(char **)prop->data);
}

// One nonblocking eventfd coalesces render notifications and core events.
// Removing this source before destroying the session drops late notifications.
static gboolean events(int fd, GIOCondition condition, gpointer data) {
    (void)condition;
    GpPlayer *p = data;
    GpSession *s = p->session;
    uint64_t count;
    if (read(fd, &count, sizeof count) < 0)
        return G_SOURCE_CONTINUE;
    for (;;) {
        mpv_event *ev = mpv_wait_event(s->core, 0);
        if (ev->event_id == MPV_EVENT_NONE)
            break;
        if (ev->event_id == MPV_EVENT_PROPERTY_CHANGE)
            changed(p, ev->data);
        if (ev->event_id == MPV_EVENT_FILE_LOADED) {
            if (s->trace)
                g_printerr("mpv: loaded\n");
            p->loaded = TRUE;
            if (p->audio) {
                g_autofree char *name = g_filename_display_basename(p->path);
                show_message(p, name, "audio-x-generic-symbolic");
            } else {
                gtk_widget_set_visible(p->info, FALSE);
                gtk_gl_area_queue_render(GTK_GL_AREA(p->area));
            }
            gtk_widget_set_visible(p->controls, TRUE);
        }
        if (ev->event_id == MPV_EVENT_END_FILE) {
            mpv_event_end_file *end = ev->data;
            if (end->reason == MPV_END_FILE_REASON_ERROR ||
                end->reason == MPV_END_FILE_REASON_REDIRECT) {
                if (s->trace)
                    g_printerr("mpv: %s\n", mpv_error_string(end->error));
                failed(p, "Playback failed · unsupported file or codec");
                return G_SOURCE_REMOVE;
            }
        }
        if (ev->event_id == MPV_EVENT_COMMAND_REPLY && ev->reply_userdata == 1 && ev->error < 0) {
            failed(p, "Could not open this media file");
            return G_SOURCE_REMOVE;
        }
    }
    if (s->render) {
        gtk_gl_area_make_current(GTK_GL_AREA(p->area));
        if (mpv_render_context_update(s->render) & MPV_RENDER_UPDATE_FRAME) {
            p->viewport.dirty = TRUE;
            gtk_gl_area_queue_render(GTK_GL_AREA(p->area));
        }
    }
    return G_SOURCE_CONTINUE;
}

static void free_load(gpointer data) {
    GpLoad *load = data;
    g_weak_ref_clear(&load->widget);
    g_free(load->path);
    g_free(load);
}

static void load_worker(GTask *task, gpointer object, gpointer data, GCancellable *cancel) {
    (void)object;
    (void)cancel;
    GpLoad *load = data;
    if (g_task_return_error_if_cancelled(task))
        return;
    GpSession *s = session_create(load->path, load->audio, load->wayland != NULL,
                                  load->can_reuse);
    g_task_return_pointer(task, s, (GDestroyNotify)session_destroy);
}

static void ready(GObject *source, GAsyncResult *res, gpointer data) {
    (void)source;
    (void)data;
    GTask *task = G_TASK(res);
    GpLoad *load = g_task_get_task_data(task);
    g_autoptr(GtkWidget) widget = g_weak_ref_get(&load->widget);
    if (!widget)
        return;
    GpPlayer *p = g_object_get_data(G_OBJECT(widget), "gp-player");
    if (!p || p->loading != g_task_get_cancellable(task))
        return;
    g_clear_object(&p->loading);
    p->session = g_task_propagate_pointer(task, NULL);
    GpSession *s = p->session;
    if (!s) {
        failed(p, "Unsupported local media file");
        return;
    }
    if (!s->core) {
        if (!p->idle) {
            // The cache expired while validating the next local file.
            session_destroy(g_steal_pointer(&p->session));
            start(p);
            return;
        }
        g_clear_handle_id(&p->expiry, g_source_remove);
        p->idle->fd = s->fd;
        p->idle->size = s->size;
        s->fd = -1;
        session_destroy(s);
        p->session = s = g_steal_pointer(&p->idle);
        if (s->trace) g_printerr("mpv: reused renderer\n");
    } else {
        release_idle(p);
    }
    if (!p->audio && !s->render) {
        GtkGLArea *area = GTK_GL_AREA(p->area);
        gtk_gl_area_make_current(area);
        mpv_opengl_init_params gl = {.get_proc_address = gl_lookup};
        mpv_render_param params[] = {{MPV_RENDER_PARAM_API_TYPE, MPV_RENDER_API_TYPE_OPENGL},
                                     {MPV_RENDER_PARAM_OPENGL_INIT_PARAMS, &gl},
                                     {0}, {0}};
        if (s->direct_mov)
            params[2] = (mpv_render_param){MPV_RENDER_PARAM_WL_DISPLAY, load->wayland};
        if (gtk_gl_area_get_error(area) ||
            mpv_render_context_create(&s->render, s->core, params) < 0) {
            failed(p, "OpenGL video output unavailable");
            return;
        }
    }
    if (!p->audio) {
        mpv_observe_property(s->core, 0, "dwidth", MPV_FORMAT_INT64);
        mpv_observe_property(s->core, 0, "dheight", MPV_FORMAT_INT64);
        mpv_render_context_set_update_callback(s->render, session_wakeup, s);
    }
    p->watch = g_unix_fd_add(s->wake, G_IO_IN, events, p);
    mpv_observe_property(s->core, 0, "time-pos", MPV_FORMAT_DOUBLE);
    mpv_observe_property(s->core, 0, "duration", MPV_FORMAT_DOUBLE);
    mpv_observe_property(s->core, 0, "pause", MPV_FORMAT_FLAG);
    mpv_observe_property(s->core, 0, "eof-reached", MPV_FORMAT_FLAG);
    mpv_observe_property(s->core, 0, "track-list", MPV_FORMAT_NODE);
    if (s->trace) {
        mpv_observe_property(s->core, 0, "hwdec-current", MPV_FORMAT_STRING);
        mpv_observe_property(s->core, 0, "current-ao", MPV_FORMAT_STRING);
    }
    const char *cmd[] = {"loadfile", "glimpse://media", NULL};
    if (mpv_command_async(s->core, 1, cmd) < 0)
        failed(p, "Could not start playback");
}

static void start(GpPlayer *p) {
    if (!p->path || p->session || p->loading || !gtk_widget_get_mapped(p->root))
        return;
    GpLoad *load = g_new0(GpLoad, 1);
    g_weak_ref_init(&load->widget, p->root);
    load->path = g_strdup(p->path);
    load->audio = p->audio;
#ifdef GDK_WINDOWING_WAYLAND
    GdkDisplay *display = gtk_widget_get_display(p->area);
    if (GDK_IS_WAYLAND_DISPLAY(display))
        load->wayland = gdk_wayland_display_get_wl_display(display);
#endif
    load->can_reuse = p->idle && !p->audio;
    if (!load->can_reuse)
        release_idle(p);
    p->loading = g_cancellable_new();
    GTask *task = g_task_new(NULL, p->loading, ready, NULL);
    g_task_set_task_data(task, load, free_load);
    g_task_run_in_thread(task, load_worker);
    g_object_unref(task);
}

void gp_player_stop(GtkWidget *widget) {
    GpPlayer *p = g_object_get_data(G_OBJECT(widget), "gp-player");
    clear_session(p);
    g_clear_pointer(&p->path, g_free);
    gtk_widget_set_visible(p->info, FALSE);
    gtk_widget_set_visible(p->controls, FALSE);
    gtk_widget_set_visible(p->area, FALSE);
}

void gp_player_open(GtkWidget *widget, const char *path, gboolean audio) {
    GpPlayer *p = g_object_get_data(G_OBJECT(widget), "gp-player");
    gp_player_stop(widget);
    p->path = g_strdup(path ? path : "");
    p->audio = audio;
    show_message(p, "Loading…", audio ? "audio-x-generic-symbolic" : "video-x-generic-symbolic");
    gtk_widget_set_visible(p->area, !audio);
    p->syncing = TRUE;
    gtk_range_set_value(GTK_RANGE(p->volume), 80);
    lg_choice_select(&p->rate, 2);
    p->syncing = FALSE;
    update_play(p);
    update_time(p);
    start(p);
}

void gp_player_toggle(GtkWidget *widget) {
    GpPlayer *p = g_object_get_data(G_OBJECT(widget), "gp-player");
    if (!p->session)
        return;
    if (p->ended) {
        session_number(p->session, "time-pos", 0);
        session_set(p->session, "pause", "no");
    } else {
        const char *command[] = {"cycle", "pause", NULL};
        mpv_command_async(p->session->core, 0, command);
    }
}

static void free_player(gpointer data) {
    GpPlayer *p = data;
    clear_session(p);
    release_idle(p);
    g_free(p->path);
    g_free(p);
}

#include "../../packages/player/controls.h"

GtkWidget *gp_player_new(void) {
    GpPlayer *p = g_new0(GpPlayer, 1);
    p->root = gtk_overlay_new();
    gtk_widget_set_hexpand(p->root, TRUE);
    gtk_widget_set_vexpand(p->root, TRUE);
    p->area = gtk_gl_area_new();
    gtk_gl_area_set_allowed_apis(GTK_GL_AREA(p->area), GDK_GL_API_GL);
    gtk_gl_area_set_required_version(GTK_GL_AREA(p->area), 3, 3);
    gtk_gl_area_set_auto_render(GTK_GL_AREA(p->area), FALSE);
    gtk_widget_set_visible(p->area, FALSE);
    gtk_overlay_set_child(GTK_OVERLAY(p->root), p->area);
    viewport_bind(&p->viewport, p->area, p->root);
    create_controls(p);
    g_object_set_data_full(G_OBJECT(p->root), "gp-player", p, free_player);
    g_signal_connect_swapped(p->area, "unrealize", G_CALLBACK(release_idle), p);
    g_signal_connect(p->area, "render", G_CALLBACK(draw_frame), p);
    g_signal_connect_swapped(p->root, "map", G_CALLBACK(start), p);
    g_signal_connect_swapped(p->root, "unmap", G_CALLBACK(clear_session), p);
    return p->root;
}
