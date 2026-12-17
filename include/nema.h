/* Nema Session - common definitions */
#ifndef NEMA_H
#define NEMA_H

#include <glib.h>
#include <gio/gio.h>
#include <libintl.h>
#include <sys/types.h>

#define NEMA_VERSION "0.3.0"
#define NEMA_GETTEXT_DOMAIN "nema-session"
#define _(s) gettext(s)
#define N_(s) (s)

/* Process exit codes */
typedef enum {
    NEMA_EXIT_OK = 0,
    NEMA_EXIT_FAILED = 1,
    NEMA_EXIT_USAGE = 2,
    NEMA_EXIT_BLOCKED = 3,   /* inhibitors / open applications block the action */
    NEMA_EXIT_DENIED = 4     /* not permitted by policy */
} NemaExit;

typedef enum {
    NEMA_ERROR_FAILED,
    NEMA_ERROR_UNSUPPORTED,
    NEMA_ERROR_BLOCKED,
    NEMA_ERROR_DENIED,
    NEMA_ERROR_TIMEOUT,
    NEMA_ERROR_NO_SESSION
} NemaError;

#define NEMA_ERROR (nema_error_quark())
GQuark nema_error_quark(void);
int nema_exit_code_for_error(const GError *err);

typedef enum {
    NEMA_ACT_LOGOUT,
    NEMA_ACT_REBOOT,
    NEMA_ACT_SHUTDOWN,
    NEMA_ACT_SUSPEND,
    NEMA_ACT_HIBERNATE,
    NEMA_ACT_LOCK
} NemaAction;

const char *nema_action_name(NemaAction act);

typedef enum {
    NEMA_CAP_NO,
    NEMA_CAP_CHALLENGE,   /* allowed after authentication (polkit) */
    NEMA_CAP_YES,
    NEMA_CAP_UNKNOWN
} NemaCap;

const char *nema_cap_name(NemaCap cap);

/* Global command-line options (one behaviour for every code path) */
typedef struct {
    gboolean dry_run;        /* print what would be done, change nothing      */
    gboolean force;          /* continue although apps/inhibitors block        */
    gboolean kill;           /* SIGKILL leftovers (needs explicit confirmation)*/
    gboolean yes;            /* assume "yes" for confirmations                 */
    gboolean no_close_apps;  /* do not close applications before exiting       */
    gboolean no_native;      /* ignore desktop-native interfaces               */
    gboolean verbose;
    gboolean use_syslog;
    int      timeout;        /* seconds to wait for apps; -1 = use config      */
    char    *backend;        /* forced backend name or NULL for auto           */
    char    *session_id;     /* target session or NULL for current             */
    char    *exec_cmd;       /* `start`: command to run as the session shell   */
    char    *log_file;
    char    *delay;          /* --in: run the action after this delay          */
    gboolean if_not_inhibited; /* lock: skip while something inhibits idle      */
} NemaOptions;

extern NemaOptions nema_opts;

/* ---- logging ---- */
typedef enum { NEMA_LOG_ERROR, NEMA_LOG_WARN, NEMA_LOG_INFO, NEMA_LOG_DEBUG } NemaLogLevel;
void nema_log_init(NemaLogLevel level, gboolean use_syslog, const char *file);
void nema_log(NemaLogLevel level, const char *fmt, ...) G_GNUC_PRINTF(2, 3);
#define LOG_E(...) nema_log(NEMA_LOG_ERROR, __VA_ARGS__)
#define LOG_W(...) nema_log(NEMA_LOG_WARN, __VA_ARGS__)
#define LOG_I(...) nema_log(NEMA_LOG_INFO, __VA_ARGS__)
#define LOG_D(...) nema_log(NEMA_LOG_DEBUG, __VA_ARGS__)

/* ---- helpers (util.c) ---- */
/* Run a command with a timeout. The child gets its own process group; on
 * timeout the whole group gets SIGTERM, then SIGKILL (these are our own
 * helper processes, never user applications). Returns FALSE on spawn failure
 * or timeout. */
gboolean nema_run(char **argv, int timeout_ms, char **out, int *status, GError **err);
/* Same, also capturing stderr (either out pointer may be NULL). */
gboolean nema_run2(char **argv, int timeout_ms, char **out, char **errout, int *status, GError **err);
gboolean nema_run_ok(char **argv, int timeout_ms, GError **err);      /* status == 0 */
gboolean nema_run_effect(char **argv, int timeout_ms, GError **err);  /* honours --dry-run */
/* Start a long-lived helper (screen locker...). Fails only if it exits
 * non-zero within early_ms. Honours --dry-run. */
gboolean nema_spawn_detached(char **argv, int early_ms, GError **err);
void nema_reap_children(void);

gboolean nema_confirm(const char *prompt);
gboolean nema_program_exists(const char *name);
gboolean nema_proc_running(const char *comm);
char *nema_read_file(const char *path, gsize max, gsize *len);
void nema_dry_print(const char *fmt, ...) G_GNUC_PRINTF(1, 2);
char *nema_self_path(void);
/* "90", "90s", "10m", "1h30m" -> seconds (1 s .. 30 days) */
gboolean nema_parse_duration(const char *s, guint *secs);

#endif
