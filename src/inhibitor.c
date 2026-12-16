/* inhibitor.c - applications that block shutdown / sleep */
#include "inhibitor.h"
#include "dbus.h"

#include <gio/gunixfdlist.h>
#include <stdio.h>
#include <string.h>

gboolean nema_inhibitor_blocks(const NemaInhibitor *i, NemaAction act)
{
    if (g_strcmp0(i->mode, "block") != 0) return FALSE;
    switch (act) {
    case NEMA_ACT_REBOOT:
    case NEMA_ACT_SHUTDOWN:  return strstr(i->what, "shutdown") != NULL;
    case NEMA_ACT_SUSPEND:
    case NEMA_ACT_HIBERNATE: return strstr(i->what, "sleep") != NULL;
    default:                 return FALSE;
    }
}

GPtrArray *nema_inhibitors_blocking(const NemaBackend *b, NemaAction act)
{
    GPtrArray *res = g_ptr_array_new_with_free_func(nema_inhibitor_free);
    if (!b->list_inhibitors) return res;
    GError *e = NULL;
    GPtrArray *all = b->list_inhibitors(&e);
    if (!all) {
        LOG_D("inhibitors unavailable: %s", e->message);
        g_clear_error(&e);
        return res;
    }
    for (guint i = 0; i < all->len; i++) {
        NemaInhibitor *src = g_ptr_array_index(all, i);
        if (!nema_inhibitor_blocks(src, act)) continue;
        NemaInhibitor *c = g_new0(NemaInhibitor, 1);
        c->what = g_strdup(src->what); c->who = g_strdup(src->who);
        c->why = g_strdup(src->why);   c->mode = g_strdup(src->mode);
        c->uid = src->uid; c->pid = src->pid;
        g_ptr_array_add(res, c);
    }
    g_ptr_array_unref(all);
    return res;
}

void nema_inhibitors_print(GPtrArray *list)
{
    for (guint i = 0; list && i < list->len; i++) {
        NemaInhibitor *n = g_ptr_array_index(list, i);
        fprintf(stderr, _("  - \"%s\" (pid %u): %s\n"), n->who, n->pid, n->why);
    }
}

int nema_inhibit_delay(const char *what, const char *why, GError **err)
{
    GDBusConnection *c = nema_dbus_connection(NEMA_BUS_SYSTEM, err);
    if (!c) return -1;
    GUnixFDList *out = NULL;
    GVariant *r = g_dbus_connection_call_with_unix_fd_list_sync(
        c, "org.freedesktop.login1", "/org/freedesktop/login1", "org.freedesktop.login1.Manager",
        "Inhibit", g_variant_new("(ssss)", what, "Nema Session", why, "delay"),
        G_VARIANT_TYPE("(h)"), G_DBUS_CALL_FLAGS_NONE, 5000, NULL, &out, NULL, err);
    if (!r) return -1;
    gint32 idx = -1;
    g_variant_get(r, "(h)", &idx);
    g_variant_unref(r);
    int fd = out ? g_unix_fd_list_get(out, idx, err) : -1;
    g_clear_object(&out);
    return fd;
}
