/* logout.c - ending the session: native desktop paths and the generic path */
#define _GNU_SOURCE
#include "logout.h"
#include "app-manager.h"
#include "dbus.h"

#include <signal.h>
#include <stdio.h>
#include <unistd.h>

/* ------------------------------------------------------------------ */
/* native session managers (full desktops)                              */
/* ------------------------------------------------------------------ */

static gboolean call_ok(NemaBus bus, const char *dest, const char *path, const char *iface,
                        const char *method, GVariant *params, GError **err)
{
    GVariant *r = nema_dbus_call(bus, dest, path, iface, method, params, -1, NEMA_CALL_EFFECT, err);
    if (!r) return FALSE;
    g_variant_unref(r);
    return TRUE;
}

static gboolean native_action(const NemaDesktop *de, NemaAction act, GError **err)
{
    if (de->id == NEMA_DE_NEMA) {
        g_set_error(err, NEMA_ERROR, NEMA_ERROR_UNSUPPORTED, "Nema Desktop uses the generic path");
        return FALSE;
    }
    if (de->gnome_compatible) {
        const char *m = act == NEMA_ACT_LOGOUT ? "Logout" :
                        act == NEMA_ACT_SHUTDOWN ? "Shutdown" : "Reboot";
        /* Logout mode 1: without the confirmation dialog */
        return call_ok(NEMA_BUS_SESSION, "org.gnome.SessionManager", "/org/gnome/SessionManager",
                       "org.gnome.SessionManager", m,
                       act == NEMA_ACT_LOGOUT ? g_variant_new("(u)", 1u) : NULL, err);
    }
    switch (de->id) {
    case NEMA_DE_KDE: {
        const char *m = act == NEMA_ACT_LOGOUT ? "logout" :
                        act == NEMA_ACT_SHUTDOWN ? "logoutAndShutdown" : "logoutAndReboot";
        GError *e = NULL;
        if (call_ok(NEMA_BUS_SESSION, "org.kde.Shutdown", "/Shutdown", "org.kde.Shutdown", m, NULL, &e))
            return TRUE;
        if (act == NEMA_ACT_LOGOUT) {
            g_clear_error(&e);
            return call_ok(NEMA_BUS_SESSION, "org.kde.ksmserver", "/KSMServer",
                           "org.kde.KSMServerInterface", "logout",
                           g_variant_new("(iii)", 0, 0, 1), err);
        }
        g_propagate_error(err, e);
        return FALSE;
    }
    case NEMA_DE_XFCE: {
        char *flag = act == NEMA_ACT_LOGOUT ? "--logout" : act == NEMA_ACT_SHUTDOWN ? "--halt" : "--reboot";
        char *argv[] = { "xfce4-session-logout", flag, "--fast", NULL };
        return nema_run_effect(argv, 15000, err);
    }
    case NEMA_DE_LXQT: {
        char *flag = act == NEMA_ACT_LOGOUT ? "--logout" : act == NEMA_ACT_SHUTDOWN ? "--shutdown" : "--reboot";
        char *argv[] = { "lxqt-leave", flag, NULL };
        return nema_run_effect(argv, 15000, err);
    }
    default:
        g_set_error(err, NEMA_ERROR, NEMA_ERROR_UNSUPPORTED, "no native session manager");
        return FALSE;
    }
}

gboolean nema_native_power(NemaCtx *ctx, NemaAction act, GError **err)
{
    if (!ctx->de.has_session_mgr || nema_opts.no_native) {
        g_set_error(err, NEMA_ERROR, NEMA_ERROR_UNSUPPORTED, "no native session manager");
        return FALSE;
    }
    return native_action(&ctx->de, act, err);
}

/* ------------------------------------------------------------------ */
/* window managers: stop the WM, then the whole session is terminated   */
/* ------------------------------------------------------------------ */

static void wm_exit(const NemaDesktop *de)
{
    char *argv_openbox[] = { "openbox", "--exit", NULL };
    char *argv_i3[]      = { "i3-msg", "exit", NULL };
    char *argv_sway[]    = { "swaymsg", "exit", NULL };
    char *argv_icewm[]   = { "icesh", "logout", NULL };
    char *argv_hypr[]    = { "hyprctl", "dispatch", "exit", NULL };
    char *argv_labwc[]   = { "labwc", "--exit", NULL };
    char *argv_bspwm[]   = { "bspc", "quit", NULL };
    char *argv_awesome[] = { "awesome-client", "awesome.quit()", NULL };
    char *argv_fluxbox[] = { "fluxbox-remote", "Exit", NULL };
    char **argv = NULL;
    switch (de->id) {
    case NEMA_DE_HYPRLAND: argv = argv_hypr; break;
    case NEMA_DE_LABWC:    argv = argv_labwc; break;
    case NEMA_DE_BSPWM:    argv = argv_bspwm; break;
    case NEMA_DE_AWESOME:  argv = argv_awesome; break;
    case NEMA_DE_FLUXBOX:  argv = argv_fluxbox; break;
    case NEMA_DE_OPENBOX: argv = argv_openbox; break;
    case NEMA_DE_I3:      argv = argv_i3; break;
    case NEMA_DE_SWAY:    argv = argv_sway; break;
    case NEMA_DE_ICEWM:   argv = argv_icewm; break;
    default: return;      /* Nema Desktop, Wayfire, unknown: the session end below stops them */
    }
    GError *e = NULL;
    if (!nema_run_effect(argv, 5000, &e)) {
        LOG_W("stopping %s failed: %s (the session is terminated anyway)",
              nema_desktop_name(de->id), e->message);
        g_clear_error(&e);
    }
}

/* ------------------------------------------------------------------ */
/* closing applications                                                 */
/* ------------------------------------------------------------------ */

gboolean nema_exit_prepare(NemaCtx *ctx, NemaAction act, GError **err)
{
    (void)act;
    signal(SIGHUP, SIG_IGN);    /* closing our own terminal must not stop us */
    signal(SIGPIPE, SIG_IGN);
    if (nema_opts.no_close_apps) return TRUE;

    if (ctx->cfg.restore_state) {
        GPtrArray *apps = nema_apps_list(ctx->logind_sid);
        GError *se = NULL;
        if (!nema_state_save(ctx, apps, &se)) { LOG_W("cannot save session state: %s", se->message); g_clear_error(&se); }
        g_ptr_array_unref(apps);
    }

    GPtrArray *remaining = NULL;
    GError *ce = NULL;
    NemaCloseResult r = nema_apps_close(&ctx->de, ctx->logind_sid, nema_close_timeout(ctx),
                                       &(NemaCloseOpts){ ctx->cfg.ignore_windows, ctx->cfg.window_helper },
                                       &remaining, &ce);
    if (r == NEMA_CLOSE_OK) {
        if (remaining) g_ptr_array_unref(remaining);
        return TRUE;
    }

    fprintf(stderr, _("Cannot close all applications: %s\n"), ce ? ce->message : "?");
    for (guint i = 0; remaining && i < remaining->len; i++) {
        NemaApp *a = g_ptr_array_index(remaining, i);
        fprintf(stderr, "  - %s (pid %d)\n", a->comm, (int)a->pid);
    }
    if (!nema_opts.force) {
        fprintf(stderr, _("Nothing was closed forcibly. Save your work and close them, or use --force.\n"));
        g_propagate_error(err, ce);
        if (remaining) g_ptr_array_unref(remaining);
        return FALSE;
    }
    g_clear_error(&ce);

    fprintf(stderr, _("--force: asking the remaining applications to terminate (SIGTERM); unsaved work may be lost.\n"));
    nema_apps_signal(remaining, SIGTERM);

    if (nema_opts.kill) {
        if (!nema_confirm(_("SIGKILL can destroy unsaved data. Type 'yes' to confirm:"))) {
            g_set_error(err, NEMA_ERROR, NEMA_ERROR_DENIED,
                        _("SIGKILL needs explicit confirmation (type 'yes' or pass --yes)"));
            g_ptr_array_unref(remaining);
            return FALSE;
        }
        for (int i = 0; i < 20 && nema_apps_alive(remaining) > 0 && !nema_opts.dry_run; i++)
            g_usleep(250 * 1000);
        nema_apps_signal(remaining, SIGKILL);
    }
    g_ptr_array_unref(remaining);
    return TRUE;
}

/* ------------------------------------------------------------------ */
/* logout                                                               */
/* ------------------------------------------------------------------ */

gboolean nema_logout_run(NemaCtx *ctx, GError **err)
{
    signal(SIGHUP, SIG_IGN);
    signal(SIGPIPE, SIG_IGN);
    nema_run_hooks(ctx, "logout");

    if (ctx->de.has_session_mgr && !nema_opts.no_native) {
        GError *ne = NULL;
        LOG_I("logging out through the %s session manager", nema_desktop_name(ctx->de.id));
        if (native_action(&ctx->de, NEMA_ACT_LOGOUT, &ne)) return TRUE;
        LOG_W("native logout failed (%s); using the generic path", ne->message);
        g_clear_error(&ne);
    }

    /* generic path: independent of any desktop (window managers, Nema Desktop) */
    if (!nema_exit_prepare(ctx, NEMA_ACT_LOGOUT, err)) return FALSE;
    if (!nema_opts.no_native) wm_exit(&ctx->de);   /* then end the *whole* session below */

    if (!ctx->session_id) {
        g_set_error(err, NEMA_ERROR, NEMA_ERROR_NO_SESSION, _("cannot determine the session to end"));
        return FALSE;
    }
    GError *te = NULL;
    if (ctx->backend->terminate_session(ctx->session_id, &te)) return TRUE;
    LOG_W("%s cannot terminate the session: %s; signalling the session leader", ctx->backend->name, te->message);
    g_clear_error(&te);
    char *leader = g_strdup_printf("%d", (int)getsid(0));
    gboolean ok = nema_backend_fallback.terminate_session(
        ctx->backend == &nema_backend_fallback ? ctx->session_id : leader, err);
    g_free(leader);
    return ok;
}
