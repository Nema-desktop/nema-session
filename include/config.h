#ifndef NEMA_CONFIG_H
#define NEMA_CONFIG_H
#include "nema.h"

typedef struct {
    gboolean restore_state;    /* save apps at exit, relaunch at start        */
    gboolean lock_on_suspend;
    gboolean autostart;        /* `start` runs XDG autostart entries           */
    int      close_timeout;    /* seconds to wait for apps to close            */
    int      lock_timeout;     /* idle seconds before locking, 0 = disabled    */
    int      hook_timeout;     /* seconds per hook script                      */
    char    *exec;             /* `start`: session shell / window manager      */
    char    *desktop_names;
    char   **ignore_windows;   /* window classes / app ids that never block exit */
    char   **restore_exclude;  /* program names that are never saved for restore */
    char    *window_helper;    /* external window helper (see README)            */
    gboolean idle_respect_inhibit;    /* value for XDG_CURRENT_DESKTOP in `start`     */
} NemaConfig;

void nema_config_defaults(NemaConfig *c);
/* system file, then user file ($XDG_CONFIG_HOME/nema-session/nema-session.conf) */
void nema_config_load(NemaConfig *c);
void nema_config_clear(NemaConfig *c);
#endif
