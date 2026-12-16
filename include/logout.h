#ifndef NEMA_LOGOUT_H
#define NEMA_LOGOUT_H
#include "session.h"

/* Close the session's applications gracefully (and save the session state).
 * Honours --no-close-apps, --force, --kill. FALSE = blocked, nothing was lost. */
gboolean nema_exit_prepare(NemaCtx *ctx, NemaAction act, GError **err);

gboolean nema_logout_run(NemaCtx *ctx, GError **err);

/* native session-manager shutdown/reboot; FALSE if not available */
gboolean nema_native_power(NemaCtx *ctx, NemaAction act, GError **err);
#endif
