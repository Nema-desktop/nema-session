/* app-manager.c - find the session's applications and close them gracefully */
#define _GNU_SOURCE
#include "app-manager.h"

#include <dirent.h>
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* ------------------------------------------------------------------ */
/* parsing helpers (unit-tested)                                        */
/* ------------------------------------------------------------------ */

gboolean nema_env_has(const char *buf, gsize len, const char *key, const char *val)
{
    gsize klen = strlen(key);
    for (gsize i = 0; i < len;) {
        const char *e = buf + i;
        gsize l = strnlen(e, len - i);
        if (l > klen && strncmp(e, key, klen) == 0 && e[klen] == '=')
            if (!val || strcmp(e + klen + 1, val) == 0) return TRUE;
        i += l + 1;
    }
    return FALSE;
}

gboolean nema_cgroup_has_session(const char *text, const char *sid)
{
    if (!text || !sid || !*sid) return FALSE;
    char *needle = g_strdup_printf("session-%s.scope", sid);
    gboolean ok = FALSE;
    for (const char *p = text; (p = strstr(p, needle)); p += strlen(needle)) {
        char after = p[strlen(needle)];
        if (after == '\0' || after == '\n' || after == '/') { ok = TRUE; break; }
    }
    g_free(needle);
    return ok;
}

gboolean nema_parse_stat_ppid(const char *stat, pid_t *ppid)
{
    const char *p = strrchr(stat, ')');   /* comm may contain spaces and ')' */
    char state;
    int pp;
    if (!p || sscanf(p + 1, " %c %d", &state, &pp) != 2) return FALSE;
    *ppid = pp;
    return TRUE;
}

static const char *PROTECTED[] = {
    "systemd", "(sd-pam)", "dbus-daemon", "dbus-broker", "dbus-broker-lau",
    "pipewire", "pipewire-pulse", "wireplumber", "pulseaudio",
    "Xorg", "Xwayland", "X", "sway", "i3", "openbox", "icewm", "icewm-session",
    "gnome-shell", "gnome-session-b", "kwin_x11", "kwin_wayland", "plasmashell",
    "startplasma-x11", "startplasma-way", "xfwm4", "xfce4-session", "muffin",
    "marco", "mutter", "budgie-wm", "labwc", "Hyprland", "lxqt-session",
    "nema-session", "nema-desktop", NULL
};

gboolean nema_comm_protected(const char *comm)
{
    for (int i = 0; PROTECTED[i]; i++)
        if (strcmp(comm, PROTECTED[i]) == 0) return TRUE;
    return FALSE;
}

/* ------------------------------------------------------------------ */
/* listing                                                              */
/* ------------------------------------------------------------------ */

void nema_app_free(gpointer p)
{
    NemaApp *a = p;
    g_free(a->comm);
    g_strfreev(a->argv);
    g_free(a->cwd);
    g_free(a);
}

static GHashTable *collect_ancestors(void)
{
    GHashTable *set = g_hash_table_new(g_direct_hash, g_direct_equal);
    pid_t pid = getppid();
    for (int depth = 0; pid > 1 && depth < 64; depth++) {
        g_hash_table_add(set, GINT_TO_POINTER(pid));
        char path[64];
        snprintf(path, sizeof path, "/proc/%d/stat", pid);
        char *s = nema_read_file(path, 4096, NULL);
        pid_t pp = 0;
        gboolean ok = s && nema_parse_stat_ppid(s, &pp);
        g_free(s);
        if (!ok) break;
        pid = pp;
    }
    return set;
}

static gboolean in_session(const char *sid, const char *cgroup, const char *env, gsize envlen)
{
    if (sid) {
        return (cgroup && nema_cgroup_has_session(cgroup, sid)) ||
               nema_env_has(env, envlen, "XDG_SESSION_ID", sid);
    }
    /* no session id (system without logind): same display only */
    const char *d = g_getenv("DISPLAY"), *w = g_getenv("WAYLAND_DISPLAY");
    return (d && nema_env_has(env, envlen, "DISPLAY", d)) ||
           (w && nema_env_has(env, envlen, "WAYLAND_DISPLAY", w));
}

GPtrArray *nema_apps_list(const char *sid)
{
    GPtrArray *apps = g_ptr_array_new_with_free_func(nema_app_free);
    GHashTable *anc = collect_ancestors();
    DIR *d = opendir("/proc");
    struct dirent *e;

    while (d && (e = readdir(d))) {
        if (e->d_name[0] < '1' || e->d_name[0] > '9') continue;
        pid_t pid = (pid_t)atoi(e->d_name);
        if (pid <= 1 || pid == getpid()) continue;

        char path[96];
        struct stat st;
        snprintf(path, sizeof path, "/proc/%d", pid);
        if (stat(path, &st) != 0 || st.st_uid != getuid()) continue;

        snprintf(path, sizeof path, "/proc/%d/comm", pid);
        char *comm = nema_read_file(path, 64, NULL);
        if (!comm) continue;
        g_strchomp(comm);
        if (nema_comm_protected(comm) && !g_hash_table_contains(anc, GINT_TO_POINTER(pid))) {
            g_free(comm);
            continue;
        }

        gsize envlen = 0;
        snprintf(path, sizeof path, "/proc/%d/environ", pid);
        char *env = nema_read_file(path, 131072, &envlen);
        snprintf(path, sizeof path, "/proc/%d/cgroup", pid);
        char *cg = nema_read_file(path, 4096, NULL);
        gboolean member = env && in_session(sid, cg, env, envlen);
        g_free(cg);
        if (!member) { g_free(env); g_free(comm); continue; }

        NemaApp *a = g_new0(NemaApp, 1);
        a->pid = pid;
        a->comm = comm;
        a->gui = nema_env_has(env, envlen, "DISPLAY", NULL) ||
                 nema_env_has(env, envlen, "WAYLAND_DISPLAY", NULL);
        a->ancestor = g_hash_table_contains(anc, GINT_TO_POINTER(pid));
        g_free(env);

        snprintf(path, sizeof path, "/proc/%d/stat", pid);
        char *stat_txt = nema_read_file(path, 4096, NULL);
        if (stat_txt) { nema_parse_stat_ppid(stat_txt, &a->ppid); g_free(stat_txt); }

        gsize cl = 0;
        snprintf(path, sizeof path, "/proc/%d/cmdline", pid);
        char *cmd = nema_read_file(path, 65536, &cl);
        GPtrArray *av = g_ptr_array_new();
        for (gsize i = 0; cmd && i < cl;) {
            gsize l = strnlen(cmd + i, cl - i);
            g_ptr_array_add(av, g_strndup(cmd + i, l));
            i += l + 1;
        }
        g_ptr_array_add(av, NULL);
        a->argv = (char **)g_ptr_array_free(av, FALSE);
        g_free(cmd);

        snprintf(path, sizeof path, "/proc/%d/cwd", pid);
        a->cwd = g_file_read_link(path, NULL);
        g_ptr_array_add(apps, a);
    }
    if (d) closedir(d);
    g_hash_table_destroy(anc);
    return apps;
}

int nema_apps_alive(GPtrArray *apps)
{
    int n = 0;
    for (guint i = 0; apps && i < apps->len; i++) {
        NemaApp *a = g_ptr_array_index(apps, i);
        if (kill(a->pid, 0) == 0 || errno == EPERM) {
            char path[64];
            snprintf(path, sizeof path, "/proc/%d/stat", a->pid);
            char *s = nema_read_file(path, 512, NULL);
            gboolean zombie = FALSE;
            if (s) { const char *p = strrchr(s, ')'); zombie = p && p[2] == 'Z'; }
            g_free(s);
            if (!zombie) n++;
        }
    }
    return n;
}

int nema_apps_signal(GPtrArray *apps, int sig)
{
    int n = 0;
    for (guint i = 0; apps && i < apps->len; i++) {
        NemaApp *a = g_ptr_array_index(apps, i);
        if (a->ancestor || nema_comm_protected(a->comm)) continue;
        if (nema_opts.dry_run) {
            nema_dry_print("signal %d -> %s (pid %d)", sig, a->comm, (int)a->pid);
            n++;
        } else if (kill(a->pid, sig) == 0) {
            LOG_I("sent signal %d to %s (pid %d)", sig, a->comm, (int)a->pid);
            n++;
        }
    }
    return n;
}

/* ------------------------------------------------------------------ */
/* window-level graceful close                                          */
/* ------------------------------------------------------------------ */

typedef struct {
    const char *name;
    int      (*count)(void);                 /* open windows, -1 = unknown */
    gboolean (*close_all)(GError **err);
} WinBackend;

static int count_regex(char **argv, const char *pattern)
{
    char *out = NULL;
    int st = -1, n = 0;
    if (!nema_run(argv, 3000, &out, &st, NULL) || st != 0) { g_free(out); return -1; }
    GRegex *re = g_regex_new(pattern, 0, 0, NULL);
    GMatchInfo *mi = NULL;
    g_regex_match(re, out, 0, &mi);
    while (g_match_info_matches(mi)) { n++; g_match_info_next(mi, NULL); }
    g_match_info_free(mi);
    g_regex_unref(re);
    g_free(out);
    return n;
}

/* X11 (any EWMH window manager): wmctrl */
static int x11_count(void)
{
    char *argv[] = { "wmctrl", "-l", NULL };
    return count_regex(argv, "(?m)^0x[0-9a-fA-F]+");
}

static gboolean x11_close_all(GError **err)
{
    char *argv[] = { "wmctrl", "-l", NULL };
    char *out = NULL;
    int st = -1;
    if (!nema_run(argv, 3000, &out, &st, err) || st != 0) {
        g_free(out);
        if (err && !*err)
            g_set_error(err, NEMA_ERROR, NEMA_ERROR_FAILED, "wmctrl -l failed");
        return FALSE;
    }
    gboolean ok = TRUE;
    char **lines = g_strsplit(out, "\n", -1);
    for (int i = 0; lines[i]; i++) {
        char **f = g_strsplit(lines[i], " ", 2);
        if (f[0] && g_str_has_prefix(f[0], "0x")) {
            char *cmd[] = { "wmctrl", "-ic", f[0], NULL };   /* _NET_CLOSE_WINDOW */
            if (!nema_run_effect(cmd, 3000, NULL)) ok = FALSE;
        }
        g_strfreev(f);
    }
    g_strfreev(lines);
    g_free(out);
    return ok;
}

/* Sway: `kill` asks the client to close (xdg_toplevel close / WM_DELETE_WINDOW) */
static int sway_count(void)
{
    char *argv[] = { "swaymsg", "-t", "get_tree", NULL };
    return count_regex(argv, "\"pid\":\\s*[0-9]+");
}

static gboolean sway_close_all(GError **err)
{
    char *a1[] = { "swaymsg", "[app_id=\".*\"] kill", NULL };
    char *a2[] = { "swaymsg", "[class=\".*\"] kill", NULL };
    gboolean r1 = nema_run_effect(a1, 3000, err);
    gboolean r2 = nema_run_effect(a2, 3000, r1 ? err : NULL);
    return r1 || r2;
}

/* i3: `kill` sends WM_DELETE_WINDOW when the client supports it */
static int i3_count(void)
{
    char *argv[] = { "i3-msg", "-t", "get_tree", NULL };
    return count_regex(argv, "\"window\":\\s*[0-9]+");
}

static gboolean i3_close_all(GError **err)
{
    char *argv[] = { "i3-msg", "[class=\".*\"] kill", NULL };
    return nema_run_effect(argv, 3000, err);
}

static const WinBackend WB_X11  = { "wmctrl", x11_count, x11_close_all };
static const WinBackend WB_SWAY = { "swaymsg", sway_count, sway_close_all };
static const WinBackend WB_I3   = { "i3-msg", i3_count, i3_close_all };

static const WinBackend *pick_backend(const NemaDesktop *de)
{
    if (de->id == NEMA_DE_SWAY && g_getenv("SWAYSOCK") && nema_program_exists("swaymsg"))
        return &WB_SWAY;
    if (de->id == NEMA_DE_I3 && nema_program_exists("i3-msg"))
        return &WB_I3;
    if (de->type == NEMA_STYPE_X11 && nema_program_exists("wmctrl"))
        return &WB_X11;
    return NULL;
}

static GPtrArray *gui_only(GPtrArray *all)
{
    GPtrArray *r = g_ptr_array_new_with_free_func(nema_app_free);
    for (guint i = 0; i < all->len; i++) {
        NemaApp *a = g_ptr_array_index(all, i);
        if (!a->gui || a->ancestor || nema_comm_protected(a->comm)) continue;
        NemaApp *c = g_new0(NemaApp, 1);
        *c = *a;
        c->comm = g_strdup(a->comm);
        c->argv = g_strdupv(a->argv);
        c->cwd = g_strdup(a->cwd);
        g_ptr_array_add(r, c);
    }
    return r;
}

NemaCloseResult nema_apps_close(const NemaDesktop *de, const char *sid, int timeout_s,
                                GPtrArray **remaining, GError **err)
{
    const WinBackend *wb = pick_backend(de);
    GPtrArray *apps = nema_apps_list(sid);
    GPtrArray *gui = gui_only(apps);
    g_ptr_array_unref(apps);

    if (!wb) {
        if (gui->len == 0) { g_ptr_array_unref(gui); return NEMA_CLOSE_OK; }
        g_set_error(err, NEMA_ERROR, NEMA_ERROR_UNSUPPORTED,
                    _("no way to ask windows to close gracefully on this %s session "
                      "(install wmctrl for X11, or use a compositor with an IPC such as sway)"),
                    nema_session_type_name(de->type));
        *remaining = gui;
        return NEMA_CLOSE_BLOCKED;
    }

    int open = wb->count();
    LOG_I("%s: %d window(s) open", wb->name, open);
    if (open == 0) { g_ptr_array_unref(gui); return NEMA_CLOSE_OK; }

    GError *ce = NULL;
    if (!wb->close_all(&ce)) {
        LOG_W("asking windows to close failed: %s", ce ? ce->message : "?");
        g_clear_error(&ce);
    }
    if (nema_opts.dry_run) { g_ptr_array_unref(gui); return NEMA_CLOSE_OK; }

    gint64 deadline = g_get_monotonic_time() + (gint64)timeout_s * G_USEC_PER_SEC;
    while ((open = wb->count()) > 0 && g_get_monotonic_time() < deadline)
        g_usleep(250 * 1000);

    if (open == 0) { g_ptr_array_unref(gui); return NEMA_CLOSE_OK; }
    if (open < 0) {
        g_set_error(err, NEMA_ERROR, NEMA_ERROR_FAILED, _("cannot read the window list from %s"), wb->name);
        *remaining = gui;
        return NEMA_CLOSE_ERROR;
    }
    g_set_error(err, NEMA_ERROR, NEMA_ERROR_BLOCKED,
                _("%d window(s) are still open (an application may be asking to save its work)"), open);
    *remaining = gui;
    return NEMA_CLOSE_BLOCKED;
}
