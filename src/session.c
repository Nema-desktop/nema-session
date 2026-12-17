/* session.c - session identity, hooks, saved state, session start */
#define _GNU_SOURCE
#include "session.h"
#include "app-manager.h"
#include "dbus.h"

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

/* ------------------------------------------------------------------ */
/* context                                                              */
/* ------------------------------------------------------------------ */

static void refine_session_type(NemaCtx *ctx)
{
    if (ctx->de.type != NEMA_STYPE_UNKNOWN || ctx->backend != &nema_backend_logind ||
        !ctx->session_id)
        return;
    char *path = nema_logind_session_path(ctx->session_id, NULL);
    if (!path) return;
    GVariant *v = nema_dbus_get_property(NEMA_BUS_SYSTEM, "org.freedesktop.login1", path,
                                         "org.freedesktop.login1.Session", "Type", NULL);
    if (v) {
        ctx->de.type = nema_session_type_parse(g_variant_get_string(v, NULL));
        g_variant_unref(v);
    }
    g_free(path);
}

gboolean nema_ctx_init(NemaCtx *ctx, GError **err)
{
    memset(ctx, 0, sizeof *ctx);
    nema_config_load(&ctx->cfg);
    nema_desktop_detect(&ctx->de);

    ctx->backend = nema_backend_select(nema_opts.backend, err);
    if (!ctx->backend) return FALSE;

    const char *env = g_getenv("XDG_SESSION_ID");
    if (nema_opts.session_id) {
        ctx->session_id = g_strdup(nema_opts.session_id);
    } else if (env && *env && ctx->backend == &nema_backend_logind) {
        ctx->session_id = g_strdup(env);
    } else {
        GError *e = NULL;
        ctx->session_id = ctx->backend->current_session ? ctx->backend->current_session(&e) : NULL;
        if (!ctx->session_id) {
            LOG_W("cannot determine the session: %s", e ? e->message : "unknown");
            g_clear_error(&e);
            if (env && *env) ctx->session_id = g_strdup(env);
        }
    }
    if (ctx->backend == &nema_backend_logind)
        ctx->logind_sid = g_strdup(ctx->session_id);
    else if (env && *env)
        ctx->logind_sid = g_strdup(env);

    refine_session_type(ctx);
    LOG_I("desktop=%s verified=%d type=%s backend=%s session=%s",
          nema_desktop_name(ctx->de.id), ctx->de.verified,
          nema_session_type_name(ctx->de.type), ctx->backend->name,
          ctx->session_id ? ctx->session_id : "(none)");
    return TRUE;
}

void nema_ctx_clear(NemaCtx *ctx)
{
    nema_desktop_clear(&ctx->de);
    nema_config_clear(&ctx->cfg);
    g_free(ctx->session_id);
    g_free(ctx->logind_sid);
    memset(ctx, 0, sizeof *ctx);
}

int nema_close_timeout(const NemaCtx *ctx)
{
    return nema_opts.timeout >= 0 ? nema_opts.timeout : ctx->cfg.close_timeout;
}

void nema_sessions_print(NemaCtx *ctx)
{
    GError *e = NULL;
    GPtrArray *l = ctx->backend->list_sessions ? ctx->backend->list_sessions(&e) : NULL;
    if (!l) {
        fprintf(stderr, _("Cannot list sessions: %s\n"), e ? e->message : "?");
        g_clear_error(&e);
        return;
    }
    printf("  %-12s %-8s %-16s %s\n", _("SESSION"), _("UID"), _("USER"), _("SEAT"));
    for (guint i = 0; i < l->len; i++) {
        NemaSessionInfo *s = g_ptr_array_index(l, i);
        gboolean cur = !g_strcmp0(s->id, ctx->session_id);
        printf("%c %-12s %-8u %-16s %s\n", cur ? '*' : ' ', s->id, s->uid, s->user, s->seat);
    }
    g_ptr_array_unref(l);
}

/* ------------------------------------------------------------------ */
/* hooks                                                                */
/* ------------------------------------------------------------------ */

static int cmp_names(gconstpointer a, gconstpointer b)
{
    return g_strcmp0(*(char *const *)a, *(char *const *)b);
}

static void run_hook_dir(const NemaCtx *ctx, const char *dir, const char *event)
{
    GDir *d = g_dir_open(dir, 0, NULL);
    if (!d) return;
    GPtrArray *names = g_ptr_array_new_with_free_func(g_free);
    const char *n;
    while ((n = g_dir_read_name(d))) g_ptr_array_add(names, g_strdup(n));
    g_dir_close(d);
    g_ptr_array_sort(names, cmp_names);
    for (guint i = 0; i < names->len; i++) {
        char *path = g_build_filename(dir, g_ptr_array_index(names, i), NULL);
        if (g_file_test(path, G_FILE_TEST_IS_REGULAR) &&
            g_file_test(path, G_FILE_TEST_IS_EXECUTABLE)) {
            char *argv[] = { path, (char *)event, NULL };
            if (nema_opts.dry_run) {
                nema_dry_print("hook: %s %s", path, event);
            } else {
                GError *e = NULL;
                LOG_I("running hook %s", path);
                if (!nema_run_ok(argv, ctx->cfg.hook_timeout * 1000, &e)) {
                    LOG_W("hook %s: %s", path, e->message);
                    g_clear_error(&e);
                }
            }
        }
        g_free(path);
    }
    g_ptr_array_unref(names);
}


void nema_run_hooks(const NemaCtx *ctx, const char *event)
{
    g_setenv("NEMA_SESSION_EVENT", event, TRUE);
    if (ctx->session_id) g_setenv("NEMA_SESSION_ID", ctx->session_id, TRUE);
    char *sub = g_strdup_printf("%s.d", event);
    const char *etc = g_getenv("NEMA_SYSCONFDIR");
    char *sys = g_build_filename(etc ? etc : "/etc", "nema-session", sub, NULL);
    char *usr = g_build_filename(g_get_user_config_dir(), "nema-session", sub, NULL);
    run_hook_dir(ctx, sys, event);
    run_hook_dir(ctx, usr, event);
    g_free(sys); g_free(usr); g_free(sub);
}

/* ------------------------------------------------------------------ */
/* saved state                                                          */
/* ------------------------------------------------------------------ */

char *nema_state_path(void)
{
    return g_build_filename(g_get_user_state_dir(), "nema-session", "session.state", NULL);
}

static gboolean excluded(const NemaCtx *ctx, const NemaApp *a)
{
    if (!ctx || !ctx->cfg.restore_exclude) return FALSE;
    char *base = a->argv && a->argv[0] ? g_path_get_basename(a->argv[0]) : NULL;
    gboolean hit = FALSE;
    for (int i = 0; ctx->cfg.restore_exclude[i] && !hit; i++)
        hit = !g_strcmp0(ctx->cfg.restore_exclude[i], a->comm) ||
              !g_strcmp0(ctx->cfg.restore_exclude[i], base);
    g_free(base);
    return hit;
}

gboolean nema_state_save(const NemaCtx *ctx, GPtrArray *apps, GError **err)
{
    GHashTable *pids = g_hash_table_new(g_direct_hash, g_direct_equal);
    for (guint i = 0; i < apps->len; i++) {
        NemaApp *a = g_ptr_array_index(apps, i);
        if (a->gui && !a->ancestor && !nema_comm_protected(a->comm) && !excluded(ctx, a))
            g_hash_table_add(pids, GINT_TO_POINTER(a->pid));
    }
    GKeyFile *kf = g_key_file_new();
    GHashTable *seen = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    int n = 0;
    for (guint i = 0; i < apps->len; i++) {
        NemaApp *a = g_ptr_array_index(apps, i);
        if (!g_hash_table_contains(pids, GINT_TO_POINTER(a->pid))) continue;
        if (g_hash_table_contains(pids, GINT_TO_POINTER(a->ppid))) continue;  /* child of a saved app */
        if (!a->argv || !a->argv[0]) continue;
        char *key = g_strjoinv(" ", a->argv);
        if (g_hash_table_contains(seen, key)) { g_free(key); continue; }
        g_hash_table_add(seen, key);
        char *grp = g_strdup_printf("App%d", n++);
        g_key_file_set_string_list(kf, grp, "Argv", (const char *const *)a->argv,
                                   g_strv_length(a->argv));
        if (a->cwd) g_key_file_set_string(kf, grp, "Cwd", a->cwd);
        g_free(grp);
    }
    g_hash_table_destroy(seen);
    g_hash_table_destroy(pids);

    gboolean ok = TRUE;
    char *path = nema_state_path();
    if (nema_opts.dry_run) {
        nema_dry_print("save %d application(s) to %s", n, path);
    } else if (n == 0) {
        unlink(path);
    } else {
        char *dir = g_path_get_dirname(path);
        g_mkdir_with_parents(dir, 0700);
        g_free(dir);
        ok = g_key_file_save_to_file(kf, path, err);
        if (ok) LOG_I("saved %d application(s) to %s", n, path);
    }
    g_free(path);
    g_key_file_free(kf);
    return ok;
}

int nema_state_restore(GError **err)
{
    char *path = nema_state_path();
    GKeyFile *kf = g_key_file_new();
    int started = 0;
    if (!g_key_file_load_from_file(kf, path, G_KEY_FILE_NONE, NULL)) {
        g_key_file_free(kf);
        g_free(path);
        return 0;                 /* nothing saved */
    }
    gsize ng = 0;
    char **groups = g_key_file_get_groups(kf, &ng);
    for (gsize i = 0; i < ng; i++) {
        gsize n = 0;
        char **argv = g_key_file_get_string_list(kf, groups[i], "Argv", &n, NULL);
        char *cwd = g_key_file_get_string(kf, groups[i], "Cwd", NULL);
        if (argv && n > 0) {
            if (nema_opts.dry_run) {
                char *s = g_strjoinv(" ", argv);
                nema_dry_print("restore: %s", s);
                g_free(s);
                started++;
            } else {
                GError *e = NULL;
                if (cwd && !g_file_test(cwd, G_FILE_TEST_IS_DIR)) { g_free(cwd); cwd = NULL; }
                if (g_spawn_async(cwd, argv, NULL,
                                  G_SPAWN_SEARCH_PATH | G_SPAWN_STDOUT_TO_DEV_NULL |
                                  G_SPAWN_STDERR_TO_DEV_NULL,
                                  NULL, NULL, NULL, &e))
                    started++;
                else {
                    LOG_W("cannot restore %s: %s", argv[0], e->message);
                    g_clear_error(&e);
                }
            }
        }
        g_strfreev(argv);
        g_free(cwd);
    }
    g_strfreev(groups);
    g_key_file_free(kf);
    if (!nema_opts.dry_run) unlink(path);   /* restore once */
    g_free(path);
    (void)err;
    return started;
}

/* ------------------------------------------------------------------ */
/* XDG autostart                                                        */
/* ------------------------------------------------------------------ */

gboolean nema_autostart_entry_enabled(GKeyFile *kf, const char *current)
{
    const char *g = "Desktop Entry";
    if (!g_key_file_has_group(kf, g)) return FALSE;
    if (g_key_file_get_boolean(kf, g, "Hidden", NULL)) return FALSE;
    if (g_key_file_has_key(kf, g, "X-GNOME-Autostart-enabled", NULL) &&
        !g_key_file_get_boolean(kf, g, "X-GNOME-Autostart-enabled", NULL))
        return FALSE;
    char *type = g_key_file_get_string(kf, g, "Type", NULL);
    gboolean app = !g_strcmp0(type, "Application");
    g_free(type);
    if (!app) return FALSE;

    char **cur = g_strsplit(current ? current : "", ":", -1);
    gboolean ok = TRUE;
    char **only = g_key_file_get_string_list(kf, g, "OnlyShowIn", NULL, NULL);
    if (only) {
        ok = FALSE;
        for (int i = 0; only[i] && !ok; i++)
            ok = g_strv_contains((const char *const *)cur, only[i]);
        g_strfreev(only);
    }
    char **not_in = g_key_file_get_string_list(kf, g, "NotShowIn", NULL, NULL);
    if (not_in) {
        for (int i = 0; not_in[i] && ok; i++)
            if (g_strv_contains((const char *const *)cur, not_in[i])) ok = FALSE;
        g_strfreev(not_in);
    }
    g_strfreev(cur);
    if (!ok) return FALSE;

    char *try_exec = g_key_file_get_string(kf, g, "TryExec", NULL);
    if (try_exec && *try_exec) {
        char *p = g_find_program_in_path(try_exec);
        ok = p != NULL;
        g_free(p);
    }
    g_free(try_exec);
    return ok;
}

/* Strip desktop-entry field codes (%f %U ...) and split into argv. */
char **nema_exec_to_argv(const char *exec, GError **err)
{
    GString *s = g_string_new(NULL);
    for (const char *p = exec; *p; p++) {
        if (*p == '%' && p[1]) {
            if (p[1] == '%') g_string_append_c(s, '%');
            p++;                    /* drop the code */
            continue;
        }
        g_string_append_c(s, *p);
    }
    char **argv = NULL;
    if (!g_shell_parse_argv(s->str, NULL, &argv, err)) argv = NULL;
    g_string_free(s, TRUE);
    return argv;
}

static void run_autostart(const NemaCtx *ctx)
{
    (void)ctx;
    const char *cur = g_getenv("XDG_CURRENT_DESKTOP");
    GHashTable *files = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
    const char *const *sys = g_get_system_config_dirs();
    for (int i = 0; sys[i]; i++) {
        char *dir = g_build_filename(sys[i], "autostart", NULL);
        GDir *d = g_dir_open(dir, 0, NULL);
        const char *n;
        while (d && (n = g_dir_read_name(d)))
            if (g_str_has_suffix(n, ".desktop") && !g_hash_table_contains(files, n))
                g_hash_table_insert(files, g_strdup(n), g_build_filename(dir, n, NULL));
        if (d) g_dir_close(d);
        g_free(dir);
    }
    char *udir = g_build_filename(g_get_user_config_dir(), "autostart", NULL);
    GDir *d = g_dir_open(udir, 0, NULL);
    const char *n;
    while (d && (n = g_dir_read_name(d)))
        if (g_str_has_suffix(n, ".desktop"))
            g_hash_table_insert(files, g_strdup(n), g_build_filename(udir, n, NULL));   /* user wins */
    if (d) g_dir_close(d);
    g_free(udir);

    GHashTableIter it;
    gpointer k, v;
    g_hash_table_iter_init(&it, files);
    while (g_hash_table_iter_next(&it, &k, &v)) {
        GKeyFile *kf = g_key_file_new();
        if (g_key_file_load_from_file(kf, v, G_KEY_FILE_NONE, NULL) &&
            nema_autostart_entry_enabled(kf, cur)) {
            char *exec = g_key_file_get_string(kf, "Desktop Entry", "Exec", NULL);
            GError *e = NULL;
            char **argv = exec ? nema_exec_to_argv(exec, &e) : NULL;
            if (argv && argv[0]) {
                LOG_I("autostart %s", (char *)k);
                if (!nema_spawn_detached(argv, 0, &e)) {
                    LOG_W("autostart %s: %s", (char *)k, e->message);
                    g_clear_error(&e);
                }
            } else if (e) {
                LOG_W("autostart %s: %s", (char *)k, e->message);
                g_clear_error(&e);
            }
            g_strfreev(argv);
            g_free(exec);
        }
        g_key_file_free(kf);
    }
    g_hash_table_destroy(files);
}

/* ------------------------------------------------------------------ */
/* session start                                                        */
/* ------------------------------------------------------------------ */

static volatile sig_atomic_t g_stop;
static void on_stop(int sig) { (void)sig; g_stop = 1; }

static const char *DEFAULT_SHELLS[] = {
    "nema-desktop", "openbox-session", "icewm-session", "sway", "i3", NULL
};

static char *pick_shell(const NemaCtx *ctx)
{
    if (nema_opts.exec_cmd) return g_strdup(nema_opts.exec_cmd);
    if (ctx->cfg.exec) return g_strdup(ctx->cfg.exec);
    for (int i = 0; DEFAULT_SHELLS[i]; i++)
        if (nema_program_exists(DEFAULT_SHELLS[i])) return g_strdup(DEFAULT_SHELLS[i]);
    return NULL;
}

/* Make sure a session bus exists; re-executes under dbus-run-session if not. */
static gboolean ensure_session_bus(int argc, char **argv, GError **err)
{
    if (g_getenv("DBUS_SESSION_BUS_ADDRESS")) return TRUE;
    char *sock = g_build_filename(g_get_user_runtime_dir(), "bus", NULL);
    if (g_file_test(sock, G_FILE_TEST_EXISTS)) {
        char *addr = g_strdup_printf("unix:path=%s", sock);
        g_setenv("DBUS_SESSION_BUS_ADDRESS", addr, TRUE);
        g_free(addr); g_free(sock);
        return TRUE;
    }
    g_free(sock);
    if (g_getenv("NEMA_SESSION_INNER") || !nema_program_exists("dbus-run-session")) {
        g_set_error(err, NEMA_ERROR, NEMA_ERROR_FAILED,
                    _("no D-Bus session bus and dbus-run-session is not available"));
        return FALSE;
    }
    if (nema_opts.dry_run) { nema_dry_print("re-exec under dbus-run-session"); return TRUE; }
    g_setenv("NEMA_SESSION_INNER", "1", TRUE);
    char *self = nema_self_path();
    GPtrArray *a = g_ptr_array_new();
    g_ptr_array_add(a, "dbus-run-session");
    g_ptr_array_add(a, "--");
    g_ptr_array_add(a, self);
    for (int i = 1; i < argc; i++) g_ptr_array_add(a, argv[i]);
    g_ptr_array_add(a, NULL);
    execvp("dbus-run-session", (char **)a->pdata);
    g_set_error(err, NEMA_ERROR, NEMA_ERROR_FAILED, "dbus-run-session: %s", g_strerror(errno));
    return FALSE;
}

int nema_session_start(NemaCtx *ctx, int argc, char **argv, GError **err)
{
    if (!ensure_session_bus(argc, argv, err)) return NEMA_EXIT_FAILED;

    if (ctx->cfg.desktop_names && !g_getenv("XDG_CURRENT_DESKTOP"))
        g_setenv("XDG_CURRENT_DESKTOP", ctx->cfg.desktop_names, TRUE);
    if (!g_getenv("XDG_SESSION_TYPE"))
        g_setenv("XDG_SESSION_TYPE", g_getenv("WAYLAND_DISPLAY") ? "wayland" :
                                     g_getenv("DISPLAY") ? "x11" : "tty", TRUE);
    g_setenv("NEMA_SESSION", "1", TRUE);

    char *cmd = pick_shell(ctx);
    if (!cmd) {
        g_set_error(err, NEMA_ERROR, NEMA_ERROR_FAILED,
                    _("no session shell configured: use --exec or set Exec= in nema-session.conf"));
        return NEMA_EXIT_FAILED;
    }
    char **sh = nema_exec_to_argv(cmd, err);
    if (!sh) { g_free(cmd); return NEMA_EXIT_FAILED; }

    nema_run_hooks(ctx, "start");

    GPid shell = 0;
    if (nema_opts.dry_run) {
        nema_dry_print("start session shell: %s", cmd);
    } else if (!g_spawn_async(NULL, sh, NULL, G_SPAWN_SEARCH_PATH | G_SPAWN_DO_NOT_REAP_CHILD,
                              NULL, NULL, &shell, err)) {
        g_strfreev(sh); g_free(cmd);
        return NEMA_EXIT_FAILED;
    }
    g_strfreev(sh);
    LOG_I("session shell started: %s (pid %d)", cmd, (int)shell);
    g_free(cmd);

    struct sigaction sa = { .sa_handler = on_stop };
    sigemptyset(&sa.sa_mask);
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);

    g_usleep(500 * 1000);                    /* let the shell come up */
    if (ctx->cfg.autostart) run_autostart(ctx);
    if (ctx->cfg.restore_state) {
        int n = nema_state_restore(NULL);
        if (n) LOG_I("restored %d application(s)", n);
    }
    if (nema_opts.dry_run) return NEMA_EXIT_OK;

    int status = 0, code = NEMA_EXIT_OK;
    gboolean term_sent = FALSE;
    for (;;) {
        pid_t w = waitpid(shell, &status, 0);
        if (w == shell) {
            code = WIFEXITED(status) ? WEXITSTATUS(status) : NEMA_EXIT_FAILED;
            break;
        }
        if (w < 0 && errno == EINTR) {
            if (g_stop && !term_sent) { kill(shell, SIGTERM); term_sent = TRUE; }
            continue;
        }
        break;
    }
    nema_run_hooks(ctx, "end");
    nema_reap_children();
    return code;
}
