#include "../image.c"
#include "../../window/glass.c"

GtkWindow *window;
GtkBuilder *builder;
static guint draws;
void gp_emit(enum Action action) {}

/* Identity shader isolates the alignment and freshness of the backdrop. */
static void sample(unsigned char *dst, size_t len, const unsigned char *src,
                   size_t src_len, guint64 width, guint64 height, int red) {
    if (src) {
        g_assert_cmpuint(src_len, ==, len);
        memcpy(dst, src, len);
        ++draws;
    }
}

static void spin(gint64 delay) {
    gint64 until = g_get_monotonic_time() + delay;
    while (g_get_monotonic_time() < until) {
        g_main_context_iteration(NULL, FALSE);
        g_usleep(1000);
    }
}

static void check_pixels(guint32 expected) {
    GtkWidget *control = W("title_glass_lens");
    cairo_surface_t *patch = lg_surface_data(control)->image;
    g_assert_nonnull(patch);
    int w = cairo_image_surface_get_width(patch), h = cairo_image_surface_get_height(patch);
    g_assert_cmpint(w, ==, gtk_widget_get_width(control) * gtk_widget_get_scale_factor(control));
    const guint32 *pixels = (const guint32 *)cairo_image_surface_get_data(patch);
    g_assert_cmphex(pixels[(h/2)*w+w/2], ==, expected);

    // Check the actual texture node separately from the lens.
    GtkSnapshot *snap = gtk_snapshot_new();
    GTK_WIDGET_GET_CLASS(canvas)->snapshot(canvas, snap);
    GskRenderNode *node = gtk_snapshot_free_to_node(snap);
    g_assert_nonnull(node);
    graphene_rect_t sample = GRAPHENE_RECT_INIT(gtk_widget_get_width(canvas)/2,
                                               gtk_widget_get_height(canvas)/2, 1, 1);
    GskRenderer *renderer = gtk_native_get_renderer(GTK_NATIVE(window));
    GdkTexture *pixel = gsk_renderer_render_texture(renderer, node, &sample);
    guint32 rgba = 0;
    gdk_texture_download(pixel, (guchar *)&rgba, 4);
    g_assert_cmphex(rgba, ==, expected);
    g_object_unref(pixel);
    gsk_render_node_unref(node);
}

static GdkTexture *fake_page(GObject *document, int index, GCancellable *cancel) {
    g_assert_cmpint(index,>=,0);
    g_assert_cmpint(index,<,3);
    if (!index) return g_object_ref(GDK_TEXTURE(document));
    guint32 *pixels = g_new(guint32,1920*1080);
    for (int i=0;i<1920*1080;i++) pixels[i] = index == 1 ? 0xffffffff : 0xff00ff00;
    g_autoptr(GBytes) bytes = g_bytes_new_take(pixels,1920*1080*4);
    return gdk_memory_texture_new(1920,1080,GDK_MEMORY_DEFAULT,bytes,1920*4);
}

static void check_lens(const char *id,guint32 expected) {
    GtkWidget *control = W(id);
    LgSurface *s = lg_surface_data(control);
    g_assert_false(s->interactive);
    g_assert_nonnull(s->image);
    int w = cairo_image_surface_get_width(s->image), h = cairo_image_surface_get_height(s->image);
    guint32 *pixels = (guint32 *)cairo_image_surface_get_data(s->image);
    g_assert_cmphex(pixels[(h/2)*w+w/2],==,expected);
    g_assert_cmpint(s->light,==,(expected == 0xffffffff || expected == 0xff00ff00));
}

static void check_pdf(void) {
    GpResult source = {.pages=3,.pdf=G_OBJECT(g_object_ref(image)),.render_page=fake_page};
    gp_canvas_pdf(&source);
    spin(180000);
    g_assert_nonnull(pdf.after);
    pdf_move(600);
    g_assert_cmpint(pdf.index,==,1);
    spin(180000);
    g_assert_nonnull(pdf.after);
    g_assert_nonnull(pdf.before);
    // Previous page at the top, active page at the bottom.
    check_lens("title_glass_lens",0xffff0000);
    check_lens("zoom_controls_lens",0xffffffff);
    pdf_move(494);
    spin(100000);
    check_lens("title_glass_lens",0xffffffff);
    pdf_move(470);
    spin(100000);
    check_lens("zoom_controls_lens",0xff00ff00);
    g_assert_true(gp_pdf_step(1));
    g_assert_cmpint(pdf.index,==,2);
    g_assert_null(pdf.after);
    g_assert_true(gp_pdf_step(-1));
    g_assert_cmpint(pdf.index,==,1);
    g_assert_true(gp_pdf_step(-1));
    spin(180000);
    g_assert_cmpint(pdf.index,==,0);
    g_assert_null(pdf.before);
    gtk_editable_set_text(GTK_EDITABLE(pager.entry),"3");
    g_signal_emit_by_name(pager.entry,"activate");
    spin(200000);
    g_assert_cmpint(pdf.index,==,2);
    gtk_adjustment_set_value(pager.adjustment,0);
    spin(200000);
    g_assert_cmpint(pdf.index,==,0);
    g_signal_emit_by_name(pager.next,"clicked");
    spin(120000);
    g_assert_cmpint(pdf.index,==,1);
    gp_canvas_set(NULL);
    g_object_unref(source.pdf);
    spin(50000);
    g_assert_false(gp_pdf_step(1));
    g_assert_null(pdf.busy);
    g_assert_null(pdf.after);
}

// Feed both paths identical page bytes. The untagged texture takes the
// original download + allocation path. No rasterization or frame is timed.
static void check_handoff(void) {
    const int w = 1190, h = 1684, stride = w*4;
    cairo_surface_t *pixels = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
    guint32 *data = (guint32 *)cairo_image_surface_get_data(pixels);
    for (int i = 0; i < w*h; i++) data[i] = 0xff000000 | i;
    cairo_surface_mark_dirty(pixels);
    g_autoptr(GBytes) bytes = g_bytes_new_with_free_func(data, (gsize)stride*h,
        release_surface, cairo_surface_reference(pixels));
    g_autoptr(GdkTexture) raw = gdk_memory_texture_new(w, h, GDK_MEMORY_DEFAULT, bytes, stride);
    g_autoptr(GdkTexture) page = gdk_memory_texture_new(w, h, GDK_MEMORY_DEFAULT, bytes, stride);
    g_object_set_data_full(G_OBJECT(page), "glimpse-pixels", pixels, release_surface);
    for (int i = 0; i < 22; i++) {
        gint64 elapsed[2];
        for (int j = 0; j < 2; j++) {
            int reuse = (i+j)%2;
            gp_canvas_set(NULL);
            gint64 start = g_get_monotonic_time();
            gp_canvas_set(reuse ? page : raw);
            elapsed[reuse] = g_get_monotonic_time() - start;
            g_assert_true(reuse ? image == page : image != raw);
            cairo_surface_t *out = g_object_get_data(G_OBJECT(image), "glimpse-pixels");
            g_assert_nonnull(out);
            g_assert_cmpmem(data, stride*h, cairo_image_surface_get_data(out), stride*h);
        }
        if (i >= 2 && g_getenv("GLIMPSE_BENCH_HANDOFF"))
            g_print("handoff_us %" G_GINT64_FORMAT " %" G_GINT64_FORMAT "\n",elapsed[0],elapsed[1]);
    }
    gp_canvas_set(NULL);
}

int main(void) {
    gtk_init();
    builder = gtk_builder_new_from_file("packages/design/window.ui");
    window = GTK_WINDOW(W("window"));
    gp_shader = sample;
    gp_glass_init();
    gp_canvas_init();
    gtk_stack_set_visible_child_name(GTK_STACK(W("stack")), "image");
    gtk_label_set_text(GTK_LABEL(W("title_label")), "Backdrop alignment");
    gtk_window_present(window);
    spin(350000);

    check_handoff();
    const int w = 1920, h = 1080;
    guint32 *pixels = g_new(guint32, w*h);
    for (int i = 0; i < w*h; ++i)
        pixels[i] = i%w < w/2 ? 0xffff0000 : 0xff0000ff;
    GBytes *bytes = g_bytes_new_take(pixels, w*h*4);
    GdkTexture *source = gdk_memory_texture_new(w, h, GDK_MEMORY_DEFAULT, bytes, w*4);
    g_bytes_unref(bytes);
    gp_canvas_set(source);
    g_object_unref(source);
    gp_camera(1., 180., 0.);
    spin(250000);
    check_pixels(0xffff0000);
    gboolean saw_interactive = FALSE;
    for (int i = 0; i < 30; ++i) {
        gp_camera(1. + i/30., 180. - 13.*i, 0.);
        spin(8000);
        saw_interactive |= lg_surface_data(W("title_glass_lens"))->interactive;
    }
    g_assert_true(saw_interactive);
    spin(300000);
    g_assert_false(lg_surface_data(W("title_glass_lens"))->interactive);
    g_assert_cmpuint(tick, ==, 0);
    check_pixels(0xff0000ff);
    guint idle = draws;
    spin(150000);
    g_assert_cmpuint(draws, ==, idle);
    gp_camera(1., 0., 0.);
    guint scheduled = tick;
    g_assert_cmpuint(scheduled, !=, 0);
    gp_camera(1., 30., 30.);
    g_assert_cmpuint(tick, ==, scheduled);
    check_pdf();
    g_assert_cmpuint(tick, ==, 0);
    spin(50000);
    g_assert_null(image);
    gtk_window_destroy(window);
    g_object_unref(builder);
    g_print("Texture, backdrop and idle checks OK\n");
}
