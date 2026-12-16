#ifndef NEMA_APP_MANAGER_H
#define NEMA_APP_MANAGER_H
#include "nema.h"
#include "desktop-detect.h"

typedef struct {
    pid_t   pid, ppid;
    char   *comm;
    char  **argv;
    char   *cwd;
    gboolean gui;        /* started with DISPLAY / WAYLAND_DISPLAY */
    gboolean ancestor;   /* the process that launched us (e.g. the terminal) */
} NemaApp;

typedef enum { NEMA_CLOSE_OK, NEMA_CLOSE_BLOCKED, NEMA_CLOSE_ERROR } NemaCloseResult;

/* Session membership is decided from (1) the logind session scope in
 * /proc/PID/cgroup, (2) XDG_SESSION_ID in the process environment, and only on
 * systems without a session id (3) the same DISPLAY / WAYLAND_DISPLAY. */
GPtrArray *nema_apps_list(const char *logind_sid);
void       nema_app_free(gpointer app);

/* Ask the windows of the session to close (graceful: apps can ask to save).
 * OK      -> no window left
 * BLOCKED -> windows are still open, or no graceful method exists; `remaining`
 *            lists the GUI processes and `err` explains why. */
NemaCloseResult nema_apps_close(const NemaDesktop *de, const char *logind_sid,
                                int timeout_s, GPtrArray **remaining, GError **err);

/* SIGTERM / SIGKILL for the listed processes. Protected processes and our own
 * ancestors are never signalled. Returns number of processes signalled. */
int nema_apps_signal(GPtrArray *apps, int sig);
int nema_apps_alive(GPtrArray *apps);

/* exposed for tests */
gboolean nema_env_has(const char *buf, gsize len, const char *key, const char *val);
gboolean nema_cgroup_has_session(const char *cgroup_text, const char *sid);
gboolean nema_parse_stat_ppid(const char *stat, pid_t *ppid);
gboolean nema_comm_protected(const char *comm);
#endif
