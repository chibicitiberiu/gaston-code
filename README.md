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

## Tools

The agent works on the Windows 98 machine through these tools. Whether a
tool call asks first or runs without asking depends on the permission
mode chosen in the client (Configure > What can run without asking).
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
add its path to `tools_detect.ini` beside `GASTON.EXE`. The agent can still
run programs that are not in this list through `exec`; it is just not told
about them in advance.

## Minimum requirements

**Windows 98 machine** (runs the client):

- Windows 95 OSR2 or later. Developed and tested on Windows 98 SE.
- Pentium MMX 200 MHz.
- 32 MB of RAM, the tested minimum. It may run on 16 or 24 MB, but that is
  not tested. About 8–12 MB of the 32 is free after boot, and Windows 98
  swaps to a slow IDE disk, so the client keeps its memory use small and
  bounded.
- About 1 MB of free disk space.
- TCP/IP, with the modern machine reachable on the LAN (the bridge listens
  on port 7890 by default). Designed for a 10 Mbit/s LAN (about 750 KB/s)
  and usable down to dial-up speeds (about 5 KB/s).

**Modern machine** (runs the bridge; Linux, macOS or Windows):

- Python 3.11 or newer. On an older system Python, `uv` can install the
  bridge with its own Python; the guide shows how.
- Claude Code 2.0.0 or newer, installed and signed in. The bridge refuses
  to start without it.
- `pipx` or `uv`.

[docs/GUIDE.md](docs/GUIDE.md) has the full setup.

## Download

Releases are on the
[releases page](https://github.com/chibicitiberiu/gaston-code/releases).

| File | What it is |
|---|---|
| `gaston-code-<ver>-guide.zip` | The setup guide, as HTML that opens in Internet Explorer 5 on the Windows 98 machine. Start here. |
| `gaston-<ver>-win98.zip` | The client, for the Windows 98 machine. |
| `gremote-<ver>-win98.zip` | Optional. A server that lets another computer control the Windows 98 machine remotely. Separate because it opens a network port. |
| `gaston_code_bridge-<ver>-py3-none-any.whl` | The bridge, for Linux, macOS or Windows. |
| `gremote_client-<ver>-py3-none-any.whl` | Optional. The Python client for the gremote server. |

Install Claude Code and sign in first. Then install the bridge:

```sh
export PIP_NO_BINARY=claude-agent-sdk
pipx install gaston_code_bridge-<ver>-py3-none-any.whl
```

`PIP_NO_BINARY` makes pip build the Agent SDK from source. The SDK's
prebuilt wheels include their own copy of Claude Code (219 MB of the 220 MB
download), and the SDK uses that copy instead of yours.

## Status

**Alpha.** Tested on a physical Pentium 200 MMX and an Athlon, both running
Windows 98 SE, and in QEMU. Not yet installed by anyone other than the
author.

## Repository layout

```
docs/       GUIDE.md (setup), ARCHITECTURE.md, REMOTE.md (gremote),
            PERMISSIONS.md, UIAUTOMATION.md, FORKED.md
make/       ow.mk: shared Open Watcom build rules
win/        the Windows 98 programs: GASTON.EXE, GREMOTE.EXE, GUPDATE.EXE
bridge/     the Python bridge: Agent SDK, MCP tools, pagination, markdown,
            compression
gremote/    Python client for the gremote server, and the build deploy tool
tests/      the test suite; tests/guest/ holds test programs built from the
            client's C++ sources and run under Wine
research/   probes and measurements of real hardware
tools/      check/: build checks; vm/: QEMU and QMP scripts;
            gen/: generators for the icon, the tools ISO and the release
vm/         QEMU run scripts (disk images are not in the repository)
```

Nothing under `tests/` or `research/` is shipped.

## Build

```sh
make              # build the Windows 98 binaries
make check        # static checks on the binaries: imports, CMOV, frames, BSS
make test-fast    # the Python test suite, without the Wine tests
make wine-smoke   # the tests that run under Wine (checks code, not Windows 98)
make release      # all release files into build/release, with SHA256SUMS
```

Requires Open Watcom 2.0 at `/usr/bin/watcom` (override with `WATCOM=`).
`.github/workflows/release.yml` installs a pinned build from
`ow-snapshot.tar.xz`, which is the easiest way to get one.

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
