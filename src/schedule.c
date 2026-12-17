/* schedule.c - run an action later (`shutdown --in 10m`), cancel it */
#define _GNU_SOURCE
#include "schedule.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

char *nema_schedule_path(void)
{
    return g_build_filename(g_get_user_runtime_dir(), "nema-session", "scheduled", NULL);
}

char *nema_format_duration(guint s)
{
    guint h = s / 3600, m = (s % 3600) / 60, sec = s % 60;
    GString *o = g_string_new(NULL);
    if (h) g_string_append_printf(o, "%uh ", h);
    if (m) g_string_append_printf(o, "%um ", m);
    if (sec || (!h && !m)) g_string_append_printf(o, "%us", sec);
    return g_strchomp(g_string_free(o, FALSE));
}

typedef struct { pid_t pid; gint64 deadline; char *action; } Sched;

static gboolean read_sched(Sched *s)
{
    char *path = nema_schedule_path();
    char *txt = NULL;
    gboolean ok = FALSE;
    if (g_file_get_contents(path, &txt, NULL, NULL)) {
        char **l = g_strsplit(txt, "\n", -1);
        if (l[0] && l[1] && l[2]) {
            s->pid = (pid_t)atoi(l[0]);
            s->deadline = g_ascii_strtoll(l[1], NULL, 10);
            s->action = g_strdup(l[2]);
            ok = s->pid > 1;
        }
        g_strfreev(l);
    }
    g_free(txt);
    g_free(path);
    if (ok) {                       /* the process must still exist and be ours */
        char p[64];
        snprintf(p, sizeof p, "/proc/%d/comm", (int)s->pid);
        char *comm = nema_read_file(p, 64, NULL);
        ok = comm && g_str_has_prefix(comm, "nema-session");
        g_free(comm);
        if (!ok) g_free(s->action);
    }
    return ok;
}

char *nema_schedule_describe(void)
{
    Sched s;
    if (!read_sched(&s)) return NULL;
    gint64 left = s.deadline - g_get_real_time() / G_USEC_PER_SEC;
    char *d = nema_format_duration(left > 0 ? (guint)left : 0);
    char *r = g_strdup_printf("%s in %s", s.action, d);
    g_free(d);
    g_free(s.action);
    return r;
}

gboolean nema_schedule_cancel(void)
{
    Sched s;
    gboolean had = FALSE;
    if (read_sched(&s)) {
        kill(s.pid, SIGTERM);
        g_free(s.action);
        had = TRUE;
    }
    char *path = nema_schedule_path();
    if (unlink(path) == 0) had = TRUE;
    g_free(path);
    return had;
}

static void notify(const char *action, guint left)
{
    if (!nema_program_exists("notify-send")) return;
    char *d = nema_format_duration(left);
    char *msg = g_strdup_printf("%s in %s (nema-session cancel)", action, d);
    char *argv[] = { "notify-send", "-u", "critical", "Nema Session", msg, NULL };
    nema_run(argv, 3000, NULL, NULL, NULL);
    g_free(d);
    g_free(msg);
}

static void child_loop(const char *action, guint secs, char **cargv, const char *self)
{
    setsid();
    signal(SIGHUP, SIG_IGN);
    char *logp = g_build_filename(g_get_user_state_dir(), "nema-session", "scheduled.log", NULL);
    char *dir = g_path_get_dirname(logp);
    g_mkdir_with_parents(dir, 0700);
    g_free(dir);
    int lf = open(logp, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600);
    int dn = open("/dev/null", O_RDONLY);
    if (dn >= 0) dup2(dn, STDIN_FILENO);
    if (lf >= 0) { dup2(lf, STDOUT_FILENO); dup2(lf, STDERR_FILENO); }
    g_free(logp);

    gint64 deadline = g_get_real_time() / G_USEC_PER_SEC + secs;
    char *path = nema_schedule_path();
    dir = g_path_get_dirname(path);
    g_mkdir_with_parents(dir, 0700);
    g_free(dir);
    char *content = g_strdup_printf("%d\n%" G_GINT64_FORMAT "\n%s\n", (int)getpid(), deadline, action);
    g_file_set_contents(path, content, -1, NULL);
    g_free(content);

    gboolean n60 = FALSE, n10 = FALSE;
    for (;;) {
        char *txt = NULL;
        gboolean mine = g_file_get_contents(path, &txt, NULL, NULL) &&
                        atoi(txt) == (int)getpid();
        g_free(txt);
        if (!mine) _exit(0);                              /* cancelled or replaced */
        gint64 left = deadline - g_get_real_time() / G_USEC_PER_SEC;
        if (left <= 0) break;
        if (left <= 60 && !n60 && secs > 60) { n60 = TRUE; notify(action, (guint)left); }
        if (left <= 10 && !n10 && secs > 10) { n10 = TRUE; notify(action, (guint)left); }
        g_usleep(300 * 1000);
    }
    unlink(path);
    g_free(path);
    printf("nema-session: running scheduled %s\n", action);
    fflush(stdout);
    execv(self, cargv);
    fprintf(stderr, "nema-session: cannot run %s: %s\n", self, g_strerror(errno));
    _exit(1);
}

int nema_schedule_start(const char *cmd, guint secs, int argc, char **argv, GError **err)
{
    char *self = nema_self_path();
    GPtrArray *a = g_ptr_array_new();
    g_ptr_array_add(a, self);
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--in") || !strcmp(argv[i], "-i")) { i++; continue; }
        if (g_str_has_prefix(argv[i], "--in=")) continue;
        g_ptr_array_add(a, argv[i]);
    }
    g_ptr_array_add(a, NULL);

    char *d = nema_format_duration(secs);
    if (nema_opts.dry_run) {
        nema_dry_print("schedule '%s' in %s", cmd, d);
        g_free(d); g_ptr_array_free(a, TRUE); g_free(self);
        return NEMA_EXIT_OK;
    }
    if (nema_schedule_cancel())
        fprintf(stderr, _("The previously scheduled action was replaced.\n"));

    fflush(NULL);
    pid_t pid = fork();
    if (pid < 0) {
        g_set_error(err, NEMA_ERROR, NEMA_ERROR_FAILED, "fork: %s", g_strerror(errno));
        g_free(d); g_ptr_array_free(a, TRUE); g_free(self);
        return NEMA_EXIT_FAILED;
    }
    if (pid == 0)
        child_loop(cmd, secs, (char **)a->pdata, self);   /* never returns */

    /* parent: wait until the child registered itself */
    gboolean up = FALSE;
    char *path = nema_schedule_path();
    for (int i = 0; i < 30 && !up; i++) {
        char *txt = NULL;
        up = g_file_get_contents(path, &txt, NULL, NULL) && atoi(txt) == (int)pid;
        g_free(txt);
        if (!up) g_usleep(100 * 1000);
    }
    g_free(path);
    if (!up) {
        g_set_error(err, NEMA_ERROR, NEMA_ERROR_FAILED, _("could not start the timer process"));
        g_free(d); g_ptr_array_free(a, TRUE); g_free(self);
        return NEMA_EXIT_FAILED;
    }
    printf(_("%s scheduled in %s. Cancel with: nema-session cancel\n"), cmd, d);
    g_free(d);
    g_ptr_array_free(a, TRUE);
    g_free(self);
    return NEMA_EXIT_OK;
}
