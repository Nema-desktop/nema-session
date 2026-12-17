#ifndef NEMA_DESKTOP_DETECT_H
#define NEMA_DESKTOP_DETECT_H
#include "nema.h"

typedef enum {
    NEMA_DE_UNKNOWN = 0, NEMA_DE_GNOME, NEMA_DE_KDE, NEMA_DE_XFCE, NEMA_DE_CINNAMON,
    NEMA_DE_MATE, NEMA_DE_LXQT, NEMA_DE_BUDGIE, NEMA_DE_ICEWM, NEMA_DE_OPENBOX,
    NEMA_DE_I3, NEMA_DE_SWAY, NEMA_DE_NEMA, NEMA_DE_HYPRLAND, NEMA_DE_LABWC,
    NEMA_DE_WAYFIRE, NEMA_DE_BSPWM, NEMA_DE_AWESOME, NEMA_DE_FLUXBOX
} NemaDesktopId;

typedef enum {
    NEMA_STYPE_UNKNOWN = 0, NEMA_STYPE_TTY, NEMA_STYPE_X11, NEMA_STYPE_WAYLAND
} NemaSessionType;

typedef struct {
    NemaDesktopId   id;
    NemaSessionType type;
    gboolean        verified;         /* its session manager / WM is really running */
    gboolean        has_session_mgr;  /* a native session manager handles app exit  */
    gboolean        gnome_compatible; /* exposes org.gnome.SessionManager           */
    char           *source;           /* how it was found (env var / process / bus)  */
} NemaDesktop;

NemaDesktopId   nema_desktop_from_list(const char *colon_separated);
NemaSessionType nema_session_type_parse(const char *s);
const char     *nema_desktop_name(NemaDesktopId id);
const char     *nema_session_type_name(NemaSessionType t);
gboolean        nema_desktop_is_wm_only(NemaDesktopId id);

void nema_desktop_detect(NemaDesktop *out);
void nema_desktop_clear(NemaDesktop *d);
#endif
