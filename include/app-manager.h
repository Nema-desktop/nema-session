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

typedef struct { char *id, *cls, *title; pid_t pid; } NemaWindow;
void nema_window_free(gpointer w);

typedef struct {
    char       **ignore;    /* window classes / app ids that never block exit */
    const char  *helper;    /* external window helper, or NULL */
} NemaCloseOpts;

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
                                int timeout_s, const NemaCloseOpts *opts,
                                GPtrArray **remaining, GError **err);

/* window list parsers (NemaWindow*), one per compositor / window manager */
GPtrArray *nema_windows_parse_x11(const char *wmctrl_lpx_output);
GPtrArray *nema_windows_parse_sway(const char *json, GError **err);
GPtrArray *nema_windows_parse_i3(const char *json, GError **err);
GPtrArray *nema_windows_parse_hypr(const char *json, GError **err);
GPtrArray *nema_windows_parse_helper(const char *text);
gboolean   nema_window_ignored(const NemaWindow *w, char **ignore);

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
