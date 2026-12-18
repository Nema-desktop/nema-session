#!/bin/sh
# Integration tests that need no real desktop. A private D-Bus bus and a fake
# logind (tests/mock-logind.c) stand in for the system. Real X11/Wayland and
# desktop-environment tests are listed in tests/MATRIX.md.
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
    PATH=$_sb:$PATH; export PATH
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
fail=0
OUT=$(mktemp)
ok()   { echo "ok   - $1"; }
bad()  { echo "FAIL - $1"; fail=1; }
why() { sed 's/^/      | /' "$1" | head -15; }
check() { # description, command...
    d=$1; shift
    if "$@" >"$OUT" 2>&1; then ok "$d"; else bad "$d"; why "$OUT"; fi
}
code() { # expected exit code, description, command...
    want=$1; d=$2; shift 2
    "$@" >"$OUT" 2>&1; got=$?
    if [ "$got" = "$want" ]; then ok "$d"; else bad "$d (exit $got, wanted $want)"; why "$OUT"; fi
}

export NEMA_SYSCONFDIR=$(mktemp -d) XDG_CONFIG_HOME=$(mktemp -d) XDG_STATE_HOME=$(mktemp -d)
export DBUS_SYSTEM_BUS_ADDRESS=unix:path=/nonexistent

echo "# without any bus (fallback backend)"
code 2 "no command -> usage error"          "$BIN"
code 2 "unknown command -> usage error"     "$BIN" frobnicate
for d in GNOME KDE XFCE X-Cinnamon MATE LXQt Budgie IceWM Openbox i3 sway Nema; do
    out=$(XDG_CURRENT_DESKTOP=$d "$BIN" detect 2>/dev/null)
    [ -n "$out" ] && [ "$out" != unknown ] && ok "detect $d -> $out" || bad "detect $d"
done
out=$(XDG_CURRENT_DESKTOP=Budgie:GNOME "$BIN" detect 2>/dev/null)
[ "$out" = Budgie ] && ok "Budgie:GNOME resolves to Budgie" || bad "Budgie:GNOME ($out)"
out=$(XDG_CURRENT_DESKTOP=Nema XDG_SESSION_DESKTOP=GNOME DESKTOP_SESSION=gnome "$BIN" --dry-run logout 2>&1 </dev/null)
case "$out" in *org.gnome*) bad "Nema logout must not touch org.gnome.*";; *) ok "Nema logout never calls GNOME";; esac
out=$(NEMA_DESKTOP=1 XDG_CURRENT_DESKTOP=GNOME XDG_SESSION_DESKTOP=GNOME DESKTOP_SESSION=gnome "$BIN" detect 2>/dev/null)
[ "$out" = "Nema Desktop" ] && ok "NEMA_DESKTOP wins over stale GNOME variables" || bad "NEMA_DESKTOP precedence ($out)"
out=$(NEMA_DESKTOP=1 XDG_CURRENT_DESKTOP=GNOME XDG_SESSION_DESKTOP=GNOME "$BIN" --dry-run logout 2>&1 </dev/null)
case "$out" in *org.gnome*) bad "NEMA_DESKTOP logout must not touch org.gnome.*";; *) ok "NEMA_DESKTOP logout never calls GNOME";; esac
check "dry-run logout changes nothing" env XDG_CURRENT_DESKTOP=Openbox "$BIN" --dry-run logout
check "lock --list"                     "$BIN" lock --list
check "--version"                       "$BIN" --version

echo "# with a private bus and a fake logind"
[ -x "$MOCK" ] || { echo "mock-system not built"; exit 1; }
cat > "${TMPDIR:-/tmp}/nema-inner.sh" <<'INNER'
BIN=$1; MOCK=$2
export DBUS_SYSTEM_BUS_ADDRESS=$DBUS_SESSION_BUS_ADDRESS
export MOCK_LOG=$(mktemp)
export XDG_SESSION_ID=332 XDG_CURRENT_DESKTOP=Openbox
$MOCK & MP=$!
for i in 1 2 3 4 5 6 7 8 9 10; do
    gdbus call --session -d org.freedesktop.DBus -o /org/freedesktop/DBus -m org.freedesktop.DBus.NameHasOwner org.freedesktop.login1 2>/dev/null | grep -q true && break
    sleep 0.3
done
fail=0
O=$(mktemp)
t() { d=$1; shift; if "$@" >"$O" 2>&1; then echo "ok   - $d"; else echo "FAIL - $d"; sed 's/^/      | /' "$O" | head -15; fail=1; fi; }
logged() { grep -q "$1" "$MOCK_LOG" && echo "ok   - $2" || { echo "FAIL - $2 (mock log below)"; sed 's/^/      | /' "$MOCK_LOG" | head -10; fail=1; }; }
notlogged() { grep -q "$1" "$MOCK_LOG" && { echo "FAIL - $2"; fail=1; } || echo "ok   - $2"; }

out=$($BIN status 2>&1); echo "$out" | grep -q "Backend: logind" && echo "ok   - backend logind selected" || { echo "FAIL - backend ($out)"; fail=1; }
t "sessions lists the mock session" sh -c "$BIN sessions | grep -q tester"

: > "$MOCK_LOG"
t "dry-run shutdown calls nothing" $BIN --dry-run shutdown
notlogged PowerOff "dry-run did not reach logind"
t "shutdown"  $BIN --no-close-apps shutdown
logged "PowerOff (true" "PowerOff(interactive=true) sent to logind"
t "reboot"    $BIN --no-close-apps reboot
logged Reboot "Reboot sent"
t "suspend (no locker: still suspends)" $BIN suspend
logged Suspend "Suspend sent"
t "hibernate" $BIN hibernate
logged Hibernate "Hibernate sent"
t "lock via logind when no locker exists" $BIN --no-native lock
logged "LockSession ('332',)" "LockSession for session 332"
t "logout ends the whole session" $BIN --no-native --no-close-apps logout
logged "TerminateSession ('332',)" "TerminateSession for session 332"

: > "$MOCK_LOG"
kill $MP; wait $MP 2>/dev/null
MOCK_INHIBIT=1 $MOCK & MP=$!
for i in 1 2 3 4 5 6 7 8 9 10; do
    gdbus call --session -d org.freedesktop.DBus -o /org/freedesktop/DBus -m org.freedesktop.DBus.NameHasOwner org.freedesktop.login1 2>/dev/null | grep -q true && break
    sleep 0.3
done
$BIN shutdown >/dev/null 2>&1; rc=$?
[ $rc = 3 ] && echo "ok   - blocking inhibitor -> exit 3" || { echo "FAIL - inhibitor exit $rc"; fail=1; }
notlogged PowerOff "nothing powered off while blocked"
$BIN --force --no-close-apps shutdown >/dev/null 2>&1; rc=$?
[ $rc = 0 ] && echo "ok   - --force continues" || { echo "FAIL - force exit $rc"; fail=1; }
logged PowerOff "PowerOff sent after --force"

# --- graceful window closing, with a fake wmctrl on an "X11" session
FAKE=$(mktemp -d)
cat > $FAKE/wmctrl <<'W'
#!/bin/sh
case "$1" in
  -lpx) cat "$WM_STATE" ;;
  -ic) [ -n "$WM_STUBBORN" ] || { grep -v "^$2 " "$WM_STATE" > "$WM_STATE.n"; mv "$WM_STATE.n" "$WM_STATE"; } ;;
esac
W
chmod +x $FAKE/wmctrl
export WM_STATE=$FAKE/windows XDG_SESSION_TYPE=x11
export PATH=$FAKE:$PATH
printf '0x01 0 1234 editor.Editor host Editor\n0x02 0 1235 term.Term host Terminal\n' > $WM_STATE
unset MOCK_INHIBIT
: > "$MOCK_LOG"
t "logout closes windows gracefully, then ends the session" $BIN --no-native logout
[ ! -s "$WM_STATE" ] && echo "ok   - all windows were asked to close" || { echo "FAIL - windows left"; fail=1; }
logged "TerminateSession ('332',)" "session terminated after windows closed"

printf '0x01 0 1234 editor.Editor host Editor (Save changes?)\n' > $WM_STATE
: > "$MOCK_LOG"
WM_STUBBORN=1 $BIN --no-native --timeout 1 logout >/dev/null 2>&1; rc=$?
[ $rc = 3 ] && echo "ok   - window that refuses to close -> exit 3" || { echo "FAIL - stubborn exit $rc"; fail=1; }
notlogged TerminateSession "session NOT terminated while a window is open (no data loss)"
WM_STUBBORN=1 $BIN --no-native --timeout 1 --force logout >/dev/null 2>&1; rc=$?
[ $rc = 0 ] && echo "ok   - --force proceeds (SIGTERM only)" || { echo "FAIL - force exit $rc"; fail=1; }
logged "TerminateSession ('332',)" "session terminated after --force"
WM_STUBBORN=1 $BIN --no-native --timeout 1 --kill logout </dev/null >/dev/null 2>&1; rc=$?
[ $rc = 4 ] && echo "ok   - --kill without confirmation is refused" || { echo "FAIL - kill exit $rc"; fail=1; }

kill $MP 2>/dev/null
exit $fail
INNER
INLOG=$(mktemp)
dbus-run-session -- sh "${TMPDIR:-/tmp}/nema-inner.sh" "$BIN" "$MOCK" >"$INLOG" 2>&1 || fail=1
cat "$INLOG"
grep -q '^FAIL' "$INLOG" && fail=1

[ $fail = 0 ] && echo "ALL INTEGRATION CHECKS PASSED" || echo "SOME CHECKS FAILED"
exit $fail
