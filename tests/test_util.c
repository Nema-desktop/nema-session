#include "nema.h"

static void test_run_status(void)
{
    char *t[] = { "true", NULL }, *f[] = { "false", NULL };
    int st = -1;
    g_assert_true(nema_run(t, 2000, NULL, &st, NULL));
    g_assert_cmpint(st, ==, 0);
    g_assert_true(nema_run(f, 2000, NULL, &st, NULL));
    g_assert_cmpint(st, ==, 1);
    GError *e = NULL;
    g_assert_false(nema_run_ok(f, 2000, &e));
    g_clear_error(&e);
}

static void test_capture(void)
{
    char *argv[] = { "echo", "hello", NULL };
    char *out = NULL;
    int st = -1;
    g_assert_true(nema_run(argv, 2000, &out, &st, NULL));
    g_assert_cmpstr(out, ==, "hello\n");
    g_free(out);
}

static void test_missing_program(void)
{
    char *argv[] = { "definitely-not-a-program-nema", NULL };
    GError *e = NULL;
    g_assert_false(nema_run(argv, 2000, NULL, NULL, &e));
    g_assert_nonnull(e);
    g_clear_error(&e);
}

/* a hung helper is stopped, together with the processes it started */
static void test_timeout_kills_group(void)
{
    char *argv[] = { "sh", "-c", "sleep 30 & wait", NULL };
    GError *e = NULL;
    gint64 t0 = g_get_monotonic_time();
    g_assert_false(nema_run(argv, 300, NULL, NULL, &e));
    g_assert_true(g_error_matches(e, NEMA_ERROR, NEMA_ERROR_TIMEOUT));
    g_assert_cmpint(g_get_monotonic_time() - t0, <, 3 * G_USEC_PER_SEC);
    g_clear_error(&e);
}

static void test_dry_run(void)
{
    char *argv[] = { "false", NULL };
    nema_opts.dry_run = TRUE;
    g_assert_true(nema_run_effect(argv, 1000, NULL));   /* not executed */
    nema_opts.dry_run = FALSE;
}

static void test_detached(void)
{
    GError *e = NULL;
    char *ok[] = { "true", NULL }, *bad[] = { "false", NULL };
    g_assert_true(nema_spawn_detached(ok, 1000, &e));
    g_assert_false(nema_spawn_detached(bad, 1000, &e));
    g_clear_error(&e);
}

static void test_exit_codes(void)
{
    GError *b = g_error_new_literal(NEMA_ERROR, NEMA_ERROR_BLOCKED, "x");
    GError *d = g_error_new_literal(NEMA_ERROR, NEMA_ERROR_DENIED, "x");
    GError *f = g_error_new_literal(NEMA_ERROR, NEMA_ERROR_FAILED, "x");
    g_assert_cmpint(nema_exit_code_for_error(b), ==, NEMA_EXIT_BLOCKED);
    g_assert_cmpint(nema_exit_code_for_error(d), ==, NEMA_EXIT_DENIED);
    g_assert_cmpint(nema_exit_code_for_error(f), ==, NEMA_EXIT_FAILED);
    g_assert_cmpint(nema_exit_code_for_error(NULL), ==, NEMA_EXIT_OK);
    g_error_free(b); g_error_free(d); g_error_free(f);
}

int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/util/status", test_run_status);
    g_test_add_func("/util/capture", test_capture);
    g_test_add_func("/util/missing", test_missing_program);
    g_test_add_func("/util/timeout-group", test_timeout_kills_group);
    g_test_add_func("/util/dry-run", test_dry_run);
    g_test_add_func("/util/detached", test_detached);
    g_test_add_func("/util/exit-codes", test_exit_codes);
    return g_test_run();
}
