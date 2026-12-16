# Nema Session

مدير جلسات Linux عام ومستقل بلغة C. لا يعتمد على GNOME أو KDE أو IceWM أو أي بيئة بعينها،
ولا يشترط systemd.

A generic, standalone Linux session manager in C. It does not depend on any desktop
environment and does not require systemd.

## Build

```
# Debian/Ubuntu: sudo apt install build-essential pkg-config libglib2.0-dev gettext
# Fedora:        sudo dnf install gcc make pkgconf-pkg-config glib2-devel gettext
make
make check          # unit + integration tests (needs dbus-daemon, gdbus)
sudo make install   # PREFIX=/usr/local by default
sudo make uninstall
```

Runtime dependency: GLib/GIO only. Optional helpers: `wmctrl` (graceful window close on X11),
`swayidle` / `xprintidle` (idle lock), `dbus-run-session` (for `start` without a user bus).

## Usage

```
nema-session logout | reboot | shutdown | suspend | hibernate | lock
nema-session status | detect | sessions | apps | lock --list
nema-session save-state | restore | start | daemon
```

Options: `--dry-run`, `--force`, `--kill`, `--yes`, `--no-close-apps`, `--no-native`,
`--timeout N`, `--backend NAME`, `--session ID`, `--exec CMD`, `--log-file`, `--syslog`, `-v`.
Full reference: `man nema-session`.

Exit codes: `0` ok, `1` failure, `2` usage, `3` blocked (nothing was lost), `4` not permitted.

## Architecture

```
main.c          command line (GOptionContext, gettext)
session.c       context, session identity, hooks, saved state, `start`, autostart
logout.c        native desktop paths + generic path, closing applications
power.c         permission check, inhibitors, reboot/shutdown/suspend/hibernate
lock.c          locker detection and choice, idle lock
desktop-detect.c  environment detection and verification
app-manager.c   session applications, graceful window close
inhibitor.c     blocking inhibitors, delay lock for the daemon
dbus.c          D-Bus access with reconnect
daemon.c        logind signals, lock before sleep, reconnect
backends/       logind (+ elogind), consolekit, fallback (plain commands)
```

### Backends
`auto` tries logind (systemd-logind and elogind), then ConsoleKit2, then a command fallback
(`poweroff`, `shutdown`, `loginctl`, `pm-suspend`, `zzz`, `sudo -n`, `doas -n`...).
Force one with `--backend` or `NEMA_SESSION_BACKEND`.

### Desktops
The desktop is read from `XDG_CURRENT_DESKTOP`, `XDG_SESSION_DESKTOP`, `DESKTOP_SESSION`,
then sockets and processes. A desktop is trusted only if it is **verified running** (its session
manager owns its D-Bus name, or its process exists). Otherwise the generic path is used.

| Environment | Logout | Notes |
|---|---|---|
| GNOME, Cinnamon, MATE, Budgie | `org.gnome.SessionManager` | session manager closes apps |
| KDE Plasma | `org.kde.Shutdown` (ksmserver fallback) | |
| XFCE | `xfce4-session-logout` | |
| LXQt | `lxqt-leave` | |
| IceWM, Openbox, i3, Sway | generic path | stop the WM, then end the whole session |
| Nema Desktop | generic path | never calls GNOME interfaces |
| unknown | generic path | `org.gnome.SessionManager` only if it really exists |

### Generic path (no data loss)
1. run `logout.d` hooks; 2. save the GUI applications; 3. ask every window to close
(`wmctrl -ic` on X11, `swaymsg`/`i3-msg ... kill` on sway/i3): applications can show
"Save changes?"; 4. wait `CloseTimeout` seconds; 5. **if windows remain, stop with exit 3**;
6. stop the window manager; 7. terminate the session through the backend.

`--force` continues after step 5 (remaining apps get SIGTERM). `--kill` adds SIGKILL and
needs a typed `yes` or `--yes`. On Wayland compositors without an IPC (and without any
way to close windows gracefully) the logout is blocked while GUI apps run, rather than
killing them.

Applications are recognised by the logind session scope in `/proc/PID/cgroup`, then
`XDG_SESSION_ID` in their environment; only without a session id by the same display.
The compositor, Xorg, D-Bus, PipeWire etc. are never signalled, nor is the terminal you run
the command from (the command ignores SIGHUP while closing it).

### Nema Desktop contract
Detected through `XDG_CURRENT_DESKTOP=Nema` and one of: env `NEMA_DESKTOP`, process
`nema-desktop`, or D-Bus name `org.nema.Desktop`. To save its own state, add an executable to
`~/.config/nema-session/logout.d/`. It runs before the apps are closed, with the event name as `$1`.

### Hooks
`/etc/nema-session/<event>.d/` and `~/.config/nema-session/<event>.d/`; events:
`start`, `logout`, `end`, `sleep`, `shutdown`.

### Session start
`nema-session start` (also installed as the "Nema Session" display-manager entry) ensures a D-Bus
session bus, runs start hooks, runs the shell (`--exec` or `Exec=`), XDG autostart, restores the
saved applications, waits for the shell, then runs the `end` hooks.

### Daemon
`nema-session daemon` (user systemd unit or XDG autostart): takes a logind *delay* inhibitor,
locks the screen before sleep, answers logind `Lock` signals, optional idle lock, and
re-subscribes when the system bus restarts.

## Tests
`make check` runs 4 unit-test programs (detection, app discovery/SIGTERM, process
timeouts, config/state/hooks/autostart) and an integration script against a fake logind on a private
bus, including the "window refuses to close → no logout" case with a fake `wmctrl`.
Real desktop and X11/Wayland checks are in `tests/MATRIX.md` and must be run on real sessions.

## Translations
English (source) and Arabic (`po/ar.po`). Add a language: create `po/<lang>.po`
(start from `po/nema-session.pot`). `python3 po/gen.py` refreshes the catalog from the sources.

## Known limits
- Closing windows is graceful only where a method exists (wmctrl, sway, i3). Applications
  without WM_DELETE_WINDOW support are closed by the window manager the hard way.
- Idle lock needs `swayidle` (Wayland) or `xprintidle` (X11). Compositors without them are not covered.
- ConsoleKit2 and the non-systemd fallback are written against their documented interfaces
  and have only been exercised through the logind mock and unit tests.
- Saved state relaunches commands; it does not restore documents, windows or workspaces.
