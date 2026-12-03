#!/usr/bin/env python3
"""vt.py -- screenshots and settling for a scratch guest, over QMP.

    vt.py shot NAME            screenshot to notes/vmtest/NAME.png
    vt.py settle [SECONDS]     wait until the screen stops changing
    vt.py send TEXT...         type TEXT (as qmp.py type), then settle

Point it at an instance with QMP_SOCK (scratchvm.sh env N prints it).

WHY SETTLE. A 32 MB guest under emulation queues input and applies it
late -- measured on a scratch instance 2026-12-03: an Alt+C opened its
menu forty seconds after it was sent. A fixed sleep either wastes minutes
or reads the screen before the input has landed, and the second one looks
exactly like a bug in the program under test. Settling means two
screendumps a few seconds apart that are identical.
"""

from __future__ import annotations

import hashlib
import os
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import toolkit                                              # noqa: E402

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import qmp                                                  # noqa: E402

OUT = toolkit.repo_path("notes", "vmtest")


def _grab(q) -> bytes:
    fd, path = tempfile.mkstemp(suffix=".ppm")
    os.close(fd)
    try:
        q.shot(path)
        with open(path, "rb") as fh:
            return fh.read()
    finally:
        os.unlink(path)


def settle(q, limit: float = 90.0, gap: float = 3.0) -> bool:
    """True once two dumps `gap` apart match; False if `limit` ran out."""
    end = time.monotonic() + limit
    last = hashlib.sha1(_grab(q)).digest()
    while time.monotonic() < end:
        time.sleep(gap)
        now = hashlib.sha1(_grab(q)).digest()
        if now == last:
            return True
        last = now
    return False


def shot(q, name: str) -> str:
    from PIL import Image
    os.makedirs(OUT, exist_ok=True)
    fd, ppm = tempfile.mkstemp(suffix=".ppm")
    os.close(fd)
    try:
        q.shot(ppm)
        dest = os.path.join(OUT, name + ".png")
        Image.open(ppm).save(dest)
    finally:
        os.unlink(ppm)
    return dest


def main() -> int:
    if len(sys.argv) < 2:
        print(__doc__)
        return 2
    verb, rest = sys.argv[1], sys.argv[2:]
    q = qmp.connect()
    if verb == "shot":
        print(shot(q, rest[0] if rest else "shot"))
    elif verb == "settle":
        ok = settle(q, float(rest[0]) if rest else 90.0)
        print("settled" if ok else "still changing")
        return 0 if ok else 1
    elif verb == "send":
        q.type(" ".join(rest))
        settle(q)
    else:
        print(__doc__)
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main())
