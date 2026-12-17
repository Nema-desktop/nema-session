/* switch-user.c - go to the login screen, keep this session running */
#include "power.h"
#include "dbus.h"

static gboolean call_ok(const char *dest, const char *path, const char *iface,
                        const char *method, GError **err)
{
    GVariant *r = nema_dbus_call(NEMA_BUS_SYSTEM, dest, path, iface, method, NULL, 10000,
                                 NEMA_CALL_EFFECT, err);
    if (!r) return FALSE;
    g_variant_unref(r);
    return TRUE;
}

gboolean nema_switch_user(NemaCtx *ctx, GError **err)
{
    (void)ctx;
    GError *e = NULL;

    /* freedesktop DisplayManager API (LightDM and others set XDG_SEAT_PATH) */
    const char *seat = g_getenv("XDG_SEAT_PATH");
    if (seat && *seat) {
        if (call_ok("org.freedesktop.DisplayManager", seat,
                    "org.freedesktop.DisplayManager.Seat", "SwitchToGreeter", &e))
            return TRUE;
        LOG_W("SwitchToGreeter failed: %s", e->message);
        g_clear_error(&e);
    }
    /* GDM */
    if (nema_dbus_name_has_owner(NEMA_BUS_SYSTEM, "org.gnome.DisplayManager")) {
        if (call_ok("org.gnome.DisplayManager", "/org/gnome/DisplayManager/LocalDisplayFactory",
                    "org.gnome.DisplayManager.LocalDisplayFactory", "CreateTransientDisplay", &e))
            return TRUE;
        LOG_W("GDM CreateTransientDisplay failed: %s", e->message);
        g_clear_error(&e);
    }
    /* LightDM command line */
    if (nema_program_exists("dm-tool")) {
        char *argv[] = { "dm-tool", "switch-to-greeter", NULL };
        if (nema_run_effect(argv, 10000, &e)) return TRUE;
        LOG_W("dm-tool failed: %s", e->message);
        g_clear_error(&e);
    }
    g_set_error(err, NEMA_ERROR, NEMA_ERROR_UNSUPPORTED,
                _("switching user is not supported by this display manager"));
    return FALSE;
}
