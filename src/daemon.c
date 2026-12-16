/* daemon.c - long-running helper: lock before sleep, react to logind signals,
 * idle lock, survive D-Bus restarts */
#include "daemon.h"
#include "dbus.h"
#include "inhibitor.h"
#include "lock.h"

#include <glib-unix.h>
#include <unistd.h>

typedef struct {
    NemaCtx   *ctx;
    GMainLoop *loop;
    int        inhibit_fd;
    guint      subs[4];
    guint      reconnect_src;
} Daemon;

static Daemon D;

static void release_inhibitor(void)
{
    if (D.inhibit_fd >= 0) { close(D.inhibit_fd); D.inhibit_fd = -1; }
}

static void take_inhibitor(void)
{
    if (D.inhibit_fd >= 0) return;
    GError *e = NULL;
    D.inhibit_fd = nema_inhibit_delay("sleep:shutdown", "Lock the screen and run exit hooks", &e);
    if (D.inhibit_fd < 0) { LOG_W("cannot take delay inhibitor: %s", e->message); g_clear_error(&e); }
}

static void on_sleep(GDBusConnection *c, const char *s, const char *p, const char *i,
                     const char *sig, GVariant *params, gpointer u)
{
    (void)c; (void)s; (void)p; (void)i; (void)sig; (void)u;
    gboolean starting = FALSE;
    g_variant_get(params, "(b)", &starting);
    if (starting) {
        LOG_I("going to sleep");
        if (D.ctx->cfg.lock_on_suspend) {
            GError *e = NULL;
            if (!nema_lock(D.ctx, TRUE, &e)) { LOG_W("lock before sleep failed: %s", e->message); g_clear_error(&e); }
        }
        nema_run_hooks(D.ctx, "sleep");
        release_inhibitor();            /* let the system continue */
    } else {
        LOG_I("resumed");
        take_inhibitor();
    }
}

static void on_shutdown(GDBusConnection *c, const char *s, const char *p, const char *i,
                        const char *sig, GVariant *params, gpointer u)
{
    (void)c; (void)s; (void)p; (void)i; (void)sig; (void)u;
    gboolean starting = FALSE;
    g_variant_get(params, "(b)", &starting);
    if (starting) {
        LOG_I("system is shutting down");
        nema_run_hooks(D.ctx, "shutdown");
        release_inhibitor();
    }
}

static void on_lock(GDBusConnection *c, const char *s, const char *p, const char *i,
                    const char *sig, GVariant *params, gpointer u)
{
    (void)c; (void)s; (void)p; (void)i; (void)sig; (void)params; (void)u;
    GError *e = NULL;
    LOG_I("lock requested by logind");
    if (!nema_lock(D.ctx, TRUE, &e)) { LOG_W("lock failed: %s", e->message); g_clear_error(&e); }
}

static gboolean subscribe(void)
{
    GError *e = NULL;
    GDBusConnection *c = nema_dbus_connection(NEMA_BUS_SYSTEM, &e);
    if (!c) { LOG_W("system bus unavailable: %s", e->message); g_clear_error(&e); return FALSE; }

    const char *L = "org.freedesktop.login1";
    D.subs[0] = g_dbus_connection_signal_subscribe(c, L, "org.freedesktop.login1.Manager",
                "PrepareForSleep", "/org/freedesktop/login1", NULL, G_DBUS_SIGNAL_FLAGS_NONE, on_sleep, NULL, NULL);
    D.subs[1] = g_dbus_connection_signal_subscribe(c, L, "org.freedesktop.login1.Manager",
                "PrepareForShutdown", "/org/freedesktop/login1", NULL, G_DBUS_SIGNAL_FLAGS_NONE, on_shutdown, NULL, NULL);
    char *spath = D.ctx->session_id ? nema_logind_session_path(D.ctx->session_id, NULL) : NULL;
    if (spath) {
        D.subs[2] = g_dbus_connection_signal_subscribe(c, L, "org.freedesktop.login1.Session",
                    "Lock", spath, NULL, G_DBUS_SIGNAL_FLAGS_NONE, on_lock, NULL, NULL);
        g_free(spath);
    } else {
        LOG_W("no logind session path: Lock signals will not be handled");
    }
    take_inhibitor();
    LOG_I("subscribed to logind signals");
    return TRUE;
}

static gboolean reconnect_cb(gpointer u)
{
    (void)u;
    if (subscribe()) { D.reconnect_src = 0; return G_SOURCE_REMOVE; }
    return G_SOURCE_CONTINUE;
}

static void on_bus_closed(NemaBus bus, gpointer u)
{
    (void)u;
    if (bus == NEMA_BUS_SESSION) {          /* the session is going away */
        g_main_loop_quit(D.loop);
        return;
    }
    LOG_W("system bus lost, retrying every 3 s");
    for (int i = 0; i < 4; i++) D.subs[i] = 0;
    D.inhibit_fd = -1;                      /* fd died with the connection */
    if (!D.reconnect_src) D.reconnect_src = g_timeout_add_seconds(3, reconnect_cb, NULL);
}

static gboolean on_term(gpointer u) { g_main_loop_quit(u); return G_SOURCE_REMOVE; }
static gboolean reap_cb(gpointer u) { (void)u; nema_reap_children(); return G_SOURCE_CONTINUE; }

int nema_daemon_run(NemaCtx *ctx, GError **err)
{
    if (nema_dbus_name_has_owner(NEMA_BUS_SESSION, "org.nema.Session")) {
        LOG_I("daemon already running");
        return NEMA_EXIT_OK;
    }
    GDBusConnection *sc = nema_dbus_connection(NEMA_BUS_SESSION, err);
    if (!sc) return NEMA_EXIT_FAILED;
    g_bus_own_name_on_connection(sc, "org.nema.Session", G_BUS_NAME_OWNER_FLAGS_DO_NOT_QUEUE,
                                 NULL, NULL, NULL, NULL);

    memset(&D, 0, sizeof D);
    D.ctx = ctx;
    D.inhibit_fd = -1;
    D.loop = g_main_loop_new(NULL, FALSE);
    nema_dbus_set_closed_callback(on_bus_closed, NULL);
    g_unix_signal_add(SIGTERM, on_term, D.loop);
    g_unix_signal_add(SIGINT, on_term, D.loop);
    g_timeout_add_seconds(10, reap_cb, NULL);

    if (ctx->backend == &nema_backend_logind) {
        if (!subscribe()) D.reconnect_src = g_timeout_add_seconds(3, reconnect_cb, NULL);
    } else {
        LOG_W("backend %s has no sleep/lock signals; only idle locking is active", ctx->backend->name);
    }
    nema_idle_lock_start(ctx);
    LOG_I("daemon running");
    g_main_loop_run(D.loop);
    nema_idle_lock_stop();
    release_inhibitor();
    g_main_loop_unref(D.loop);
    return NEMA_EXIT_OK;
}
