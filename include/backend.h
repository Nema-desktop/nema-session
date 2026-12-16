#ifndef NEMA_BACKEND_H
#define NEMA_BACKEND_H
#include "nema.h"

typedef struct { char *id; guint uid; char *user; char *seat; } NemaSessionInfo;
typedef struct { char *what, *who, *why, *mode; guint uid, pid; } NemaInhibitor;
void nema_session_info_free(gpointer p);
void nema_inhibitor_free(gpointer p);

/* A backend hides which system service performs power/session operations. */
typedef struct NemaBackend {
    const char *name;
    gboolean   (*probe)(void);
    NemaCap    (*can)(NemaAction act);
    gboolean   (*power)(NemaAction act, GError **err);      /* reboot/shutdown/suspend/hibernate */
    gboolean   (*lock_session)(const char *sid, GError **err);
    gboolean   (*terminate_session)(const char *sid, GError **err);
    char      *(*current_session)(GError **err);
    GPtrArray *(*list_sessions)(GError **err);               /* NemaSessionInfo* */
    GPtrArray *(*list_inhibitors)(GError **err);             /* NemaInhibitor*   */
} NemaBackend;

extern const NemaBackend nema_backend_logind;      /* systemd-logind and elogind */
extern const NemaBackend nema_backend_consolekit;  /* ConsoleKit2 */
extern const NemaBackend nema_backend_fallback;    /* external commands, no daemon */

const NemaBackend *nema_backend_select(const char *forced, GError **err);

/* logind specifics used by the daemon */
char *nema_logind_session_path(const char *sid, GError **err);
#endif
