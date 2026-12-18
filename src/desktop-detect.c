/* desktop-detect.c - find the running desktop and verify it is really there */
#include "desktop-detect.h"
#include "dbus.h"

#include <string.h>
#include <strings.h>

static const struct { const char *tok; NemaDesktopId id; } MAP[] = {
    { "GNOME", NEMA_DE_GNOME },       { "GNOME-Classic", NEMA_DE_GNOME },
    { "KDE", NEMA_DE_KDE },           { "Plasma", NEMA_DE_KDE },
    { "X-Cinnamon", NEMA_DE_CINNAMON }, { "Cinnamon", NEMA_DE_CINNAMON },
    { "MATE", NEMA_DE_MATE },         { "XFCE", NEMA_DE_XFCE },
    { "LXQt", NEMA_DE_LXQT },         { "Budgie", NEMA_DE_BUDGIE },
    { "IceWM", NEMA_DE_ICEWM },       { "icewm-session", NEMA_DE_ICEWM },
    { "Openbox", NEMA_DE_OPENBOX },   { "i3", NEMA_DE_I3 },
    { "sway", NEMA_DE_SWAY },         { "Nema", NEMA_DE_NEMA },
    { "Nema-Desktop", NEMA_DE_NEMA }, { "NemaDesktop", NEMA_DE_NEMA },
    { "Hyprland", NEMA_DE_HYPRLAND }, { "labwc", NEMA_DE_LABWC },
    { "Wayfire", NEMA_DE_WAYFIRE },   { "bspwm", NEMA_DE_BSPWM },
    { "awesome", NEMA_DE_AWESOME },   { "fluxbox", NEMA_DE_FLUXBOX },
};

const char *nema_desktop_name(NemaDesktopId id)
{
    switch (id) {
    case NEMA_DE_GNOME:    return "GNOME";
    case NEMA_DE_KDE:      return "KDE Plasma";
    case NEMA_DE_XFCE:     return "XFCE";
    case NEMA_DE_CINNAMON: return "Cinnamon";
    case NEMA_DE_MATE:     return "MATE";
    case NEMA_DE_LXQT:     return "LXQt";
    case NEMA_DE_BUDGIE:   return "Budgie";
    case NEMA_DE_ICEWM:    return "IceWM";
    case NEMA_DE_OPENBOX:  return "Openbox";
    case NEMA_DE_I3:       return "i3";
    case NEMA_DE_SWAY:     return "Sway";
    case NEMA_DE_NEMA:     return "Nema Desktop";
    case NEMA_DE_HYPRLAND: return "Hyprland";
    case NEMA_DE_LABWC:    return "labwc";
    case NEMA_DE_WAYFIRE:  return "Wayfire";
    case NEMA_DE_BSPWM:    return "bspwm";
    case NEMA_DE_AWESOME:  return "awesome";
    case NEMA_DE_FLUXBOX:  return "Fluxbox";
    default:               return "unknown";
    }
}

const char *nema_session_type_name(NemaSessionType t)
{
    switch (t) {
    case NEMA_STYPE_TTY:     return "tty";
    case NEMA_STYPE_X11:     return "x11";
    case NEMA_STYPE_WAYLAND: return "wayland";
    default:                 return "unknown";
    }
}

NemaSessionType nema_session_type_parse(const char *s)
{
    if (!s) return NEMA_STYPE_UNKNOWN;
    if (!strcasecmp(s, "x11"))     return NEMA_STYPE_X11;
    if (!strcasecmp(s, "wayland")) return NEMA_STYPE_WAYLAND;
    if (!strcasecmp(s, "tty"))     return NEMA_STYPE_TTY;
    return NEMA_STYPE_UNKNOWN;
}

/* "Budgie:GNOME", "ubuntu:GNOME": the first recognised token wins. */
NemaDesktopId nema_desktop_from_list(const char *list)
{
    if (!list || !*list) return NEMA_DE_UNKNOWN;
    char **tokens = g_strsplit(list, ":", -1);
    NemaDesktopId found = NEMA_DE_UNKNOWN;
    for (int i = 0; tokens[i] && found == NEMA_DE_UNKNOWN; i++)
        for (guint j = 0; j < G_N_ELEMENTS(MAP); j++)
            if (strcasecmp(tokens[i], MAP[j].tok) == 0) { found = MAP[j].id; break; }
    g_strfreev(tokens);
    return found;
}

gboolean nema_desktop_is_wm_only(NemaDesktopId id)
{
    return id == NEMA_DE_ICEWM || id == NEMA_DE_OPENBOX || id == NEMA_DE_I3 ||
           id == NEMA_DE_SWAY || id == NEMA_DE_NEMA || id == NEMA_DE_HYPRLAND ||
           id == NEMA_DE_LABWC || id == NEMA_DE_WAYFIRE || id == NEMA_DE_BSPWM ||
           id == NEMA_DE_AWESOME || id == NEMA_DE_FLUXBOX;
}

static gboolean has_gnome_sm(void)
{
    return nema_dbus_name_has_owner(NEMA_BUS_SESSION, "org.gnome.SessionManager");
}

/* Is the desktop's own session manager / window manager actually running? */
static gboolean verify(NemaDesktopId id)
{
    switch (id) {
    case NEMA_DE_GNOME: case NEMA_DE_CINNAMON: case NEMA_DE_MATE: case NEMA_DE_BUDGIE:
        return has_gnome_sm();
    case NEMA_DE_KDE:
        return nema_dbus_name_has_owner(NEMA_BUS_SESSION, "org.kde.LogoutPrompt") ||
               nema_dbus_name_has_owner(NEMA_BUS_SESSION, "org.kde.ksmserver") ||
               nema_proc_running("plasmashell");
    case NEMA_DE_XFCE:    return nema_proc_running("xfce4-session");
    case NEMA_DE_LXQT:    return nema_proc_running("lxqt-session");
    case NEMA_DE_ICEWM:   return nema_proc_running("icewm") || nema_proc_running("icewm-session");
    case NEMA_DE_OPENBOX: return nema_proc_running("openbox");
    case NEMA_DE_I3:      return nema_proc_running("i3");
    case NEMA_DE_SWAY:    return nema_proc_running("sway");
    case NEMA_DE_HYPRLAND: return nema_proc_running("Hyprland") || g_getenv("HYPRLAND_INSTANCE_SIGNATURE") != NULL;
    case NEMA_DE_LABWC:   return nema_proc_running("labwc");
    case NEMA_DE_WAYFIRE: return nema_proc_running("wayfire");
    case NEMA_DE_BSPWM:   return nema_proc_running("bspwm");
    case NEMA_DE_AWESOME: return nema_proc_running("awesome");
    case NEMA_DE_FLUXBOX: return nema_proc_running("fluxbox");
    case NEMA_DE_NEMA:
        /* contract for Nema Desktop: any of these marks it as running */
        return g_getenv("NEMA_DESKTOP") != NULL ||
               nema_proc_running("nema-desktop") ||
               nema_dbus_name_has_owner(NEMA_BUS_SESSION, "org.nema.Desktop");
    default:
        return FALSE;
    }
}

static gboolean has_session_manager(NemaDesktopId id)
{
    return id == NEMA_DE_GNOME || id == NEMA_DE_KDE || id == NEMA_DE_XFCE ||
           id == NEMA_DE_CINNAMON || id == NEMA_DE_MATE || id == NEMA_DE_LXQT ||
           id == NEMA_DE_BUDGIE;
}

static NemaSessionType detect_type(void)
{
    NemaSessionType t = nema_session_type_parse(g_getenv("XDG_SESSION_TYPE"));
    if (t != NEMA_STYPE_UNKNOWN) return t;
    if (g_getenv("WAYLAND_DISPLAY")) return NEMA_STYPE_WAYLAND;
    if (g_getenv("DISPLAY")) return NEMA_STYPE_X11;
    return NEMA_STYPE_UNKNOWN;
}

void nema_desktop_detect(NemaDesktop *d)
{
    static const char *vars[] = { "XDG_CURRENT_DESKTOP", "XDG_SESSION_DESKTOP",
                                  "DESKTOP_SESSION", NULL };
    static const struct { const char *comm; NemaDesktopId id; } procs[] = {
        { "sway", NEMA_DE_SWAY }, { "i3", NEMA_DE_I3 }, { "openbox", NEMA_DE_OPENBOX },
        { "icewm", NEMA_DE_ICEWM }, { "icewm-session", NEMA_DE_ICEWM },
        { "xfce4-session", NEMA_DE_XFCE }, { "lxqt-session", NEMA_DE_LXQT },
        { "nema-desktop", NEMA_DE_NEMA }, { "Hyprland", NEMA_DE_HYPRLAND },
        { "labwc", NEMA_DE_LABWC }, { "wayfire", NEMA_DE_WAYFIRE }, { "bspwm", NEMA_DE_BSPWM },
        { "awesome", NEMA_DE_AWESOME }, { "fluxbox", NEMA_DE_FLUXBOX },
    };
    memset(d, 0, sizeof *d);
    d->type = detect_type();

    NemaDesktopId first = NEMA_DE_UNKNOWN;
    const char *first_src = NULL;

    /* 0. Nema Desktop's own contract wins over every XDG_* variable. These are
     * often stale or set by a display manager (GNOME, Cinnamon...), and a
     * foreign session manager may still be reachable on D-Bus. If Nema Desktop
     * declares itself, the generic path is used and no other desktop's
     * interface is ever called. */
    if (g_getenv("NEMA_DESKTOP") != NULL) {
        d->id = NEMA_DE_NEMA; d->verified = TRUE; d->source = g_strdup("NEMA_DESKTOP");
        goto done;
    }
    if (nema_dbus_name_has_owner(NEMA_BUS_SESSION, "org.nema.Desktop")) {
        d->id = NEMA_DE_NEMA; d->verified = TRUE; d->source = g_strdup("org.nema.Desktop");
        goto done;
    }
    if (nema_proc_running("nema-desktop")) {
        d->id = NEMA_DE_NEMA; d->verified = TRUE; d->source = g_strdup("process:nema-desktop");
        goto done;
    }

    /* 1. environment, accepted only when the desktop is really running */
    for (int i = 0; vars[i]; i++) {
        NemaDesktopId id = nema_desktop_from_list(g_getenv(vars[i]));
        if (id == NEMA_DE_UNKNOWN) continue;
        if (verify(id)) {
            d->id = id; d->verified = TRUE; d->source = g_strdup(vars[i]);
            goto done;
        }
        if (first == NEMA_DE_UNKNOWN) { first = id; first_src = vars[i]; }

        /* XDG_CURRENT_DESKTOP=Nema is an explicit declaration of the active
         * desktop. Do not let a stale lower-priority XDG_SESSION_DESKTOP such
         * as GNOME/Cinnamon override it merely because that old session
         * manager is still reachable on D-Bus. Nema must use the generic
         * session-ending path, never a foreign desktop's native API. */
        if (i == 0 && id == NEMA_DE_NEMA)
            break;
    }
    /* 2. window-manager sockets */
    if (g_getenv("SWAYSOCK") && verify(NEMA_DE_SWAY)) {
        d->id = NEMA_DE_SWAY; d->verified = TRUE; d->source = g_strdup("SWAYSOCK");
        goto done;
    }
    if (g_getenv("I3SOCK") && verify(NEMA_DE_I3)) {
        d->id = NEMA_DE_I3; d->verified = TRUE; d->source = g_strdup("I3SOCK");
        goto done;
    }
    /* 3. running processes */
    for (guint i = 0; i < G_N_ELEMENTS(procs); i++) {
        if (nema_proc_running(procs[i].comm)) {
            d->id = procs[i].id; d->verified = TRUE;
            d->source = g_strdup_printf("process:%s", procs[i].comm);
            goto done;
        }
    }
    /* 4. unverified environment value (e.g. the bus is not reachable) */
    if (first != NEMA_DE_UNKNOWN) {
        d->id = first; d->source = g_strdup_printf("%s (unverified)", first_src);
        LOG_W("%s says %s but it could not be confirmed as running",
              first_src, nema_desktop_name(first));
    } else {
        d->source = g_strdup("none");
    }

done:
    /* only a verified desktop is trusted to close applications itself */
    d->has_session_mgr = d->verified && has_session_manager(d->id);
    /* Nema Desktop never goes through GNOME interfaces. An unknown desktop that
     * really exposes org.gnome.SessionManager is treated as compatible. */
    if (d->id != NEMA_DE_NEMA) {
        if (d->id == NEMA_DE_GNOME || d->id == NEMA_DE_CINNAMON ||
            d->id == NEMA_DE_MATE || d->id == NEMA_DE_BUDGIE)
            d->gnome_compatible = d->verified;
        else if (d->id == NEMA_DE_UNKNOWN && has_gnome_sm()) {
            d->gnome_compatible = TRUE;
            d->has_session_mgr = TRUE;
        }
    }
}

void nema_desktop_clear(NemaDesktop *d)
{
    g_free(d->source);
    memset(d, 0, sizeof *d);
}
