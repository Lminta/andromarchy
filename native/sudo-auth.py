#!/usr/bin/python3
"""Authenticate the setup account for the Andromarchy sudo shim."""

import ctypes
import getpass
import hashlib
import hmac
import os
from pathlib import Path
import sys
import tempfile
import time
import warnings

TIMEOUT_SECONDS = 300


def terminal_ticket(runtime):
    if not runtime:
        return None
    # /dev/tty itself reports the same device number for every terminal.
    # Use the controlling terminal and session from procfs, even with piped stdin.
    stat = Path("/proc/self/stat").read_text().rsplit(")", 1)[1].split()
    session, terminal = map(int, stat[3:5])
    if terminal == 0:
        return None
    return Path(runtime) / "sudo" / f"{session}-{terminal}"


def stdin_password():
    # Read only one line, leaving any following input for the command.
    password = bytearray()
    while byte := os.read(0, 1):
        if byte == b"\n":
            return bytes(password)
        password.extend(byte)
    if not password:
        raise EOFError
    return bytes(password)


def authenticate(input_mode, invalidate, action):
    runtime = os.environ.get("XDG_RUNTIME_DIR")
    ticket = terminal_ticket(runtime)
    if invalidate == "all" and runtime:
        for entry in (Path(runtime) / "sudo").glob("*"):
            entry.unlink(missing_ok=True)
    elif invalidate == "terminal" and ticket:
        ticket.unlink(missing_ok=True)
    if action == "clear":
        return True

    username = Path("/opt/lotfix/account").read_bytes().strip()
    password_hash = b""
    for line in Path("/etc/shadow").read_bytes().splitlines():
        name, _, fields = line.partition(b":")
        if name == username:
            password_hash = fields.partition(b":")[0]
            break
    if not password_hash or password_hash.startswith((b"!", b"*")):
        print("sudo: the Linux account has no usable password", file=sys.stderr)
        return False

    # Invalidate the ticket when the password changes or the account is locked.
    fingerprint = hashlib.sha256(password_hash).hexdigest()
    now = time.monotonic()
    try:
        expires, saved_fingerprint = ticket.read_text().split() if ticket else ("0", "")
        valid = 0 < float(expires) - now <= TIMEOUT_SECONDS and saved_fingerprint == fingerprint
    except (FileNotFoundError, ValueError):
        valid = False

    if not valid:
        if input_mode == "none":
            print("sudo: a password is required", file=sys.stderr)
            return False
        if input_mode == "terminal":
            # Reject getpass's fallback to echoed input when it cannot open the TTY.
            warnings.simplefilter("error", getpass.GetPassWarning)
            try:
                os.close(os.open("/dev/tty", os.O_RDWR | os.O_NOCTTY))
            except OSError:
                print("sudo: a terminal is required to read the password", file=sys.stderr)
                return False

        crypt = ctypes.CDLL("libcrypt.so.2").crypt
        crypt.argtypes = (ctypes.c_char_p, ctypes.c_char_p)
        crypt.restype = ctypes.c_char_p
        prompt = f"[sudo] password for {username.decode('ascii')}: "
        for _ in range(3):
            if input_mode == "stdin":
                print(prompt, end="", file=sys.stderr, flush=True)
                password = stdin_password()
            else:
                password = os.fsencode(getpass.getpass(prompt))
            candidate = crypt(password, password_hash) if b"\0" not in password else None
            if candidate and hmac.compare_digest(candidate, password_hash):
                break
            print("sudo: incorrect password", file=sys.stderr)
        else:
            return False

    if ticket and invalidate == "none":
        ticket.parent.mkdir(mode=0o700, exist_ok=True)
        fd, temporary = tempfile.mkstemp(dir=ticket.parent)
        try:
            with os.fdopen(fd, "w") as record:
                record.write(f"{time.monotonic() + TIMEOUT_SECONDS} {fingerprint}\n")
            os.replace(temporary, ticket)
        finally:
            Path(temporary).unlink(missing_ok=True)
    return True


if __name__ == "__main__":
    try:
        sys.exit(0 if authenticate(*sys.argv[1:]) else 1)
    except (EOFError, getpass.GetPassWarning):
        sys.exit("sudo: unable to read the password")
    except OSError as error:
        sys.exit(f"sudo: {error.strerror}")
    except KeyboardInterrupt:
        sys.exit(130)
