/* dbus.c - D-Bus access with reconnect on connection loss */
#include "dbus.h"

static GDBusConnection *g_conn[2];
static NemaBusClosedFunc g_closed_cb;
static gpointer g_closed_data;

void nema_dbus_set_closed_callback(NemaBusClosedFunc cb, gpointer data)
{
    g_closed_cb = cb;
    g_closed_data = data;
}

static void on_closed(GDBusConnection *c, gboolean remote_vanished, GError *error, gpointer data)
{
    NemaBus bus = GPOINTER_TO_INT(data);
    LOG_W("%s bus connection closed (%s)", bus == NEMA_BUS_SYSTEM ? "system" : "session",
          error ? error->message : (remote_vanished ? "peer vanished" : "closed locally"));
    if (g_conn[bus] == c)
        g_clear_object(&g_conn[bus]);
    if (remote_vanished && g_closed_cb)
        g_closed_cb(bus, g_closed_data);
}

GDBusConnection *nema_dbus_connection(NemaBus bus, GError **err)
{
    if (g_conn[bus] && !g_dbus_connection_is_closed(g_conn[bus]))
        return g_conn[bus];
    g_clear_object(&g_conn[bus]);

    char *addr = g_dbus_address_get_for_bus_sync(
        bus == NEMA_BUS_SYSTEM ? G_BUS_TYPE_SYSTEM : G_BUS_TYPE_SESSION, NULL, err);
    if (!addr) return NULL;
    /* a private connection: unlike g_bus_get() it never kills the process
     * when the bus goes away, so we can reconnect */
    GDBusConnection *c = g_dbus_connection_new_for_address_sync(
        addr,
        G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT | G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION,
        NULL, NULL, err);
    g_free(addr);
    if (!c) return NULL;
    g_dbus_connection_set_exit_on_close(c, FALSE);
    g_signal_connect(c, "closed", G_CALLBACK(on_closed), GINT_TO_POINTER(bus));
    g_conn[bus] = c;
    return c;
}

GVariant *nema_dbus_call(NemaBus bus, const char *dest, const char *path, const char *iface,
                         const char *method, GVariant *params, int timeout_ms,
                         NemaCallKind kind, GError **err)
{
    if (params) g_variant_ref_sink(params);

    if (kind == NEMA_CALL_EFFECT && nema_opts.dry_run) {
        nema_dry_print("D-Bus %s call: %s %s %s.%s", bus == NEMA_BUS_SYSTEM ? "system" : "session",
                       dest, path, iface, method);
        if (params) g_variant_unref(params);
        return g_variant_ref_sink(g_variant_new("()"));
    }

    for (int attempt = 0; attempt < 2; attempt++) {
        GError *e = NULL;
        GDBusConnection *c = nema_dbus_connection(bus, &e);
        if (!c) {
            g_propagate_error(err, e);
            if (params) g_variant_unref(params);
            return NULL;
        }
        GVariant *r = g_dbus_connection_call_sync(
            c, dest, path, iface, method, params, NULL,
            G_DBUS_CALL_FLAGS_ALLOW_INTERACTIVE_AUTHORIZATION,
            timeout_ms > 0 ? timeout_ms : -1, NULL, &e);
        if (r) {
            if (params) g_variant_unref(params);
            return r;
        }
        gboolean lost = g_error_matches(e, G_IO_ERROR, G_IO_ERROR_CLOSED) ||
                        g_dbus_connection_is_closed(c);
        if (lost && attempt == 0) {
            LOG_W("D-Bus connection lost during %s.%s, reconnecting", iface, method);
            g_clear_error(&e);
            g_clear_object(&g_conn[bus]);
            continue;
        }
        g_propagate_error(err, e);
        break;
    }
    if (params) g_variant_unref(params);
    return NULL;
}

GVariant *nema_dbus_get_property(NemaBus bus, const char *dest, const char *path,
                                 const char *iface, const char *prop, GError **err)
{
    GVariant *r = nema_dbus_call(bus, dest, path, "org.freedesktop.DBus.Properties", "Get",
                                 g_variant_new("(ss)", iface, prop), -1, NEMA_CALL_QUERY, err);
    if (!r) return NULL;
    GVariant *v = NULL;
    g_variant_get(r, "(v)", &v);
    g_variant_unref(r);
    return v;
}

gboolean nema_dbus_name_has_owner(NemaBus bus, const char *name)
{
    GVariant *r = nema_dbus_call(bus, "org.freedesktop.DBus", "/org/freedesktop/DBus",
                                 "org.freedesktop.DBus", "NameHasOwner",
                                 g_variant_new("(s)", name), 2000, NEMA_CALL_QUERY, NULL);
    if (!r) return FALSE;
    gboolean owned = FALSE;
    g_variant_get(r, "(b)", &owned);
    g_variant_unref(r);
    return owned;
}

gboolean nema_dbus_name_activatable(NemaBus bus, const char *name)
{
    GVariant *r = nema_dbus_call(bus, "org.freedesktop.DBus", "/org/freedesktop/DBus",
                                 "org.freedesktop.DBus", "ListActivatableNames", NULL,
                                 2000, NEMA_CALL_QUERY, NULL);
    if (!r) return FALSE;
    GVariantIter *it;
    const char *n;
    gboolean found = FALSE;
    g_variant_get(r, "(as)", &it);
    while (!found && g_variant_iter_next(it, "&s", &n))
        found = g_strcmp0(n, name) == 0;
    g_variant_iter_free(it);
    g_variant_unref(r);
    return found;
}

gboolean nema_dbus_name_available(NemaBus bus, const char *name)
{
    return nema_dbus_name_has_owner(bus, name) || nema_dbus_name_activatable(bus, name);
}

void nema_dbus_shutdown(void)
{
    for (int i = 0; i < 2; i++) {
        if (g_conn[i]) {
            g_signal_handlers_disconnect_by_func(g_conn[i], on_closed, GINT_TO_POINTER(i));
            g_clear_object(&g_conn[i]);
        }
    }
}
