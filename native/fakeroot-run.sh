#!/bin/bash
# Run a command with Android-compatible fakeroot. Used by sudo and guest provisioning.
[[ $# -gt 0 ]] || exit 2
# Keep the invoking user available to commands running with guest UID 0.
[ "${USER:-}" != root ] && export SUDO_USER=${USER:-android}
export USER=root LOGNAME=root
[ -n "${FAKEROOTKEY:-}" ] && exec "$@" # already fake root

B=$FAKECHROOT_BASE
compat=${LD_PRELOAD%%:*} # lotfix-run puts android-compat.so first
state=$B/var/lib/fakeroot.state
keyf=$(mktemp)
: >> /var/lib/fakeroot.state
# faked runs without fakechroot (only android-compat: accept -> accept4), so its arguments are host paths (the exec
# itself still goes through fakechroot: guest path). Its stdout must be
# a file: a pipe would close after the key is read and kill it with SIGPIPE later.
LD_PRELOAD=$compat /usr/local/bin/faked --load --save-file "$state" < /var/lib/fakeroot.state > "$keyf" ||
  { echo "sudo: faked failed" >&2; rm -f "$keyf"; exit 1; }
read -r key_pid < "$keyf"
rm -f "$keyf"
export FAKEROOTKEY=${key_pid%%:*}
LD_PRELOAD="$compat:$B/usr/local/lib/libfakeroot.so:${LD_PRELOAD#*:}" "$@"
rc=$?
# faked writes the whole database when it exits: wait for that, or the next sudo loads a half-written file
# ("Database load failed", then "sudo: faked failed").
# ponytail: two sudo running at the same time each save their own view, the last one wins; add a lock if that bites.
pid=${key_pid##*:}
kill "$pid" 2>/dev/null
for i in $(seq 100); do kill -0 "$pid" 2>/dev/null || break; sleep 0.05; done
kill -9 "$pid" 2>/dev/null # saved, but some faked never exit on SIGTERM: sudo hung there
exit $rc
