/* power.c - reboot, shutdown, suspend, hibernate */
#include "power.h"
#include "dbus.h"
#include "inhibitor.h"
#include "lock.h"
#include "logout.h"

#include <stdio.h>

static gboolean is_sleep(NemaAction a) { return a == NEMA_ACT_SUSPEND || a == NEMA_ACT_HIBERNATE; }

gboolean nema_power_run(NemaCtx *ctx, NemaAction act, GError **err)
{
    const NemaBackend *b = ctx->backend;

    /* 1. permission check before doing anything */
    NemaCap cap = b->can ? b->can(act) : NEMA_CAP_UNKNOWN;
    LOG_I("%s: capability %s via %s", nema_action_name(act), nema_cap_name(cap), b->name);
    if (cap == NEMA_CAP_NO) {
        g_set_error(err, NEMA_ERROR, NEMA_ERROR_DENIED,
                    _("%s is not permitted or not supported on this system (backend: %s)"),
                    nema_action_name(act), b->name);
        return FALSE;
    }

    /* 2. applications that block the action */
    GPtrArray *blockers = nema_inhibitors_blocking(b, act);
    if (blockers->len > 0) {
        fprintf(stderr, _("These applications ask not to %s:\n"), nema_action_name(act));
        nema_inhibitors_print(blockers);
        if (!nema_opts.force) {
            g_ptr_array_unref(blockers);
            g_set_error(err, NEMA_ERROR, NEMA_ERROR_BLOCKED,
                        _("blocked by running applications (use --force to try anyway)"));
            return FALSE;
        }
    }
    g_ptr_array_unref(blockers);

    if (is_sleep(act)) {
        /* the daemon locks on PrepareForSleep; do it here only without it */
        if (ctx->cfg.lock_on_suspend && !nema_dbus_name_has_owner(NEMA_BUS_SESSION, "org.nema.Session")) {
            GError *le = NULL;
            if (!nema_lock(ctx, FALSE, &le)) { LOG_W("lock before sleep failed: %s", le->message); g_clear_error(&le); }
        }
    } else {
        nema_run_hooks(ctx, "logout");
        if (ctx->de.has_session_mgr && !nema_opts.no_native) {
            GError *ne = NULL;
            if (nema_native_power(ctx, act, &ne)) return TRUE;
            LOG_W("native %s failed (%s); using %s", nema_action_name(act), ne->message, b->name);
            g_clear_error(&ne);
        }
        if (!nema_exit_prepare(ctx, act, err)) return FALSE;
    }
    return b->power(act, err);
}
