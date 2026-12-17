# Nema Session

مدير جلسات Linux عام ومستقل بلغة C. لا يعتمد على GNOME أو KDE أو IceWM أو أي بيئة بعينها،
ولا يشترط systemd.

A generic, standalone Linux session manager in C. It does not depend on any desktop
environment and does not require systemd.

## Build

```
# Debian/Ubuntu: sudo apt install build-essential pkg-config libglib2.0-dev gettext
# Fedora:        sudo dnf install gcc make pkgconf-pkg-config glib2-devel gettext
# Arch:          sudo pacman -S base-devel glib2 gettext
make
make check          # unit + integration tests (needs dbus-daemon and gdbus)
sudo make install   # PREFIX=/usr/local by default; DESTDIR is supported
sudo make uninstall
make dist           # nema-session-VERSION.tar.gz
```

Runtime dependency: GLib/GIO only. Optional helpers: `wmctrl` (close windows on X11),
`swayidle` / `xprintidle` (idle lock), `notify-send` (warning before a scheduled action),
`dbus-run-session` (`start` without a user bus). Window tools for sway, i3 and Hyprland are
their own `swaymsg`, `i3-msg`, `hyprctl`.

## Usage

```
nema-session logout | reboot | shutdown | suspend | hibernate | lock | switch-user
nema-session status | detect | sessions | apps | lock --list
nema-session --in 10m shutdown        # later; see also: nema-session cancel
nema-session save-state | restore | start | daemon
```

Options: `--dry-run`, `--force`, `--kill`, `--yes`, `--no-close-apps`, `--no-native`, `--in TIME`,
`--timeout N`, `--backend NAME`, `--session ID`, `--exec CMD`, `--log-file`, `--syslog`, `-v`.
Full reference: `man nema-session`. Completions for bash, zsh and fish are installed.

Exit codes: `0` ok, `1` failure, `2` usage, `3` blocked (open windows or inhibitors; nothing was lost),
`4` not permitted.

## Architecture

```
main.c            command line (GOptionContext, gettext)
session.c         context, session identity, hooks, saved state, `start`, autostart
logout.c          native desktop paths + generic path, closing applications
power.c           permission check, inhibitors, reboot/shutdown/suspend/hibernate
switch-user.c     display manager API (LightDM-style seat API, GDM, dm-tool)
schedule.c        --in / cancel: a detached timer process
lock.c            locker detection and choice, idle lock
idle.c            org.freedesktop.ScreenSaver service + "is idle locking inhibited?"
desktop-detect.c  environment detection and verification
app-manager.c     session applications; window list/close for X11, sway, i3, Hyprland, helper
json.c            small JSON reader for compositor output (no dependency)
inhibitor.c       blocking inhibitors, delay lock for the daemon
dbus.c            D-Bus access with reconnect
daemon.c          logind signals, org.nema.Session1 API, reconnect
backends/         logind (+ elogind), consolekit, fallback (plain commands)
```

### Backends
`auto` tries logind (systemd-logind and elogind), then ConsoleKit2, then a command fallback
(`poweroff`, `shutdown`, `loginctl`, `pm-suspend`, `zzz`, `sudo -n`, `doas -n`...).
Force one with `--backend` or `NEMA_SESSION_BACKEND`.

### Desktops
Detected from `XDG_CURRENT_DESKTOP`, `XDG_SESSION_DESKTOP`, `DESKTOP_SESSION`, then sockets and
processes. A desktop is trusted only if it is **verified running** (its session manager owns its
D-Bus name, or its process exists). Otherwise the generic path is used.

| Environment | Logout | Notes |
|---|---|---|
| GNOME, Cinnamon, MATE, Budgie | `org.gnome.SessionManager` | session manager closes apps |
| KDE Plasma | `org.kde.Shutdown` (ksmserver fallback) | |
| XFCE | `xfce4-session-logout` | |
| LXQt | `lxqt-leave` | |
| IceWM, Openbox, i3, Sway, Hyprland, labwc, bspwm, awesome, Fluxbox | generic path | stop the WM, then end the whole session |
| Wayfire | generic path | no WM exit command; the session end stops it |
| Nema Desktop | generic path | never calls GNOME interfaces |
| unknown | generic path | `org.gnome.SessionManager` only if it really exists |

### Generic path (no data loss)
1. run `logout.d` hooks; 2. save the GUI applications; 3. ask every window to close, one by one
(`wmctrl -ic`, `swaymsg [con_id=..] kill`, `i3-msg [id=..] kill`, `hyprctl dispatch closewindow`,
or a window helper): applications can show "Save changes?"; 4. wait `CloseTimeout` seconds;
5. **if windows remain, stop with exit 3** and name them; 6. stop the window manager;
7. terminate the session through the backend.

`--force` continues after step 5 (remaining apps get SIGTERM). `--kill` adds SIGKILL and needs a typed
`yes` or `--yes`. If no way to close windows exists and GUI apps run (Wayland compositor without IPC
and without a helper), the logout is blocked instead of killing them.

Windows listed in `IgnoreWindows=` (class or app id, e.g. `conky`) never block the exit.

Applications are recognised by the logind session scope in `/proc/PID/cgroup`, then
`XDG_SESSION_ID` in their environment; only without a session id by the same display.
The compositor, Xorg, D-Bus, PipeWire etc. are never signalled, nor is the terminal you run
the command from (the command ignores SIGHUP while closing it).

### Window helper (compositors without an IPC)
Native Wayland protocols (e.g. wlr-foreign-toplevel) are **not** built in: they need libwayland and could
not be built or tested here. Instead, any executable can act as a helper
(`WindowHelper=` in the config, `$NEMA_WINDOW_HELPER`, or `nema-session-windows` in `PATH`):

```
helper list         # one line per window:  id<TAB>class<TAB>title<TAB>pid
helper close ID     # ask that window to close
```
A wrapper around `wlrctl`, `lswt` or your compositor's tool is enough for labwc, Wayfire and others.

### D-Bus API (for Nema Desktop and other shells)
The daemon owns `org.nema.Session`, object `/org/nema/Session`, interface `org.nema.Session1`:

| Member | |
|---|---|
| `Logout() Reboot() Shutdown() Suspend() Hibernate() SwitchUser()` | start the action and return at once |
| `Lock()` | lock now |
| `Can(action) -> s` | `yes`, `challenge`, `no`, `unknown` |
| `Schedule(action, seconds)`, `CancelScheduled()` | deferred actions |
| `IsIdleInhibited() -> b` | |
| signal `ActionStarted(s)` | |
| signal `ActionFinished(s action, i exit_code, s message)` | exit 3 = blocked, message names the windows; nothing was lost |
| properties | `Version Desktop SessionType Backend SessionId Scheduled` |

```
gdbus call --session -d org.nema.Session -o /org/nema/Session -m org.nema.Session1.Logout
```
A shell can show its own countdown dialog, call `Logout()`, and react to `ActionFinished`.

### Idle locking and inhibit
With `LockTimeout=N` the daemon locks after N idle seconds (X11: `xprintidle`; Wayland: `swayidle`),
unless something inhibits idle: apps calling `org.freedesktop.ScreenSaver.Inhibit` (browsers, video players;
the daemon provides this service when the desktop does not), logind `idle` inhibitors, or the GNOME
session manager. `IdleRespectInhibit=false` turns this off.

### Scheduling, switch user
`nema-session --in 90s|10m|1h30m ACTION` starts a detached timer (notify-send warnings at 60 s and 10 s),
`nema-session cancel` stops it, `status` shows it. `switch-user` uses the display manager API.

### Nema Desktop contract
Detected through `XDG_CURRENT_DESKTOP=Nema` and one of: env `NEMA_DESKTOP`, process `nema-desktop`, or
D-Bus name `org.nema.Desktop`. To save its own state, add an executable to
`~/.config/nema-session/logout.d/` (runs before the apps are closed, event name as `$1`) or use the API.

### Hooks
`/etc/nema-session/<event>.d/` and `~/.config/nema-session/<event>.d/`; events:
`start`, `logout`, `end`, `sleep`, `shutdown`.

### Session start
`nema-session start` (also the "Nema Session" display-manager entry) ensures a D-Bus session bus, runs
start hooks, the shell (`--exec` or `Exec=`), XDG autostart, restores saved applications, waits for the shell,
then runs the `end` hooks.

## Tests
`make check` runs: 6 unit-test programs (detection, apps, windows/JSON/durations, util, session/config/state/hooks)
and two integration scripts on a private D-Bus bus with fake system services (`tests/mock-system.c`: logind,
ConsoleKit, LightDM-style and GDM display managers) and fake `wmctrl`, `swaymsg`, `hyprctl` and window helper.
They cover the daemon API and signals, idle inhibit, scheduling, every backend, switch-user, and the
"window refuses to close -> no logout" cases. CI (`.github/workflows/ci.yml`) also runs the suite under
ASAN/UBSAN, installs and uninstalls, and builds on Ubuntu and Arch.

**Real desktops cannot be tested by a script alone.** Run `tests/real-session-check.sh` in each session and
fill in `tests/MATRIX.md`.

## Translations
English (source) and Arabic (`po/ar.po`). Add a language: create `po/<lang>.po` from `po/nema-session.pot`.
`make pot` regenerates the template from the sources and checks the Arabic catalog.

## Known limits
- Native Wayland toplevel protocols are not included (see "Window helper").
- Closing is graceful only where a method exists; clients without WM_DELETE_WINDOW support are closed by the
  window manager the hard way.
- Saved state relaunches commands; it does not restore documents, windows or workspaces. Many apps
  restore their own documents.
- `zsh` and `fish` completions, the GDM switch-user call and the Fluxbox/awesome/bspwm exit commands are
  written from the documented interfaces and were not run against the real programs.
