/* main.c - command line of Nema Session */
#include "nema.h"
#include "app-manager.h"
#include "daemon.h"
#include "dbus.h"
#include "inhibitor.h"
#include "lock.h"
#include "logout.h"
#include "power.h"
#include "idle.h"
#include "schedule.h"
#include "session.h"

#include <locale.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#ifndef LOCALEDIR
#define LOCALEDIR "/usr/local/share/locale"
#endif

static gboolean opt_version, opt_list;

static const GOptionEntry ENTRIES[] = {
    { "dry-run", 'n', 0, G_OPTION_ARG_NONE, &nema_opts.dry_run, N_("Show what would be done, change nothing"), NULL },
    { "force", 'f', 0, G_OPTION_ARG_NONE, &nema_opts.force, N_("Continue although applications or inhibitors block (apps get SIGTERM)"), NULL },
    { "kill", 0, 0, G_OPTION_ARG_NONE, &nema_opts.kill, N_("With --force: SIGKILL leftovers (needs explicit confirmation)"), NULL },
    { "yes", 'y', 0, G_OPTION_ARG_NONE, &nema_opts.yes, N_("Answer yes to confirmations"), NULL },
    { "no-close-apps", 0, 0, G_OPTION_ARG_NONE, &nema_opts.no_close_apps, N_("Do not close applications before exiting"), NULL },
    { "no-native", 0, 0, G_OPTION_ARG_NONE, &nema_opts.no_native, N_("Ignore desktop-specific interfaces"), NULL },
    { "timeout", 't', 0, G_OPTION_ARG_INT, &nema_opts.timeout, N_("Seconds to wait for applications to close"), "N" },
    { "backend", 'b', 0, G_OPTION_ARG_STRING, &nema_opts.backend, N_("Backend: auto, logind, consolekit, fallback"), "NAME" },
    { "session", 's', 0, G_OPTION_ARG_STRING, &nema_opts.session_id, N_("Target session id (default: current)"), "ID" },
    { "exec", 0, 0, G_OPTION_ARG_STRING, &nema_opts.exec_cmd, N_("start: command to run as the session shell"), "CMD" },
    { "in", 'i', 0, G_OPTION_ARG_STRING, &nema_opts.delay, N_("Run the action after a delay (90s, 10m, 1h30m); see also: cancel"), "TIME" },
    { "if-not-inhibited", 0, 0, G_OPTION_ARG_NONE, &nema_opts.if_not_inhibited, N_("lock: do nothing while something inhibits idle locking"), NULL },
    { "list", 0, 0, G_OPTION_ARG_NONE, &opt_list, N_("lock: list the detected screen lockers"), NULL },
    { "log-file", 0, 0, G_OPTION_ARG_FILENAME, &nema_opts.log_file, N_("Also write the log to FILE"), "FILE" },
    { "syslog", 0, 0, G_OPTION_ARG_NONE, &nema_opts.use_syslog, N_("Also log to syslog"), NULL },
    { "verbose", 'v', 0, G_OPTION_ARG_NONE, &nema_opts.verbose, N_("Verbose output"), NULL },
    { "version", 0, 0, G_OPTION_ARG_NONE, &opt_version, N_("Print the version"), NULL },
    { NULL }
};

/* the daemon knows apps that inhibited through org.freedesktop.ScreenSaver; the
 * rest (logind, GNOME) can be asked directly */
static gboolean idle_inhibited(NemaCtx *ctx)
{
    gboolean b = FALSE;
    GVariant *q = nema_dbus_call(NEMA_BUS_SESSION, "org.nema.Session", "/org/nema/Session",
                                 "org.nema.Session1", "IsIdleInhibited", NULL, 2000,
                                 NEMA_CALL_QUERY, NULL);
    if (q) { g_variant_get(q, "(b)", &b); g_variant_unref(q); }
    return b || nema_idle_inhibited(ctx);
}

static int run_status(NemaCtx *ctx)
{
    static const NemaAction acts[] = { NEMA_ACT_SHUTDOWN, NEMA_ACT_REBOOT, NEMA_ACT_SUSPEND, NEMA_ACT_HIBERNATE };
    printf("Nema Session %s\n", NEMA_VERSION);
    printf(_("Desktop: %s (%s, source: %s)\n"), nema_desktop_name(ctx->de.id),
           ctx->de.verified ? _("verified") : _("not verified"), ctx->de.source);
    printf(_("Native session manager: %s\n"), ctx->de.has_session_mgr ? _("yes") : _("no"));
    printf(_("Session type: %s\n"), nema_session_type_name(ctx->de.type));
    printf(_("Session: %s\n"), ctx->session_id ? ctx->session_id : _("(unknown)"));
    printf(_("Backend: %s\n"), ctx->backend->name);
    for (guint i = 0; i < G_N_ELEMENTS(acts); i++) {
        NemaCap c = ctx->backend->can ? ctx->backend->can(acts[i]) : NEMA_CAP_UNKNOWN;
        GPtrArray *bl = nema_inhibitors_blocking(ctx->backend, acts[i]);
        printf("  %-10s: %s%s\n", nema_action_name(acts[i]), nema_cap_name(c),
               bl->len ? _(" (blocked by applications)") : "");
        g_ptr_array_unref(bl);
    }
    char *sched = nema_schedule_describe();
    if (sched) printf(_("Scheduled: %s\n"), sched);
    g_free(sched);
    printf(_("Daemon: %s\n"), nema_dbus_name_has_owner(NEMA_BUS_SESSION, "org.nema.Session")
                              ? _("running") : _("not running"));
    return NEMA_EXIT_OK;
}

static int run_apps(NemaCtx *ctx)
{
    GPtrArray *apps = nema_apps_list(ctx->logind_sid);
    printf("%-8s %-8s %-5s %s\n", "PID", "PPID", "GUI", "COMMAND");
    for (guint i = 0; i < apps->len; i++) {
        NemaApp *a = g_ptr_array_index(apps, i);
        printf("%-8d %-8d %-5s %s%s\n", (int)a->pid, (int)a->ppid, a->gui ? "yes" : "no", a->comm,
               a->ancestor ? " (parent)" : "");
    }
    g_ptr_array_unref(apps);
    return NEMA_EXIT_OK;
}

static int run_save_state(NemaCtx *ctx)
{
    GError *e = NULL;
    GPtrArray *apps = nema_apps_list(ctx->logind_sid);
    gboolean ok = nema_state_save(ctx, apps, &e);
    g_ptr_array_unref(apps);
    if (!ok) { fprintf(stderr, "nema-session: %s\n", e->message); g_clear_error(&e); return NEMA_EXIT_FAILED; }
    return NEMA_EXIT_OK;
}

static void usage(GOptionContext *oc)
{
    char *h = g_option_context_get_help(oc, TRUE, NULL);
    fputs(h, stderr);
    g_free(h);
}

int main(int argc, char **argv)
{
    setlocale(LC_ALL, "");
    const char *ld = g_getenv("NEMA_LOCALEDIR");
    bindtextdomain(NEMA_GETTEXT_DOMAIN, ld ? ld : LOCALEDIR);
    bind_textdomain_codeset(NEMA_GETTEXT_DOMAIN, "UTF-8");
    textdomain(NEMA_GETTEXT_DOMAIN);

    GOptionContext *oc = g_option_context_new(_("COMMAND"));
    g_option_context_set_summary(oc, _(
        "Generic Linux session manager.\n\n"
        "Commands: logout reboot shutdown suspend hibernate lock switch-user cancel\n"
        "          status detect sessions apps save-state restore start daemon"));
    g_option_context_set_translation_domain(oc, NEMA_GETTEXT_DOMAIN);
    g_option_context_add_main_entries(oc, ENTRIES, NEMA_GETTEXT_DOMAIN);

    gchar **orig = g_strdupv(argv);
    int orig_argc = argc;
    GError *err = NULL;
    int rc = NEMA_EXIT_OK;
    gboolean ok = TRUE;
    NemaCtx ctx;
    gboolean have_ctx = FALSE;
    const char *cmd = NULL;

    if (!g_option_context_parse(oc, &argc, &argv, &err)) {
        fprintf(stderr, "nema-session: %s\n", err->message);
        rc = NEMA_EXIT_USAGE;
        goto out;
    }
    if (opt_version) { printf("nema-session %s\n", NEMA_VERSION); goto out; }
    if (argc < 2) {
        /* Launched by a display manager / xinitrc as the session ("Exec=nema-session"):
         * no command, no terminal, inside a graphical login. Start the session, so
         * existing session entries keep working. From a terminal: show the usage. */
        gboolean graphical = g_getenv("DISPLAY") || g_getenv("WAYLAND_DISPLAY") || g_getenv("XDG_SESSION_TYPE");
        if (graphical && !isatty(STDIN_FILENO) && !isatty(STDOUT_FILENO) && !isatty(STDERR_FILENO))
            cmd = "start";
        else { usage(oc); rc = NEMA_EXIT_USAGE; goto out; }
    } else
        cmd = argv[1];

    if (nema_opts.kill) nema_opts.force = TRUE;
    NemaLogLevel lvl = nema_opts.verbose ? NEMA_LOG_INFO : NEMA_LOG_WARN;
    if (g_strcmp0(g_getenv("NEMA_LOG"), "debug") == 0) lvl = NEMA_LOG_DEBUG;
    nema_log_init(lvl, nema_opts.use_syslog || !strcmp(cmd, "daemon"), nema_opts.log_file);

    /* commands that need no session */
    if (!strcmp(cmd, "detect")) {
        NemaDesktop d;
        nema_desktop_detect(&d);
        printf("%s\n", nema_desktop_name(d.id));
        nema_desktop_clear(&d);
        goto out;
    }

    if (nema_opts.delay) {
        static const char *delayable[] = { "logout", "reboot", "shutdown", "poweroff", "suspend",
                                           "hibernate", "lock", "switch-user", NULL };
        guint secs = 0;
        gboolean known = FALSE;
        for (int i = 0; delayable[i]; i++) known = known || !strcmp(delayable[i], cmd);
        if (!known || !nema_parse_duration(nema_opts.delay, &secs)) {
            fprintf(stderr, _("nema-session: --in needs a delay such as 90s, 10m or 1h30m and one of: "
                              "logout reboot shutdown suspend hibernate lock switch-user\n"));
            rc = NEMA_EXIT_USAGE;
            goto out;
        }
        rc = nema_schedule_start(!strcmp(cmd, "poweroff") ? "shutdown" : cmd, secs, orig_argc, orig, &err);
        if (err) fprintf(stderr, "nema-session: %s\n", err->message);
        goto out;
    }
    if (!strcmp(cmd, "cancel")) {
        printf("%s\n", nema_schedule_cancel() ? _("Scheduled action cancelled.") : _("Nothing was scheduled."));
        goto out;
    }

    if (!nema_ctx_init(&ctx, &err)) {
        fprintf(stderr, "nema-session: %s\n", err->message);
        rc = NEMA_EXIT_FAILED;
        goto out;
    }
    have_ctx = TRUE;

    if      (!strcmp(cmd, "logout"))   ok = nema_logout_run(&ctx, &err);
    else if (!strcmp(cmd, "reboot"))   ok = nema_power_run(&ctx, NEMA_ACT_REBOOT, &err);
    else if (!strcmp(cmd, "shutdown") || !strcmp(cmd, "poweroff"))
                                       ok = nema_power_run(&ctx, NEMA_ACT_SHUTDOWN, &err);
    else if (!strcmp(cmd, "suspend"))  ok = nema_power_run(&ctx, NEMA_ACT_SUSPEND, &err);
    else if (!strcmp(cmd, "hibernate"))ok = nema_power_run(&ctx, NEMA_ACT_HIBERNATE, &err);
    else if (!strcmp(cmd, "switch-user")) ok = nema_switch_user(&ctx, &err);
    else if (!strcmp(cmd, "lock")) {
        if (opt_list) nema_lock_list(&ctx);
        else if (nema_opts.if_not_inhibited && ctx.cfg.idle_respect_inhibit && idle_inhibited(&ctx))
            LOG_I("idle lock skipped: inhibited");
        else ok = nema_lock(&ctx, FALSE, &err);
    }
    else if (!strcmp(cmd, "status"))     rc = run_status(&ctx);
    else if (!strcmp(cmd, "sessions"))   nema_sessions_print(&ctx);
    else if (!strcmp(cmd, "apps"))       rc = run_apps(&ctx);
    else if (!strcmp(cmd, "save-state")) rc = run_save_state(&ctx);
    else if (!strcmp(cmd, "restore")) {
        int n = nema_state_restore(&err);
        printf(_("Restored %d application(s)\n"), n);
    }
    else if (!strcmp(cmd, "start"))      rc = nema_session_start(&ctx, orig_argc, orig, &err);
    else if (!strcmp(cmd, "daemon"))     rc = nema_daemon_run(&ctx, &err);
    else {
        fprintf(stderr, _("nema-session: unknown command '%s'\n"), cmd);
        usage(oc);
        rc = NEMA_EXIT_USAGE;
    }

    if (!ok || (rc != NEMA_EXIT_OK && err)) {
        fprintf(stderr, "nema-session: %s\n", err ? err->message : _("failed"));
        rc = ok ? rc : nema_exit_code_for_error(err);
    }
out:
    if (err) g_clear_error(&err);
    if (have_ctx) nema_ctx_clear(&ctx);
    nema_dbus_shutdown();
    g_strfreev(orig);
    g_option_context_free(oc);
    return rc;
}
