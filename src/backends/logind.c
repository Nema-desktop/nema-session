/* backends/logind.c - systemd-logind and elogind (org.freedesktop.login1) */
#include "backend.h"
#include "dbus.h"

#include <unistd.h>

#define L_DEST  "org.freedesktop.login1"
#define L_PATH  "/org/freedesktop/login1"
#define L_MGR   "org.freedesktop.login1.Manager"
#define L_SES   "org.freedesktop.login1.Session"

void nema_session_info_free(gpointer p)
{
    NemaSessionInfo *s = p;
    g_free(s->id); g_free(s->user); g_free(s->seat); g_free(s);
}

void nema_inhibitor_free(gpointer p)
{
    NemaInhibitor *i = p;
    g_free(i->what); g_free(i->who); g_free(i->why); g_free(i->mode); g_free(i);
}

static gboolean probe(void)
{
    return nema_dbus_name_available(NEMA_BUS_SYSTEM, L_DEST);
}

static NemaCap can(NemaAction act)
{
    const char *m = NULL;
    switch (act) {
    case NEMA_ACT_SHUTDOWN:  m = "CanPowerOff"; break;
    case NEMA_ACT_REBOOT:    m = "CanReboot"; break;
    case NEMA_ACT_SUSPEND:   m = "CanSuspend"; break;
    case NEMA_ACT_HIBERNATE: m = "CanHibernate"; break;
    default: return NEMA_CAP_YES;
    }
    GVariant *r = nema_dbus_call(NEMA_BUS_SYSTEM, L_DEST, L_PATH, L_MGR, m, NULL, 3000,
                                 NEMA_CALL_QUERY, NULL);
    if (!r) return NEMA_CAP_UNKNOWN;
    const char *s = NULL;
    g_variant_get(r, "(&s)", &s);
    NemaCap c = NEMA_CAP_UNKNOWN;
    if (!g_strcmp0(s, "yes")) c = NEMA_CAP_YES;
    else if (!g_strcmp0(s, "challenge")) c = NEMA_CAP_CHALLENGE;
    else if (!g_strcmp0(s, "no") || !g_strcmp0(s, "na")) c = NEMA_CAP_NO;
    g_variant_unref(r);
    return c;
}

static gboolean power(NemaAction act, GError **err)
{
    const char *m = NULL;
    switch (act) {
    case NEMA_ACT_SHUTDOWN:  m = "PowerOff"; break;
    case NEMA_ACT_REBOOT:    m = "Reboot"; break;
    case NEMA_ACT_SUSPEND:   m = "Suspend"; break;
    case NEMA_ACT_HIBERNATE: m = "Hibernate"; break;
    default:
        g_set_error(err, NEMA_ERROR, NEMA_ERROR_UNSUPPORTED, "not a power action");
        return FALSE;
    }
    /* interactive = TRUE: polkit may ask the user to authenticate */
    GVariant *r = nema_dbus_call(NEMA_BUS_SYSTEM, L_DEST, L_PATH, L_MGR, m,
                                 g_variant_new("(b)", TRUE), -1, NEMA_CALL_EFFECT, err);
    if (!r) return FALSE;
    g_variant_unref(r);
    return TRUE;
}

static gboolean session_call(const char *method, const char *sid, GError **err)
{
    GVariant *r = nema_dbus_call(NEMA_BUS_SYSTEM, L_DEST, L_PATH, L_MGR, method,
                                 g_variant_new("(s)", sid), -1, NEMA_CALL_EFFECT, err);
    if (!r) return FALSE;
    g_variant_unref(r);
    return TRUE;
}

static gboolean lock_session(const char *sid, GError **err)      { return session_call("LockSession", sid, err); }
static gboolean terminate_session(const char *sid, GError **err) { return session_call("TerminateSession", sid, err); }

char *nema_logind_session_path(const char *sid, GError **err)
{
    GVariant *r = nema_dbus_call(NEMA_BUS_SYSTEM, L_DEST, L_PATH, L_MGR, "GetSession",
                                 g_variant_new("(s)", sid), 3000, NEMA_CALL_QUERY, err);
    if (!r) return NULL;
    const char *p = NULL;
    g_variant_get(r, "(&o)", &p);
    char *res = g_strdup(p);
    g_variant_unref(r);
    return res;
}

static char *current_session(GError **err)
{
    /* "auto" lets logind pick the caller's session; fall back to the PID lookup */
    GError *e = NULL;
    GVariant *r = nema_dbus_call(NEMA_BUS_SYSTEM, L_DEST, L_PATH, L_MGR, "GetSession",
                                 g_variant_new("(s)", "auto"), 3000, NEMA_CALL_QUERY, &e);
    if (!r) {
        g_clear_error(&e);
        r = nema_dbus_call(NEMA_BUS_SYSTEM, L_DEST, L_PATH, L_MGR, "GetSessionByPID",
                           g_variant_new("(u)", (guint32)getpid()), 3000, NEMA_CALL_QUERY, &e);
    }
    if (!r) {
        g_set_error(err, NEMA_ERROR, NEMA_ERROR_NO_SESSION, "no logind session: %s", e->message);
        g_clear_error(&e);
        return NULL;
    }
    const char *path = NULL;
    g_variant_get(r, "(&o)", &path);
    GVariant *id = nema_dbus_get_property(NEMA_BUS_SYSTEM, L_DEST, path, L_SES, "Id", err);
    char *res = id ? g_variant_dup_string(id, NULL) : NULL;
    if (id) g_variant_unref(id);
    g_variant_unref(r);
    return res;
}

static GPtrArray *list_sessions(GError **err)
{
    GVariant *r = nema_dbus_call(NEMA_BUS_SYSTEM, L_DEST, L_PATH, L_MGR, "ListSessions", NULL,
                                 3000, NEMA_CALL_QUERY, err);
    if (!r) return NULL;
    GPtrArray *res = g_ptr_array_new_with_free_func(nema_session_info_free);
    GVariantIter *it;
    const char *id, *user, *seat, *path;
    guint32 uid;
    g_variant_get(r, "(a(susso))", &it);
    while (g_variant_iter_next(it, "(&su&s&s&o)", &id, &uid, &user, &seat, &path)) {
        NemaSessionInfo *s = g_new0(NemaSessionInfo, 1);
        s->id = g_strdup(id); s->uid = uid; s->user = g_strdup(user); s->seat = g_strdup(seat);
        g_ptr_array_add(res, s);
    }
    g_variant_iter_free(it);
    g_variant_unref(r);
    return res;
}

static GPtrArray *list_inhibitors(GError **err)
{
    GVariant *r = nema_dbus_call(NEMA_BUS_SYSTEM, L_DEST, L_PATH, L_MGR, "ListInhibitors", NULL,
                                 3000, NEMA_CALL_QUERY, err);
    if (!r) return NULL;
    GPtrArray *res = g_ptr_array_new_with_free_func(nema_inhibitor_free);
    GVariantIter *it;
    const char *what, *who, *why, *mode;
    guint32 uid, pid;
    g_variant_get(r, "(a(ssssuu))", &it);
    while (g_variant_iter_next(it, "(&s&s&s&suu)", &what, &who, &why, &mode, &uid, &pid)) {
        NemaInhibitor *i = g_new0(NemaInhibitor, 1);
        i->what = g_strdup(what); i->who = g_strdup(who); i->why = g_strdup(why);
        i->mode = g_strdup(mode); i->uid = uid; i->pid = pid;
        g_ptr_array_add(res, i);
    }
    g_variant_iter_free(it);
    g_variant_unref(r);
    return res;
}

const NemaBackend nema_backend_logind = {
    "logind", probe, can, power, lock_session, terminate_session,
    current_session, list_sessions, list_inhibitors
};
