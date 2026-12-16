/* backends/consolekit.c - ConsoleKit2 for systems without systemd-logind.
 * Written against the documented ConsoleKit2 D-Bus API. */
#include "backend.h"
#include "dbus.h"

#define CK_DEST "org.freedesktop.ConsoleKit"
#define CK_PATH "/org/freedesktop/ConsoleKit/Manager"
#define CK_MGR  "org.freedesktop.ConsoleKit.Manager"
#define CK_SES  "org.freedesktop.ConsoleKit.Session"

static gboolean probe(void)
{
    return nema_dbus_name_available(NEMA_BUS_SYSTEM, CK_DEST);
}

static NemaCap can(NemaAction act)
{
    const char *m = NULL;
    switch (act) {
    case NEMA_ACT_SHUTDOWN:  m = "CanStop"; break;
    case NEMA_ACT_REBOOT:    m = "CanRestart"; break;
    case NEMA_ACT_SUSPEND:   m = "CanSuspend"; break;
    case NEMA_ACT_HIBERNATE: m = "CanHibernate"; break;
    default: return NEMA_CAP_YES;
    }
    GVariant *r = nema_dbus_call(NEMA_BUS_SYSTEM, CK_DEST, CK_PATH, CK_MGR, m, NULL, 3000,
                                 NEMA_CALL_QUERY, NULL);
    if (!r) return NEMA_CAP_UNKNOWN;
    gboolean yes = FALSE;
    g_variant_get(r, "(b)", &yes);
    g_variant_unref(r);
    return yes ? NEMA_CAP_YES : NEMA_CAP_NO;
}

static gboolean power(NemaAction act, GError **err)
{
    const char *m = NULL;
    gboolean takes_arg = FALSE;
    switch (act) {
    case NEMA_ACT_SHUTDOWN:  m = "Stop"; break;
    case NEMA_ACT_REBOOT:    m = "Restart"; break;
    case NEMA_ACT_SUSPEND:   m = "Suspend"; takes_arg = TRUE; break;
    case NEMA_ACT_HIBERNATE: m = "Hibernate"; takes_arg = TRUE; break;
    default:
        g_set_error(err, NEMA_ERROR, NEMA_ERROR_UNSUPPORTED, "not a power action");
        return FALSE;
    }
    GError *e = NULL;
    GVariant *r = nema_dbus_call(NEMA_BUS_SYSTEM, CK_DEST, CK_PATH, CK_MGR, m,
                                 takes_arg ? g_variant_new("(b)", TRUE) : NULL,
                                 -1, NEMA_CALL_EFFECT, &e);
    if (!r && !takes_arg && g_error_matches(e, G_DBUS_ERROR, G_DBUS_ERROR_INVALID_ARGS)) {
        /* some versions take a boolean for Stop/Restart as well */
        g_clear_error(&e);
        r = nema_dbus_call(NEMA_BUS_SYSTEM, CK_DEST, CK_PATH, CK_MGR, m,
                           g_variant_new("(b)", TRUE), -1, NEMA_CALL_EFFECT, &e);
    }
    if (!r) { g_propagate_error(err, e); return FALSE; }
    g_variant_unref(r);
    return TRUE;
}

static char *current_session(GError **err)
{
    GVariant *r = nema_dbus_call(NEMA_BUS_SYSTEM, CK_DEST, CK_PATH, CK_MGR, "GetCurrentSession",
                                 NULL, 3000, NEMA_CALL_QUERY, err);
    if (!r) return NULL;
    const char *p = NULL;
    g_variant_get(r, "(&o)", &p);
    char *res = g_strdup(p);          /* ConsoleKit sessions are identified by object path */
    g_variant_unref(r);
    return res;
}

static gboolean lock_session(const char *sid, GError **err)
{
    GVariant *r = nema_dbus_call(NEMA_BUS_SYSTEM, CK_DEST, sid, CK_SES, "Lock", NULL, -1,
                                 NEMA_CALL_EFFECT, err);
    if (!r) return FALSE;
    g_variant_unref(r);
    return TRUE;
}

static gboolean terminate_session(const char *sid, GError **err)
{
    (void)sid;
    g_set_error(err, NEMA_ERROR, NEMA_ERROR_UNSUPPORTED,
                "ConsoleKit cannot terminate a session; the session leader is signalled instead");
    return FALSE;
}

static GPtrArray *list_sessions(GError **err)
{
    GVariant *r = nema_dbus_call(NEMA_BUS_SYSTEM, CK_DEST, CK_PATH, CK_MGR, "GetSessions", NULL,
                                 3000, NEMA_CALL_QUERY, err);
    if (!r) return NULL;
    GPtrArray *res = g_ptr_array_new_with_free_func(nema_session_info_free);
    GVariantIter *it;
    const char *path;
    g_variant_get(r, "(ao)", &it);
    while (g_variant_iter_next(it, "&o", &path)) {
        NemaSessionInfo *s = g_new0(NemaSessionInfo, 1);
        s->id = g_strdup(path);
        GVariant *u = nema_dbus_call(NEMA_BUS_SYSTEM, CK_DEST, path, CK_SES, "GetUnixUser", NULL,
                                     2000, NEMA_CALL_QUERY, NULL);
        if (u) { g_variant_get(u, "(u)", &s->uid); g_variant_unref(u); }
        s->user = g_strdup("");
        s->seat = g_strdup("");
        g_ptr_array_add(res, s);
    }
    g_variant_iter_free(it);
    g_variant_unref(r);
    return res;
}

static GPtrArray *list_inhibitors(GError **err)
{
    g_set_error(err, NEMA_ERROR, NEMA_ERROR_UNSUPPORTED, "ConsoleKit has no inhibitor interface");
    return NULL;
}

const NemaBackend nema_backend_consolekit = {
    "consolekit", probe, can, power, lock_session, terminate_session,
    current_session, list_sessions, list_inhibitors
};
