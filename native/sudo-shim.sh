#!/bin/bash
# sudo for Andromarchy authenticates the configured guest user and runs commands under fakeroot.
unsupported_mode() {
  echo 'sudo: sudoers queries and sudoedit are unavailable in Andromarchy' >&2
  exit 1
}

[[ ${0##*/} != sudoedit ]] || unsupported_mode
input=terminal
invalidate=none
validate=0
while [ $# -gt 0 ]; do
  case $1 in
    --) shift; break ;;
    --edit|--list) unsupported_mode ;;
    --stdin) input=stdin; shift ;;
    --non-interactive) input=none; shift ;;
    --reset-timestamp) invalidate=terminal; shift ;;
    --remove-timestamp) invalidate=all; shift ;;
    --validate) validate=1; shift ;;
    --user|--group|--prompt|--close-from|--host|--role|--type|--other-user|--chdir|--command-timeout|--chroot)
      shift 2 || exit 2 ;;
    --*) shift ;;
    -?*)
      flags=${1#-}
      shift
      while [[ -n $flags ]]; do
        case ${flags:0:1} in
          e|l) unsupported_mode ;;
          S) input=stdin ;;
          n) input=none ;;
          k) invalidate=terminal ;;
          K) invalidate=all ;;
          v) validate=1 ;;
          u|g|p|C|h|r|t|U|D|T|R)
            if [[ ${#flags} == 1 ]]; then shift || exit 2; fi
            break ;;
        esac
        flags=${flags:1}
      done ;;
    *) break ;;
  esac
done
if [[ $invalidate == all && ( $# -gt 0 || $validate == 1 ) ]]; then
  echo 'sudo: --remove-timestamp takes no command' >&2
  exit 2
fi

if [[ -z ${FAKEROOTKEY:-} && ( -e /opt/lotfix/account || -e /opt/lotfix/omarchy-iso ) ]]; then
  action=authenticate
  if [[ $# == 0 && $validate == 0 ]]; then
    [[ $invalidate != none ]] || exit 0
    action=clear
  fi
  /usr/bin/python3 -I /opt/lotfix/sudo-auth "$input" "$invalidate" "$action" || exit 1
fi
[[ $# -gt 0 ]] || exit 0
exec /opt/lotfix/fakeroot-run "$@"
