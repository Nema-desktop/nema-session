#ifndef NEMA_POWER_H
#define NEMA_POWER_H
#include "session.h"

gboolean nema_power_run(NemaCtx *ctx, NemaAction act, GError **err);

/* Go to the login screen and keep this session running (display-manager API) */
gboolean nema_switch_user(NemaCtx *ctx, GError **err);
#endif
