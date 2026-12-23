#include "../editor.c"
#include <errno.h>
#include <unistd.h>
#include <sys/stat.h>

// Simulate ENOSPC after an actual partial write to a sibling temporary file.
static gboolean full;
extern ssize_t __real_write(int fd, const void *buf, size_t count);
ssize_t __wrap_write(int fd, const void *buf, size_t count) {
    if (!full) return __real_write(fd, buf, count);
    if (count > 1) return __real_write(fd, buf, count - 1);
    errno = ENOSPC;
    return -1;
}

static void check_disk(const char *path, const char *expected) {
    g_autofree char *disk = ge_read(path, NULL);
    g_assert_cmpstr(disk, ==, expected);
}

static void check_buffer(const char *expected) {
    g_autofree char *text = content();
    g_assert_cmpstr(text, ==, expected);
}

static void file_tests(const char *path) {
    g_assert_true(ge_write(path, NULL, "original", NULL));
    g_assert_false(ge_write(path, NULL, "nouveau", NULL));
    g_assert_false(ge_write(path, "autre", "nouveau", NULL));
    g_assert_cmpint(chmod(path, 0444), ==, 0);
    g_assert_false(ge_write(path, "original", "nouveau", NULL));
    check_disk(path, "original");
    g_assert_cmpint(chmod(path, 0750), ==, 0);
    full = TRUE;
    g_autoptr(GError) error = NULL;
    g_assert_false(ge_write(path, "original", "nouveau", &error));
    g_assert_cmpstr(error->message, ==, g_strerror(ENOSPC));
    full = FALSE;
    check_disk(path, "original");
    g_assert_true(ge_write(path, "original", "nouveau", NULL));
    struct stat st;
    g_assert_cmpint(stat(path, &st), ==, 0);
    g_assert_cmpint(st.st_mode & 0777, ==, 0750);
    g_autofree char *alias = g_strconcat(path, ".link", NULL);
    g_assert_cmpint(symlink(path, alias), ==, 0);
    g_assert_false(ge_write(alias, "nouveau", "autre", NULL));
    g_assert_null(ge_read(alias, NULL));
    check_disk(path, "nouveau");
    unlink(alias);
    unlink(path);
}

static int token(const unsigned char *word, size_t n) {
    return n == 2 && !memcmp(word, "fn", 2);
}

static int rubies, clear;
static void shader(unsigned char *dst, size_t len, const unsigned char *src,
                   size_t src_len, guint64 w, guint64 h, int accent) {
    g_assert_nonnull(dst);
    g_assert_cmpuint(len, ==, w * h * 4);
    g_assert_cmpuint(src_len, ==, src ? len : 0);
    if (accent) ++rubies;
    else ++clear;
}

// Inspect the launch request without starting an external application.
static GFile *launched;
void __wrap_gtk_file_launcher_launch(GtkFileLauncher *launcher, GtkWindow *parent,
                                     GCancellable *cancel, GAsyncReadyCallback done, gpointer data) {
    g_assert_true(parent == ed.window);
    g_set_object(&launched, gtk_file_launcher_get_file(launcher));
}

static void test_host(const char *path, gboolean standalone) {
    const char *initial = GE_BOM "fn Été\r\n  Ω";
    g_assert_true(ge_write(path, NULL, initial, NULL));
    GtkWindow *window = GTK_WINDOW(gtk_window_new());
    GtkWidget *scroll = gtk_scrolled_window_new();
    GtkWidget *view = gtk_text_view_new();
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), view);
    GtkWidget *stage = gtk_overlay_new();
    gtk_overlay_set_child(GTK_OVERLAY(stage), scroll);
    gtk_window_set_child(window, stage);
    gtk_window_set_default_size(window, 800, 480);
    ge_token = token;
    ge_shader = shader;
    rubies = clear = 0;
    ge_init(window, GTK_TEXT_VIEW(view), standalone);
    ge_watch_copy(GTK_OVERLAY(stage));
    GtkTextBuffer *buffer = ed.buffer;
    GtkWidget *layer = gtk_button_get_child(GTK_BUTTON(ed.edit));
    g_assert_true(GTK_IS_OVERLAY(layer));
    g_assert_true(gtk_widget_is_ancestor(GTK_WIDGET(ed.edit_label), layer));
    g_autofree char *uri = g_filename_to_uri(path, NULL, NULL);
    if (standalone) {
        char *snapshot = ge_read(path, NULL);
        ge_open_document(path, snapshot);
        g_assert_true(ed.baseline == snapshot);
        check_buffer(plain(initial));
    } else {
        gtk_text_buffer_set_text(buffer, plain(initial), -1);
        ge_attach(uri, FALSE);
    }
    gtk_window_present(window);
    for (int i = 0; i < 2000 && !gtk_widget_get_mapped(GTK_WIDGET(window)); i++) {
        while (g_main_context_iteration(NULL, FALSE)) {}
        g_usleep(1000);
    }
    g_assert_true(gtk_widget_get_mapped(GTK_WIDGET(window)));
    if (!standalone) {
        g_assert_false(gtk_text_view_get_editable(ed.view));
        GtkTextIter start, end;
        gtk_text_buffer_get_bounds(buffer, &start, &end);
        gtk_text_buffer_place_cursor(buffer, &start);
        g_signal_emit_by_name(view, "copy-clipboard");
        g_assert_false(gtk_revealer_get_reveal_child(GTK_REVEALER(ed.toast)));
        gtk_text_buffer_select_range(buffer, &start, &end);
        g_signal_emit_by_name(view, "copy-clipboard");
        g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(ed.message)), ==, "Copied");
        g_assert_true(gtk_revealer_get_reveal_child(GTK_REVEALER(ed.toast)));
        dismiss_toast(NULL);
        gtk_text_buffer_place_cursor(buffer, &start);
        g_assert_cmpint(ge_key(GDK_KEY_space, 0), ==, -1);
        g_assert_true(ge_key(GDK_KEY_e, GDK_CONTROL_MASK));
    }
    g_assert_true(layer == gtk_button_get_child(GTK_BUTTON(ed.edit)));
    g_assert_cmpstr(gtk_label_get_text(ed.edit_label), ==, "Preview");
    while (ed.idle) g_main_context_iteration(NULL, TRUE);
    check_disk(path, initial);
    GtkTextIter a, b;
    gtk_text_buffer_get_start_iter(buffer, &a);
    g_assert_true(gtk_text_iter_has_tag(&a, ed.styles[1]));
    g_assert_cmpint(ge_key(GDK_KEY_space, 0), ==, FALSE);
    g_assert_cmpint(ge_key(GDK_KEY_Left, 0), ==, FALSE);
    g_assert_false(gtk_widget_is_ancestor(ed.toolbar, view));
    g_assert_true(gtk_widget_grab_focus(gtk_widget_get_first_child(ed.actions)));
    gtk_text_buffer_get_end_iter(buffer, &b);
    gtk_text_buffer_place_cursor(buffer, &b);
    g_assert_true(ge_key(GDK_KEY_space, 0));
    check_buffer("fn Été\r\n  Ω ");
    undo();
    check_buffer(plain(initial));
    search();
    g_assert_false(ge_key(GDK_KEY_space, 0));
    gtk_editable_set_text(GTK_EDITABLE(ed.query), "Été");
    gtk_editable_set_text(GTK_EDITABLE(ed.replacement), "🌇");
    find_next();
    g_assert_true(gtk_text_buffer_get_selection_bounds(buffer, &a, &b));
    GdkClipboard *clipboard = gtk_widget_get_clipboard(view);
    g_assert_false(gtk_revealer_get_reveal_child(GTK_REVEALER(ed.toast)));
    gtk_text_buffer_copy_clipboard(buffer, clipboard);
    g_assert_true(gtk_revealer_get_reveal_child(GTK_REVEALER(ed.toast)));
    g_assert_cmpstr(gtk_label_get_text(GTK_LABEL(ed.message)), ==, "Copied");
    g_assert_false(gtk_widget_get_visible(ed.open_saved));
    replace();
    check_buffer("fn 🌇\r\n  Ω");
    undo();
    check_buffer(plain(initial));
    redo();
    check_buffer("fn 🌇\r\n  Ω");
    gtk_text_buffer_get_end_iter(buffer, &b);
    gtk_text_buffer_place_cursor(buffer, &b);
    newline();
    gtk_text_buffer_paste_clipboard(buffer, clipboard, NULL, TRUE);
    // Resting controls share the capsule. Exercise neutral and accent hover.
    for (GtkWidget *btn = gtk_widget_get_first_child(ed.actions); btn; btn = gtk_widget_get_next_sibling(btn)) {
        GtkWidget *layer = gtk_button_get_child(GTK_BUTTON(btn));
        GtkWidget *area = gtk_overlay_get_child(GTK_OVERLAY(layer));
        g_assert_true(gtk_widget_has_css_class(area, "lg-nested"));
        gtk_widget_set_state_flags(btn, GTK_STATE_FLAG_PRELIGHT, FALSE);
    }
    for (int i = 0; i < 60; i++) {
        while (g_main_context_iteration(NULL, FALSE)) {}
        g_usleep(1000);
    }
    g_assert_cmpint(rubies, >, 0);
    g_assert_cmpint(clear, >=, 4);
    for (GtkWidget *btn = gtk_widget_get_first_child(ed.actions); btn; btn = gtk_widget_get_next_sibling(btn))
        gtk_widget_unset_state_flags(btn, GTK_STATE_FLAG_PRELIGHT);
    g_assert_true(ge_key(GDK_KEY_Escape, 0));
    check_buffer("fn 🌇\r\n  Ω\r\n  Été");
    g_assert_true(ge_key(GDK_KEY_s, GDK_CONTROL_MASK));
    check_disk(path, GE_BOM "fn 🌇\r\n  Ω\r\n  Été");
    g_assert_true(gtk_revealer_get_reveal_child(GTK_REVEALER(ed.toast)));
    g_assert_cmpstr(g_file_peek_path(ed.saved), ==, path);
    g_assert_true(ge_guard());
    g_assert_cmpint(gtk_widget_get_width(ed.toolbar), >, 0);
    g_assert_cmpint(gtk_widget_get_width(ed.numbers), >, 0);
    g_autofree char *copy = g_strconcat(path, ".txt", NULL);
    insert(ed.eol);
    g_assert_true(save_to(copy, NULL));
    check_disk(copy, GE_BOM "fn 🌇\r\n  Ω\r\n  Été\r\n");
    check_disk(path, GE_BOM "fn 🌇\r\n  Ω\r\n  Été");
    g_assert_cmpstr(g_file_peek_path(ed.saved), ==, copy);
    g_assert_true(gtk_widget_get_visible(ed.open_saved));
    g_signal_emit_by_name(ed.open_saved, "clicked");
    g_assert_cmpstr(g_file_peek_path(launched), ==, copy);
    g_clear_object(&launched);
    g_assert_false(gtk_revealer_get_reveal_child(GTK_REVEALER(ed.toast)));
    g_assert_cmpuint(ed.toast_timeout, ==, 0);
    unlink(copy);
    if (!standalone) {
        ge_key(GDK_KEY_Escape, 0);
        g_assert_true(layer == gtk_button_get_child(GTK_BUTTON(ed.edit)));
        g_assert_cmpstr(gtk_label_get_text(ed.edit_label), ==, "Edit  Ctrl+E");
        check_buffer("fn 🌇\r\n  Ω\r\n  Été");
        g_assert_cmpstr(ed.path, ==, path);
        g_assert_cmpint(ge_key(GDK_KEY_Left, 0), ==, -1);
    }
    ge_reset();
    g_assert_null(ed.saved);
    g_assert_cmpuint(ed.toast_timeout, ==, 0);
    ge_attach(uri, TRUE);
    g_assert_cmpint(ge_key(GDK_KEY_e, GDK_CONTROL_MASK), ==, -1);
    ge_shutdown();
    gtk_window_destroy(window);
    unlink(path);
}

int main(int argc, char **argv) {
    g_assert_cmpint(argc, ==, 2);
    file_tests(argv[1]);
    gtk_init();
    test_host(argv[1], FALSE);
    test_host(argv[1], TRUE);
    g_print("editor OK\n");
    return 0;
}
