# fish completion for nema-session
set -l cmds logout reboot shutdown poweroff suspend hibernate lock switch-user cancel status detect sessions apps save-state restore start daemon
complete -c nema-session -f
complete -c nema-session -n "not __fish_seen_subcommand_from $cmds" -a "$cmds"
complete -c nema-session -s n -l dry-run -d 'Show what would be done'
complete -c nema-session -s f -l force -d 'Continue although applications or inhibitors block'
complete -c nema-session -l kill -d 'With --force: SIGKILL leftovers (asks first)'
complete -c nema-session -s y -l yes -d 'Answer yes to confirmations'
complete -c nema-session -l no-close-apps -d 'Do not close applications first'
complete -c nema-session -l no-native -d 'Ignore desktop-specific interfaces'
complete -c nema-session -s t -l timeout -x -d 'Seconds to wait for windows'
complete -c nema-session -s b -l backend -x -a 'auto logind consolekit fallback' -d 'Backend'
complete -c nema-session -s s -l session -x -d 'Target session id'
complete -c nema-session -l exec -x -a '(__fish_complete_command)' -d 'Session shell for start'
complete -c nema-session -s i -l in -x -a '30s 5m 10m 30m 1h' -d 'Run after a delay'
complete -c nema-session -l if-not-inhibited -d 'lock: skip while idle locking is inhibited'
complete -c nema-session -l list -d 'lock: list screen lockers'
complete -c nema-session -l log-file -r -d 'Also log to a file'
complete -c nema-session -l syslog -d 'Also log to syslog'
complete -c nema-session -s v -l verbose -d 'Verbose output'
complete -c nema-session -l version -d 'Print the version'
