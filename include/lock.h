#ifndef NEMA_LOCK_H
#define NEMA_LOCK_H
#include "session.h"

/* Detect screen lockers, choose the best for this desktop, lock.
 * from_signal: triggered by a logind Lock signal, so never ask logind to lock
 * again (would loop). */
gboolean nema_lock(NemaCtx *ctx, gboolean from_signal, GError **err);
void     nema_lock_list(const NemaCtx *ctx);

/* idle locking (daemon): swayidle on Wayland, xprintidle polling on X11 */
void nema_idle_lock_start(NemaCtx *ctx);
void nema_idle_lock_stop(void);
#endif
