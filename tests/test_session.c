#include "session.h"
#include "app-manager.h"
#include <glib/gstdio.h>

static char *tmp;

static GKeyFile *kf_from(const char *txt)
{
    GKeyFile *kf = g_key_file_new();
    g_assert_true(g_key_file_load_from_data(kf, txt, -1, G_KEY_FILE_NONE, NULL));
    return kf;
}

static void test_autostart(void)
{
    GKeyFile *k;
    k = kf_from("[Desktop Entry]\nType=Application\nExec=x\n");
    g_assert_true(nema_autostart_entry_enabled(k, "Nema")); g_key_file_free(k);
    k = kf_from("[Desktop Entry]\nType=Application\nExec=x\nHidden=true\n");
    g_assert_false(nema_autostart_entry_enabled(k, "Nema")); g_key_file_free(k);
    k = kf_from("[Desktop Entry]\nType=Application\nExec=x\nOnlyShowIn=GNOME;KDE;\n");
    g_assert_false(nema_autostart_entry_enabled(k, "Nema"));
    g_assert_true(nema_autostart_entry_enabled(k, "ubuntu:GNOME")); g_key_file_free(k);
    k = kf_from("[Desktop Entry]\nType=Application\nExec=x\nNotShowIn=Nema;\n");
    g_assert_false(nema_autostart_entry_enabled(k, "Nema")); g_key_file_free(k);
    k = kf_from("[Desktop Entry]\nType=Application\nExec=x\nTryExec=no-such-program-nema\n");
    g_assert_false(nema_autostart_entry_enabled(k, "Nema")); g_key_file_free(k);
    k = kf_from("[Desktop Entry]\nType=Application\nExec=x\nX-GNOME-Autostart-enabled=false\n");
    g_assert_false(nema_autostart_entry_enabled(k, "Nema")); g_key_file_free(k);
    k = kf_from("[Desktop Entry]\nType=Link\n");
    g_assert_false(nema_autostart_entry_enabled(k, "Nema")); g_key_file_free(k);
}

static void test_exec(void)
{
    char **a = nema_exec_to_argv("firefox %u --new-window", NULL);
    g_assert_cmpstr(a[0], ==, "firefox");
    g_assert_cmpstr(a[1], ==, "--new-window");
    g_assert_null(a[2]);
    g_strfreev(a);
    a = nema_exec_to_argv("sh -c 'echo 100%% %f'", NULL);
    g_assert_cmpstr(a[2], ==, "echo 100% ");
    g_strfreev(a);
    GError *e = NULL;
    g_assert_null(nema_exec_to_argv("broken 'quote", &e));
    g_clear_error(&e);
}

static void test_config(void)
{
    char *dir = g_build_filename(tmp, "config", "nema-session", NULL);
    g_mkdir_with_parents(dir, 0700);
    char *f = g_build_filename(dir, "nema-session.conf", NULL);
    g_file_set_contents(f, "[Session]\nRestoreState=false\nCloseTimeout=7\nLockTimeout=120\n"
                           "Exec=my-wm --flag\nDesktopNames=Nema\nIgnoreWindows=conky; Plank ;\n"
                           "RestoreExclude=slack;\nWindowHelper=/usr/bin/my-helper\nIdleRespectInhibit=false\n", -1, NULL);
    NemaConfig c;
    nema_config_load(&c);
    g_assert_false(c.restore_state);
    g_assert_true(c.lock_on_suspend);              /* default kept */
    g_assert_cmpint(c.close_timeout, ==, 7);
    g_assert_cmpint(c.lock_timeout, ==, 120);
    g_assert_cmpstr(c.exec, ==, "my-wm --flag");
    g_assert_cmpstr(c.ignore_windows[0], ==, "conky");
    g_assert_cmpstr(c.ignore_windows[1], ==, "Plank");       /* whitespace trimmed */
    g_assert_cmpstr(c.restore_exclude[0], ==, "slack");
    g_assert_cmpstr(c.window_helper, ==, "/usr/bin/my-helper");
    g_assert_false(c.idle_respect_inhibit);
    nema_config_clear(&c);
    g_free(f); g_free(dir);
}

static void test_state_roundtrip(void)
{
    GPtrArray *apps = g_ptr_array_new_with_free_func(nema_app_free);
    NemaApp *a = g_new0(NemaApp, 1);
    a->pid = 4242; a->ppid = 1; a->comm = g_strdup("true"); a->gui = TRUE;
    a->argv = g_strsplit("true --some arg", " ", -1);
    g_ptr_array_add(apps, a);
    NemaApp *child = g_new0(NemaApp, 1);        /* child of a saved app: not saved separately */
    child->pid = 4243; child->ppid = 4242; child->comm = g_strdup("true"); child->gui = TRUE;
    child->argv = g_strsplit("true --child", " ", -1);
    g_ptr_array_add(apps, child);
    NemaApp *bg = g_new0(NemaApp, 1);           /* not a GUI app: not saved */
    bg->pid = 4244; bg->ppid = 1; bg->comm = g_strdup("daemonx"); bg->argv = g_strsplit("daemonx", " ", -1);
    g_ptr_array_add(apps, bg);

    GError *e = NULL;
    g_assert_true(nema_state_save(NULL, apps, &e));
    char *p = nema_state_path();
    g_assert_true(g_file_test(p, G_FILE_TEST_EXISTS));
    char *txt = NULL;
    g_file_get_contents(p, &txt, NULL, NULL);
    g_assert_nonnull(strstr(txt, "--some"));
    g_assert_null(strstr(txt, "--child"));
    g_assert_null(strstr(txt, "daemonx"));
    g_free(txt);

    g_assert_cmpint(nema_state_restore(NULL), ==, 1);
    g_assert_false(g_file_test(p, G_FILE_TEST_EXISTS));   /* restored once only */
    g_free(p);
    g_ptr_array_unref(apps);
}

static void test_restore_exclude(void)
{
    NemaCtx ctx;
    memset(&ctx, 0, sizeof ctx);
    nema_config_defaults(&ctx.cfg);
    ctx.cfg.restore_exclude = g_strsplit("slack;secret-tool", ";", -1);
    GPtrArray *apps = g_ptr_array_new_with_free_func(nema_app_free);
    const char *names[] = { "slack", "secret-tool", "keepme" };
    for (int i = 0; i < 3; i++) {
        NemaApp *a = g_new0(NemaApp, 1);
        a->pid = 5000 + i; a->ppid = 1; a->comm = g_strdup(names[i]); a->gui = TRUE;
        a->argv = g_new0(char *, 2);
        a->argv[0] = g_strdup_printf("/usr/bin/%s", names[i]);
        g_ptr_array_add(apps, a);
    }
    g_assert_true(nema_state_save(&ctx, apps, NULL));
    char *p = nema_state_path(), *txt = NULL;
    g_file_get_contents(p, &txt, NULL, NULL);
    g_assert_nonnull(strstr(txt, "keepme"));
    g_assert_null(strstr(txt, "slack"));
    g_assert_null(strstr(txt, "secret-tool"));
    g_free(txt); unlink(p); g_free(p);
    g_ptr_array_unref(apps);
    nema_config_clear(&ctx.cfg);
}

static void test_hooks(void)
{
    char *sys = g_build_filename(tmp, "etc", NULL);
    char *hd = g_build_filename(sys, "nema-session", "logout.d", NULL);
    g_mkdir_with_parents(hd, 0700);
    char *out = g_build_filename(tmp, "hook.out", NULL);
    char *script = g_build_filename(hd, "10-test", NULL);
    char *body = g_strdup_printf("#!/bin/sh\necho \"$1 $NEMA_SESSION_ID\" >> %s\n", out);
    g_file_set_contents(script, body, -1, NULL);
    g_chmod(script, 0755);
    char *skipped = g_build_filename(hd, "20-not-executable", NULL);
    g_file_set_contents(skipped, "#!/bin/sh\necho bad >> /dev/null\n", -1, NULL);
    g_setenv("NEMA_SYSCONFDIR", sys, TRUE);

    NemaCtx ctx;
    memset(&ctx, 0, sizeof ctx);
    nema_config_defaults(&ctx.cfg);
    ctx.session_id = g_strdup("77");
    nema_run_hooks(&ctx, "logout");
    char *txt = NULL;
    g_file_get_contents(out, &txt, NULL, NULL);
    g_assert_cmpstr(txt, ==, "logout 77\n");
    g_free(txt); g_free(ctx.session_id);
    g_free(sys); g_free(hd); g_free(out); g_free(script); g_free(body); g_free(skipped);
}

int main(int argc, char **argv)
{
    tmp = g_dir_make_tmp("nema-test-XXXXXX", NULL);
    char *cfg = g_build_filename(tmp, "config", NULL);
    char *st = g_build_filename(tmp, "state", NULL);
    g_setenv("XDG_CONFIG_HOME", cfg, TRUE);
    g_setenv("XDG_STATE_HOME", st, TRUE);
    g_setenv("NEMA_SYSCONFDIR", tmp, TRUE);   /* empty: no system config */
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/session/autostart", test_autostart);
    g_test_add_func("/session/exec", test_exec);
    g_test_add_func("/session/config", test_config);
    g_test_add_func("/session/state", test_state_roundtrip);
    g_test_add_func("/session/restore-exclude", test_restore_exclude);
    g_test_add_func("/session/hooks", test_hooks);
    int rc = g_test_run();
    g_free(cfg); g_free(st); g_free(tmp);
    return rc;
}
