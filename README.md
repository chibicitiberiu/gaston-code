# Gaston Code

A native Windows 98 GUI client for Claude Code.

The Windows 98 machine is both the terminal you type at and the machine
Claude works on. A bridge process on a modern computer runs Claude Code
through the Agent SDK and talks to a single executable on the Windows 98
machine over one TCP connection on the LAN.

Related projects:
[claudewin9x](https://github.com/ryandeering/claudewin9x) proxies the real
Claude Code CLI to a console client on Windows 9x.
[retro-agent](https://github.com/voidsstr/retro-agent) has a full set of
guest-side tools and a hardened protocol, but no GUI, and it uses the Agent
SDK directly rather than Claude Code.

![Gaston Code writing, compiling and running a Win32 app on a Windows 98 machine](docs/images/demo-athlon.webp)

*Recorded in real time on real hardware. The request was a
Fahrenheit/Celsius converter in C++, with no compiler named. The agent found
Visual C++ 6.0 on the machine, wrote `tempconv.cpp` and a `build.bat` that
sets the compiler paths itself (`vcvars32.bat` does not work in that shell),
compiled it, ran it and typed 212 into it to check the result. 97 seconds,
$0.13. The banner at the top shows that the agent is controlling the
desktop, and which key stops it.*

![Gaston Code building a Win32 polygon drawer in Auto mode](docs/images/demo-polygon.webp)

*Also real time, in Auto mode: the agent works in its own folder without
asking, and a second model reviews anything outside that folder. The request
was a program that draws a polygon with as many sides as you type. It wrote
`polygon.cpp` and a `build.bat`, compiled it, and described the result:
3 to 360 sides, redrawn as you type, other input rejected. 30 seconds,
$0.11.*

![Gaston Code on a Pentium 200, running a VBScript it just wrote](docs/images/p200-converter.png)

*The same request on a Pentium 200 MMX with 32 MB of RAM and no C compiler.
It wrote `TEMPCONV.VBS` instead, tested both conversion directions by driving
the script's dialogs from the keyboard, and listed what it had not tested.*

## Getting started

You need two machines on the same network:

- **the Windows 98 machine** (Windows 98 SE with Internet Explorer 5,
  32 MB of RAM, TCP/IP), where you type and where the agent works;
- **a modern machine** (Linux, macOS or Windows) with Python 3.11 or newer,
  which runs the bridge and Claude Code.

[Minimum requirements](#minimum-requirements) has the details, and
[docs/GUIDE.md](docs/GUIDE.md) is the same setup with more explanation and
troubleshooting. Everything below comes from the
[releases page](https://github.com/chibicitiberiu/gaston-code/releases).

### 1. Install Claude Code on the modern machine

If you already use Claude Code, check that `claude -v` says 2.0.0 or newer
and skip this step. Otherwise:

```sh
curl -fsSL https://claude.ai/install.sh | bash     # Linux, macOS
```

On Windows, in PowerShell: `irm https://claude.ai/install.ps1 | iex`.

Then run `claude` once and sign in. The bridge uses this copy and your
account.

### 2. Install the bridge

Download `gaston_code_bridge-<version>-py3-none-any.whl`, then:

```sh
export PIP_NO_BINARY=claude-agent-sdk
pipx install gaston_code_bridge-<version>-py3-none-any.whl
```

On Windows, in PowerShell, set the variable with
`$env:PIP_NO_BINARY="claude-agent-sdk"` instead of `export`. With `uv`
instead of `pipx`:
`UV_NO_BINARY_PACKAGE=claude-agent-sdk uv tool install <the .whl>`.

`PIP_NO_BINARY` makes pip build the Agent SDK from source. The SDK's
prebuilt wheels carry their own 219 MB copy of Claude Code, which the SDK
would use instead of yours.

### 3. Run the bridge

```sh
export GASTON_SECRET=pick-something-long-and-random
gaston-bridge --host 192.168.1.10 --cwd ~/gaston-work
```

- `--host` is the modern machine's own address on the network the Windows
  98 machine is on. Without it the bridge listens on 127.0.0.1 only and the
  Windows 98 machine cannot reach it.
- `GASTON_SECRET` is the shared secret. The client must use the same value.
  The bridge refuses to listen on the network without one. Put the `export`
  in your shell profile so it survives a new terminal.
- `--cwd` is the folder the conversations work in. It is mirrored to the
  Windows 98 machine, so use a small folder of its own, not a large
  repository.

It prints the Claude Code it found and `listening on ('192.168.1.10',
7890)`. Leave it running.

### 4. Install the client on the Windows 98 machine

Download `gaston-<version>-win98.zip` and **unpack it on the modern
machine** (Windows 98 has no zip support). Copy the folder to the Windows 98
machine by network share, CD or floppy, then copy its contents into a
folder of its own. Any folder works; these steps use `C:\GASTON`:

```
MD C:\GASTON
COPY *.* C:\GASTON
```

Keep the long file names (`tools_detect.ini`, `view.css`). If a CD or
floppy shortened them, rename them back.

Run `C:\GASTON\GASTON.EXE`. The first time, Options opens on the
Connection page: set **Host** to the modern machine's address (the
`--host` above), leave **Port** at 7890, set **Secret** to the value of
`GASTON_SECRET`, and press OK. The window says **Connected to bridge**.

Each conversation gets its own folder inside `WORK`, beside `GASTON.EXE`
(`C:\GASTON\WORK` here). Options > Files changes where that is.

### 5. First conversation

Type a request and press Send, for example "what version of DOS is this?"
or "write a hello world in QBasic and run it". The agent runs commands on
the Windows 98 machine.

When it wants to change something, a bar asks you to Allow or Deny. The
mode menu at the bottom of the window sets how often you are asked; start
with **Ask first**. To let the agent see the screen or control the
desktop, turn those on in the **Configure** menu; both are off by default.

### Downloads

| File | What it is |
|---|---|
| `gaston_code_bridge-<ver>-py3-none-any.whl` | The bridge, for Linux, macOS or Windows. |
| `gaston-<ver>-win98.zip` | The client, for the Windows 98 machine. |
| `gaston-code-<ver>-guide.zip` | The setup guide as HTML that opens in Internet Explorer 5 on the Windows 98 machine. |
| `gremote-<ver>-win98.zip` | Optional. The gremote server, below. |
| `gremote_client-<ver>-py3-none-any.whl` | Optional. The Python client for gremote. |

## gremote: remote control for the Windows 98 machine (optional)

gremote is a separate server for the Windows 98 machine. Gaston Code does
not need it. It lets a program on the modern machine run commands there,
copy files both ways, take screenshots, read the window tree, and send
keystrokes and clicks. Use it to control a Windows 98 machine in another
room, from a script or from an agent such as Claude Code running on the
modern machine.

**Security.** gremote opens TCP port 7401. Anyone who can reach it with
the secret can run programs, read any file and type at the desktop. The
secret travels unencrypted. Use it on a trusted network, and restrict it
to the one machine that should connect.

### Install the server on the Windows 98 machine

1. Unpack `gremote-<version>-win98.zip` on the modern machine, copy the
   folder across, and copy its contents into a folder of its own; these
   steps use `C:\GREMOTE`. `GUPDATE.EXE`
   must stay beside `GREMOTE.EXE`.
2. Edit `C:\GREMOTE\gremote.ini`:
   - `secret=` something long and random. gremote refuses to start while
     it is `change-me`.
   - `allow=` the modern machine's address, for example
     `allow=192.168.1.10`. Empty means any machine on the network.
   - `[ui] automation=` `2` allows screenshots, keystrokes and clicks,
     `1` screenshots only, `0` neither.
3. Run `C:\GREMOTE\GREMOTE.EXE`. `GREMOTE.LOG` beside it should say
   `listen: on 0.0.0.0:7401`, and an icon appears in the notification
   area. Right-click it to see who is connected or to quit.
4. To start it at every boot, before anyone logs on, right-click the
   tray icon and tick **Start at boot**. gremote records its own path, so
   it works wherever you installed it.

There is no remote shutdown: only the tray icon's Exit or a reboot stops
it.

### Install the client on the modern machine

The client is a Python library. It needs the bridge's wheel from the same
release beside it, so install both into one virtual environment:

```sh
python3 -m venv ~/gremote-env
export PIP_NO_BINARY=claude-agent-sdk
~/gremote-env/bin/pip install gremote_client-<version>-py3-none-any.whl \
    gaston_code_bridge-<version>-py3-none-any.whl
```

### Use it

```python
import os
from gremote import Remote

with Remote("192.168.1.50", secret=os.environ["GREMOTE_SECRET"]) as r:
    print(r.hello["os"])
    res = r.exec(r"C:\WINDOWS\COMMAND.COM /C DIR C:\ ")
    print(res.output.decode("cp1252", "replace"))
    r.put(r"C:\TEMP\HELLO.TXT", b"hi\r\n")
    data = r.get(r"C:\AUTOEXEC.BAT")
    open("screen.png", "wb").write(r.png())
    for sel in r.tree().selectors:   # one per window and control
        print(sel)
```

`192.168.1.50` is the Windows 98 machine. Other calls: `ls`, `launch`,
`ps`, `kill`, `mkdir`, `rm`, `mv`, `drives`, `sysinfo`, `clipboard`, and
`run` for a list of input steps (focus, click, type, keys). A command run
through `COMMAND.COM` always reports exit code 0; run a program directly
to get its real exit code. [docs/REMOTE.md](docs/REMOTE.md) describes the
protocol and every operation.

### Let an agent on the modern machine use it

An agent with a shell, such as Claude Code, can drive the Windows 98
machine through this library. Give it a small script and tell it about
it, for example in your project's `CLAUDE.md`:

```python
# w98.py -- run a DOS command on the Windows 98 machine
import os, sys
from gremote import Remote

with Remote("192.168.1.50", secret=os.environ["GREMOTE_SECRET"]) as r:
    res = r.exec(r"C:\WINDOWS\COMMAND.COM /C " + " ".join(sys.argv[1:]),
                 timeout=60)
    sys.stdout.write(res.output.decode("cp1252", "replace"))
```

```markdown
A Windows 98 machine is reachable through gremote. Run DOS commands
on it with `~/gremote-env/bin/python w98.py <command>`. For files,
screenshots and input, write Python against `gremote.Remote` (see
docs/REMOTE.md in gaston-code).
```

## Tools

The agent works on the Windows 98 machine through these tools. Whether a
tool call asks first or runs without asking depends on the permission
mode chosen in the client's Mode menu (or the mode list at the bottom of
the window). Configure > What can run without asking edits the modes.
`sync_status` and `toolnote` only read the bridge's own data and never
ask.

**Commands and programs**

| Tool | What it does |
|---|---|
| `exec` | Runs a command in the machine's shell and returns its output, up to 32 KB. |
| `launch` | Starts a program that opens a window and returns without waiting for it to exit. |
| `ps` | Lists running programs. |
| `kill` | Ends a program by process id. Some system processes are refused. |

**Files**

| Tool | What it does |
|---|---|
| `get_file` | Reads a file from any path. |
| `put_file` | Writes a file to any path, creating missing folders. |
| `list_dir` | Lists one folder: names, sizes, which entries are folders. |
| `drives` | Lists drive letters, drive types and free space. |
| `mkdir` | Creates a folder and any missing parent folders. |
| `copy` | Copies a file or folder, to any drive. Does not overwrite unless asked to. |
| `move` | Moves or renames a file or folder, to any drive. Does not overwrite unless asked to. |
| `delete` | Deletes a file or folder to the Recycle Bin, or permanently if asked to. |
| `rmdir` | Removes an empty folder. |

**Synchronisation**

| Tool | What it does |
|---|---|
| `sync_status` | Reports which files did not reach the Windows 98 machine, and why. |
| `sync_resolve` | Clears a sync conflict after the user has finished with the file. |

**Screen.** Configure > Let it see the screen offers `ui`, `shot`, `ocr`
and `get_clipboard`; Configure > Let it control the desktop adds `input`
and `set_clipboard`. Both are off on a new install.

| Tool | What it does |
|---|---|
| `ui` | Lists the windows and controls on screen, with their text and a selector for each. |
| `input` | Clicks, types and presses keys, as a list of steps run in order on the machine. |
| `shot` | Takes a screenshot. |
| `ocr` | Reads text from screen pixels, for programs that draw their own text. |
| `get_clipboard` | Reads the clipboard text. |
| `set_clipboard` | Replaces the clipboard text. |

**Other**

| Tool | What it does |
|---|---|
| `toolnote` | Returns tested notes on driving a specific compiler, shell or tool found on the machine. |

The agent also has Claude Code's own tools (Read, Write, Edit, Bash, web
search and others). They run on the bridge machine, in a folder that is
mirrored to the Windows 98 machine. Bash on the bridge
machine is subject to the same permission modes.

## Development tools on the Windows 98 machine

When it connects, the client checks for the tools below and reports what it
finds. The agent is told which ones are installed and what each is for,
and it can fetch usage notes for a tool before using it (`toolnote`).
The compilers, linkers and make programs of a detected tool (`cl`,
`javac`, `wcc386`, `tcc`, ...) count as trusted programs in the permission
modes: in "Free in work folder" and Auto they run without asking when
they only touch the work folder.

| Tool | Kind | Looked for at (default paths, or the environment variable) | Tested |
|---|---|---|---|
| COMMAND.COM | shell | `COMSPEC`, `C:\WINDOWS\COMMAND.COM` | Yes |
| 4DOS | shell | `C:\4DOS\4DOS.COM` | No |
| Microsoft Visual C++ 6.0 | C/C++ | `MSVCDIR`, `...\Microsoft Visual Studio\VC98\Bin\CL.EXE`, `C:\MSDEV`, `C:\MSVC` | Yes |
| Open Watcom C/C++ 1.9 | C/C++ | `WATCOM`, `C:\WATCOM`, `C:\OW` | Yes |
| Sun JDK 1.1 | Java | `JAVA_HOME`, `C:\JDK1.1.x`, `C:\JAVA`, Java WorkShop 2.0 | Yes (JDK 1.1.3) |
| Windows Script Host (CScript) | VBScript, JScript | `C:\WINDOWS\COMMAND\CSCRIPT.EXE` and others | Yes (WSH 5.0) |
| DJGPP | C/C++ (32-bit DOS) | `DJGPP`, `C:\DJGPP` | No |
| Turbo C / Turbo C++ | C/C++ (16-bit DOS) | `C:\TC`, `C:\TURBOC` | No |
| Borland C++ | C/C++ (DOS, Win16; Win32 from 4.5) | `C:\BC5`, `C:\BC45`, `C:\BORLANDC` | Yes (5.x) |
| Turbo Pascal | Pascal | `C:\TP` | No |
| MASM | x86 assembler | `C:\MASM`, `C:\MASM611` | No |
| TASM | x86 assembler | `C:\TASM` | No |
| QBasic | BASIC interpreter | `C:\WINDOWS\COMMAND\QBASIC.EXE`, `C:\DOS` | No |
| DEBUG | debugger, assembler | `C:\WINDOWS\COMMAND\DEBUG.EXE` | No |
| PKZIP / PKUNZIP | archiver | `C:\PKZIP`, `C:\WINDOWS\COMMAND` | No |

"No" means the bridge has a description of the tool but its usage has not
been tested. If a tool is installed somewhere else,
add its path to `tools.ini` beside `GASTON.EXE` (it is read after
`tools_detect.ini`, which an upgrade replaces). The agent can still
run programs that are not in this list through `exec`; it is just not told
about them in advance.

## Minimum requirements

**Windows 98 machine** (runs the client):

- Windows 98 SE, which includes Internet Explorer 5: the transcript is
  drawn by IE's HTML engine. Windows 95 OSR2, 98 first edition and Me may
  work with IE 5 installed, but are not tested.
- Pentium MMX 200 MHz.
- 32 MB of RAM, the tested minimum. It may run on 16 or 24 MB, but that is
  not tested. About 8–12 MB of the 32 is free after boot, and Windows 98
  swaps to a slow IDE disk, so the client keeps its memory use small and
  bounded.
- About 1 MB of free disk space.
- TCP/IP, with the modern machine reachable on the LAN (the bridge listens
  on port 7890 by default). Designed for a 10 Mbit/s LAN (about 750 KB/s)
  and usable down to dial-up speeds (about 5 KB/s).

**Modern machine** (runs the bridge; tested on Linux, and macOS and
Windows should work but are not tested):

- Python 3.11 or newer. On an older system Python, `uv` can install the
  bridge with its own Python; the guide shows how.
- Claude Code 2.0.0 or newer, installed and signed in. The bridge refuses
  to start without it.
- `pipx` or `uv`.

## Status

**Alpha.** Tested on a physical Pentium 200 MMX and an Athlon, both running
Windows 98 SE, and in QEMU. Not yet installed by anyone other than the
author.

## Documentation

| Document | What it covers |
|---|---|
| [docs/GUIDE.md](docs/GUIDE.md) | Setup and troubleshooting, for a user. |
| [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) | How the system works: the two halves, the wire, sync, the client's structure. |
| [docs/PERMISSIONS.md](docs/PERMISSIONS.md) | Permission modes, the permission bar, and the security model. |
| [docs/UIAUTOMATION.md](docs/UIAUTOMATION.md) | The screen tools: window tree, selectors, input steps, screenshots. |
| [docs/REMOTE.md](docs/REMOTE.md) | gremote: the server, its protocol and the Python client. |
| [docs/FORKED.md](docs/FORKED.md) | Code taken from other projects. |
| [docs/OPEN-WORK.md](docs/OPEN-WORK.md) | Known problems and planned work. |
| [CONTRIBUTING.md](CONTRIBUTING.md) | Building, testing, the design rules, and how to send a change. |
| [SECURITY.md](SECURITY.md) | What the secret protects, what not to expose, how to report a vulnerability. |
| [CHANGELOG.md](CHANGELOG.md) | What changed in each release. |

## Repository layout

```
bridge/     the Python bridge: the Agent SDK session, the tools, file sync,
            permissions, the wire protocol
win/        the Windows 98 programs: GASTON.EXE, GREMOTE.EXE, GUPDATE.EXE
gremote/    the Python client for the gremote server
docs/       the documentation above, and its images
tests/      the test suite; tests/guest/ holds test programs built from the
            client's C++ sources and run under Wine
tools/      check/: checks on the built binaries; gen/: release, icon and
            ISO generators; vm/: QEMU and libvirt scripts
make/       ow.mk: shared Open Watcom build rules
vm/         VM configuration (disk images are not in the repository)
research/   probes and measurements taken on real hardware
```

Nothing under `tests/` or `research/` is shipped.

## Build

```sh
make              # build the Windows 98 programs (needs Open Watcom)
make check        # checks on the binaries: size budgets, imports, CMOV, frames
make lint         # ruff and mypy on the Python
make test-py      # the Python tests; needs no Open Watcom
make test-fast    # the same, after building the client
make wine-smoke   # the tests that run the client's C code under Wine
make release      # every release file into build/release, with SHA256SUMS
```

[CONTRIBUTING.md](CONTRIBUTING.md) has the setup: the Python environment,
the pinned Open Watcom build, and Wine.

## Why "Gaston Code"?

Claude is a French name, and so is Gaston. The name also refers to Gaston
Lagaffe, the office junior in André Franquin's comic *Spirou* (from 1957),
who builds gadgets on the office equipment that nobody asked for, and which
usually go wrong.

The application icon is an original drawing of a monitor showing a
mop-haired figure in a green turtleneck. It does not use Franquin's
artwork.

## Licence

**GNU AGPL v3 only**, see `LICENSE`.

Under section 13, if you modify the program and let people use it over a
network, you must offer them the source of your modified version. The
client connects to the bridge over a network, so this applies to any
modified bridge that other people's clients connect to.

Two third-party components are included under the MIT licence: code from
retro-agent in the client, and miniz for deflate. `NOTICE` has both
notices, and `docs/FORKED.md` lists what came from retro-agent and what was
changed.
