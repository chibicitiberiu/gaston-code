# The scripts

| folder | what lives there |
|---|---|
| `vm/` | drive the guest from outside it: QMP, screenshots, the DOS box, shipping a build |
| `gen/` | generate what ships: the icon, the spinner, the CD images, the kit, the release assets |
| `check/` | the static gates `make check` runs against the built PE |

The host-side probes that measure a real machine are in `research/probes/`,
not here.

Two shared modules, both about finding the repo root instead of counting
directory levels by hand:

- **`toolkit.py`**: `REPO`, `on_path()`, `repo_path()`, `DOMAIN`, `URI`.
- **`vmlib.sh`**: the same for the shell scripts. Source it, don't run it.

## The ones you actually run

    tools/vm/runvm.sh run            start the VM by hand, QMP on vm/qmp.sock
    tools/vm/vmship.sh               rebuild tools.iso and insert it
    tools/vm/qmp.py click 208 190    drive the guest: shot, key, type, click
    tools/vm/dos.py "DIR C:\\"        type into the MS-DOS box, focus checked first
    tools/vm/vmshot.sh out.png       screenshot as PNG

`qmp.py` is the interesting one. The guest's mouse is PS/2, so it is
relative and every move is arithmetic; see the acceleration table in its
`_walk`, and `tests/python/tools/test_qmp_pointer.py`, which models the
measured guest so the constants cannot rot unnoticed.

## Every script

### `vm/`

| script | what it does |
|---|---|
| `mkvm.sh` | build an unattended Windows 98 SE guest from your own ISO and product key (needs `WIN98_ISO`, `WIN98_KEY`) |
| `vmdefine.sh` | redefine the libvirt guest from `vm/win98.xml`, checking the XML first |
| `runvm.sh` | run the guest directly under QEMU: `install`, `run` |
| `scratchvm.sh` | disposable guests (overlays on a base image), several at once, each with its own ports |
| `vmship.sh` | rebuild `vm/tools.iso` and swap it into the guest's CD drive (ejects first, because re-inserting the same path is a no-op) |
| `vmsnap.sh` | copy the guest disk to a known-good snapshot, and restore it |
| `vmshot.sh` | screenshot the guest as PNG |
| `watchvm.sh` | passive monitor: screenshot, read the screen by OCR, log changes; works when the guest is wedged |
| `qmp.py` | QMP client: `shot`, `key`, `type`, `click`, `save`, `load` |
| `dos.py` | type a command into the guest's MS-DOS Prompt, after checking focus |
| `vt.py` | screenshots (to `tmp/vmtest/`) and wait-until-settled for a scratch guest, over QMP |
| `record.py` | record a Windows 9x screen over gremote as an animated GIF |

### `gen/`

| script | what it does |
|---|---|
| `mkrelease.sh` | build the two guest zips (`gaston-<v>-win98.zip`, `gremote-<v>-win98.zip`); runs `make check` first |
| `mkwheel.sh` | build the bridge wheel |
| `mkgremote.sh` | build the `gremote-client` wheel |
| `mkguide.py` | render `docs/GUIDE.md` into the guide zip |
| `mktools-iso.sh` | build `vm/tools.iso`: the binaries plus the probe and test programs, for the VM |
| `mkw98kit.sh` | build the zip (and optionally a USB or floppy copy with `--dest`) for a real Windows 98 machine |
| `mkwatcom-iso.sh` | build `vm/watcom.iso`: an Open Watcom the guest itself can compile with |
| `mkicon.py` | generate `win/resources/gaston.ico` |
| `mkspin.py` | generate the transcript spinner, `win/resources/spin.gif` |
| `w98kit/` | the fixed files that go into the kit (`README.TXT`, `TEST.BAT`, `UITEST.HTM`) |

`make release` runs `mkrelease.sh`, `mkwheel.sh`, `mkgremote.sh` and
`mkguide.py` in that order and writes one `SHA256SUMS` over the five assets.

### `check/`

| script | what it does |
|---|---|
| `imports.py` | the import gate: allowed DLLs, no NT-only symbols, no W-suffix imports, PE version 4.0 |
| `cmovcheck.py` | fail if a CMOV lands in code we compiled (the target CPU has none) |
| `stackframes.py` | report and gate on oversized stack frames |
| `msgids.py` | fail if two private window messages share a number |
| `mapsize.py` | where an exe's bytes went, per object module, from the wlink map (a tool for reading, not a gate) |

## Wired into the build

`win/Makefile`'s `check` target runs everything in `check/` except `mapsize.py`.
`gen/mktools-iso.sh` is invoked by `vm/vmship.sh`; `make release` runs the
four release scripts. The `vm/` scripts and the rest of `gen/` are run by
hand.
