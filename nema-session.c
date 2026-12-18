/*
 * Nema Session - generic, standalone Linux session manager.
 *
 * Not tied to Nema Desktop, IceWM or any other desktop environment.
 * Uses standard Linux interfaces:
 *   - systemd-logind (via D-Bus)   : power + session operations
 *   - D-Bus                        : talking to desktop session services
 *   - Desktop Integration layer    : detects the running environment and
 *                                    uses its native interface when present,
 *                                    otherwise falls back to logind.
 *
 * Build:
 *   gcc -Wall -Wextra -O2 nema-session.c -o nema-session \
 *       $(pkg-config --cflags --libs libsystemd)
 */

#define _GNU_SOURCE
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <systemd/sd-bus.h>
#include <systemd/sd-login.h>

/* ------------------------------------------------------------------ */
/* Options                                                             */
/* ------------------------------------------------------------------ */

static struct {
    int no_native;    /* skip desktop-native interfaces, use logind only   */
    int close_apps;   /* ask GUI apps to terminate before the action       */
    int force;        /* SIGKILL apps that ignore SIGTERM                  */
    int timeout;      /* seconds to wait for apps to exit                  */
} opt = { 0, 0, 0, 10 };

/* ------------------------------------------------------------------ */
/* Desktop Integration: detection                                      */
/* ------------------------------------------------------------------ */

typedef enum {
    DE_UNKNOWN = 0, DE_GNOME, DE_KDE, DE_XFCE, DE_CINNAMON, DE_MATE,
    DE_LXQT, DE_BUDGIE, DE_ICEWM, DE_OPENBOX, DE_I3, DE_SWAY, DE_NEMA
} Desktop;

static const char *de_name(Desktop d)
{
    switch (d) {
    case DE_GNOME:    return "GNOME";
    case DE_KDE:      return "KDE Plasma";
    case DE_XFCE:     return "XFCE";
    case DE_CINNAMON: return "Cinnamon";
    case DE_MATE:     return "MATE";
    case DE_LXQT:     return "LXQt";
    case DE_BUDGIE:   return "Budgie";
    case DE_ICEWM:    return "IceWM";
    case DE_OPENBOX:  return "Openbox";
    case DE_I3:       return "i3";
    case DE_SWAY:     return "Sway";
    case DE_NEMA:     return "Nema Desktop";
    default:          return "Unknown (generic)";
    }
}

static const struct { const char *tok; Desktop de; } DE_MAP[] = {
    { "GNOME", DE_GNOME },       { "GNOME-Classic", DE_GNOME },
    { "KDE", DE_KDE },           { "Plasma", DE_KDE },
    { "X-Cinnamon", DE_CINNAMON }, { "Cinnamon", DE_CINNAMON },
    { "MATE", DE_MATE },         { "XFCE", DE_XFCE },
    { "LXQt", DE_LXQT },         { "Budgie", DE_BUDGIE },
    { "IceWM", DE_ICEWM },       { "icewm-session", DE_ICEWM },
    { "Openbox", DE_OPENBOX },   { "i3", DE_I3 },
    { "sway", DE_SWAY },         { "Nema", DE_NEMA },
    { "Nema-Desktop", DE_NEMA }, { "NemaDesktop", DE_NEMA },
};

/* Match a colon-separated list such as "Budgie:GNOME" or "ubuntu:GNOME".
 * The first recognised token wins (Budgie before GNOME). */
static Desktop match_list(const char *s)
{
    if (!s || !*s) return DE_UNKNOWN;
    char *copy = strdup(s), *save = NULL;
    if (!copy) return DE_UNKNOWN;
    for (char *t = strtok_r(copy, ":", &save); t; t = strtok_r(NULL, ":", &save)) {
        for (size_t i = 0; i < sizeof DE_MAP / sizeof DE_MAP[0]; i++) {
            if (strcasecmp(t, DE_MAP[i].tok) == 0) {
                Desktop d = DE_MAP[i].de;
                free(copy);
                return d;
            }
        }
    }
    free(copy);
    return DE_UNKNOWN;
}

static int proc_running(const char *name)
{
    DIR *d = opendir("/proc");
    if (!d) return 0;
    struct dirent *e;
    int found = 0;
    while (!found && (e = readdir(d))) {
        if (!isdigit((unsigned char)e->d_name[0])) continue;
        char path[64], comm[64];
        struct stat st;
        snprintf(path, sizeof path, "/proc/%s", e->d_name);
        if (stat(path, &st) != 0 || st.st_uid != getuid()) continue;
        snprintf(path, sizeof path, "/proc/%s/comm", e->d_name);
        FILE *f = fopen(path, "r");
        if (!f) continue;
        if (fgets(comm, sizeof comm, f)) {
            comm[strcspn(comm, "\n")] = 0;
            if (strcmp(comm, name) == 0) found = 1;
        }
        fclose(f);
    }
    closedir(d);
    return found;
}

static Desktop detect_desktop(void)
{
    static const char *vars[] = { "XDG_CURRENT_DESKTOP", "XDG_SESSION_DESKTOP",
                                  "DESKTOP_SESSION", NULL };
    for (int i = 0; vars[i]; i++) {
        Desktop d = match_list(getenv(vars[i]));
        if (d != DE_UNKNOWN) return d;
    }
    if (getenv("SWAYSOCK")) return DE_SWAY;
    if (getenv("I3SOCK"))   return DE_I3;
    if (proc_running("sway"))    return DE_SWAY;
    if (proc_running("i3"))      return DE_I3;
    if (proc_running("openbox")) return DE_OPENBOX;
    if (proc_running("icewm"))   return DE_ICEWM;
    return DE_UNKNOWN;
}

/* ------------------------------------------------------------------ */
/* Helpers: processes and D-Bus                                        */
/* ------------------------------------------------------------------ */

/* Run a command. wait=1: wait for completion. wait=0: start it and only
 * check that it did not fail immediately (for lockers that stay alive). */
static int run_cmd(char *const argv[], int wait)
{
    pid_t p = fork();
    if (p < 0) return -1;
    if (p == 0) {
        int dn = open("/dev/null", O_RDWR);
        if (dn >= 0) {
            dup2(dn, 1);
            dup2(dn, 2);
            if (dn > 2) close(dn);
        }
        execvp(argv[0], argv);
        _exit(127);
    }
    int st;
    if (wait) {
        if (waitpid(p, &st, 0) < 0) return -1;
    } else {
        struct timespec ts = { 0, 300 * 1000 * 1000 };
        nanosleep(&ts, NULL);
        pid_t r = waitpid(p, &st, WNOHANG);
        if (r == 0) return 0;               /* still running: success */
        if (r < 0) return -1;
    }
    return (WIFEXITED(st) && WEXITSTATUS(st) == 0) ? 0 : -1;
}

static sd_bus *g_user, *g_sys;

static sd_bus *user_bus(void)
{
    if (!g_user) {
        sd_bus *b = NULL;
        if (sd_bus_open_user(&b) < 0) return NULL;
        g_user = b;
    }
    return g_user;
}

static sd_bus *system_bus(void)
{
    if (!g_sys) {
        sd_bus *b = NULL;
        if (sd_bus_open_system(&b) < 0) return NULL;
        g_sys = b;
    }
    return g_sys;
}

/* Session-bus call with no arguments. */
static int ucall(const char *dest, const char *path, const char *iface,
                 const char *member)
{
    sd_bus *b = user_bus();
    if (!b) return -1;
    sd_bus_error e = SD_BUS_ERROR_NULL;
    int r = sd_bus_call_method(b, dest, path, iface, member, &e, NULL, NULL);
    sd_bus_error_free(&e);
    return r < 0 ? -1 : 0;
}

/* Session-bus call with one string argument. */
static int ucall_s(const char *dest, const char *path, const char *iface,
                   const char *member, const char *arg)
{
    sd_bus *b = user_bus();
    if (!b) return -1;
    sd_bus_error e = SD_BUS_ERROR_NULL;
    int r = sd_bus_call_method(b, dest, path, iface, member, &e, NULL, "s", arg);
    sd_bus_error_free(&e);
    return r < 0 ? -1 : 0;
}

/* ------------------------------------------------------------------ */
/* systemd-logind layer                                                */
/* ------------------------------------------------------------------ */

#define LOGIND_DEST  "org.freedesktop.login1"
#define LOGIND_PATH  "/org/freedesktop/login1"
#define LOGIND_MGR   "org.freedesktop.login1.Manager"

static int get_session_id(char **out)
{
    char *s = NULL;
    if (sd_pid_get_session(0, &s) >= 0 && s) { *out = s; return 0; }
    const char *env = getenv("XDG_SESSION_ID");
    if (env && *env && (*out = strdup(env))) return 0;
    return -1;
}

static int logind_power(const char *method)
{
    sd_bus *b = system_bus();
    if (!b) { fprintf(stderr, "nema-session: cannot reach the system bus\n"); return -1; }
    sd_bus_error e = SD_BUS_ERROR_NULL;
    /* interactive=true lets polkit ask for authorisation if needed */
    int r = sd_bus_call_method(b, LOGIND_DEST, LOGIND_PATH, LOGIND_MGR,
                               method, &e, NULL, "b", 1);
    if (r < 0)
        fprintf(stderr, "nema-session: %s failed: %s\n", method,
                e.message ? e.message : strerror(-r));
    sd_bus_error_free(&e);
    return r < 0 ? -1 : 0;
}

static int logind_session_call(const char *method)
{
    char *sid = NULL;
    if (get_session_id(&sid) < 0) {
        fprintf(stderr, "nema-session: no logind session found\n");
        return -1;
    }
    sd_bus *b = system_bus();
    if (!b) { free(sid); return -1; }
    sd_bus_error e = SD_BUS_ERROR_NULL;
    int r = sd_bus_call_method(b, LOGIND_DEST, LOGIND_PATH, LOGIND_MGR,
                               method, &e, NULL, "s", sid);
    if (r < 0)
        fprintf(stderr, "nema-session: %s failed: %s\n", method,
                e.message ? e.message : strerror(-r));
    sd_bus_error_free(&e);
    free(sid);
    return r < 0 ? -1 : 0;
}

/* Returns "yes", "challenge", "no", "na" ... (caller frees). */
static char *logind_can(const char *method)
{
    sd_bus *b = system_bus();
    if (!b) return NULL;
    sd_bus_error e = SD_BUS_ERROR_NULL;
    sd_bus_message *m = NULL;
    const char *s = NULL;
    char *res = NULL;
    if (sd_bus_call_method(b, LOGIND_DEST, LOGIND_PATH, LOGIND_MGR,
                           method, &e, &m, NULL) >= 0 &&
        sd_bus_message_read(m, "s", &s) >= 0 && s)
        res = strdup(s);
    sd_bus_error_free(&e);
    sd_bus_message_unref(m);
    return res;
}

/* Print inhibitors that block the given operation. Returns their count. */
static int show_inhibitors(const char *what_match)
{
    sd_bus *b = system_bus();
    if (!b) return 0;
    sd_bus_error e = SD_BUS_ERROR_NULL;
    sd_bus_message *m = NULL;
    int count = 0;

    if (sd_bus_call_method(b, LOGIND_DEST, LOGIND_PATH, LOGIND_MGR,
                           "ListInhibitors", &e, &m, NULL) < 0)
        goto out;
    if (sd_bus_message_enter_container(m, 'a', "(ssssuu)") < 0)
        goto out;

    const char *what, *who, *why, *mode;
    uint32_t uid, pid;
    while (sd_bus_message_read(m, "(ssssuu)", &what, &who, &why, &mode,
                               &uid, &pid) > 0) {
        if (strcmp(mode, "block") == 0 && strstr(what, what_match)) {
            fprintf(stderr, "nema-session: blocked by \"%s\" (pid %u): %s\n",
                    who, pid, why);
            count++;
        }
    }
out:
    sd_bus_error_free(&e);
    sd_bus_message_unref(m);
    return count;
}

/* ------------------------------------------------------------------ */
/* Handling open applications before exit                              */
/* ------------------------------------------------------------------ */

static int is_protected(const char *comm)
{
    static const char *p[] = {
        "systemd", "(sd-pam)", "dbus-daemon", "dbus-broker", "dbus-broker-lau",
        "pipewire", "pipewire-pulse", "wireplumber", "pulseaudio",
        "Xorg", "Xwayland", "sway", "i3", "openbox", "icewm", "icewm-session",
        "gnome-shell", "gnome-session-b", "kwin_x11", "kwin_wayland",
        "plasmashell", "startplasma-x11", "startplasma-way", "xfwm4",
        "xfce4-session", "muffin", "marco", "mutter", "budgie-wm", "labwc",
        "nema-session", NULL
    };
    for (int i = 0; p[i]; i++)
        if (strcmp(comm, p[i]) == 0) return 1;
    return 0;
}

/* A process belongs to our graphical session if it was started with the same
 * DISPLAY / WAYLAND_DISPLAY (works even for apps launched by systemd --user). */
static int uses_our_display(pid_t pid)
{
    const char *d = getenv("DISPLAY"), *w = getenv("WAYLAND_DISPLAY");
    if (!d && !w) return 0;

    char path[64];
    snprintf(path, sizeof path, "/proc/%d/environ", pid);
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    char *buf = malloc(65536);
    if (!buf) { fclose(f); return 0; }
    size_t n = fread(buf, 1, 65535, f);
    fclose(f);
    buf[n] = 0;

    int match = 0;
    for (size_t i = 0; i < n && !match;) {
        char *e = buf + i;
        size_t l = strnlen(e, n - i);
        if (d && strncmp(e, "DISPLAY=", 8) == 0 && strcmp(e + 8, d) == 0)
            match = 1;
        if (w && strncmp(e, "WAYLAND_DISPLAY=", 16) == 0 && strcmp(e + 16, w) == 0)
            match = 1;
        i += l + 1;
    }
    free(buf);
    return match;
}

static int collect_apps(pid_t *pids, int max)
{
    DIR *d = opendir("/proc");
    if (!d) return 0;
    struct dirent *e;
    int n = 0;
    while (n < max && (e = readdir(d))) {
        if (!isdigit((unsigned char)e->d_name[0])) continue;
        pid_t pid = (pid_t)atoi(e->d_name);
        if (pid <= 1 || pid == getpid() || pid == getppid()) continue;

        char path[64], comm[64];
        struct stat st;
        snprintf(path, sizeof path, "/proc/%d", pid);
        if (stat(path, &st) != 0 || st.st_uid != getuid()) continue;

        snprintf(path, sizeof path, "/proc/%d/comm", pid);
        FILE *f = fopen(path, "r");
        if (!f) continue;
        comm[0] = 0;
        if (!fgets(comm, sizeof comm, f)) { fclose(f); continue; }
        fclose(f);
        comm[strcspn(comm, "\n")] = 0;

        if (is_protected(comm) || !uses_our_display(pid)) continue;
        pids[n++] = pid;
    }
    closedir(d);
    return n;
}

static int count_alive(const pid_t *pids, int n)
{
    int alive = 0;
    for (int i = 0; i < n; i++)
        if (pids[i] > 0 && kill(pids[i], 0) == 0) alive++;
        else pids[i] = 0;
    return alive;
}

static void close_apps(void)
{
    pid_t pids[4096];
    int n = collect_apps(pids, 4096);
    if (n == 0) return;

    fprintf(stderr, "nema-session: asking %d application(s) to close...\n", n);
    for (int i = 0; i < n; i++) kill(pids[i], SIGTERM);

    struct timespec ts = { 0, 200 * 1000 * 1000 };
    int waited_ms = 0, alive = n;
    while (waited_ms < opt.timeout * 1000) {
        alive = count_alive(pids, n);
        if (alive == 0) return;
        nanosleep(&ts, NULL);
        waited_ms += 200;
    }
    alive = count_alive(pids, n);
    if (alive == 0) return;

    if (opt.force) {
        fprintf(stderr, "nema-session: force-killing %d application(s)\n", alive);
        for (int i = 0; i < n; i++)
            if (pids[i] > 0) kill(pids[i], SIGKILL);
    } else {
        fprintf(stderr, "nema-session: %d application(s) still running "
                        "(use --force to kill them)\n", alive);
    }
}

/* ------------------------------------------------------------------ */
/* Desktop Integration: native logout / lock                           */
/* ------------------------------------------------------------------ */

/* Used by GNOME, Cinnamon, MATE, Budgie and any compatible session manager.
 * mode 1 = logout without confirmation prompt. */
static int gnome_style_logout(void)
{
    sd_bus *b = user_bus();
    if (!b) return -1;
    sd_bus_error e = SD_BUS_ERROR_NULL;
    int r = sd_bus_call_method(b, "org.gnome.SessionManager",
                               "/org/gnome/SessionManager",
                               "org.gnome.SessionManager", "Logout",
                               &e, NULL, "u", 1u);
    sd_bus_error_free(&e);
    return r < 0 ? -1 : 0;
}

static int kde_logout(void)
{
    if (ucall("org.kde.Shutdown", "/Shutdown", "org.kde.Shutdown", "logout") == 0)
        return 0;
    sd_bus *b = user_bus();
    if (!b) return -1;
    sd_bus_error e = SD_BUS_ERROR_NULL;
    int r = sd_bus_call_method(b, "org.kde.ksmserver", "/KSMServer",
                               "org.kde.KSMServerInterface", "logout",
                               &e, NULL, "iii", 0, 0, 1);
    sd_bus_error_free(&e);
    return r < 0 ? -1 : 0;
}

static int native_logout(Desktop de)
{
    switch (de) {
    case DE_GNOME: case DE_CINNAMON: case DE_MATE: case DE_BUDGIE:
        return gnome_style_logout();
    case DE_KDE:
        return kde_logout();
    case DE_XFCE:
        return run_cmd((char *[]){ "xfce4-session-logout", "--logout", "--fast", NULL }, 1);
    case DE_LXQT:
        return run_cmd((char *[]){ "lxqt-leave", "--logout", NULL }, 1);
    case DE_ICEWM:
        return run_cmd((char *[]){ "icesh", "logout", NULL }, 1);
    case DE_OPENBOX:
        return run_cmd((char *[]){ "openbox", "--exit", NULL }, 1);
    case DE_I3:
        return run_cmd((char *[]){ "i3-msg", "exit", NULL }, 1);
    case DE_SWAY:
        return run_cmd((char *[]){ "swaymsg", "exit", NULL }, 1);
    case DE_NEMA:
    default:
        /* Unknown / Nema Desktop: try the widely used standard interface. */
        return gnome_style_logout();
    }
}

static int do_logout(Desktop de)
{
    if (!opt.no_native && native_logout(de) == 0)
        return 0;

    /* Generic path: close the user's apps, then ask logind to end the session */
    close_apps();
    return logind_session_call("TerminateSession");
}

static int native_lock(Desktop de)
{
    switch (de) {
    case DE_CINNAMON:
        if (ucall_s("org.cinnamon.ScreenSaver", "/org/cinnamon/ScreenSaver",
                    "org.cinnamon.ScreenSaver", "Lock", "") == 0) return 0;
        break;
    case DE_MATE:
        if (ucall("org.mate.ScreenSaver", "/org/mate/ScreenSaver",
                  "org.mate.ScreenSaver", "Lock") == 0) return 0;
        break;
    case DE_GNOME: case DE_BUDGIE:
        if (ucall("org.gnome.ScreenSaver", "/org/gnome/ScreenSaver",
                  "org.gnome.ScreenSaver", "Lock") == 0) return 0;
        break;
    case DE_XFCE:
        if (run_cmd((char *[]){ "xflock4", NULL }, 0) == 0) return 0;
        break;
    case DE_LXQT:
        if (run_cmd((char *[]){ "lxqt-leave", "--lockscreen", NULL }, 1) == 0) return 0;
        break;
    case DE_SWAY:
        if (run_cmd((char *[]){ "swaylock", "-f", NULL }, 0) == 0) return 0;
        break;
    case DE_I3:
        if (run_cmd((char *[]){ "i3lock", NULL }, 0) == 0) return 0;
        break;
    default:
        break;
    }

    /* Standard freedesktop screensaver interface (KDE and others) */
    if (ucall("org.freedesktop.ScreenSaver", "/org/freedesktop/ScreenSaver",
              "org.freedesktop.ScreenSaver", "Lock") == 0) return 0;
    if (run_cmd((char *[]){ "xdg-screensaver", "lock", NULL }, 1) == 0) return 0;
    if (run_cmd((char *[]){ "xscreensaver-command", "-lock", NULL }, 1) == 0) return 0;
    return -1;
}

static int do_lock(Desktop de)
{
    if (!opt.no_native && native_lock(de) == 0)
        return 0;
    /* logind emits the Lock signal; the desktop's locker reacts to it */
    return logind_session_call("LockSession");
}

/* ------------------------------------------------------------------ */
/* Power Manager                                                       */
/* ------------------------------------------------------------------ */

static int do_power(const char *method, const char *inhibit_what)
{
    if (show_inhibitors(inhibit_what) > 0)
        fprintf(stderr, "nema-session: continuing; logind may still refuse "
                        "or ask for authorisation.\n");
    if (opt.close_apps)
        close_apps();
    return logind_power(method);
}

/* ------------------------------------------------------------------ */
/* Status / CLI                                                        */
/* ------------------------------------------------------------------ */

static void print_can(const char *label, const char *method)
{
    char *s = logind_can(method);
    printf("  %-10s : %s\n", label, s ? s : "unknown");
    free(s);
}

static int do_status(Desktop de)
{
    char *sid = NULL;
    get_session_id(&sid);
    char *type = NULL;
    if (sid) sd_session_get_type(sid, &type);

    printf("Nema Session\n");
    printf("  Desktop    : %s\n", de_name(de));
    printf("  Session ID : %s\n", sid ? sid : "none");
    printf("  Type       : %s\n", type ? type : "unknown");
    print_can("Shutdown", "CanPowerOff");
    print_can("Reboot",   "CanReboot");
    print_can("Suspend",  "CanSuspend");
    print_can("Hibernate", "CanHibernate");
    free(sid);
    free(type);
    return 0;
}

static void usage(const char *prog)
{
    printf("Nema Session - generic Linux session manager\n\n"
           "Usage: %s [options] <command>\n\n"
           "Commands:\n"
           "  logout       end the user session\n"
           "  reboot       restart the machine\n"
           "  shutdown     power off the machine\n"
           "  suspend      suspend to RAM\n"
           "  hibernate    suspend to disk\n"
           "  lock         lock the screen\n"
           "  status       show detected desktop, session and capabilities\n"
           "  detect       print the detected desktop environment\n\n"
           "Options:\n"
           "  --close-apps   ask GUI applications to close first (SIGTERM)\n"
           "  --force        with --close-apps/logout: SIGKILL stubborn apps\n"
           "  --timeout N    seconds to wait for apps (default 10)\n"
           "  --no-native    skip desktop-specific interfaces, use logind only\n"
           "  -h, --help     show this help\n", prog);
}

int main(int argc, char **argv)
{
    const char *cmd = NULL;

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-h") || !strcmp(argv[i], "--help")) {
            usage(argv[0]);
            return 0;
        } else if (!strcmp(argv[i], "--close-apps")) {
            opt.close_apps = 1;
        } else if (!strcmp(argv[i], "--force")) {
            opt.force = 1;
        } else if (!strcmp(argv[i], "--no-native")) {
            opt.no_native = 1;
        } else if (!strcmp(argv[i], "--timeout") && i + 1 < argc) {
            opt.timeout = atoi(argv[++i]);
            if (opt.timeout < 0) opt.timeout = 0;
        } else if (argv[i][0] != '-' && !cmd) {
            cmd = argv[i];
        } else {
            fprintf(stderr, "nema-session: unknown option '%s'\n", argv[i]);
            usage(argv[0]);
            return 2;
        }
    }

    if (!cmd) { usage(argv[0]); return 2; }

    Desktop de = detect_desktop();
    int rc;

    if      (!strcmp(cmd, "logout"))                         rc = do_logout(de);
    else if (!strcmp(cmd, "reboot"))                         rc = do_power("Reboot", "shutdown");
    else if (!strcmp(cmd, "shutdown") || !strcmp(cmd, "poweroff"))
                                                             rc = do_power("PowerOff", "shutdown");
    else if (!strcmp(cmd, "suspend"))                        rc = do_power("Suspend", "sleep");
    else if (!strcmp(cmd, "hibernate"))                      rc = do_power("Hibernate", "sleep");
    else if (!strcmp(cmd, "lock"))                           rc = do_lock(de);
    else if (!strcmp(cmd, "status"))                         rc = do_status(de);
    else if (!strcmp(cmd, "detect")) { puts(de_name(de));    rc = 0; }
    else {
        fprintf(stderr, "nema-session: unknown command '%s'\n", cmd);
        usage(argv[0]);
        rc = 2;
    }

    if (g_user) sd_bus_unref(g_user);
    if (g_sys)  sd_bus_unref(g_sys);
    return rc == 0 ? 0 : 1;
}
