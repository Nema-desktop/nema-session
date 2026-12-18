/* app-manager.c - find the session's applications and close them gracefully */
#define _GNU_SOURCE
#include "app-manager.h"
#include <stdlib.h>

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
    "wayfire", "bspwm", "awesome", "fluxbox",
    "nema-session", "nema-desktop", "nema-panel", "nema-wallpaper", "nema-start", NULL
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
/* windows: list, filter, close one by one                              */
/* ------------------------------------------------------------------ */

#include "json.h"

void nema_window_free(gpointer p)
{
    NemaWindow *w = p;
    if (!w) return;
    g_free(w->id); g_free(w->cls); g_free(w->title); g_free(w);
}

static void add_window(GPtrArray *a, const char *id, const char *cls, const char *title, pid_t pid)
{
    NemaWindow *w = g_new0(NemaWindow, 1);
    w->id = g_strdup(id);
    w->cls = g_strdup(cls ? cls : "");
    w->title = g_strdup(title ? title : "");
    w->pid = pid;
    g_ptr_array_add(a, w);
}

/* Ignore list entries match the window class or app id, case-insensitively.
 * "conky" matches class "conky.Conky"; so does "Conky". */
gboolean nema_window_ignored(const NemaWindow *w, char **ignore)
{
    if (!ignore || !w->cls || !*w->cls) return FALSE;
    for (int i = 0; ignore[i]; i++) {
        if (!*ignore[i]) continue;
        if (g_ascii_strcasecmp(ignore[i], w->cls) == 0) return TRUE;
        char **parts = g_strsplit(w->cls, ".", -1);
        gboolean hit = FALSE;
        for (int j = 0; parts[j] && !hit; j++)
            hit = g_ascii_strcasecmp(ignore[i], parts[j]) == 0;
        g_strfreev(parts);
        if (hit) return TRUE;
    }
    return FALSE;
}

/* `wmctrl -lpx`: id desktop pid class host title... */
GPtrArray *nema_windows_parse_x11(const char *text)
{
    GPtrArray *r = g_ptr_array_new_with_free_func(nema_window_free);
    char **lines = g_strsplit(text ? text : "", "\n", -1);
    for (int i = 0; lines[i]; i++) {
        char **raw = g_strsplit_set(lines[i], " \t", -1);
        GPtrArray *tok = g_ptr_array_new();
        for (int j = 0; raw[j]; j++)
            if (*raw[j]) g_ptr_array_add(tok, raw[j]);
        if (tok->len >= 5 && g_str_has_prefix(g_ptr_array_index(tok, 0), "0x")) {
            GString *title = g_string_new(NULL);
            for (guint j = 5; j < tok->len; j++) {
                if (title->len) g_string_append_c(title, ' ');
                g_string_append(title, g_ptr_array_index(tok, j));
            }
            add_window(r, g_ptr_array_index(tok, 0), g_ptr_array_index(tok, 3), title->str,
                       (pid_t)atoi(g_ptr_array_index(tok, 2)));
            g_string_free(title, TRUE);
        }
        g_ptr_array_unref(tok);
        g_strfreev(raw);
    }
    g_strfreev(lines);
    return r;
}

static void walk_tree(const NemaJson *n, gboolean sway, GPtrArray *out, int depth)
{
    if (!n || n->type != NJ_OBJ || depth > 64) return;
    const NemaJson *wp = nema_json_get(n, "window_properties");
    if (sway) {
        double pid = nema_json_num(nema_json_get(n, "pid"), 0);
        double id = nema_json_num(nema_json_get(n, "id"), -1);
        if (pid > 0 && id >= 0) {
            const char *cls = nema_json_str(nema_json_get(n, "app_id"));
            if (!cls || !*cls) cls = nema_json_str(nema_json_get(wp, "class"));
            char *ids = g_strdup_printf("%.0f", id);
            add_window(out, ids, cls, nema_json_str(nema_json_get(n, "name")), (pid_t)pid);
            g_free(ids);
        }
    } else {
        const NemaJson *win = nema_json_get(n, "window");
        if (win && win->type == NJ_NUM) {
            char *ids = g_strdup_printf("%.0f", win->num);
            add_window(out, ids, nema_json_str(nema_json_get(wp, "class")),
                       nema_json_str(nema_json_get(n, "name")), 0);
            g_free(ids);
        }
    }
    const char *kids[] = { "nodes", "floating_nodes" };
    for (int k = 0; k < 2; k++) {
        const NemaJson *a = nema_json_get(n, kids[k]);
        if (a && a->type == NJ_ARR)
            for (guint i = 0; i < a->items->len; i++)
                walk_tree(g_ptr_array_index(a->items, i), sway, out, depth + 1);
    }
}

static GPtrArray *parse_tree(const char *json, gboolean sway, GError **err)
{
    NemaJson *root = nema_json_parse(json, err);
    if (!root) return NULL;
    GPtrArray *r = g_ptr_array_new_with_free_func(nema_window_free);
    walk_tree(root, sway, r, 0);
    nema_json_free(root);
    return r;
}

GPtrArray *nema_windows_parse_sway(const char *json, GError **err) { return parse_tree(json, TRUE, err); }
GPtrArray *nema_windows_parse_i3(const char *json, GError **err)   { return parse_tree(json, FALSE, err); }

/* `hyprctl clients -j`: array of {address, class, title, pid, mapped} */
GPtrArray *nema_windows_parse_hypr(const char *json, GError **err)
{
    NemaJson *root = nema_json_parse(json, err);
    if (!root) return NULL;
    GPtrArray *r = g_ptr_array_new_with_free_func(nema_window_free);
    if (root->type == NJ_ARR)
        for (guint i = 0; i < root->items->len; i++) {
            const NemaJson *c = g_ptr_array_index(root->items, i);
            const NemaJson *mapped = nema_json_get(c, "mapped");
            const char *addr = nema_json_str(nema_json_get(c, "address"));
            if (!addr || (mapped && mapped->type == NJ_BOOL && !mapped->b)) continue;
            add_window(r, addr, nema_json_str(nema_json_get(c, "class")),
                       nema_json_str(nema_json_get(c, "title")),
                       (pid_t)nema_json_num(nema_json_get(c, "pid"), 0));
        }
    nema_json_free(root);
    return r;
}

/* helper contract: `list` prints "id<TAB>class<TAB>title<TAB>pid" per window */
GPtrArray *nema_windows_parse_helper(const char *text)
{
    GPtrArray *r = g_ptr_array_new_with_free_func(nema_window_free);
    char **lines = g_strsplit(text ? text : "", "\n", -1);
    for (int i = 0; lines[i]; i++) {
        char **f = g_strsplit(lines[i], "\t", 4);
        if (f[0] && *f[0] && f[1])
            add_window(r, f[0], f[1], f[2], f[2] && f[3] ? (pid_t)atoi(f[3]) : 0);
        g_strfreev(f);
    }
    g_strfreev(lines);
    return r;
}

typedef struct {
    const char *name;
    GPtrArray *(*list)(GError **err);
    gboolean   (*close_one)(const NemaWindow *w, GError **err);
} WinBackend;

static const char *g_helper;

static GPtrArray *list_run(char **argv, int kind, GError **err)
{
    char *out = NULL;
    int st = -1;
    if (!nema_run(argv, 5000, &out, &st, err)) { g_free(out); return NULL; }
    if (st != 0) {
        g_free(out);
        g_set_error(err, NEMA_ERROR, NEMA_ERROR_FAILED, "'%s' exited with status %d", argv[0], st);
        return NULL;
    }
    GPtrArray *r = NULL;
    switch (kind) {
    case 0: r = nema_windows_parse_x11(out); break;
    case 1: r = nema_windows_parse_sway(out, err); break;
    case 2: r = nema_windows_parse_i3(out, err); break;
    case 3: r = nema_windows_parse_hypr(out, err); break;
    default: r = nema_windows_parse_helper(out); break;
    }
    g_free(out);
    return r;
}

static GPtrArray *x11_list(GError **e)   { char *a[] = { "wmctrl", "-lpx", NULL }; return list_run(a, 0, e); }
static GPtrArray *sway_list(GError **e)  { char *a[] = { "swaymsg", "-t", "get_tree", NULL }; return list_run(a, 1, e); }
static GPtrArray *i3_list(GError **e)    { char *a[] = { "i3-msg", "-t", "get_tree", NULL }; return list_run(a, 2, e); }
static GPtrArray *hypr_list(GError **e)  { char *a[] = { "hyprctl", "clients", "-j", NULL }; return list_run(a, 3, e); }
static GPtrArray *helper_list(GError **e){ char *a[] = { (char *)g_helper, "list", NULL }; return list_run(a, 4, e); }

static gboolean x11_close(const NemaWindow *w, GError **e)
{
    char *a[] = { "wmctrl", "-ic", w->id, NULL };           /* _NET_CLOSE_WINDOW */
    return nema_run_effect(a, 3000, e);
}

static gboolean msg_close(const char *prog, const char *crit_fmt, const NemaWindow *w, GError **e)
{
    char *crit = g_strdup_printf(crit_fmt, w->id);
    char *a[] = { (char *)prog, crit, NULL };
    gboolean ok = nema_run_effect(a, 3000, e);
    g_free(crit);
    return ok;
}

/* sway/i3 `kill` closes politely (xdg_toplevel close / WM_DELETE_WINDOW) */
static gboolean sway_close(const NemaWindow *w, GError **e) { return msg_close("swaymsg", "[con_id=%s] kill", w, e); }
static gboolean i3_close(const NemaWindow *w, GError **e)   { return msg_close("i3-msg", "[id=%s] kill", w, e); }

static gboolean hypr_close(const NemaWindow *w, GError **e)
{
    char *addr = g_strdup_printf("address:%s", w->id);
    char *a[] = { "hyprctl", "dispatch", "closewindow", addr, NULL };
    gboolean ok = nema_run_effect(a, 3000, e);
    g_free(addr);
    return ok;
}

static gboolean helper_close(const NemaWindow *w, GError **e)
{
    char *a[] = { (char *)g_helper, "close", w->id, NULL };
    return nema_run_effect(a, 3000, e);
}

static const WinBackend WB_X11    = { "wmctrl", x11_list, x11_close };
static const WinBackend WB_SWAY   = { "swaymsg", sway_list, sway_close };
static const WinBackend WB_I3     = { "i3-msg", i3_list, i3_close };
static const WinBackend WB_HYPR   = { "hyprctl", hypr_list, hypr_close };
static const WinBackend WB_HELPER = { "window helper", helper_list, helper_close };

static const WinBackend *pick_backend(const NemaDesktop *de, const char *helper)
{
    const char *env = g_getenv("NEMA_WINDOW_HELPER");
    if (!helper || !*helper) helper = env;
    if (helper && *helper) { g_helper = helper; return &WB_HELPER; }   /* explicit choice wins */
    if (de->id == NEMA_DE_SWAY && g_getenv("SWAYSOCK") && nema_program_exists("swaymsg")) return &WB_SWAY;
    if (de->id == NEMA_DE_I3 && nema_program_exists("i3-msg")) return &WB_I3;
    if ((de->id == NEMA_DE_HYPRLAND || g_getenv("HYPRLAND_INSTANCE_SIGNATURE")) &&
        nema_program_exists("hyprctl")) return &WB_HYPR;
    if (de->type == NEMA_STYPE_X11 && nema_program_exists("wmctrl")) return &WB_X11;
    if (nema_program_exists("nema-session-windows")) { g_helper = "nema-session-windows"; return &WB_HELPER; }
    return NULL;
}

static GPtrArray *gui_only(GPtrArray *all, GPtrArray *wins)
{
    GHashTable *wp = g_hash_table_new(g_direct_hash, g_direct_equal);
    for (guint i = 0; wins && i < wins->len; i++) {
        NemaWindow *w = g_ptr_array_index(wins, i);
        if (w->pid > 0) g_hash_table_add(wp, GINT_TO_POINTER(w->pid));
    }
    gboolean by_window = g_hash_table_size(wp) > 0;
    GPtrArray *r = g_ptr_array_new_with_free_func(nema_app_free);
    for (guint i = 0; i < all->len; i++) {
        NemaApp *a = g_ptr_array_index(all, i);
        if (!a->gui || a->ancestor || nema_comm_protected(a->comm)) continue;
        if (by_window && !g_hash_table_contains(wp, GINT_TO_POINTER(a->pid))) continue;
        NemaApp *c = g_new0(NemaApp, 1);
        *c = *a;
        c->comm = g_strdup(a->comm);
        c->argv = g_strdupv(a->argv);
        c->cwd = g_strdup(a->cwd);
        g_ptr_array_add(r, c);
    }
    g_hash_table_destroy(wp);
    return r;
}

/* windows that count: everything except the ignore list */
static GPtrArray *relevant(const WinBackend *wb, char **ignore, GError **err)
{
    GPtrArray *all = wb->list(err);
    if (!all) return NULL;
    GPtrArray *r = g_ptr_array_new_with_free_func(nema_window_free);
    for (guint i = 0; i < all->len; i++) {
        NemaWindow *w = g_ptr_array_index(all, i);
        if (nema_window_ignored(w, ignore)) continue;
        g_ptr_array_add(r, w);
        g_ptr_array_index(all, i) = NULL;      /* moved */
    }
    g_ptr_array_unref(all);
    return r;
}

static char *titles(GPtrArray *wins)
{
    GString *s = g_string_new(NULL);
    for (guint i = 0; i < wins->len && i < 3; i++) {
        NemaWindow *w = g_ptr_array_index(wins, i);
        if (i) g_string_append(s, ", ");
        g_string_append_printf(s, "\"%s\"", *w->title ? w->title : (*w->cls ? w->cls : w->id));
    }
    if (wins->len > 3) g_string_append(s, ", ...");
    return g_string_free(s, FALSE);
}

NemaCloseResult nema_apps_close(const NemaDesktop *de, const char *sid, int timeout_s,
                                const NemaCloseOpts *opts, GPtrArray **remaining, GError **err)
{
    char **ignore = opts ? opts->ignore : NULL;
    const WinBackend *wb = pick_backend(de, opts ? opts->helper : NULL);
    GPtrArray *apps = nema_apps_list(sid);

    if (!wb) {
        GPtrArray *gui = gui_only(apps, NULL);
        g_ptr_array_unref(apps);
        if (gui->len == 0) { g_ptr_array_unref(gui); return NEMA_CLOSE_OK; }
        /* nothing was closed or lost: report it as "blocked" (exit 3) */
        g_set_error(err, NEMA_ERROR, NEMA_ERROR_BLOCKED,
                    _("no way to ask windows to close gracefully on this %s session "
                      "(install wmctrl for X11, use sway, i3 or Hyprland, or provide a "
                      "window helper: see the README)"),
                    nema_session_type_name(de->type));
        *remaining = gui;
        return NEMA_CLOSE_BLOCKED;
    }

    GError *le = NULL;
    GPtrArray *wins = relevant(wb, ignore, &le);
    if (!wins) {
        g_set_error(err, NEMA_ERROR, NEMA_ERROR_FAILED, _("cannot read the window list from %s: %s"),
                    wb->name, le ? le->message : "?");
        g_clear_error(&le);
        *remaining = gui_only(apps, NULL);
        g_ptr_array_unref(apps);
        return NEMA_CLOSE_ERROR;
    }
    LOG_I("%s: %u window(s) to close", wb->name, wins->len);
    if (wins->len == 0) { g_ptr_array_unref(wins); g_ptr_array_unref(apps); return NEMA_CLOSE_OK; }

    for (guint i = 0; i < wins->len; i++) {
        GError *ce = NULL;
        if (!wb->close_one(g_ptr_array_index(wins, i), &ce)) {
            LOG_W("asking a window to close failed: %s", ce->message);
            g_clear_error(&ce);
        }
    }
    if (nema_opts.dry_run) { g_ptr_array_unref(wins); g_ptr_array_unref(apps); return NEMA_CLOSE_OK; }

    GPtrArray *left = NULL;
    gint64 deadline = g_get_monotonic_time() + (gint64)timeout_s * G_USEC_PER_SEC;
    for (;;) {
        g_ptr_array_unref(wins);
        wins = relevant(wb, ignore, &le);
        if (!wins) {
            g_set_error(err, NEMA_ERROR, NEMA_ERROR_FAILED, _("cannot read the window list from %s: %s"),
                        wb->name, le ? le->message : "?");
            g_clear_error(&le);
            *remaining = gui_only(apps, NULL);
            g_ptr_array_unref(apps);
            return NEMA_CLOSE_ERROR;
        }
        if (wins->len == 0) { g_ptr_array_unref(wins); g_ptr_array_unref(apps); return NEMA_CLOSE_OK; }
        if (g_get_monotonic_time() >= deadline) break;
        g_usleep(250 * 1000);
    }
    left = wins;
    char *t = titles(left);
    g_set_error(err, NEMA_ERROR, NEMA_ERROR_BLOCKED,
                _("%u window(s) are still open: %s (an application may be asking to save its work)"),
                left->len, t);
    g_free(t);
    *remaining = gui_only(apps, left);
    g_ptr_array_unref(apps);
    g_ptr_array_unref(left);
    return NEMA_CLOSE_BLOCKED;
}
