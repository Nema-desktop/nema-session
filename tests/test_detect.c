#include "desktop-detect.h"

static void test_lists(void)
{
    g_assert_cmpint(nema_desktop_from_list("Budgie:GNOME"), ==, NEMA_DE_BUDGIE);
    g_assert_cmpint(nema_desktop_from_list("ubuntu:GNOME"), ==, NEMA_DE_GNOME);
    g_assert_cmpint(nema_desktop_from_list("X-Cinnamon"), ==, NEMA_DE_CINNAMON);
    g_assert_cmpint(nema_desktop_from_list("KDE"), ==, NEMA_DE_KDE);
    g_assert_cmpint(nema_desktop_from_list("MATE"), ==, NEMA_DE_MATE);
    g_assert_cmpint(nema_desktop_from_list("XFCE"), ==, NEMA_DE_XFCE);
    g_assert_cmpint(nema_desktop_from_list("LXQt"), ==, NEMA_DE_LXQT);
    g_assert_cmpint(nema_desktop_from_list("icewm-session"), ==, NEMA_DE_ICEWM);
    g_assert_cmpint(nema_desktop_from_list("openbox"), ==, NEMA_DE_OPENBOX);
    g_assert_cmpint(nema_desktop_from_list("i3"), ==, NEMA_DE_I3);
    g_assert_cmpint(nema_desktop_from_list("sway"), ==, NEMA_DE_SWAY);
    g_assert_cmpint(nema_desktop_from_list("Nema"), ==, NEMA_DE_NEMA);
    g_assert_cmpint(nema_desktop_from_list("something"), ==, NEMA_DE_UNKNOWN);
    g_assert_cmpint(nema_desktop_from_list(""), ==, NEMA_DE_UNKNOWN);
    g_assert_cmpint(nema_desktop_from_list(NULL), ==, NEMA_DE_UNKNOWN);
}

static void test_types(void)
{
    g_assert_cmpint(nema_session_type_parse("wayland"), ==, NEMA_STYPE_WAYLAND);
    g_assert_cmpint(nema_session_type_parse("X11"), ==, NEMA_STYPE_X11);
    g_assert_cmpint(nema_session_type_parse("tty"), ==, NEMA_STYPE_TTY);
    g_assert_cmpint(nema_session_type_parse("mir"), ==, NEMA_STYPE_UNKNOWN);
    g_assert_cmpint(nema_session_type_parse(NULL), ==, NEMA_STYPE_UNKNOWN);
}

static void test_wm_only(void)
{
    g_assert_true(nema_desktop_is_wm_only(NEMA_DE_I3));
    g_assert_true(nema_desktop_is_wm_only(NEMA_DE_NEMA));
    g_assert_false(nema_desktop_is_wm_only(NEMA_DE_GNOME));
}

/* An environment that claims GNOME but has no GNOME session manager must not
 * be trusted to close applications. */
static void test_unverified_not_trusted(void)
{
    g_setenv("XDG_CURRENT_DESKTOP", "GNOME", TRUE);
    g_setenv("DBUS_SESSION_BUS_ADDRESS", "unix:path=/nonexistent/bus", TRUE);
    NemaDesktop d;
    nema_desktop_detect(&d);
    g_assert_false(d.verified);
    g_assert_false(d.has_session_mgr);
    nema_desktop_clear(&d);
}

int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/detect/lists", test_lists);
    g_test_add_func("/detect/types", test_types);
    g_test_add_func("/detect/wm-only", test_wm_only);
    g_test_add_func("/detect/unverified", test_unverified_not_trusted);
    return g_test_run();
}
