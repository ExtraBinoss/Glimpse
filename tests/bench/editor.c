/* Test-only observer for the unmodified standalone editor. Load in that
 * process alone. after-paint measures GTK submission, not display scanout. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <gtk/gtk.h>

static void painted(GdkFrameClock *clock, GtkWindow *window)
{
    (void)clock;
    static enum { START, HOME, END, TYPED, SAVED, DONE } step;
    static int chars;
    gint64 stamp = g_get_monotonic_time();
    GtkWidget *focus = gtk_window_get_focus(window);
    if (!GTK_IS_TEXT_VIEW(focus) || !gtk_widget_get_mapped(focus) || step == DONE)
        return;

    GtkTextView *view = GTK_TEXT_VIEW(focus);
    GtkTextBuffer *buffer = gtk_text_view_get_buffer(view);
    if (gtk_text_buffer_get_line_count(buffer) != 10000)
        return;
    if (step == START) {
        chars = gtk_text_buffer_get_char_count(buffer);
    } else {
        GtkTextIter cursor;
        GdkRectangle pos, visible;
        gtk_text_buffer_get_iter_at_mark(buffer, &cursor, gtk_text_buffer_get_insert(buffer));
        if (step == HOME ? !gtk_text_iter_is_start(&cursor) : !gtk_text_iter_is_end(&cursor))
            return;
        gtk_text_view_get_iter_location(view, &cursor, &pos);
        gtk_text_view_get_visible_rect(view, &visible);
        if (pos.y < visible.y || pos.y + pos.height > visible.y + visible.height)
            return;
        if (step >= TYPED && (gtk_text_buffer_get_char_count(buffer) != chars + 1 ||
                             gtk_text_buffer_get_modified(buffer) != (step == TYPED)))
            return;
    }
    const char *names[] = {"first", "home", "end", "typed", "saved"};
    g_printerr("paint %s %" G_GINT64_FORMAT "\n", names[step++], stamp);
}

void gtk_window_present(GtkWindow *window)
{
    void (*present)(GtkWindow *) = dlsym(RTLD_NEXT, "gtk_window_present");
    present(window);
    GdkFrameClock *clock = gtk_widget_get_frame_clock(GTK_WIDGET(window));
    g_signal_connect_object(clock, "after-paint", G_CALLBACK(painted), window, 0);
}
