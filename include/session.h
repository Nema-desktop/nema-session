#ifndef NEMA_SESSION_H
#define NEMA_SESSION_H
#include "nema.h"
#include "backend.h"
#include "config.h"
#include "desktop-detect.h"

typedef struct {
    NemaDesktop        de;
    const NemaBackend *backend;
    char              *session_id;  /* target session (current one unless --session) */
    char              *logind_sid;  /* id usable for cgroup/env matching, or NULL     */
    NemaConfig         cfg;
} NemaCtx;

gboolean nema_ctx_init(NemaCtx *ctx, GError **err);
void     nema_ctx_clear(NemaCtx *ctx);
int      nema_close_timeout(const NemaCtx *ctx);

void     nema_sessions_print(NemaCtx *ctx);

/* hooks: executables in /etc/nema-session/<event>.d and
 * $XDG_CONFIG_HOME/nema-session/<event>.d, run in name order */
void     nema_run_hooks(const NemaCtx *ctx, const char *event);

/* session state (running apps) */
gboolean nema_state_save(const NemaCtx *ctx, GPtrArray *apps, GError **err);
int      nema_state_restore(GError **err);   /* returns number of apps started */
char    *nema_state_path(void);

/* start the session: bus, hooks, shell, autostart, restore; waits for the shell */
int      nema_session_start(NemaCtx *ctx, int argc, char **argv, GError **err);

/* parsing helpers exposed for tests */
gboolean nema_autostart_entry_enabled(GKeyFile *kf, const char *current_desktops);
char   **nema_exec_to_argv(const char *exec, GError **err);
#endif
