#pragma once
#include "../loader/loader.h"
enum Action { CLOSE, READY, SHOW, PREV, NEXT, UP, DOWN, OPEN, DEFAULT_APP,
              FULLSCREEN, ZOOM_IN, ZOOM_OUT, FIT, ACTUAL, PAN, RESIZE, TICK, TOGGLE_CONTROLS };
extern GtkWindow *window;
extern GtkBuilder *builder;
#define W(id) GTK_WIDGET(gtk_builder_get_object(builder, id))
void gp_emit(enum Action action);
void gp_bind_input(void);
void gp_canvas_init(void);
void gp_canvas_set(GdkTexture *texture);
void gp_request_close(void);
typedef void (*GpShader)(unsigned char *, size_t, const unsigned char *, size_t, guint64, guint64, int);
extern GpShader gp_shader;
void gp_glass_init(void);

void gp_glass_invalidate(void);
void gp_glass_camera_changed(void);
cairo_surface_t *gp_backdrop(GtkWidget *control, int width, int height, double factor);
void gp_stop_page(void);
void gp_toggle_playback(void);
const char *gp_open_page(const char *uri, const char *surface);
void gp_refresh_page(void);
void gp_prepare_media(void);
void gp_glass_dismiss(GtkWidget *button);

void gp_canvas_pdf(const GpResult *file);
gboolean gp_pdf_step(int direction);
void gp_glass_nested(GtkWidget *button);
