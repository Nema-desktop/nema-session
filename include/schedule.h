#ifndef NEMA_SCHEDULE_H
#define NEMA_SCHEDULE_H
#include "nema.h"

/* Run `cmd` (a nema-session command) after `secs` seconds, in a detached
 * process. argv is our own command line; --in/-i is removed for the re-exec. */
int      nema_schedule_start(const char *cmd, guint secs, int argc, char **argv, GError **err);
gboolean nema_schedule_cancel(void);
char    *nema_schedule_describe(void);     /* "shutdown in 4m 30s" or NULL */
char    *nema_schedule_path(void);
char    *nema_format_duration(guint secs);
#endif
