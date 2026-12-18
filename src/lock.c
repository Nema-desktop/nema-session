/* lock.c - detect the available screen lockers and pick the right one */
#include "lock.h"
#include "dbus.h"
#include "idle.h"

#include <stdio.h>
#include <string.h>

typedef struct {
    const char *name;
    gboolean    dbus;                    /* D-Bus method (else external command)  */
    NemaSessionType only;                /* STYPE_UNKNOWN = any                    */
    const char *dest, *path, *iface, *method;
    gboolean    str_arg;                 /* the method takes one empty string      */
    char       *argv[4];
} Locker;

static const Locker LOCKERS[] = {
    { "gnome-screensaver", TRUE, 0, "org.gnome.ScreenSaver", "/org/gnome/ScreenSaver",
      "org.gnome.ScreenSaver", "Lock", FALSE, { NULL } },
    { "cinnamon-screensaver", TRUE, 0, "org.cinnamon.ScreenSaver", "/org/cinnamon/ScreenSaver",
      "org.cinnamon.ScreenSaver", "Lock", TRUE, { NULL } },
    { "mate-screensaver", TRUE, 0, "org.mate.ScreenSaver", "/org/mate/ScreenSaver",
      "org.mate.ScreenSaver", "Lock", FALSE, { NULL } },
    { "xfce4-screensaver", TRUE, 0, "org.xfce.ScreenSaver", "/org/xfce/ScreenSaver",
      "org.xfce.ScreenSaver", "Lock", FALSE, { NULL } },
    { "freedesktop-screensaver", TRUE, 0, "org.freedesktop.ScreenSaver",
      "/org/freedesktop/ScreenSaver", "org.freedesktop.ScreenSaver", "Lock", FALSE, { NULL } },
    { "xflock4", FALSE, 0, NULL, NULL, NULL, NULL, FALSE, { "xflock4", NULL } },
    { "lxqt-leave", FALSE, 0, NULL, NULL, NULL, NULL, FALSE, { "lxqt-leave", "--lockscreen", NULL } },
    { "swaylock", FALSE, NEMA_STYPE_WAYLAND, NULL, NULL, NULL, NULL, FALSE, { "swaylock", "-f", NULL } },
    { "hyprlock", FALSE, NEMA_STYPE_WAYLAND, NULL, NULL, NULL, NULL, FALSE, { "hyprlock", NULL } },
    { "xsecurelock", FALSE, NEMA_STYPE_X11, NULL, NULL, NULL, NULL, FALSE, { "xsecurelock", NULL } },
    { "slock", FALSE, NEMA_STYPE_X11, NULL, NULL, NULL, NULL, FALSE, { "slock", NULL } },
    { "i3lock", FALSE, NEMA_STYPE_X11, NULL, NULL, NULL, NULL, FALSE, { "i3lock", NULL } },
    { "light-locker", FALSE, NEMA_STYPE_X11, NULL, NULL, NULL, NULL, FALSE, { "light-locker-command", "-l", NULL } },
    { "xscreensaver", FALSE, NEMA_STYPE_X11, NULL, NULL, NULL, NULL, FALSE, { "xscreensaver-command", "-lock", NULL } },
    { "dm-tool", FALSE, 0, NULL, NULL, NULL, NULL, FALSE, { "dm-tool", "lock", NULL } },
};
#define N_LOCKERS G_N_ELEMENTS(LOCKERS)

static const char *preferred(NemaDesktopId id)
{
    switch (id) {
    case NEMA_DE_GNOME: case NEMA_DE_BUDGIE: return "gnome-screensaver";
    case NEMA_DE_CINNAMON: return "cinnamon-screensaver";
    case NEMA_DE_MATE:     return "mate-screensaver";
    case NEMA_DE_XFCE:     return "xfce4-screensaver,xflock4";
    case NEMA_DE_KDE:      return "freedesktop-screensaver";
    case NEMA_DE_LXQT:     return "lxqt-leave";
    case NEMA_DE_SWAY:     return "swaylock";
    case NEMA_DE_I3:       return "i3lock";
    case NEMA_DE_HYPRLAND: return "hyprlock,swaylock";
    case NEMA_DE_LABWC: case NEMA_DE_WAYFIRE: return "swaylock";
    default:               return "";
    }
}

/* indexes into LOCKERS: the desktop's own locker first, then the rest */
static int build_order(const NemaDesktop *de, int *order)
{
    char **pref = g_strsplit(preferred(de->id), ",", -1);
    gboolean used[N_LOCKERS] = { FALSE };
    int n = 0;
    for (int p = 0; pref[p]; p++)
        for (guint i = 0; i < N_LOCKERS; i++)
            if (!used[i] && !strcmp(LOCKERS[i].name, pref[p])) { used[i] = TRUE; order[n++] = i; }
    for (guint i = 0; i < N_LOCKERS; i++)
        if (!used[i]) order[n++] = i;
    g_strfreev(pref);
    return n;
}

static gboolean available(const Locker *l, const NemaDesktop *de)
{
    if (l->only != NEMA_STYPE_UNKNOWN && de->type != NEMA_STYPE_UNKNOWN && de->type != l->only)
        return FALSE;

    /* These are desktop-specific wrappers, not universal screen lockers. */
    if (!strcmp(l->name, "xflock4") && de->id != NEMA_DE_XFCE)
        return FALSE;
    if (!strcmp(l->name, "lxqt-leave") && de->id != NEMA_DE_LXQT)
        return FALSE;
    if (l->dbus && !strcmp(l->dest, "org.freedesktop.ScreenSaver") && nema_screensaver_is_ours())
        return FALSE;                       /* calling ourselves would loop */
    if (l->dbus) return nema_dbus_name_has_owner(NEMA_BUS_SESSION, l->dest);
    return nema_program_exists(l->argv[0]);
}

static gboolean run_locker(const Locker *l, GError **err)
{
    if (l->dbus) {
        GVariant *r = nema_dbus_call(NEMA_BUS_SESSION, l->dest, l->path, l->iface, l->method,
                                     l->str_arg ? g_variant_new("(s)", "") : NULL,
                                     5000, NEMA_CALL_EFFECT, err);
        if (!r) return FALSE;
        g_variant_unref(r);
        return TRUE;
    }
    return nema_spawn_detached((char **)l->argv, 500, err);
}

void nema_lock_list(const NemaCtx *ctx)
{
    int order[N_LOCKERS];
    int n = build_order(&ctx->de, order);
    printf(_("Screen lockers for %s (%s session), in the order they are tried:\n"),
           nema_desktop_name(ctx->de.id), nema_session_type_name(ctx->de.type));
    for (int i = 0; i < n; i++) {
        const Locker *l = &LOCKERS[order[i]];
        printf("  [%c] %s\n", available(l, &ctx->de) ? 'x' : ' ', l->name);
    }
    printf("  [%c] %s (%s)\n", ctx->backend->lock_session ? 'x' : ' ', "lock-session", ctx->backend->name);
}

gboolean nema_lock(NemaCtx *ctx, gboolean from_signal, GError **err)
{
    gboolean any = FALSE;
    if (!nema_opts.no_native) {
        int order[N_LOCKERS];
        int n = build_order(&ctx->de, order);
        for (int i = 0; i < n; i++) {
            const Locker *l = &LOCKERS[order[i]];
            if (!available(l, &ctx->de)) continue;
            any = TRUE;
            GError *e = NULL;
            LOG_I("locking with %s", l->name);
            if (run_locker(l, &e)) return TRUE;
            LOG_W("locker %s failed: %s", l->name, e->message);
            g_clear_error(&e);
        }
    }
    if (from_signal) {
        g_set_error(err, NEMA_ERROR, NEMA_ERROR_FAILED, _("no working screen locker found"));
        return FALSE;
    }
    /* last resort: ask the session service; works if a locker listens for it */
    if (!ctx->backend->lock_session || !ctx->session_id) {
        g_set_error(err, NEMA_ERROR, NEMA_ERROR_UNSUPPORTED, _("no screen locker is available"));
        return FALSE;
    }
    if (!any)
        fprintf(stderr, _("Warning: no screen locker was detected; asked %s to lock the session. "
                          "This only works if a locker listens for it.\n"), ctx->backend->name);
    return ctx->backend->lock_session(ctx->session_id, err);
}

/* ------------------------------------------------------------------ */
/* idle locking                                                         */
/* ------------------------------------------------------------------ */

static guint g_idle_src;
static gboolean g_idle_locked;

static gboolean poll_x11_idle(gpointer data)
{
    NemaCtx *ctx = data;
    char *argv[] = { "xprintidle", NULL };
    char *out = NULL;
    int st = -1;
    if (!nema_run(argv, 2000, &out, &st, NULL) || st != 0) { g_free(out); return G_SOURCE_CONTINUE; }
    gint64 ms = g_ascii_strtoll(out ? out : "0", NULL, 10);
    g_free(out);
    if (ms >= (gint64)ctx->cfg.lock_timeout * 1000) {
        if (!g_idle_locked) {
            if (ctx->cfg.idle_respect_inhibit && nema_idle_inhibited(ctx)) {
                LOG_D("idle, but locking is inhibited");
                return G_SOURCE_CONTINUE;
            }
            GError *e = NULL;
            LOG_I("idle for %d s, locking", ctx->cfg.lock_timeout);
            if (!nema_lock(ctx, FALSE, &e)) { LOG_W("idle lock failed: %s", e->message); g_clear_error(&e); }
            g_idle_locked = TRUE;
        }
    } else if (ms < 1000) {
        g_idle_locked = FALSE;
    }
    return G_SOURCE_CONTINUE;
}

void nema_idle_lock_start(NemaCtx *ctx)
{
    if (ctx->cfg.lock_timeout <= 0) return;
    if (ctx->de.type == NEMA_STYPE_WAYLAND) {
        if (!nema_program_exists("swayidle")) {
            LOG_W("idle lock needs swayidle on Wayland; not installed");
            return;
        }
        char *self = nema_self_path();
        char *q = g_shell_quote(self);
        char *cmd = g_strdup_printf("%s lock --if-not-inhibited", q);
        char *t = g_strdup_printf("%d", ctx->cfg.lock_timeout);
        char *argv[] = { "swayidle", "-w", "timeout", t, cmd, NULL };
        GError *e = NULL;
        if (!nema_spawn_detached(argv, 500, &e)) { LOG_W("swayidle: %s", e->message); g_clear_error(&e); }
        g_free(self); g_free(q); g_free(cmd); g_free(t);
    } else if (ctx->de.type == NEMA_STYPE_X11) {
        if (!nema_program_exists("xprintidle")) {
            LOG_W("idle lock needs xprintidle on X11; not installed");
            return;
        }
        g_idle_src = g_timeout_add_seconds(5, poll_x11_idle, ctx);
    } else {
        LOG_W("idle lock: unknown session type, disabled");
    }
}

void nema_idle_lock_stop(void)
{
    if (g_idle_src) { g_source_remove(g_idle_src); g_idle_src = 0; }
}
