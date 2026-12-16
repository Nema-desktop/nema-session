# Manual test matrix (real desktops)

The automated tests (`make check`) use a private D-Bus bus, a fake logind and a
fake wmctrl. They cannot replace the checks below, which need real sessions.
Mark each cell with the date and the result.

Per session run: `nema-session status`, `nema-session lock --list`, then

| Check | Command |
|---|---|
| Detection is right and `verified` | `nema-session status` |
| Lock works, unlock works | `nema-session lock` |
| Logout with an unsaved document open: **must not log out**, exit 3 | `nema-session logout` |
| Logout after saving / closing: whole session ends, back at the login screen | `nema-session logout` |
| Suspend: screen is locked after resume | `nema-session suspend` |
| Shutdown / reboot with a blocking inhibitor: exit 3 and the app is named | `nema-session shutdown` |
| Reboot / shutdown (real) | `nema-session reboot` |
| `--force` and `--kill` behave as documented | |
| Arabic UI: `LANGUAGE=ar nema-session status` (needs an Arabic locale) | |
| Daemon: lock on suspend, reconnect after `systemctl restart dbus` | `nema-session daemon` |
| `start` from a display manager entry, autostart and restore | pick "Nema Session" |

| Environment | X11 | Wayland |
|---|---|---|
| GNOME | | |
| KDE Plasma | | |
| XFCE | | n/a |
| Cinnamon | | n/a |
| MATE | | n/a |
| LXQt | | |
| Budgie | | |
| IceWM | | n/a |
| Openbox | | n/a |
| i3 | | n/a |
| Sway | n/a | |
| Nema Desktop | | |

Systems without systemd: repeat one row each for elogind, ConsoleKit2 and a
runit/OpenRC system with neither (`--backend fallback`).
