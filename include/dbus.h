#ifndef NEMA_DBUS_H
#define NEMA_DBUS_H
#include "nema.h"

typedef enum { NEMA_BUS_SYSTEM = 0, NEMA_BUS_SESSION = 1 } NemaBus;
typedef enum { NEMA_CALL_QUERY = 0, NEMA_CALL_EFFECT = 1 } NemaCallKind;

/* Connection cached per bus. A closed connection is detected and re-opened. */
GDBusConnection *nema_dbus_connection(NemaBus bus, GError **err);

/* Method call with automatic reconnect (once) when the bus connection was lost.
 * `params` may be floating. EFFECT calls are skipped (and printed) in --dry-run.
 * Returns the reply tuple (caller unrefs) or NULL. */
GVariant *nema_dbus_call(NemaBus bus, const char *dest, const char *path,
                         const char *iface, const char *method, GVariant *params,
                         int timeout_ms, NemaCallKind kind, GError **err);

GVariant *nema_dbus_get_property(NemaBus bus, const char *dest, const char *path,
                                 const char *iface, const char *prop, GError **err);

gboolean nema_dbus_name_has_owner(NemaBus bus, const char *name);
gboolean nema_dbus_name_activatable(NemaBus bus, const char *name);
gboolean nema_dbus_name_available(NemaBus bus, const char *name);

/* Notification when a bus connection is lost (used by the daemon). */
typedef void (*NemaBusClosedFunc)(NemaBus bus, gpointer user_data);
void nema_dbus_set_closed_callback(NemaBusClosedFunc cb, gpointer user_data);

void nema_dbus_shutdown(void);
#endif
