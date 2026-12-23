#include "../window/host.h"
#include <math.h>

/* Keep a single immutable pixel buffer for GSK and the small glass samples.
 * Only the destination rectangle changes during zoom and pan. */
static GdkTexture *image;
static GtkWidget *canvas;
static double scale, dx, dy, pan_x, pan_y, last_x, last_y;
static int percent;
static GtkEventController *pdf_wheel;
#include "pdf.h"
typedef struct { GtkDrawingArea parent; } GpCanvas;
typedef GtkDrawingAreaClass GpCanvasClass;
G_DEFINE_TYPE(GpCanvas, gp_image_canvas, GTK_TYPE_DRAWING_AREA)

// The same three placements drive both GSK and the backdrop of each lens.
typedef struct { GdkTexture *texture; graphene_rect_t bounds; } Placement;
static int placements(Placement pages[3]) {
    if (!image || scale <= 0) return 0;
    GdkTexture *textures[] = {image, pdf.before, pdf.after};
    int n = 0;
    for (int i = 0; i < 3; i++) {
        GdkTexture *page = textures[i];
        if (!page) continue;
        double width = gdk_texture_get_width(page)*scale, height = gdk_texture_get_height(page)*scale;
        double top = (gtk_widget_get_height(canvas)-height)*.5 + dy - pdf.offset;
        if (i) top += (i == 1 ? -1 : 1)*pdf_gap(page);
        if (top >= gtk_widget_get_height(canvas) || top+height <= 0) continue;
        pages[n++] = (Placement){page, GRAPHENE_RECT_INIT(
            (gtk_widget_get_width(canvas)-width)*.5+dx,top,width,height)};
    }
    return n;
}

static void snapshot(GtkWidget *widget, GtkSnapshot *snapshot) {
    Placement pages[3];
    int count = placements(pages);
    for (int i = 0; i < count; i++)
        gtk_snapshot_append_scaled_texture(snapshot,pages[i].texture,
            scale < 1 ? GSK_SCALING_FILTER_TRILINEAR : GSK_SCALING_FILTER_LINEAR,&pages[i].bounds);
}

static void gp_image_canvas_class_init(GpCanvasClass *klass) {
    GTK_WIDGET_CLASS(klass)->snapshot = snapshot;
}

static void gp_image_canvas_init(GpCanvas *self) {
    GtkWidget *widget = GTK_WIDGET(self);
    gtk_widget_set_overflow(widget, GTK_OVERFLOW_HIDDEN);
    gtk_widget_set_hexpand(widget, TRUE);
    gtk_widget_set_vexpand(widget, TRUE);
    gtk_accessible_update_property(GTK_ACCESSIBLE(widget), GTK_ACCESSIBLE_PROPERTY_LABEL,
                                   "Image preview", -1);
}

static void drag_begin(GtkGestureDrag *drag, double x, double y, gpointer data) {
    last_x = last_y = 0;
}
static void drag_update(GtkGestureDrag *drag, double x, double y, gpointer data) {
    pan_x += x - last_x; pan_y += y - last_y;
    last_x = x; last_y = y;
    gp_emit(PAN);
}
static gboolean scroll(GtkEventControllerScroll *controller, double x, double y, gpointer data) {
    GdkModifierType state = gtk_event_controller_get_current_event_state(GTK_EVENT_CONTROLLER(controller));
    if (pdf.source && !(state & GDK_CONTROL_MASK)) {
        double unit = gtk_event_controller_scroll_get_unit(controller) == GDK_SCROLL_UNIT_SURFACE
            ? 1. : MAX(64.,gtk_widget_get_height(canvas)*.16);
        pdf_move(y*unit);
    } else if (y != 0) gp_emit(y < 0 ? ZOOM_IN : ZOOM_OUT);
    return TRUE;
}
static void resize(GtkDrawingArea *area, int w, int h, gpointer data) {
    gp_glass_invalidate();
    gp_emit(RESIZE);
}

void gp_canvas_init(void) {
    GtkWidget *parent = gtk_widget_get_parent(W("image_area"));
    canvas = g_object_new(gp_image_canvas_get_type(), NULL);
    gtk_overlay_set_child(GTK_OVERLAY(parent), canvas);
    g_signal_connect(canvas, "resize", G_CALLBACK(resize), NULL);
    GtkGesture *drag = gtk_gesture_drag_new();
    g_signal_connect(drag, "drag-begin", G_CALLBACK(drag_begin), NULL);
    g_signal_connect(drag, "drag-update", G_CALLBACK(drag_update), NULL);
    gtk_widget_add_controller(canvas, GTK_EVENT_CONTROLLER(drag));
    GtkEventController *wheel = gtk_event_controller_scroll_new(
        GTK_EVENT_CONTROLLER_SCROLL_VERTICAL | GTK_EVENT_CONTROLLER_SCROLL_DISCRETE);
    g_signal_connect(wheel, "scroll", G_CALLBACK(scroll), NULL);
    pdf_wheel = wheel;
    gtk_widget_add_controller(canvas, wheel);
    pdf_controls_init(parent);
}

static void release_surface(gpointer data) {
    cairo_surface_destroy(data);
}

void gp_canvas_set(GdkTexture *texture) {
    pdf_reset();
    gtk_event_controller_scroll_set_flags(GTK_EVENT_CONTROLLER_SCROLL(pdf_wheel),
        GTK_EVENT_CONTROLLER_SCROLL_VERTICAL | GTK_EVENT_CONTROLLER_SCROLL_DISCRETE);
    gp_glass_invalidate();
    g_clear_object(&image);
    pan_x = pan_y = scale = dx = dy = 0;
    if (!texture) return;
    // PDF pages and font specimens already own the ARGB32 source used by
    // the lenses. Keep that immutable texture instead of copying every pixel.
    if (g_object_get_data(G_OBJECT(texture), "glimpse-pixels")) {
        image = g_object_ref(texture);
        return;
    }
    int w = gdk_texture_get_width(texture), h = gdk_texture_get_height(texture);
    cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
    if (cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy(surface);
        return;
    }
    int stride = cairo_image_surface_get_stride(surface);
    unsigned char *pixels = cairo_image_surface_get_data(surface);
    gdk_texture_download(texture, pixels, stride);
    cairo_surface_mark_dirty(surface);
    g_autoptr(GBytes) bytes = g_bytes_new_with_free_func(pixels, (gsize)stride * h,
        release_surface, cairo_surface_reference(surface));
    image = gdk_memory_texture_new(w, h, GDK_MEMORY_DEFAULT, bytes, stride);
    g_object_set_data_full(G_OBJECT(image),"glimpse-pixels",surface,release_surface);
}

double gp_metric(int key) {
    switch (key) {
    case 0: return gtk_widget_get_width(canvas);
    case 1: return gtk_widget_get_height(canvas);
    case 2: return image ? gdk_texture_get_width(image) : 0;
    case 3: return image ? gdk_texture_get_height(image) : 0;
    case 4: { double x = pan_x; pan_x = 0; return x; }
    case 5: { double y = pan_y; pan_y = 0; return y; }
    default: return 0;
    }
}

void gp_camera(double zoom, double x, double y) {
    if (!image || (zoom == scale && x == dx && y == dy)) return;
    gboolean initial = scale == 0;
    if (pdf.source && scale > 0) pdf.offset *= zoom/scale;
    scale = zoom; dx = x; dy = y;
    int next = (int)lround(scale * 100);
    if (next != percent) {
        percent = next;
        char label[32];
        g_snprintf(label, sizeof label, "%d %%", percent);
        gtk_label_set_text(GTK_LABEL(g_object_get_data(G_OBJECT(W("zoom_label")), "glimpse-value")), label);
    }
    gtk_widget_queue_draw(canvas);
    if (pdf.source) gp_glass_invalidate();
    else if (!initial) gp_glass_camera_changed();
}

// Sample only the pixels beneath this control, directly from the decoded image.
// This never reads the desktop or recursively samples the overlays themselves.
cairo_surface_t *gp_backdrop(GtkWidget *control, int width, int height, double factor) {
    if (!image || scale <= 0) return NULL;
    graphene_point_t origin;
    if (!gtk_widget_compute_point(control, canvas, &GRAPHENE_POINT_INIT(0, 0), &origin))
        return NULL;
    cairo_surface_t *patch = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height);
    if (cairo_surface_status(patch) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy(patch);
        return NULL;
    }
    cairo_t *cr = cairo_create(patch);
    cairo_set_source_rgb(cr, .035, .035, .035);
    cairo_paint(cr);
    cairo_scale(cr, factor, factor);
    graphene_rect_t sample = GRAPHENE_RECT_INIT(origin.x,origin.y,width/factor,height/factor);
    Placement pages[3];
    int count = placements(pages);
    for (int i = 0; i < count; i++) {
        graphene_rect_t *rect = &pages[i].bounds;
        if (!graphene_rect_intersection(rect,&sample,NULL)) continue;
        GdkTexture *page = pages[i].texture;
        cairo_surface_t *pixels = g_object_get_data(G_OBJECT(page),"glimpse-pixels");
        if (!pixels) {
            pixels = cairo_image_surface_create(CAIRO_FORMAT_ARGB32,
                gdk_texture_get_width(page),gdk_texture_get_height(page));
            if (cairo_surface_status(pixels) != CAIRO_STATUS_SUCCESS) {
                cairo_surface_destroy(pixels);
                continue;
            }
            gdk_texture_download(page,cairo_image_surface_get_data(pixels),cairo_image_surface_get_stride(pixels));
            cairo_surface_mark_dirty(pixels);
            g_object_set_data_full(G_OBJECT(page),"glimpse-pixels",pixels,release_surface);
        }
        cairo_save(cr);
        cairo_translate(cr,rect->origin.x-origin.x,rect->origin.y-origin.y);
        cairo_scale(cr,scale,scale);
        cairo_set_source_surface(cr,pixels,0,0);
        cairo_pattern_set_filter(cairo_get_source(cr),pdf.source && scale < .8 ?
            CAIRO_FILTER_GOOD : CAIRO_FILTER_BILINEAR);
        cairo_paint(cr);
        cairo_restore(cr);
    }
    cairo_destroy(cr);
    cairo_surface_flush(patch);
    return patch;
}
