/* backends/backend.c - choose logind, ConsoleKit or the command fallback */
#include "backend.h"

#include <string.h>

static const NemaBackend *ALL[] = {
    &nema_backend_logind, &nema_backend_consolekit, &nema_backend_fallback
};

const NemaBackend *nema_backend_select(const char *forced, GError **err)
{
    if (!forced || !*forced || !strcmp(forced, "auto"))
        forced = g_getenv("NEMA_SESSION_BACKEND");

    if (forced && *forced && strcmp(forced, "auto") != 0) {
        for (guint i = 0; i < G_N_ELEMENTS(ALL); i++)
            if (!strcmp(ALL[i]->name, forced)) {
                if (!ALL[i]->probe())
                    LOG_W("backend '%s' was requested but does not look available", forced);
                return ALL[i];
            }
        g_set_error(err, NEMA_ERROR, NEMA_ERROR_UNSUPPORTED,
                    "unknown backend '%s' (use logind, consolekit, fallback or auto)", forced);
        return NULL;
    }
    for (guint i = 0; i < G_N_ELEMENTS(ALL); i++) {
        if (ALL[i]->probe()) {
            LOG_I("using backend %s", ALL[i]->name);
            return ALL[i];
        }
    }
    return &nema_backend_fallback;
}
