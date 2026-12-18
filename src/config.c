/* config.c - /etc/nema-session/nema-session.conf and the per-user override */
#include "config.h"

void nema_config_defaults(NemaConfig *c)
{
    memset(c, 0, sizeof *c);
    c->restore_state = TRUE;
    c->lock_on_suspend = TRUE;
    c->autostart = TRUE;
    c->close_timeout = 15;
    c->lock_timeout = 0;
    c->hook_timeout = 5;
    c->idle_respect_inhibit = TRUE;
    /* Nema's own shell components are windows too: they must never block
     * (or be closed by) logout / shutdown / reboot. */
    c->ignore_windows = g_strsplit("nema-panel;nema-wallpaper;nema-start;nema-desktop;nema", ";", -1);
}

static void load_file(NemaConfig *c, const char *path)
{
    GKeyFile *kf = g_key_file_new();
    GError *e = NULL;
    if (!g_key_file_load_from_file(kf, path, G_KEY_FILE_NONE, &e)) {
        if (!g_error_matches(e, G_FILE_ERROR, G_FILE_ERROR_NOENT))
            LOG_W("cannot read %s: %s", path, e->message);
        g_clear_error(&e);
        g_key_file_free(kf);
        return;
    }
    const char *g = "Session";
    if (g_key_file_has_key(kf, g, "RestoreState", NULL))
        c->restore_state = g_key_file_get_boolean(kf, g, "RestoreState", NULL);
    if (g_key_file_has_key(kf, g, "LockOnSuspend", NULL))
        c->lock_on_suspend = g_key_file_get_boolean(kf, g, "LockOnSuspend", NULL);
    if (g_key_file_has_key(kf, g, "Autostart", NULL))
        c->autostart = g_key_file_get_boolean(kf, g, "Autostart", NULL);
    if (g_key_file_has_key(kf, g, "CloseTimeout", NULL))
        c->close_timeout = CLAMP(g_key_file_get_integer(kf, g, "CloseTimeout", NULL), 0, 600);
    if (g_key_file_has_key(kf, g, "LockTimeout", NULL))
        c->lock_timeout = CLAMP(g_key_file_get_integer(kf, g, "LockTimeout", NULL), 0, 86400);
    if (g_key_file_has_key(kf, g, "HookTimeout", NULL))
        c->hook_timeout = CLAMP(g_key_file_get_integer(kf, g, "HookTimeout", NULL), 1, 120);
    char *s = g_key_file_get_string(kf, g, "Exec", NULL);
    if (s && *s) { g_free(c->exec); c->exec = s; } else g_free(s);
    s = g_key_file_get_string(kf, g, "DesktopNames", NULL);
    if (s && *s) { g_free(c->desktop_names); c->desktop_names = s; } else g_free(s);
    if (g_key_file_has_key(kf, g, "IdleRespectInhibit", NULL))
        c->idle_respect_inhibit = g_key_file_get_boolean(kf, g, "IdleRespectInhibit", NULL);
    s = g_key_file_get_string(kf, g, "WindowHelper", NULL);
    if (s && *s) { g_free(c->window_helper); c->window_helper = s; } else g_free(s);
    const char *lists[2] = { "IgnoreWindows", "RestoreExclude" };
    char ***dst[2] = { &c->ignore_windows, &c->restore_exclude };
    for (int i = 0; i < 2; i++) {
        char **v = g_key_file_get_string_list(kf, g, lists[i], NULL, NULL);
        if (!v) continue;
        for (int j = 0; v[j]; j++) g_strstrip(v[j]);
        g_strfreev(*dst[i]);
        *dst[i] = v;
    }
    g_key_file_free(kf);
}

void nema_config_load(NemaConfig *c)
{
    nema_config_defaults(c);
    const char *etc = g_getenv("NEMA_SYSCONFDIR");
    char *sys = g_build_filename(etc ? etc : "/etc", "nema-session", "nema-session.conf", NULL);
    load_file(c, sys);
    g_free(sys);
    char *usr = g_build_filename(g_get_user_config_dir(), "nema-session", "nema-session.conf", NULL);
    load_file(c, usr);
    g_free(usr);
}

void nema_config_clear(NemaConfig *c)
{
    g_free(c->exec);
    g_free(c->desktop_names);
    g_strfreev(c->ignore_windows);
    g_strfreev(c->restore_exclude);
    g_free(c->window_helper);
    memset(c, 0, sizeof *c);
}
