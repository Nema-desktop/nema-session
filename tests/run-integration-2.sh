#!/bin/sh
# Integration tests, part 2: the D-Bus API of the daemon, idle inhibit, scheduling,
# ConsoleKit and command-fallback backends, switch-user, and window closing on
# sway / Hyprland / a custom helper. Fake system services and fake tools stand
# in for real ones (see tests/mock-system.c). Real desktops: tests/MATRIX.md.
# Run once more with all output captured, so that a failure anywhere in the
# script is repeated, with its reason, at the very end of the output.
if [ -z "$NEMA_TEST_CAPTURED" ]; then
    NEMA_TEST_CAPTURED=1; export NEMA_TEST_CAPTURED
    # Hermetic tools: a real wmctrl on the build machine
    # must never be used by the tests (it needs a real display). This stand-in
    # reports "no windows"; individual tests put their own fakes in front.
    _sb=$(mktemp -d)
    printf '#!/bin/sh\nexit 0\n' > "$_sb/wmctrl"
    chmod +x "$_sb"/*
    # Likewise a real screen locker (xdg-screensaver, dm-tool, i3lock, xflock4...)
    # must be invisible: tests expect "no locker -> logind LockSession". Link every
    # tool on PATH except the lockers into a private directory and use only that.
    _bin=$(mktemp -d)
    _oldifs=$IFS; IFS=:
    for _d in $PATH; do
        [ -d "$_d" ] || continue
        for _f in "$_d"/*; do
            [ -x "$_f" ] && [ -f "$_f" ] || continue
            _n=${_f##*/}
            case $_n in
                xflock4|lxqt-leave|swaylock|hyprlock|xsecurelock|slock|i3lock|light-locker-command|xscreensaver-command|xdg-screensaver|dm-tool) continue;;
            esac
            [ -e "$_bin/$_n" ] || ln -s "$_f" "$_bin/$_n"
        done
    done
    IFS=$_oldifs
    PATH=$_sb:$_bin; export PATH
    _log=$(mktemp)
    sh "$0" "$@" >"$_log" 2>&1; _rc=$?
    cat "$_log"
    if [ $_rc -ne 0 ] || grep -q '^FAIL' "$_log"; then
        echo "==== FAILED CHECKS ($0) ===="
        grep -A16 '^FAIL' "$_log" | grep -v '^ok ' | head -80
        grep -q '^FAIL' "$_log" || { echo "(no FAIL line: the script itself stopped, last output:)"; tail -15 "$_log"; }
        exit 1
    fi
    exit 0
fi

BIN=${1:-./nema-session}
MOCK=build/tests/mock-system
if [ -z "$NEMA_IT_INNER" ]; then
    [ -x "$MOCK" ] || { echo "mock-system not built"; exit 1; }
    NEMA_IT_INNER=1 exec dbus-run-session -- sh "$0" "$BIN"
fi

fail=0
ok()  { echo "ok   - $1"; }
bad() { echo "FAIL - $1"; fail=1; }
T=$(mktemp -d)
export NEMA_SYSCONFDIR=$T/etc XDG_CONFIG_HOME=$T/cfg XDG_STATE_HOME=$T/state XDG_RUNTIME_DIR=$T/run
mkdir -p $NEMA_SYSCONFDIR/nema-session $XDG_RUNTIME_DIR; chmod 700 $XDG_RUNTIME_DIR
printf '[Session]\nIgnoreWindows=conky\nCloseTimeout=2\n' > $NEMA_SYSCONFDIR/nema-session/nema-session.conf
export DBUS_SYSTEM_BUS_ADDRESS=$DBUS_SESSION_BUS_ADDRESS
export MOCK_LOG=$T/mock.log FAKELOG=$T/fake.log
export XDG_SESSION_ID=332 XDG_CURRENT_DESKTOP=Nema XDG_SESSION_TYPE=x11
: > $MOCK_LOG; : > $FAKELOG

wait_name() { for i in $(seq 1 24); do
    gdbus call --session -d org.freedesktop.DBus -o /org/freedesktop/DBus -m org.freedesktop.DBus.NameHasOwner "$1" 2>/dev/null | grep -q true && return 0
    sleep 0.25; done; return 1; }
wait_in() { for i in $(seq 1 $3); do grep -q "$1" "$2" 2>/dev/null && return 0; sleep 0.5; done; return 1; }
logged()    { wait_in "$1" "$MOCK_LOG" ${3:-6} && ok "$2" || bad "$2"; }
notlogged() { grep -q "$1" "$MOCK_LOG" && bad "$2" || ok "$2"; }
fakelogged(){ wait_in "$1" "$FAKELOG" 6 && ok "$2" || bad "$2"; }
rc_is()  { want=$1; d=$2; shift 2; "$@" >$T/out 2>&1; got=$?; [ $got = $want ] && ok "$d" || { bad "$d (exit $got, wanted $want)"; }; }
has()    { grep -q "$1" "$T/out" && ok "$2" || bad "$2: $(head -c 200 $T/out)"; }
gcall()  { gdbus call --session -d org.nema.Session -o /org/nema/Session -m "$@" 2>&1; }
gprop()  { gcall org.freedesktop.DBus.Properties.Get org.nema.Session1 "$1"; }
ss()     { m=$1; shift; gdbus call --session -d org.freedesktop.ScreenSaver -o /org/freedesktop/ScreenSaver -m "org.freedesktop.ScreenSaver.$m" "$@" 2>&1; }
clearlog() { : > $MOCK_LOG; : > $FAKELOG; }

# fake X11 window manager tools (wmctrl); stubborn when $T/stubborn exists
FAKE=$T/fake; mkdir -p $FAKE
cat > $FAKE/wmctrl <<'W'
#!/bin/sh
case "$1" in
  -lpx) cat "$WM_STATE" ;;
  -ic)  [ -e "$WM_STUB" ] || { grep -v "^$2 " "$WM_STATE" > "$WM_STATE.n"; mv "$WM_STATE.n" "$WM_STATE"; } ;;
esac
W
chmod +x $FAKE/wmctrl
export WM_STATE=$T/windows WM_STUB=$T/stubborn PATH=$FAKE:$PATH
: > $WM_STATE

$MOCK logind & P1=$!
$MOCK consolekit & P2=$!
wait_name org.freedesktop.login1 && wait_name org.freedesktop.ConsoleKit || { echo "mocks did not start"; exit 1; }

echo "# daemon: org.nema.Session1 API"
$BIN daemon > $T/daemon.log 2>&1 & DP=$!
wait_name org.nema.Session && ok "daemon owns org.nema.Session" || { bad "daemon did not start: $(cat $T/daemon.log)"; }
out=$(gcall org.nema.Session1.Can shutdown);  case "$out" in *yes*) ok "Can(shutdown) = yes";; *) bad "Can: $out";; esac
out=$(gcall org.nema.Session1.Can switch-user); case "$out" in *yes*) ok "Can(switch-user) = yes";; *) bad "Can: $out";; esac
out=$(gprop Backend);  case "$out" in *logind*) ok "property Backend = logind";; *) bad "Backend: $out";; esac
out=$(gprop Desktop);  case "$out" in *Nema*) ok "property Desktop = Nema Desktop";; *) bad "Desktop: $out";; esac
out=$(gprop SessionId); case "$out" in *332*) ok "property SessionId";; *) bad "SessionId: $out";; esac

gdbus monitor --session -d org.nema.Session > $T/mon.log 2>&1 & MP=$!
sleep 0.5
clearlog
gcall org.nema.Session1.Shutdown >/dev/null
logged "PowerOff" "Shutdown() reaches logind"
wait_in "ActionFinished ('shutdown', 0" $T/mon.log 10 && ok "ActionFinished(shutdown, 0) signal" || bad "no ActionFinished: $(cat $T/mon.log)"
grep -q "ActionStarted ('shutdown'" $T/mon.log && ok "ActionStarted signal" || bad "no ActionStarted"

printf '0x01 0 1234 editor.Editor host Unsaved notes\n' > $WM_STATE; touch $WM_STUB
clearlog
gcall org.nema.Session1.Logout >/dev/null
wait_in "ActionFinished ('logout', 3" $T/mon.log 15 && ok "Logout() with an open window: ActionFinished exit 3" || bad "blocked logout not reported: $(tail -3 $T/mon.log)"
grep -q "Unsaved notes" $T/mon.log && ok "the blocking window is named in the signal" || bad "window not named"
notlogged TerminateSession "no session end while a window is open"
rm -f $WM_STUB; : > $WM_STATE

clearlog
gcall org.nema.Session1.Schedule "'shutdown'" 2 >/dev/null
logged "PowerOff" "Schedule(shutdown, 2) fires" 14
gcall org.nema.Session1.Schedule "'reboot'" 60 >/dev/null; sleep 1
out=$(gprop Scheduled); case "$out" in *reboot*) ok "property Scheduled shows the pending action";; *) bad "Scheduled: $out";; esac
gcall org.nema.Session1.CancelScheduled >/dev/null; sleep 0.5
out=$(gprop Scheduled); case "$out" in *"''"*) ok "CancelScheduled clears it";; *) bad "after cancel: $out";; esac

echo "# idle inhibit: org.freedesktop.ScreenSaver"
wait_name org.freedesktop.ScreenSaver && ok "daemon provides org.freedesktop.ScreenSaver" || bad "no ScreenSaver service"
out=$(ss Inhibit "'player'" "'playing video'"); case "$out" in *"uint32 1"*) ok "Inhibit returns a cookie";; *) bad "Inhibit: $out";; esac
out=$(gcall org.nema.Session1.IsIdleInhibited); case "$out" in *true*) ok "idle is inhibited";; *) bad "IsIdleInhibited: $out";; esac
clearlog
rc_is 0 "lock --if-not-inhibited skips while inhibited" $BIN lock --if-not-inhibited
notlogged LockSession "no lock while video is playing"
ss UnInhibit 1 >/dev/null
out=$(gcall org.nema.Session1.IsIdleInhibited); case "$out" in *false*) ok "UnInhibit releases";; *) bad "after UnInhibit: $out";; esac
rc_is 0 "lock --if-not-inhibited locks when nothing inhibits" $BIN lock --if-not-inhibited
logged LockSession "lock reached logind (no desktop locker, no self-loop)"
ss Inhibit "'crashy'" "'x'" >/dev/null; sleep 5
out=$(gcall org.nema.Session1.IsIdleInhibited); case "$out" in *false*) ok "inhibit of an exited application is released";; *) bad "stale inhibit: $out";; esac
clearlog
out=$(gcall org.nema.Session1.Lock); [ $? = 0 ] && ok "Lock() through the API does not loop" || bad "Lock: $out"
logged LockSession "API Lock reached logind"

kill $MP 2>/dev/null
echo "# scheduling from the command line"
clearlog
rc_is 2 "--in with a bad delay -> usage error" $BIN --in soon shutdown
rc_is 0 "--in 2s shutdown starts a timer" $BIN --no-close-apps --in 2s shutdown
rc_is 0 "status shows the pending action" $BIN status; has "Scheduled: shutdown in" "status: Scheduled line"
logged PowerOff "scheduled shutdown ran" 14
rc_is 0 "--in 60s reboot" $BIN --no-close-apps --in 60s reboot
rc_is 0 "cancel" $BIN cancel; has "cancelled" "cancel confirms"
$BIN status > $T/out 2>&1; grep -q Scheduled $T/out && bad "still scheduled" || ok "nothing scheduled after cancel"
sleep 1; notlogged Reboot "cancelled reboot never ran"
rc_is 0 "--dry-run --in only describes" $BIN --dry-run --in 10m shutdown; has "dry-run" "dry-run output"

kill $DP 2>/dev/null; wait $DP 2>/dev/null

echo "# ConsoleKit backend"
clearlog
rc_is 0 "status via consolekit" $BIN --backend consolekit status; has "Backend: consolekit" "consolekit selected"
has "shutdown  *: yes" "capability read from ConsoleKit"
rc_is 0 "shutdown" $BIN --backend consolekit --no-close-apps shutdown;  logged "^Stop" "ConsoleKit Stop"
rc_is 0 "reboot"   $BIN --backend consolekit --no-close-apps reboot;    logged "^Restart" "ConsoleKit Restart"
rc_is 0 "suspend"  $BIN --backend consolekit --no-native suspend;        logged "Suspend (true" "ConsoleKit Suspend(true)"
rc_is 0 "lock"     $BIN --backend consolekit --no-native lock;           logged "^Lock" "ConsoleKit session Lock"
rc_is 0 "logout (dry-run) falls back to the session leader" $BIN --backend consolekit --dry-run --no-native --no-close-apps logout
has "session leader" "leader is signalled when ConsoleKit cannot terminate"
rc_is 0 "sessions" $BIN --backend consolekit sessions; has "Session1" "ConsoleKit sessions listed"

echo "# command fallback backend (no session daemon)"
clearlog
F2=$T/fb; mkdir -p $F2
for c in poweroff reboot; do printf '#!/bin/sh\necho "%s $*" >> "$FAKELOG"\n' $c > $F2/$c; done
printf '#!/bin/sh\necho "loginctl $*" >> "$FAKELOG"\n' > $F2/loginctl
chmod +x $F2/*
export PATH=$F2:$PATH
rc_is 0 "shutdown"  $BIN --backend fallback --no-close-apps shutdown;  fakelogged "^poweroff" "runs poweroff"
rc_is 0 "reboot"    $BIN --backend fallback --no-close-apps reboot;    fakelogged "^reboot" "runs reboot"
rc_is 0 "suspend"   $BIN --backend fallback --no-native suspend;       fakelogged "loginctl suspend" "runs loginctl suspend"
rc_is 0 "hibernate" $BIN --backend fallback --no-native hibernate;     fakelogged "loginctl hibernate" "runs loginctl hibernate"
rc_is 0 "lock"      $BIN --backend fallback --no-native lock;          fakelogged "loginctl lock-session" "runs loginctl lock-session"

echo "# switch-user"
$MOCK dm & P3=$!; $MOCK gdm & P4=$!
wait_name org.freedesktop.DisplayManager && wait_name org.gnome.DisplayManager
clearlog
XDG_SEAT_PATH=/org/freedesktop/DisplayManager/Seat0 $BIN switch-user >/dev/null 2>&1
logged SwitchToGreeter "LightDM-style SwitchToGreeter via XDG_SEAT_PATH"
env -u XDG_SEAT_PATH $BIN switch-user >/dev/null 2>&1
logged CreateTransientDisplay "GDM CreateTransientDisplay"
kill $P3 $P4; wait $P3 $P4 2>/dev/null; sleep 0.5
printf '#!/bin/sh\necho "dm-tool $*" >> "$FAKELOG"\n' > $F2/dm-tool; chmod +x $F2/dm-tool
env -u XDG_SEAT_PATH $BIN switch-user >/dev/null 2>&1
fakelogged "dm-tool switch-to-greeter" "dm-tool fallback"
rm -f $F2/dm-tool
rc_is 1 "unsupported display manager is reported" env -u XDG_SEAT_PATH $BIN switch-user; has "not supported" "clear message"

echo "# closing windows: sway, Hyprland, custom helper, X11 ignore list"
clearlog
S=$T/sway; mkdir -p $S
cat > $S/swaymsg <<'W'
#!/bin/sh
case "$1" in
  -t) printf '{"id":1,"type":"root","nodes":['; first=1
      while read id cls; do [ -n "$id" ] || continue; [ $first = 1 ] || printf ','; first=0
        printf '{"id":%s,"type":"con","name":"win%s","pid":%s,"app_id":"%s","nodes":[],"floating_nodes":[]}' "$id" "$id" "$((4000+id))" "$cls"
      done < "$SW_STATE"; printf ']}\n' ;;
  "[con_id="*) id=${1#\[con_id=}; id=${id%%\]*}; grep -v "^$id " "$SW_STATE" > "$SW_STATE.n"; mv "$SW_STATE.n" "$SW_STATE" ;;
  exit) echo "sway exit" >> "$FAKELOG" ;;
esac
W
chmod +x $S/swaymsg
printf '5 org.editor\n6 conky\n' > $T/sw.state
PATH=$S:$PATH SW_STATE=$T/sw.state SWAYSOCK=/x XDG_CURRENT_DESKTOP=sway XDG_SESSION_TYPE=wayland \
    $BIN logout >$T/out 2>&1; [ $? = 0 ] && ok "sway: logout succeeds" || bad "sway logout: $(cat $T/out)"
[ "$(cat $T/sw.state)" = "6 conky" ] && ok "sway: editor closed, ignored conky left alone" || bad "sway windows: $(cat $T/sw.state)"
fakelogged "sway exit" "sway: window manager stopped"
logged "TerminateSession ('332',)" "sway: whole session terminated afterwards"

clearlog
H=$T/hypr; mkdir -p $H
cat > $H/hyprctl <<'W'
#!/bin/sh
case "$1" in
  clients) printf '['; first=1
      while read a cls; do [ -n "$a" ] || continue; [ $first = 1 ] || printf ','; first=0
        printf '{"address":"%s","mapped":true,"class":"%s","title":"t-%s","pid":0}' "$a" "$cls" "$cls"
      done < "$HY_STATE"; printf ']\n' ;;
  dispatch) case "$2" in
      closewindow) a=${3#address:}; grep -v "^$a " "$HY_STATE" > "$HY_STATE.n"; mv "$HY_STATE.n" "$HY_STATE" ;;
      exit) echo "hypr exit" >> "$FAKELOG" ;;
  esac ;;
esac
W
chmod +x $H/hyprctl
printf '0xa1 firefox\n0xa2 kitty\n' > $T/hy.state
PATH=$H:$PATH HY_STATE=$T/hy.state HYPRLAND_INSTANCE_SIGNATURE=x XDG_CURRENT_DESKTOP=Hyprland XDG_SESSION_TYPE=wayland \
    $BIN logout >$T/out 2>&1; [ $? = 0 ] && ok "Hyprland: logout succeeds" || bad "hypr logout: $(cat $T/out)"
[ ! -s $T/hy.state ] && ok "Hyprland: all windows closed" || bad "hypr windows left: $(cat $T/hy.state)"
fakelogged "hypr exit" "Hyprland: compositor exit dispatched"

clearlog
HP=$T/helper; mkdir -p $HP
cat > $HP/helper <<'W'
#!/bin/sh
case "$1" in
  list)  while IFS="$(printf '\t')" read id cls title; do [ -n "$id" ] && printf '%s\t%s\t%s\t0\n' "$id" "$cls" "$title"; done < "$HELPER_STATE" ;;
  close) [ -e "$HELPER_STUB" ] || { grep -v "^$2	" "$HELPER_STATE" > "$HELPER_STATE.n"; mv "$HELPER_STATE.n" "$HELPER_STATE"; } ;;
esac
W
chmod +x $HP/helper
printf 'w1\tnotes\tMy notes\n' > $T/helper.state
NEMA_WINDOW_HELPER=$HP/helper HELPER_STATE=$T/helper.state XDG_CURRENT_DESKTOP=labwc XDG_SESSION_TYPE=wayland \
    $BIN logout >$T/out 2>&1; [ $? = 0 ] && ok "helper (labwc): logout succeeds" || bad "helper logout: $(cat $T/out)"
[ ! -s $T/helper.state ] && ok "helper: window closed" || bad "helper window left"
logged "TerminateSession" "helper: session terminated"
clearlog
printf 'w1\tnotes\tUnsaved report\n' > $T/helper.state; touch $T/hstub
NEMA_WINDOW_HELPER=$HP/helper HELPER_STATE=$T/helper.state HELPER_STUB=$T/hstub XDG_CURRENT_DESKTOP=labwc XDG_SESSION_TYPE=wayland \
    $BIN logout >$T/out 2>&1; [ $? = 3 ] && ok "helper: window refuses to close -> exit 3" || bad "helper stubborn exit $?"
grep -q "Unsaved report" $T/out && ok "the message names the window" || bad "window not named: $(cat $T/out)"
notlogged TerminateSession "helper: session kept"

clearlog
printf '0x01 0 1234 editor.Editor host Editor\n0x09 -1 4999 conky.conky host conky\n' > $WM_STATE
XDG_CURRENT_DESKTOP=Openbox XDG_SESSION_TYPE=x11 $BIN --no-native logout >$T/out 2>&1; [ $? = 0 ] && ok "X11: logout succeeds with conky running" || bad "x11 conky: $(cat $T/out)"
grep -q conky $WM_STATE && ! grep -q editor $WM_STATE && ok "X11: editor closed, conky ignored" || bad "x11 windows: $(cat $WM_STATE)"

clearlog
rm -f $WM_STATE; : > $WM_STATE
WAYLAND_DISPLAY=wayland-0 sleep 40 & SP=$!
sleep 0.3
XDG_CURRENT_DESKTOP=wayfire XDG_SESSION_TYPE=wayland $BIN logout >$T/out 2>&1; rc=$?
[ $rc = 3 ] && ok "Wayland without any way to close windows: logout is blocked (exit 3)" || bad "wayland unsupported exit $rc: $(cat $T/out)"
grep -q "sleep" $T/out && ok "the running application is listed" || bad "app not listed: $(cat $T/out)"
notlogged TerminateSession "nothing was killed or ended"
kill -0 $SP 2>/dev/null && ok "the application is still alive" || bad "application died"
XDG_CURRENT_DESKTOP=wayfire XDG_SESSION_TYPE=wayland $BIN --force logout >$T/out 2>&1; rc=$?
[ $rc = 0 ] && ok "--force: continues" || bad "force exit $rc"
wait $SP 2>/dev/null; kill -0 $SP 2>/dev/null && bad "SIGTERM was not sent" || ok "--force sent SIGTERM (not SIGKILL)"
logged TerminateSession "--force: session ended"

kill $P1 $P2 2>/dev/null
[ $fail = 0 ] && echo "ALL INTEGRATION-2 CHECKS PASSED" || echo "SOME INTEGRATION-2 CHECKS FAILED"
exit $fail
