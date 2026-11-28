#!/usr/bin/env python3
"""Repair mise-generated links that escape the guest because of extra ../ components."""
import os
from pathlib import Path
import tempfile

mise = Path("/usr/bin/mise")
if mise.is_file():
    data = Path(os.environ.get("MISE_DATA_DIR") or
                Path(os.environ.get("XDG_DATA_HOME", Path.home() / ".local/share")) / "mise")
    for directory in (data / "shims", data / "command-wrappers/bin"):
        if not directory.is_dir():
            continue
        for link in directory.iterdir():
            if not link.is_symlink() or link.exists():
                continue
            target = os.readlink(link)
            if os.path.normpath(os.path.join(directory, target)) != str(mise):
                continue
            # Build the relative path from the real guest directory, including
            # when Andromarchy's compatibility /root symlink is used.
            relative = os.path.relpath(mise, directory.resolve())
            with tempfile.TemporaryDirectory(prefix=".andromarchy-", dir=directory) as temp:
                replacement = Path(temp) / "shim"
                replacement.symlink_to(relative)
                replacement.replace(link)
    # Mise may regenerate its own shims during a lazy install. Keep a
    # fallback on PATH behind the user's shims and account wrappers.
    if Path("/opt/lotfix/omarchy-iso").is_file():
        fallback = Path("/opt/lotfix/mise-shims")
        fallback.mkdir(exist_ok=True)
        for name in ("codex", "claude", "opencode"):
            try:
                (fallback / name).symlink_to(os.path.relpath(mise, fallback))
            except FileExistsError:
                pass
