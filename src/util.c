/* util.c - logging, safe process execution, small helpers */
#define _GNU_SOURCE
#include "nema.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <syslog.h>
#include <time.h>
#include <unistd.h>

NemaOptions nema_opts = { .timeout = -1 };

G_DEFINE_QUARK(nema-error, nema_error)

int nema_exit_code_for_error(const GError *e)
{
    if (!e) return NEMA_EXIT_OK;
    if (e->domain == NEMA_ERROR) {
        if (e->code == NEMA_ERROR_BLOCKED) return NEMA_EXIT_BLOCKED;
        if (e->code == NEMA_ERROR_DENIED)  return NEMA_EXIT_DENIED;
    }
    if (g_dbus_error_is_remote_error(e)) {
        char *r = g_dbus_error_get_remote_error(e);
        int denied = r && (g_str_has_suffix(r, "AccessDenied") ||
                           g_str_has_suffix(r, "InteractiveAuthorizationRequired"));
        g_free(r);
        if (denied) return NEMA_EXIT_DENIED;
    }
    return NEMA_EXIT_FAILED;
}

const char *nema_action_name(NemaAction a)
{
    switch (a) {
    case NEMA_ACT_LOGOUT:    return "logout";
    case NEMA_ACT_REBOOT:    return "reboot";
    case NEMA_ACT_SHUTDOWN:  return "shutdown";
    case NEMA_ACT_SUSPEND:   return "suspend";
    case NEMA_ACT_HIBERNATE: return "hibernate";
    case NEMA_ACT_LOCK:      return "lock";
    }
    return "?";
}

const char *nema_cap_name(NemaCap c)
{
    switch (c) {
    case NEMA_CAP_NO:        return "no";
    case NEMA_CAP_CHALLENGE: return "challenge";
    case NEMA_CAP_YES:       return "yes";
    default:                 return "unknown";
    }
}

/* ------------------------------------------------------------------ */
/* logging                                                              */
/* ------------------------------------------------------------------ */

static int g_level = NEMA_LOG_WARN;
static gboolean g_syslog;
static FILE *g_logf;

void nema_log_init(NemaLogLevel level, gboolean use_syslog, const char *file)
{
    g_level = level;
    g_syslog = use_syslog;
    if (use_syslog)
        openlog("nema-session", LOG_PID, LOG_USER);
    if (file && *file && !g_logf) {
        char *dir = g_path_get_dirname(file);
        g_mkdir_with_parents(dir, 0700);
        g_free(dir);
        g_logf = fopen(file, "a");
        if (g_logf) fchmod(fileno(g_logf), 0600);
    }
}

void nema_log(NemaLogLevel lvl, const char *fmt, ...)
{
    static const char *names[] = { "error", "warning", "info", "debug" };
    static const int prio[] = { LOG_ERR, LOG_WARNING, LOG_INFO, LOG_DEBUG };
    if ((int)lvl > g_level) return;

    va_list ap;
    va_start(ap, fmt);
    char *msg = g_strdup_vprintf(fmt, ap);
    va_end(ap);

    fprintf(stderr, "nema-session: %s: %s\n", names[lvl], msg);
    if (g_syslog) syslog(prio[lvl], "%s", msg);
    if (g_logf) {
        char ts[32];
        time_t t = time(NULL);
        struct tm tm;
        localtime_r(&t, &tm);
        strftime(ts, sizeof ts, "%Y-%m-%d %H:%M:%S", &tm);
        fprintf(g_logf, "%s [%s] %s\n", ts, names[lvl], msg);
        fflush(g_logf);
    }
    g_free(msg);
}

void nema_dry_print(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    char *msg = g_strdup_vprintf(fmt, ap);
    va_end(ap);
    printf("[dry-run] %s\n", msg);
    fflush(stdout);
    g_free(msg);
}

/* ------------------------------------------------------------------ */
/* running helper commands                                              */
/* ------------------------------------------------------------------ */

static int decode_status(int st)
{
    if (WIFEXITED(st)) return WEXITSTATUS(st);
    if (WIFSIGNALED(st)) return 128 + WTERMSIG(st);
    return -1;
}

static gboolean wait_ms(pid_t pid, int ms, int *st)
{
    for (int waited = 0;; waited += 20) {
        pid_t w = waitpid(pid, st, WNOHANG);
        if (w == pid) return TRUE;
        if (w < 0 && errno != EINTR) return TRUE;
        if (waited >= ms) return FALSE;
        poll(NULL, 0, 20);
    }
}

static void drain(int *fd, GString *buf)
{
    if (*fd < 0 || !buf) return;
    char tmp[4096];
    ssize_t n;
    while ((n = read(*fd, tmp, sizeof tmp)) > 0)
        g_string_append_len(buf, tmp, n);
    close(*fd);
    *fd = -1;
}

static void pump(int *fd, GString *buf)
{
    if (*fd < 0) return;
    char tmp[4096];
    ssize_t n = read(*fd, tmp, sizeof tmp);
    if (n > 0) g_string_append_len(buf, tmp, n);
    else if (n == 0) { close(*fd); *fd = -1; }
}

gboolean nema_run2(char **argv, int timeout_ms, char **out, char **errout, int *status, GError **err)
{
    int po[2] = { -1, -1 }, pe[2] = { -1, -1 };
    if (out) *out = NULL;
    if (errout) *errout = NULL;
    if ((out && pipe2(po, O_CLOEXEC | O_NONBLOCK) < 0) ||
        (errout && pipe2(pe, O_CLOEXEC | O_NONBLOCK) < 0)) {
        g_set_error(err, NEMA_ERROR, NEMA_ERROR_FAILED, "pipe: %s", g_strerror(errno));
        for (int i = 0; i < 2; i++) { if (po[i] >= 0) close(po[i]); if (pe[i] >= 0) close(pe[i]); }
        return FALSE;
    }
    pid_t pid = fork();
    if (pid < 0) {
        g_set_error(err, NEMA_ERROR, NEMA_ERROR_FAILED, "fork: %s", g_strerror(errno));
        for (int i = 0; i < 2; i++) { if (po[i] >= 0) close(po[i]); if (pe[i] >= 0) close(pe[i]); }
        return FALSE;
    }
    if (pid == 0) {
        setpgid(0, 0);
        int dn = open("/dev/null", O_RDWR);
        if (dn >= 0) {
            dup2(dn, STDIN_FILENO);
            dup2(out ? po[1] : dn, STDOUT_FILENO);
            dup2(errout ? pe[1] : dn, STDERR_FILENO);
        }
        execvp(argv[0], argv);
        _exit(127);
    }
    setpgid(pid, pid);
    if (po[1] >= 0) close(po[1]);
    if (pe[1] >= 0) close(pe[1]);

    GString *bo = out ? g_string_new(NULL) : NULL;
    GString *be = errout ? g_string_new(NULL) : NULL;
    gint64 deadline = timeout_ms > 0 ? g_get_monotonic_time() + (gint64)timeout_ms * 1000 : 0;
    int st = 0;
    gboolean exited = FALSE, timedout = FALSE;

    while (!exited) {
        struct pollfd p[2];
        int n = 0;
        if (po[0] >= 0) p[n++] = (struct pollfd){ po[0], POLLIN, 0 };
        if (pe[0] >= 0) p[n++] = (struct pollfd){ pe[0], POLLIN, 0 };
        if (n) {
            if (poll(p, n, 30) > 0) { pump(&po[0], bo); pump(&pe[0], be); }
        } else {
            poll(NULL, 0, 20);
        }
        pid_t w = waitpid(pid, &st, WNOHANG);
        if (w == pid || (w < 0 && errno != EINTR)) exited = TRUE;
        else if (deadline && g_get_monotonic_time() > deadline) { timedout = TRUE; break; }
    }

    if (timedout) {
        kill(-pid, SIGTERM);
        if (!wait_ms(pid, 500, &st)) {
            kill(-pid, SIGKILL);
            waitpid(pid, &st, 0);
        }
    }
    drain(&po[0], bo);
    drain(&pe[0], be);
    if (out) *out = g_string_free(bo, FALSE);
    if (errout) *errout = g_string_free(be, FALSE);

    if (timedout) {
        g_set_error(err, NEMA_ERROR, NEMA_ERROR_TIMEOUT, "'%s' timed out after %d ms", argv[0], timeout_ms);
        return FALSE;
    }
    int code = decode_status(st);
    if (status) *status = code;
    if (code == 127) {
        g_set_error(err, NEMA_ERROR, NEMA_ERROR_FAILED, "cannot execute '%s'", argv[0]);
        return FALSE;
    }
    return TRUE;
}

gboolean nema_run(char **argv, int timeout_ms, char **out, int *status, GError **err)
{
    return nema_run2(argv, timeout_ms, out, NULL, status, err);
}

gboolean nema_run_ok(char **argv, int timeout_ms, GError **err)
{
    int st = -1;
    if (!nema_run(argv, timeout_ms, NULL, &st, err)) return FALSE;
    if (st != 0) {
        g_set_error(err, NEMA_ERROR, NEMA_ERROR_FAILED, "'%s' exited with status %d", argv[0], st);
        return FALSE;
    }
    return TRUE;
}

gboolean nema_run_effect(char **argv, int timeout_ms, GError **err)
{
    if (nema_opts.dry_run) {
        char *s = g_strjoinv(" ", argv);
        nema_dry_print("run: %s", s);
        g_free(s);
        return TRUE;
    }
    LOG_D("running %s", argv[0]);
    return nema_run_ok(argv, timeout_ms, err);
}

gboolean nema_spawn_detached(char **argv, int early_ms, GError **err)
{
    if (nema_opts.dry_run) {
        char *s = g_strjoinv(" ", argv);
        nema_dry_print("start: %s", s);
        g_free(s);
        return TRUE;
    }
    pid_t pid = fork();
    if (pid < 0) {
        g_set_error(err, NEMA_ERROR, NEMA_ERROR_FAILED, "fork: %s", g_strerror(errno));
        return FALSE;
    }
    if (pid == 0) {
        setsid();
        int dn = open("/dev/null", O_RDWR);
        if (dn >= 0) {
            dup2(dn, STDIN_FILENO);
            dup2(dn, STDOUT_FILENO);
            dup2(dn, STDERR_FILENO);
        }
        execvp(argv[0], argv);
        _exit(127);
    }
    int st;
    if (wait_ms(pid, early_ms, &st)) {
        int code = decode_status(st);
        if (code != 0) {
            g_set_error(err, NEMA_ERROR, NEMA_ERROR_FAILED, "'%s' failed to start (status %d)", argv[0], code);
            return FALSE;
        }
    }
    return TRUE;   /* still running (or finished cleanly) */
}

void nema_reap_children(void)
{
    while (waitpid(-1, NULL, WNOHANG) > 0) { }
}

/* ------------------------------------------------------------------ */
/* misc                                                                 */
/* ------------------------------------------------------------------ */

gboolean nema_confirm(const char *prompt)
{
    if (nema_opts.yes) return TRUE;
    if (!isatty(STDIN_FILENO)) return FALSE;
    fprintf(stderr, "%s ", prompt);
    fflush(stderr);
    char line[64];
    if (!fgets(line, sizeof line, stdin)) return FALSE;
    g_strstrip(line);
    return strcasecmp(line, "yes") == 0 || strcasecmp(line, "y") == 0 ||
           strcmp(line, _("yes")) == 0;
}

gboolean nema_program_exists(const char *name)
{
    char *p = g_find_program_in_path(name);
    gboolean ok = p != NULL;
    g_free(p);
    return ok;
}

char *nema_read_file(const char *path, gsize max, gsize *len)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return NULL;
    GString *s = g_string_new(NULL);
    char tmp[4096];
    ssize_t n;
    while (s->len < max && (n = read(fd, tmp, sizeof tmp)) > 0)
        g_string_append_len(s, tmp, n);
    close(fd);
    if (len) *len = s->len;
    return g_string_free(s, FALSE);
}

gboolean nema_proc_running(const char *comm)
{
    DIR *d = opendir("/proc");
    if (!d) return FALSE;
    struct dirent *e;
    gboolean found = FALSE;
    while (!found && (e = readdir(d))) {
        if (e->d_name[0] < '0' || e->d_name[0] > '9') continue;
        char path[320];
        struct stat st;
        snprintf(path, sizeof path, "/proc/%s", e->d_name);
        if (stat(path, &st) != 0 || st.st_uid != getuid()) continue;
        snprintf(path, sizeof path, "/proc/%s/comm", e->d_name);
        char *c = nema_read_file(path, 64, NULL);
        if (c) {
            g_strchomp(c);
            found = strcmp(c, comm) == 0;
            g_free(c);
        }
    }
    closedir(d);
    return found;
}

char *nema_self_path(void)
{
    char *p = g_file_read_link("/proc/self/exe", NULL);
    return p ? p : g_strdup("nema-session");
}

gboolean nema_parse_duration(const char *s, guint *secs)
{
    if (!s || !*s) return FALSE;
    guint64 total = 0;
    const char *p = s;
    gboolean any_unit = FALSE;
    while (*p) {
        if (!g_ascii_isdigit(*p)) return FALSE;
        char *end = NULL;
        guint64 v = g_ascii_strtoull(p, &end, 10);
        if (end == p || v > 3000000) return FALSE;
        guint64 mult = 1;
        if (*end == 'h') { mult = 3600; end++; any_unit = TRUE; }
        else if (*end == 'm') { mult = 60; end++; any_unit = TRUE; }
        else if (*end == 's') { mult = 1; end++; any_unit = TRUE; }
        else if (*end != '\0' || any_unit) return FALSE;   /* bare number only when alone */
        total += v * mult;
        p = end;
    }
    if (total == 0 || total > 30 * 24 * 3600) return FALSE;
    *secs = (guint)total;
    return TRUE;
}
