#!/bin/sh
# Select the Android GPU bridge for one Linux program.
set -eu

if [ "$#" -eq 0 ]; then
    echo "Usage: andromarchy-virgl PROGRAM [ARGS...]" >&2
    exit 2
fi
if [ -z "${XDG_RUNTIME_DIR:-}" ] || [ ! -S "$XDG_RUNTIME_DIR/virgl-test.sock" ]; then
    echo "Andromarchy's VirGL server is unavailable. Check run/virgl.log in the Android app's files." >&2
    exit 1
fi

export VTEST_SOCKET_NAME="$XDG_RUNTIME_DIR/virgl-test.sock"
export MESA_LOADER_DRIVER_OVERRIDE=swrast LIBGL_ALWAYS_SOFTWARE=1 LIBGL_KOPPER_DISABLE=1
export GALLIUM_DRIVER=virpipe
exec "$@"
