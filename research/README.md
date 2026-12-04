# research/

Probes and measurements taken on real hardware and on the QEMU guest, kept
as the evidence behind design decisions. Nothing here ships and nothing
here is part of the product build, with one exception: `make -C win` also
builds the programs in `guest/` so they can be copied to a guest.

## Layout

| path | what it is |
|---|---|
| `probes/` | host-side Python scripts. Each stands in for the bridge (or drives `gremote`), connects to a guest and measures or exercises one thing: the sync state machine (`syncprobe.py`), memory (`memprobe.py`, `wsprobe.py`), the cancel path, the clipboard, the `input` step list, whole-tree copy and delete, compiler flags (`flagsprobe.py`), tray behaviour. `probelib.py` is the shared handshake. Run one *instead of* the bridge, then start the client on the guest. |
| `guest/` | Windows 98 programs (C and C++98, built by `win/Makefile`) that answer questions only the real OS can: `probe.c` (the first experiments), `execprobe.cpp`, `focusprobe.cpp`, `keyprobe.cpp`, `stripprobe.cpp`, `autocheck.cpp`, `htmlspike.c`. Wine cannot answer these, because Wine's window manager, keyboard layouts and foreground rules are the host's. |
| `deflate-speeds/` | `mkcorpus.py`, the fixed text corpus the compression-speed measurements use, so two runs are the same experiment. |
| `measurements/` | the records. Plain text output from the probes and from sessions at the keyboard, plus screenshots (PNG). |

## Reading the measurements

File names say what was measured, where, and when:
`<subject>-<machine>-<YYYYMMDD>.txt`, where the machine is `p200` (the
200 MHz Pentium MMX with 32 MB that the client targets), `vm` (the QEMU
guest) or another box named in the file. A VM figure and a P200 figure for
the same subject are different measurements: the VM runs under TCG on a
modern host and says nothing reliable about speed.

They are raw records, left as measured. Addresses, secrets, session ids,
tool names and the project's earlier names appear as they were at the time,
and a few files cite scripts or documents that have since moved. Where a
measurement set a number in the code (an image budget in `win/Makefile`, a
timeout, a cap), the comment next to that number names the file.

The probes and `guest/` programs are code and are kept working; the
measurement files are evidence and are not edited.
