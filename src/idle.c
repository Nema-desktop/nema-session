/* idle.c - respect "do not lock/blank now" requests */
#include "idle.h"
#include "dbus.h"
#include "inhibitor.h"
#include "lock.h"

#include <string.h>

typedef struct { char *sender, *app, *reason; } Inh;

static GHashTable *g_inh;      /* guint cookie -> Inh* */
static guint g_cookie = 1;
static guint g_cleanup_src;
static NemaCtx *g_ctx;
static gboolean g_ours;     /* we provide org.freedesktop.ScreenSaver */

gboolean nema_screensaver_is_ours(void) { return g_ours; }

static void inh_free(gpointer p)
{
    Inh *i = p;
    g_free(i->sender); g_free(i->app); g_free(i->reason); g_free(i);
}

guint nema_screensaver_inhibit_count(void)
{
    return g_inh ? g_hash_table_size(g_inh) : 0;
}

/* an application that exited without calling UnInhibit must not block locking forever */
static gboolean cleanup(gpointer u)
{
    (void)u;
    GHashTableIter it;
    gpointer k, v;
    g_hash_table_iter_init(&it, g_inh);
    while (g_hash_table_iter_next(&it, &k, &v)) {
        Inh *i = v;
        if (!nema_dbus_name_has_owner(NEMA_BUS_SESSION, i->sender)) {
            LOG_I("inhibit by %s released: the application is gone", i->app);
            g_hash_table_iter_remove(&it);
        }
    }
    return G_SOURCE_CONTINUE;
}

gboolean nema_idle_inhibited(NemaCtx *ctx)
{
    if (nema_screensaver_inhibit_count() > 0) return TRUE;

    if (ctx->backend && ctx->backend->list_inhibitors) {
        GPtrArray *l = ctx->backend->list_inhibitors(NULL);
        gboolean hit = FALSE;
        for (guint i = 0; l && i < l->len && !hit; i++) {
            NemaInhibitor *n = g_ptr_array_index(l, i);
            hit = !g_strcmp0(n->mode, "block") && strstr(n->what, "idle");
        }
        if (l) g_ptr_array_unref(l);
        if (hit) return TRUE;
    }
    if (nema_dbus_name_has_owner(NEMA_BUS_SESSION, "org.gnome.SessionManager")) {
        GVariant *r = nema_dbus_call(NEMA_BUS_SESSION, "org.gnome.SessionManager",
                                     "/org/gnome/SessionManager", "org.gnome.SessionManager",
                                     "IsInhibited", g_variant_new("(u)", 8u), 2000,
                                     NEMA_CALL_QUERY, NULL);
        if (r) {
            gboolean b = FALSE;
            g_variant_get(r, "(b)", &b);
            g_variant_unref(r);
            if (b) return TRUE;
        }
    }
    return FALSE;
}

static const char *SS_XML =
 "<node><interface name='org.freedesktop.ScreenSaver'>"
 "<method name='Inhibit'><arg type='s' direction='in'/><arg type='s' direction='in'/><arg type='u' direction='out'/></method>"
 "<method name='UnInhibit'><arg type='u' direction='in'/></method>"
 "<method name='Lock'/>"
 "<method name='SimulateUserActivity'/>"
 "<method name='GetActive'><arg type='b' direction='out'/></method>"
 "<method name='SetActive'><arg type='b' direction='in'/><arg type='b' direction='out'/></method>"
 "<method name='GetActiveTime'><arg type='u' direction='out'/></method>"
 "</interface></node>";

static void on_call(GDBusConnection *c, const char *sender, const char *path, const char *iface,
                    const char *method, GVariant *params, GDBusMethodInvocation *inv, gpointer u)
{
    (void)c; (void)path; (void)iface; (void)u;
    if (!strcmp(method, "Inhibit")) {
        const char *app = NULL, *reason = NULL;
        g_variant_get(params, "(&s&s)", &app, &reason);
        Inh *i = g_new0(Inh, 1);
        i->sender = g_strdup(sender); i->app = g_strdup(app); i->reason = g_strdup(reason);
        guint cookie = g_cookie++;
        g_hash_table_insert(g_inh, GUINT_TO_POINTER(cookie), i);
        LOG_I("idle inhibited by %s: %s (cookie %u)", app, reason, cookie);
        g_dbus_method_invocation_return_value(inv, g_variant_new("(u)", cookie));
    } else if (!strcmp(method, "UnInhibit")) {
        guint cookie = 0;
        g_variant_get(params, "(u)", &cookie);
        if (g_hash_table_remove(g_inh, GUINT_TO_POINTER(cookie)))
            g_dbus_method_invocation_return_value(inv, NULL);
        else
            g_dbus_method_invocation_return_dbus_error(inv, "org.freedesktop.DBus.Error.InvalidArgs",
                                                       "no such cookie");
    } else if (!strcmp(method, "Lock")) {
        GError *e = NULL;
        if (nema_lock(g_ctx, FALSE, &e)) g_dbus_method_invocation_return_value(inv, NULL);
        else { g_dbus_method_invocation_return_dbus_error(inv, "org.freedesktop.DBus.Error.Failed", e->message); g_clear_error(&e); }
    } else if (!strcmp(method, "GetActive")) {
        g_dbus_method_invocation_return_value(inv, g_variant_new("(b)", FALSE));
    } else if (!strcmp(method, "SetActive")) {
        g_dbus_method_invocation_return_value(inv, g_variant_new("(b)", FALSE));
    } else if (!strcmp(method, "GetActiveTime")) {
        g_dbus_method_invocation_return_value(inv, g_variant_new("(u)", 0u));
    } else {
        g_dbus_method_invocation_return_value(inv, NULL);   /* SimulateUserActivity */
    }
}

void nema_screensaver_service_start(GDBusConnection *conn, NemaCtx *ctx)
{
    g_ctx = ctx;
    if (!g_inh) g_inh = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, inh_free);
    if (nema_dbus_name_has_owner(NEMA_BUS_SESSION, "org.freedesktop.ScreenSaver")) {
        LOG_I("org.freedesktop.ScreenSaver is provided by the desktop; not taking it over");
        return;
    }
    static const GDBusInterfaceVTable vt = { on_call, NULL, NULL, { 0 } };
    GDBusNodeInfo *ni = g_dbus_node_info_new_for_xml(SS_XML, NULL);
    GError *e = NULL;
    if (!g_dbus_connection_register_object(conn, "/org/freedesktop/ScreenSaver", ni->interfaces[0], &vt, NULL, NULL, &e) ||
        !g_dbus_connection_register_object(conn, "/ScreenSaver", ni->interfaces[0], &vt, NULL, NULL, &e)) {
        LOG_W("cannot register ScreenSaver: %s", e->message);
        g_clear_error(&e);
        return;
    }
    g_ours = TRUE;
    g_bus_own_name_on_connection(conn, "org.freedesktop.ScreenSaver",
                                 G_BUS_NAME_OWNER_FLAGS_DO_NOT_QUEUE, NULL, NULL, NULL, NULL);
    g_cleanup_src = g_timeout_add_seconds(2, cleanup, NULL);
    LOG_I("providing org.freedesktop.ScreenSaver");
}
