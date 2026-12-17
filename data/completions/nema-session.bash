# bash completion for nema-session
_nema_session() {
    local cur prev cmds opts
    COMPREPLY=()
    cur=${COMP_WORDS[COMP_CWORD]}
    prev=${COMP_WORDS[COMP_CWORD-1]}
    cmds="logout reboot shutdown poweroff suspend hibernate lock switch-user cancel status detect sessions apps save-state restore start daemon"
    opts="--dry-run --force --kill --yes --no-close-apps --no-native --timeout --backend --session --exec --in --if-not-inhibited --list --log-file --syslog --verbose --version --help -n -f -y -t -b -s -i -v -h"
    case $prev in
        --backend|-b) mapfile -t COMPREPLY < <(compgen -W "auto logind consolekit fallback" -- "$cur"); return ;;
        --in|-i)      mapfile -t COMPREPLY < <(compgen -W "30s 5m 10m 30m 1h" -- "$cur"); return ;;
        --exec)       mapfile -t COMPREPLY < <(compgen -c -- "$cur"); return ;;
        --log-file)   mapfile -t COMPREPLY < <(compgen -f -- "$cur"); return ;;
        --timeout|-t|--session|-s) return ;;
    esac
    if [[ $cur == -* ]]; then
        mapfile -t COMPREPLY < <(compgen -W "$opts" -- "$cur")
    else
        mapfile -t COMPREPLY < <(compgen -W "$cmds" -- "$cur")
    fi
}
complete -F _nema_session nema-session
