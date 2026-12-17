#ifndef NEMA_IDLE_H
#define NEMA_IDLE_H
#include "session.h"

/* TRUE while something asks the screen not to lock/blank: our own
 * org.freedesktop.ScreenSaver inhibits, logind "idle" block inhibitors, or the
 * GNOME session manager. */
gboolean nema_idle_inhibited(NemaCtx *ctx);

/* Provide org.freedesktop.ScreenSaver on the session bus when no desktop does,
 * so media players, browsers and xdg-screensaver can inhibit idle locking. */
void nema_screensaver_service_start(GDBusConnection *conn, NemaCtx *ctx);
guint nema_screensaver_inhibit_count(void);
/* TRUE when this daemon owns org.freedesktop.ScreenSaver (its Lock must not call itself) */
gboolean nema_screensaver_is_ours(void);
#endif
