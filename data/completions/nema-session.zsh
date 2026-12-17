#compdef nema-session
local -a cmds
cmds=(
  'logout:end the session'
  'reboot:restart the machine'
  'shutdown:power off the machine'
  'poweroff:power off the machine'
  'suspend:suspend to RAM'
  'hibernate:suspend to disk'
  'lock:lock the screen'
  'switch-user:go to the login screen'
  'cancel:cancel the scheduled action'
  'status:show desktop, session, backend and permissions'
  'detect:print the detected desktop'
  'sessions:list sessions'
  'apps:list the session applications'
  'save-state:save the running applications'
  'restore:relaunch the saved applications'
  'start:run as the session leader'
  'daemon:lock before sleep, idle lock, D-Bus API'
)
_arguments -s \
  '(-n --dry-run)'{-n,--dry-run}'[show what would be done]' \
  '(-f --force)'{-f,--force}'[continue although applications or inhibitors block]' \
  '--kill[with --force: SIGKILL leftovers (asks for confirmation)]' \
  '(-y --yes)'{-y,--yes}'[answer yes to confirmations]' \
  '--no-close-apps[do not close applications first]' \
  '--no-native[ignore desktop-specific interfaces]' \
  '(-t --timeout)'{-t,--timeout}'[seconds to wait for windows]:seconds:' \
  '(-b --backend)'{-b,--backend}'[backend]:backend:(auto logind consolekit fallback)' \
  '(-s --session)'{-s,--session}'[target session id]:id:' \
  '--exec[session shell for start]:command:_command_names -e' \
  '(-i --in)'{-i,--in}'[run after a delay]:delay:(30s 5m 10m 30m 1h)' \
  '--if-not-inhibited[lock: skip while idle locking is inhibited]' \
  '--list[lock: list screen lockers]' \
  '--log-file[also log to a file]:file:_files' \
  '--syslog[also log to syslog]' \
  '(-v --verbose)'{-v,--verbose}'[verbose output]' \
  '--version[print the version]' \
  '1:command:->cmd' && return
case $state in
  cmd) _describe -t commands 'nema-session command' cmds ;;
esac
