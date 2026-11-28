#!/bin/bash
# The Android connectivity callback supplies the current default transport.
# nm-online's libnm requires a full NetworkManager ObjectManager, which the
# guest's read-only NetworkManager service does not provide.
wait_seconds=30 immediate=false startup=false quiet=false
options=$(getopt -o hqsxt: -l help,quiet,wait-for-startup,exit,timeout: -- "$@") || exit 2
eval "set -- $options"
while [[ $1 != -- ]]; do
    case $1 in
        -q|--quiet) quiet=true ;;
        -x|--exit) immediate=true ;;
        -s|--wait-for-startup) startup=true ;;
        -t|--timeout) wait_seconds=$2; shift ;;
        -h|--help) echo 'Usage: nm-online [-q] [-s] [-x] [-t seconds]'; exit 0 ;;
    esac
    shift
done
[[ $# == 1 && $wait_seconds =~ ^[0-9]{1,8}$ ]] || exit 2
deadline=$((SECONDS + 10#$wait_seconds))
state=${XDG_RUNTIME_DIR:-/run}/network
while :; do
    if [[ -r $state ]]; then
        read -r kind rest < "$state"
        case $kind in
            wifi|wired) exit 0 ;;
            none) $startup && exit 0; $immediate && break ;;
        esac
    fi
    (( SECONDS < deadline )) || break
    sleep 0.25
done
$quiet || echo 'Android has no active network connection.'
exit 1
