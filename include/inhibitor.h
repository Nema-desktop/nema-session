#ifndef NEMA_INHIBITOR_H
#define NEMA_INHIBITOR_H
#include "nema.h"
#include "backend.h"

/* Inhibitors in "block" mode that stop the given action (NemaInhibitor*). */
GPtrArray *nema_inhibitors_blocking(const NemaBackend *b, NemaAction act);
void       nema_inhibitors_print(GPtrArray *list);
gboolean   nema_inhibitor_blocks(const NemaInhibitor *i, NemaAction act);

/* logind "delay" inhibitor lock (daemon): returns an fd to close to release, or -1 */
int nema_inhibit_delay(const char *what, const char *why, GError **err);
#endif
