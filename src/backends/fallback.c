/* backends/fallback.c - no session daemon at all: external commands only.
 * Works on minimal systems (runit/OpenRC/s6 without elogind/ConsoleKit). */
#define _GNU_SOURCE
#include "backend.h"

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

typedef char *Cmd[6];

static const Cmd SHUTDOWN_CMDS[] = {
    { "poweroff", NULL }, { "shutdown", "-h", "now", NULL }, { "loginctl", "poweroff", NULL },
    { "systemctl", "poweroff", NULL }, { "sudo", "-n", "poweroff", NULL },
    { "doas", "-n", "poweroff", NULL }, { NULL }
};
static const Cmd REBOOT_CMDS[] = {
    { "reboot", NULL }, { "shutdown", "-r", "now", NULL }, { "loginctl", "reboot", NULL },
    { "systemctl", "reboot", NULL }, { "sudo", "-n", "reboot", NULL },
    { "doas", "-n", "reboot", NULL }, { NULL }
};
static const Cmd SUSPEND_CMDS[] = {
    { "loginctl", "suspend", NULL }, { "pm-suspend", NULL }, { "zzz", NULL },
    { "systemctl", "suspend", NULL }, { "sudo", "-n", "zzz", NULL }, { NULL }
};
static const Cmd HIBERNATE_CMDS[] = {
    { "loginctl", "hibernate", NULL }, { "pm-hibernate", NULL }, { "ZZZ", NULL },
    { "systemctl", "hibernate", NULL }, { "sudo", "-n", "ZZZ", NULL }, { NULL }
};

static const Cmd *cmds_for(NemaAction a)
{
    switch (a) {
    case NEMA_ACT_SHUTDOWN:  return SHUTDOWN_CMDS;
    case NEMA_ACT_REBOOT:    return REBOOT_CMDS;
    case NEMA_ACT_SUSPEND:   return SUSPEND_CMDS;
    case NEMA_ACT_HIBERNATE: return HIBERNATE_CMDS;
    default:                 return NULL;
    }
}

static gboolean probe(void) { return TRUE; }   /* always the last resort */

static NemaCap can(NemaAction act)
{
    const Cmd *c = cmds_for(act);
    if (!c) return NEMA_CAP_YES;
    for (; (*c)[0]; c++)
        if (nema_program_exists((*c)[0])) return NEMA_CAP_UNKNOWN;  /* may still need root */
    return NEMA_CAP_NO;
}

static gboolean power(NemaAction act, GError **err)
{
    const Cmd *c = cmds_for(act);
    GString *errs = g_string_new(NULL);
    gboolean ok = FALSE;
    for (; c && (*c)[0] && !ok; c++) {
        if (!nema_program_exists((*c)[0])) continue;
        GError *e = NULL;
        if (nema_run_effect((char **)*c, 60000, &e)) ok = TRUE;
        else { g_string_append_printf(errs, "%s: %s; ", (*c)[0], e->message); g_clear_error(&e); }
    }
    if (!ok)
        g_set_error(err, NEMA_ERROR, NEMA_ERROR_FAILED, "no working command (%s)",
                    errs->len ? errs->str : "none installed");
    g_string_free(errs, TRUE);
    return ok;
}

static gboolean lock_session(const char *sid, GError **err)
{
    (void)sid;
    char *argv[] = { "loginctl", "lock-session", NULL };
    return nema_run_effect(argv, 5000, err);
}

/* the "session id" here is the pid of the session leader */
static char *current_session(GError **err)
{
    (void)err;
    return g_strdup_printf("%d", (int)getsid(0));
}

static gboolean terminate_session(const char *sid, GError **err)
{
    pid_t leader = (pid_t)atoi(sid);
    if (nema_opts.dry_run) { nema_dry_print("signal SIGHUP/SIGTERM -> session leader %d", (int)leader); return TRUE; }
    if (leader <= 1) {
        g_set_error(err, NEMA_ERROR, NEMA_ERROR_NO_SESSION, "unknown session leader '%s'", sid);
        return FALSE;
    }
    if (leader == getpid()) return TRUE;           /* we are the leader: caller just exits */
    if (kill(leader, SIGHUP) != 0) {
        g_set_error(err, NEMA_ERROR, NEMA_ERROR_FAILED, "cannot signal session leader %d: %s",
                    (int)leader, g_strerror(errno));
        return FALSE;
    }
    kill(leader, SIGTERM);
    return TRUE;
}

static GPtrArray *list_sessions(GError **err)
{
    (void)err;
    GPtrArray *res = g_ptr_array_new_with_free_func(nema_session_info_free);
    NemaSessionInfo *s = g_new0(NemaSessionInfo, 1);
    s->id = g_strdup_printf("%d", (int)getsid(0));
    s->uid = getuid();
    s->user = g_strdup(g_get_user_name());
    s->seat = g_strdup("");
    g_ptr_array_add(res, s);
    return res;
}

static GPtrArray *list_inhibitors(GError **err)
{
    g_set_error(err, NEMA_ERROR, NEMA_ERROR_UNSUPPORTED, "no inhibitor interface without logind");
    return NULL;
}

const NemaBackend nema_backend_fallback = {
    "fallback", probe, can, power, lock_session, terminate_session,
    current_session, list_sessions, list_inhibitors
};
