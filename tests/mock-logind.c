/* A fake org.freedesktop.login1 for integration tests. It runs on a private
 * test bus and appends every call it receives to $MOCK_LOG. With
 * MOCK_INHIBIT=1 it reports a blocking "shutdown" inhibitor. */
#include <gio/gio.h>
#include <stdio.h>

static const char *MGR_XML =
 "<node><interface name='org.freedesktop.login1.Manager'>"
 "<method name='CanPowerOff'><arg type='s' direction='out'/></method>"
 "<method name='CanReboot'><arg type='s' direction='out'/></method>"
 "<method name='CanSuspend'><arg type='s' direction='out'/></method>"
 "<method name='CanHibernate'><arg type='s' direction='out'/></method>"
 "<method name='PowerOff'><arg type='b' direction='in'/></method>"
 "<method name='Reboot'><arg type='b' direction='in'/></method>"
 "<method name='Suspend'><arg type='b' direction='in'/></method>"
 "<method name='Hibernate'><arg type='b' direction='in'/></method>"
 "<method name='LockSession'><arg type='s' direction='in'/></method>"
 "<method name='TerminateSession'><arg type='s' direction='in'/></method>"
 "<method name='GetSession'><arg type='s' direction='in'/><arg type='o' direction='out'/></method>"
 "<method name='ListSessions'><arg type='a(susso)' direction='out'/></method>"
 "<method name='ListInhibitors'><arg type='a(ssssuu)' direction='out'/></method>"
 "</interface></node>";

static const char *SES_XML =
 "<node><interface name='org.freedesktop.login1.Session'>"
 "<property name='Id' type='s' access='read'/>"
 "<property name='Type' type='s' access='read'/>"
 "</interface></node>";

static void logline(const char *m, GVariant *p)
{
    const char *f = g_getenv("MOCK_LOG");
    if (!f) return;
    char *args = p ? g_variant_print(p, FALSE) : g_strdup("()");
    FILE *fp = fopen(f, "a");
    if (fp) { fprintf(fp, "%s %s\n", m, args); fclose(fp); }
    g_free(args);
}

static void on_call(GDBusConnection *c, const char *sender, const char *path, const char *iface,
                    const char *method, GVariant *params, GDBusMethodInvocation *inv, gpointer u)
{
    (void)c; (void)sender; (void)path; (void)iface; (void)u;
    if (g_str_has_prefix(method, "Can")) {
        g_dbus_method_invocation_return_value(inv, g_variant_new("(s)", "yes"));
        return;
    }
    logline(method, params);
    if (!g_strcmp0(method, "GetSession"))
        g_dbus_method_invocation_return_value(inv, g_variant_new("(o)", "/org/freedesktop/login1/session/_332"));
    else if (!g_strcmp0(method, "ListSessions"))
        g_dbus_method_invocation_return_value(inv,
            g_variant_new_parsed("([('332', uint32 1000, 'tester', 'seat0', objectpath '/org/freedesktop/login1/session/_332')],)"));
    else if (!g_strcmp0(method, "ListInhibitors")) {
        if (g_getenv("MOCK_INHIBIT"))
            g_dbus_method_invocation_return_value(inv,
                g_variant_new_parsed("([('shutdown', 'Editor', 'unsaved document', 'block', uint32 1000, uint32 99)],)"));
        else
            g_dbus_method_invocation_return_value(inv, g_variant_new_parsed("(@a(ssssuu) [],)"));
    } else
        g_dbus_method_invocation_return_value(inv, NULL);
}

static GVariant *on_get(GDBusConnection *c, const char *s, const char *p, const char *i,
                        const char *prop, GError **e, gpointer u)
{
    (void)c; (void)s; (void)p; (void)i; (void)e; (void)u;
    return g_variant_new_string(!g_strcmp0(prop, "Id") ? "332" : "x11");
}

static void on_bus(GDBusConnection *c, const char *name, gpointer u)
{
    (void)name; (void)u;
    static const GDBusInterfaceVTable mv = { on_call, NULL, NULL, { 0 } };
    static const GDBusInterfaceVTable sv = { NULL, on_get, NULL, { 0 } };
    GDBusNodeInfo *mi = g_dbus_node_info_new_for_xml(MGR_XML, NULL);
    GDBusNodeInfo *si = g_dbus_node_info_new_for_xml(SES_XML, NULL);
    g_dbus_connection_register_object(c, "/org/freedesktop/login1", mi->interfaces[0], &mv, NULL, NULL, NULL);
    g_dbus_connection_register_object(c, "/org/freedesktop/login1/session/_332", si->interfaces[0], &sv, NULL, NULL, NULL);
}

int main(void)
{
    GMainLoop *l = g_main_loop_new(NULL, FALSE);
    g_bus_own_name(G_BUS_TYPE_SESSION, "org.freedesktop.login1", G_BUS_NAME_OWNER_FLAGS_NONE,
                   on_bus, NULL, NULL, NULL, NULL);
    g_main_loop_run(l);
    return 0;
}
