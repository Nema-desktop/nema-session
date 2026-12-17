#!/bin/sh
# Run this INSIDE a real desktop session (GNOME, KDE, sway, ...). It checks what
# can be checked safely, asks before anything that locks or ends the session,
# and writes a report you can paste into tests/MATRIX.md or an issue.
BIN=${1:-nema-session}
REPORT=${NEMA_REPORT:-nema-session-report-$(date +%Y%m%d-%H%M%S).txt}
say() { printf '%s\n' "$*" | tee -a "$REPORT"; }
ask() { printf '%s [y/n/s=skip] ' "$1" >&2; read a || a=s; case $a in y|Y) return 0;; n|N) return 1;; *) return 2;; esac; }
verdict() { # description, command...  (the command's own exit status is recorded)
    d=$1; shift
    "$@" >>"$REPORT.cmd" 2>&1; rc=$?
    say "  [exit $rc] $d"; return $rc
}
check() { # question
    ask "$1"; r=$?
    case $r in 0) say "  PASS  $1";; 1) say "  FAIL  $1";; *) say "  SKIP  $1";; esac
}

: > "$REPORT"; : > "$REPORT.cmd"
say "== Nema Session real-session report $(date)"
say "version : $($BIN --version 2>&1)"
say "kernel  : $(uname -sr)"
say "distro  : $( (. /etc/os-release 2>/dev/null && echo "$PRETTY_NAME") )"
say "env     : XDG_CURRENT_DESKTOP=$XDG_CURRENT_DESKTOP XDG_SESSION_TYPE=$XDG_SESSION_TYPE DESKTOP_SESSION=$DESKTOP_SESSION"
say "tools   : $(for t in wmctrl swaymsg i3-msg hyprctl swayidle xprintidle notify-send loginctl; do command -v $t >/dev/null 2>&1 && printf '%s ' $t; done)"
say
say "== Safe checks (nothing is changed)"
for c in "detect" "status" "lock --list" "sessions" "apps"; do
    say "-- nema-session $c"; $BIN $c 2>&1 | sed 's/^/     /' | tee -a "$REPORT"
done
verdict "dry-run logout"    $BIN --dry-run logout
verdict "dry-run reboot"    $BIN --dry-run reboot
verdict "dry-run shutdown"  $BIN --dry-run shutdown
verdict "dry-run suspend"   $BIN --dry-run suspend
say
say "== Guided checks (you are asked before each one)"
check "Does 'nema-session detect' name your desktop correctly?"
check "Does 'nema-session status' say the desktop is verified?"

if ask "Lock the screen now? (you will have to unlock it)"; then
    $BIN lock >>"$REPORT.cmd" 2>&1; echo "(locked: unlock, then answer)" >&2
    check "Was the screen locked, and did unlocking work?"
else say "  SKIP  lock"; fi

if ask "Test that logout refuses to lose work? Open an editor with UNSAVED text first."; then
    $BIN --timeout 5 logout >"$REPORT.out" 2>&1; rc=$?
    say "  [exit $rc] logout with an unsaved document (expected 3)"
    check "Are you still logged in, with the document intact?"
else say "  SKIP  blocked logout"; fi

if ask "Test a real logout (all work must be saved; this ENDS your session)?"; then
    say "  (logging out now; run this script again after logging in)"
    exec $BIN logout
else say "  SKIP  real logout"; fi

if ask "Test suspend? (the machine will sleep; wake it and answer)"; then
    $BIN suspend >>"$REPORT.cmd" 2>&1
    check "After waking up, was the screen locked?"
else say "  SKIP  suspend"; fi

say
say "Report written to $REPORT (command output: $REPORT.cmd)"
