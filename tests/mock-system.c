/* Fake system services for integration tests, on a private test bus.
 *   mock-system [logind]      org.freedesktop.login1 (systemd-logind / elogind)
 *   mock-system consolekit    org.freedesktop.ConsoleKit
 *   mock-system dm            org.freedesktop.DisplayManager (LightDM style)
 *   mock-system gdm           org.gnome.DisplayManager
 * Every call is appended to $MOCK_LOG. With MOCK_INHIBIT=1 logind reports a
 * blocking "shutdown" inhibitor. */
#include <gio/gio.h>
#include <stdio.h>
#include <string.h>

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

static const char *CK_XML =
 "<node><interface name='org.freedesktop.ConsoleKit.Manager'>"
 "<method name='CanStop'><arg type='b' direction='out'/></method>"
 "<method name='CanRestart'><arg type='b' direction='out'/></method>"
 "<method name='CanSuspend'><arg type='b' direction='out'/></method>"
 "<method name='CanHibernate'><arg type='b' direction='out'/></method>"
 "<method name='Stop'/><method name='Restart'/>"
 "<method name='Suspend'><arg type='b' direction='in'/></method>"
 "<method name='Hibernate'><arg type='b' direction='in'/></method>"
 "<method name='GetCurrentSession'><arg type='o' direction='out'/></method>"
 "<method name='GetSessions'><arg type='ao' direction='out'/></method>"
 "</interface></node>";
static const char *CKS_XML =
 "<node><interface name='org.freedesktop.ConsoleKit.Session'>"
 "<method name='Lock'/><method name='GetUnixUser'><arg type='u' direction='out'/></method>"
 "</interface></node>";
static const char *DM_XML =
 "<node><interface name='org.freedesktop.DisplayManager.Seat'><method name='SwitchToGreeter'/></interface></node>";
static const char *GDM_XML =
 "<node><interface name='org.gnome.DisplayManager.LocalDisplayFactory'>"
 "<method name='CreateTransientDisplay'><arg type='o' direction='out'/></method></interface></node>";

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
        if (g_strrstr(iface, "ConsoleKit"))
            g_dbus_method_invocation_return_value(inv, g_variant_new("(b)", TRUE));
        else
            g_dbus_method_invocation_return_value(inv, g_variant_new("(s)", "yes"));
        return;
    }
    logline(method, params);
    if (!g_strcmp0(method, "GetCurrentSession")) {
        g_dbus_method_invocation_return_value(inv, g_variant_new("(o)", "/org/freedesktop/ConsoleKit/Session1"));
        return;
    }
    if (!g_strcmp0(method, "GetSessions")) {
        g_dbus_method_invocation_return_value(inv, g_variant_new_parsed("([objectpath '/org/freedesktop/ConsoleKit/Session1'],)"));
        return;
    }
    if (!g_strcmp0(method, "GetUnixUser")) {
        g_dbus_method_invocation_return_value(inv, g_variant_new("(u)", 1000u));
        return;
    }
    if (!g_strcmp0(method, "CreateTransientDisplay")) {
        g_dbus_method_invocation_return_value(inv, g_variant_new("(o)", "/org/gnome/DisplayManager/Display1"));
        return;
    }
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

static const char *g_mode = "logind";

static void reg(GDBusConnection *c, const char *path, const char *xml, const GDBusInterfaceVTable *vt)
{
    GDBusNodeInfo *ni = g_dbus_node_info_new_for_xml(xml, NULL);
    g_dbus_connection_register_object(c, path, ni->interfaces[0], vt, NULL, NULL, NULL);
}

static void on_bus(GDBusConnection *c, const char *name, gpointer u)
{
    (void)name; (void)u;
    static const GDBusInterfaceVTable mv = { on_call, NULL, NULL, { 0 } };
    static const GDBusInterfaceVTable sv = { NULL, on_get, NULL, { 0 } };
    if (!strcmp(g_mode, "consolekit")) {
        reg(c, "/org/freedesktop/ConsoleKit/Manager", CK_XML, &mv);
        reg(c, "/org/freedesktop/ConsoleKit/Session1", CKS_XML, &mv);
    } else if (!strcmp(g_mode, "dm")) {
        reg(c, "/org/freedesktop/DisplayManager/Seat0", DM_XML, &mv);
    } else if (!strcmp(g_mode, "gdm")) {
        reg(c, "/org/gnome/DisplayManager/LocalDisplayFactory", GDM_XML, &mv);
    } else {
        reg(c, "/org/freedesktop/login1", MGR_XML, &mv);
        reg(c, "/org/freedesktop/login1/session/_332", SES_XML, &sv);
    }
}

int main(int argc, char **argv)
{
    if (argc > 1) g_mode = argv[1];
    const char *name = !strcmp(g_mode, "consolekit") ? "org.freedesktop.ConsoleKit" :
                       !strcmp(g_mode, "dm") ? "org.freedesktop.DisplayManager" :
                       !strcmp(g_mode, "gdm") ? "org.gnome.DisplayManager" : "org.freedesktop.login1";
    GMainLoop *l = g_main_loop_new(NULL, FALSE);
    g_bus_own_name(G_BUS_TYPE_SESSION, name, G_BUS_NAME_OWNER_FLAGS_NONE, on_bus, NULL, NULL, NULL, NULL);
    g_main_loop_run(l);
    return 0;
}
