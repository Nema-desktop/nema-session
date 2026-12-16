#include "app-manager.h"
#include <signal.h>
#include <sys/wait.h>

static void test_env(void)
{
    const char env[] = "HOME=/home/a\0XDG_SESSION_ID=2\0DISPLAY=:0\0";
    gsize n = sizeof env - 1;
    g_assert_true(nema_env_has(env, n, "XDG_SESSION_ID", "2"));
    g_assert_false(nema_env_has(env, n, "XDG_SESSION_ID", "21"));
    g_assert_true(nema_env_has(env, n, "DISPLAY", NULL));
    g_assert_false(nema_env_has(env, n, "WAYLAND_DISPLAY", NULL));
    g_assert_false(nema_env_has(env, n, "DISPLA", NULL));
}

static void test_cgroup(void)
{
    g_assert_true(nema_cgroup_has_session("0::/user.slice/user-1000.slice/session-2.scope\n", "2"));
    g_assert_false(nema_cgroup_has_session("0::/user.slice/user-1000.slice/session-21.scope\n", "2"));
    g_assert_true(nema_cgroup_has_session("0::/user.slice/user-1000.slice/session-c1.scope/x\n", "c1"));
    g_assert_false(nema_cgroup_has_session("0::/user.slice/user-1000.slice/user@1000.service/app.slice\n", "2"));
    g_assert_false(nema_cgroup_has_session(NULL, "2"));
}

static void test_stat(void)
{
    pid_t pp = 0;
    g_assert_true(nema_parse_stat_ppid("123 (my (weird) app) S 45 123 123 0 -1", &pp));
    g_assert_cmpint(pp, ==, 45);
    g_assert_false(nema_parse_stat_ppid("garbage", &pp));
}

static void test_protected(void)
{
    g_assert_true(nema_comm_protected("Xorg"));
    g_assert_true(nema_comm_protected("sway"));
    g_assert_true(nema_comm_protected("nema-session"));
    g_assert_false(nema_comm_protected("firefox"));
}

/* real discovery: a child that carries our fake session id is found and can be
 * asked to terminate with SIGTERM (never SIGKILL) */
static void test_discovery_and_term(void)
{
    char *argv[] = { "sleep", "30", NULL };
    char *envp[] = { "XDG_SESSION_ID=nematest", "DISPLAY=:99", "PATH=/usr/bin:/bin", NULL };
    GPid pid;
    g_assert_true(g_spawn_async(NULL, argv, envp, G_SPAWN_SEARCH_PATH | G_SPAWN_DO_NOT_REAP_CHILD,
                                NULL, NULL, &pid, NULL));
    g_usleep(200 * 1000);

    GPtrArray *apps = nema_apps_list("nematest");
    gboolean found = FALSE;
    for (guint i = 0; i < apps->len; i++) {
        NemaApp *a = g_ptr_array_index(apps, i);
        if (a->pid == pid) {
            found = TRUE;
            g_assert_true(a->gui);
            g_assert_cmpstr(a->comm, ==, "sleep");
            g_assert_cmpstr(a->argv[1], ==, "30");
        }
    }
    g_assert_true(found);
    g_assert_cmpint(nema_apps_alive(apps), >=, 1);
    g_assert_cmpint(nema_apps_signal(apps, SIGTERM), >=, 1);

    int st;
    waitpid(pid, &st, 0);                /* reap so it is not a zombie */
    g_assert_true(WIFSIGNALED(st) && WTERMSIG(st) == SIGTERM);
    g_ptr_array_unref(apps);

    /* a different session id must not match */
    GPtrArray *other = nema_apps_list("someone-else");
    for (guint i = 0; i < other->len; i++)
        g_assert_cmpint(((NemaApp *)g_ptr_array_index(other, i))->pid, !=, pid);
    g_ptr_array_unref(other);
    g_spawn_close_pid(pid);
}

int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/apps/env", test_env);
    g_test_add_func("/apps/cgroup", test_cgroup);
    g_test_add_func("/apps/stat", test_stat);
    g_test_add_func("/apps/protected", test_protected);
    g_test_add_func("/apps/discovery-and-term", test_discovery_and_term);
    return g_test_run();
}
