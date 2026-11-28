#!/bin/sh
# Run scopes and synchronous jobs directly. The guest has no systemd timers.
foreground=0
while [ $# -gt 0 ]; do
  case $1 in
    --scope|--wait|--pipe|-P) foreground=1; shift ;;
    --) shift; break ;;
    --on-*|--timer-property|--timer-property=*)
      echo 'systemd-run: systemd timers are unavailable in Andromarchy' >&2
      exit 1 ;;
    --*=*) shift ;;
    -u|-p|-E|-M|--unit|--slice|--property|--description|--setenv|--working-directory|--machine|--uid|--gid|--nice)
      shift 2 || exit 2 ;;
    -*) shift ;;
    *) break ;;
  esac
done
[ "$#" -gt 0 ] || exit 2
[ "$foreground" = 1 ] && exec "$@"
setsid "$@" >/dev/null 2>&1 </dev/null &
