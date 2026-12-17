/* daemon.c - long-running helper: lock before sleep, react to logind signals,
 * idle lock, survive D-Bus restarts */
#include "daemon.h"
#include "dbus.h"
#include "idle.h"
#include "inhibitor.h"
#include "lock.h"
#include "power.h"
#include "schedule.h"

#include <glib-unix.h>
#include <string.h>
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


/* ------------------------------------------------------------------ */
/* org.nema.Session1: the API for Nema Desktop and other shells         */
/* ------------------------------------------------------------------ */

#define API_PATH  "/org/nema/Session"
#define API_IFACE "org.nema.Session1"

static const char *API_XML =
 "<node><interface name='org.nema.Session1'>"
 "<method name='Logout'/><method name='Reboot'/><method name='Shutdown'/>"
 "<method name='Suspend'/><method name='Hibernate'/><method name='SwitchUser'/>"
 "<method name='Lock'/>"
 "<method name='Can'><arg type='s' name='action' direction='in'/><arg type='s' name='result' direction='out'/></method>"
 "<method name='Schedule'><arg type='s' name='action' direction='in'/><arg type='u' name='seconds' direction='in'/></method>"
 "<method name='CancelScheduled'/>"
 "<method name='IsIdleInhibited'><arg type='b' direction='out'/></method>"
 "<signal name='ActionStarted'><arg type='s' name='action'/></signal>"
 "<signal name='ActionFinished'><arg type='s' name='action'/><arg type='i' name='exit_code'/><arg type='s' name='message'/></signal>"
 "<property name='Version' type='s' access='read'/>"
 "<property name='Desktop' type='s' access='read'/>"
 "<property name='SessionType' type='s' access='read'/>"
 "<property name='Backend' type='s' access='read'/>"
 "<property name='SessionId' type='s' access='read'/>"
 "<property name='Scheduled' type='s' access='read'/>"
 "</interface></node>";

static const char *ACTIONS[] = { "logout", "reboot", "shutdown", "suspend", "hibernate",
                                 "lock", "switch-user", NULL };

static gboolean valid_action(const char *a)
{
    for (int i = 0; ACTIONS[i]; i++) if (!strcmp(ACTIONS[i], a)) return TRUE;
    return FALSE;
}

typedef struct { char *action; int status; char *message; GDBusConnection *conn; } Job;

static void job_free(gpointer p)
{
    Job *j = p;
    g_free(j->action); g_free(j->message); g_free(j);
}

/* Each action runs as `nema-session <action>` so the API behaves exactly like
 * the command line (same options, same exit codes), and never blocks the daemon. */
static void job_thread(GTask *t, gpointer so, gpointer data, GCancellable *c)
{
    (void)so; (void)c;
    Job *j = data;
    char *self = nema_self_path();
    char *argv[] = { self, j->action, NULL };
    char *errout = NULL;
    int st = -1;
    GError *e = NULL;
    if (!nema_run2(argv, 900 * 1000, NULL, &errout, &st, &e)) {
        j->status = NEMA_EXIT_FAILED;
        j->message = g_strdup(e->message);
        g_clear_error(&e);
    } else {
        j->status = st;
        char **lines = g_strsplit(errout ? errout : "", "\n", -1);
        for (int i = g_strv_length(lines) - 1; i >= 0 && !j->message; i--)
            if (*g_strstrip(lines[i])) j->message = g_strdup(lines[i]);
        g_strfreev(lines);
    }
    g_free(errout);
    g_free(self);
    g_task_return_boolean(t, TRUE);
}

static void job_done(GObject *so, GAsyncResult *res, gpointer u)
{
    (void)so; (void)u;
    Job *j = g_task_get_task_data(G_TASK(res));
    g_dbus_connection_emit_signal(j->conn, NULL, API_PATH, API_IFACE, "ActionFinished",
                                  g_variant_new("(sis)", j->action, j->status, j->message ? j->message : ""), NULL);
}

static void start_action(GDBusConnection *conn, const char *action)
{
    Job *j = g_new0(Job, 1);
    j->action = g_strdup(action);
    j->conn = conn;
    g_dbus_connection_emit_signal(conn, NULL, API_PATH, API_IFACE, "ActionStarted",
                                  g_variant_new("(s)", action), NULL);
    GTask *t = g_task_new(NULL, NULL, job_done, NULL);
    g_task_set_task_data(t, j, job_free);
    g_task_run_in_thread(t, job_thread);
    g_object_unref(t);
}

static void api_call(GDBusConnection *c, const char *sender, const char *path, const char *iface,
                     const char *method, GVariant *params, GDBusMethodInvocation *inv, gpointer u)
{
    (void)sender; (void)path; (void)iface; (void)u;
    static const struct { const char *method, *action; } simple[] = {
        { "Logout", "logout" }, { "Reboot", "reboot" }, { "Shutdown", "shutdown" },
        { "Suspend", "suspend" }, { "Hibernate", "hibernate" }, { "SwitchUser", "switch-user" },
    };
    for (guint i = 0; i < G_N_ELEMENTS(simple); i++)
        if (!strcmp(method, simple[i].method)) {
            start_action(c, simple[i].action);
            g_dbus_method_invocation_return_value(inv, NULL);
            return;
        }
    if (!strcmp(method, "Lock")) {
        GError *e = NULL;
        if (nema_lock(D.ctx, FALSE, &e)) g_dbus_method_invocation_return_value(inv, NULL);
        else { g_dbus_method_invocation_return_dbus_error(inv, "org.nema.Session.Error.Failed", e->message); g_clear_error(&e); }
    } else if (!strcmp(method, "Can")) {
        const char *a = NULL;
        g_variant_get(params, "(&s)", &a);
        NemaCap cap = NEMA_CAP_UNKNOWN;
        if (!strcmp(a, "shutdown")) cap = D.ctx->backend->can(NEMA_ACT_SHUTDOWN);
        else if (!strcmp(a, "reboot")) cap = D.ctx->backend->can(NEMA_ACT_REBOOT);
        else if (!strcmp(a, "suspend")) cap = D.ctx->backend->can(NEMA_ACT_SUSPEND);
        else if (!strcmp(a, "hibernate")) cap = D.ctx->backend->can(NEMA_ACT_HIBERNATE);
        else if (valid_action(a)) cap = NEMA_CAP_YES;
        g_dbus_method_invocation_return_value(inv, g_variant_new("(s)", nema_cap_name(cap)));
    } else if (!strcmp(method, "Schedule")) {
        const char *a = NULL;
        guint secs = 0;
        g_variant_get(params, "(&su)", &a, &secs);
        if (!valid_action(a) || secs == 0 || secs > 30u * 24 * 3600) {
            g_dbus_method_invocation_return_dbus_error(inv, "org.freedesktop.DBus.Error.InvalidArgs", "bad action or delay");
            return;
        }
        char *self = nema_self_path();
        char *delay = g_strdup_printf("%us", secs);
        char *argv[] = { self, "--in", delay, (char *)a, NULL };
        GError *e = NULL;
        if (nema_spawn_detached(argv, 100, &e)) g_dbus_method_invocation_return_value(inv, NULL);
        else { g_dbus_method_invocation_return_dbus_error(inv, "org.nema.Session.Error.Failed", e->message); g_clear_error(&e); }
        g_free(self); g_free(delay);
    } else if (!strcmp(method, "CancelScheduled")) {
        nema_schedule_cancel();
        g_dbus_method_invocation_return_value(inv, NULL);
    } else if (!strcmp(method, "IsIdleInhibited")) {
        g_dbus_method_invocation_return_value(inv, g_variant_new("(b)", nema_idle_inhibited(D.ctx)));
    } else {
        g_dbus_method_invocation_return_dbus_error(inv, "org.freedesktop.DBus.Error.UnknownMethod", method);
    }
}

static GVariant *api_get(GDBusConnection *c, const char *s, const char *p, const char *i,
                         const char *prop, GError **e, gpointer u)
{
    (void)c; (void)s; (void)p; (void)i; (void)e; (void)u;
    if (!strcmp(prop, "Version")) return g_variant_new_string(NEMA_VERSION);
    if (!strcmp(prop, "Desktop")) return g_variant_new_string(nema_desktop_name(D.ctx->de.id));
    if (!strcmp(prop, "SessionType")) return g_variant_new_string(nema_session_type_name(D.ctx->de.type));
    if (!strcmp(prop, "Backend")) return g_variant_new_string(D.ctx->backend->name);
    if (!strcmp(prop, "SessionId")) return g_variant_new_string(D.ctx->session_id ? D.ctx->session_id : "");
    char *d = nema_schedule_describe();
    GVariant *v = g_variant_new_string(d ? d : "");
    g_free(d);
    return v;
}

static void register_api(GDBusConnection *conn)
{
    static const GDBusInterfaceVTable vt = { api_call, api_get, NULL, { 0 } };
    GDBusNodeInfo *ni = g_dbus_node_info_new_for_xml(API_XML, NULL);
    GError *e = NULL;
    if (!g_dbus_connection_register_object(conn, API_PATH, ni->interfaces[0], &vt, NULL, NULL, &e)) {
        LOG_W("cannot register %s: %s", API_IFACE, e->message);
        g_clear_error(&e);
    }
}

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
    register_api(sc);
    nema_screensaver_service_start(sc, ctx);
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
