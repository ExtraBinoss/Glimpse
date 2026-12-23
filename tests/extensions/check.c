#include "host.h"
#include <string.h>
#include <errno.h>
#include <seccomp.h>

static gpointer stop(gpointer arg)
{
    g_usleep(50000);
    g_cancellable_cancel(arg);
    return NULL;
}

int main(int argc, char **argv)
{
    g_assert_cmpint(argc, ==, 4);
    g_autoptr(GCancellable) token = g_cancellable_new();
    gboolean blocked = !strcmp(argv[3], "blocked");
    if (blocked) {
        scmp_filter_ctx filter = seccomp_init(SCMP_ACT_ALLOW);
        g_assert_nonnull(filter);
        g_assert_cmpint(seccomp_rule_add(filter, SCMP_ACT_ERRNO(EPERM), SCMP_SYS(unshare), 0), ==, 0);
        g_assert_cmpint(seccomp_load(filter), ==, 0);
        seccomp_release(filter);
    }
    gboolean cancel = !strcmp(argv[3], "cancel");
    GThread *thread = cancel ? g_thread_new("cancel", stop, token) : NULL;
    gint64 begin = g_get_monotonic_time();
    g_autofree char *value = gp_extension_preview(argv[1], argv[2], token);
    gint64 elapsed = g_get_monotonic_time() - begin;
    if (thread)
        g_thread_join(thread);
    if (blocked || !strcmp(argv[3], "fallback") || cancel || !strcmp(argv[3], "timeout"))
        g_assert_null(value);
    else {
        g_assert_nonnull(value);
        g_assert_nonnull(strstr(value, argv[3]));
    }
    if (cancel)
        g_assert_cmpint(elapsed, <, 500000);
    if (!strcmp(argv[3], "timeout"))
        g_assert_cmpint(elapsed, >=, 750000);
    g_assert_cmpint(elapsed, <, 2000000);
    return 0;
}
