# Contributing to Gaston Code

Gaston Code has two halves joined by one TCP socket:

- **The client** (`win/`) is a native Windows 98 program written in C++98
  and built with Open Watcom on Linux. It is `GASTON.EXE`, plus `GREMOTE.EXE`
  (a separate remote-control server) and `GUPDATE.EXE` (gremote's updater).
- **The bridge** (`bridge/`) is Python 3.11+. It listens on one port, runs
  Claude Code through the Claude Agent SDK, and turns the agent's tool calls
  into requests the client carries out on the Windows 98 machine.

This file covers how to build it, how to test it, the rules a change is
reviewed against, and where the open work is. How the system works is in
[docs/ARCHITECTURE.md](docs/ARCHITECTURE.md); the user's view is in
[docs/GUIDE.md](docs/GUIDE.md).

## Where things live

```
win/                  the Windows 98 side, C++98 for Open Watcom
  app/                GASTON.EXE: main window, dialogs, options, the HTML view
  core/               App/Service lifecycle, IniFile, log, strings, resource guards
  wire/ net/          frame codec, Connection, Listener; the client's link and HELLO caps
  rpc/ exec/ fs/      the requests the bridge sends: run programs, the file lane
  sync/               the client half of the file sync layer
  automation/ ui/     desktop control: MSAA tree, input, screenshots, step lists
  inproc/             the in-process hook DLL
  view/ resources/    turns the bridge's block records into HTML; icons, CSS, template
  remote/             GREMOTE.EXE and GUPDATE.EXE
  third_party/miniz/  vendored deflate
bridge/               the Python bridge
  server.py           entry point (installed as `gaston-bridge`)
  agent/              the agent session, tool surface, permission desk, command guard
  services/           connection, sessions, guest exec and files, sync, options
  files/              sync engine, manifest, paths, client caps
  view/               the model's markdown parsed into block records; pagination
  wire/               frame protocol, compression, codepage fold
  profiles/           shell grammars and per-tool notes, as TOML
  prompts/            text the agent or the user reads, as TOML
  devtools/           fakegui.py, a terminal stand-in for GASTON.EXE
gremote/              Python client for GREMOTE.EXE
tests/python/         the test suites, one folder per layer (see its README.md)
tests/guest/          check programs: the shipping C++ built as small exes, run under Wine
tests/goldens/        fixtures the suites compare against
tools/                vm/ drives the QEMU guest, gen/ packages releases, check/ runs `make check`
research/             probes and measurements taken on real hardware
docs/                 how it works
```

`win/` also builds the static libraries `libcore`, `libwire`, `libexec`,
`libfs` and `libautomation`, which both exes link. [docs/REMOTE.md](docs/REMOTE.md)
describes gremote and the library split, [docs/PERMISSIONS.md](docs/PERMISSIONS.md)
the execution modes and the permission desk, and
[docs/UIAUTOMATION.md](docs/UIAUTOMATION.md) the desktop-control tier.
`build/` and `tmp/` hold everything generated; `rm -rf build tmp` (or
`make clean`) is a complete clean.

## Setting up

There are four tiers. Each one adds a tool and unlocks more of the checks.
Most bridge work needs only the first.

### Tier 1: Python only

Needs Python 3.11 or newer (the release build uses 3.13).

```sh
python3 -m venv .venv
PIP_NO_BINARY=claude-agent-sdk .venv/bin/pip install -r requirements-dev.txt
make test-py
```

`make test-py` runs every Python test except the Wine suites and builds
nothing. Without `make` it is:

```sh
.venv/bin/python -m pytest tests/python -m "not guest"
```

The Makefile uses `.venv/bin/python` when it exists and falls back to
`python3` otherwise, so create the venv at `.venv` in the checkout.

`PIP_NO_BINARY=claude-agent-sdk` builds the Agent SDK from its source
distribution. The SDK's platform wheels bundle a 219 MB copy of Claude Code
that is used in preference to the one on your PATH; the source build carries
none, which is what users install and what the tests should run against.

`requirements-dev.txt` is a lock generated from `requirements-dev.in`,
which includes `requirements.in` (the bridge's two runtime dependencies).
Edit the `.in` file and regenerate the lock rather than editing it by hand:

```sh
uv pip compile requirements-dev.in -o requirements-dev.txt --python-version 3.13
```

`make lint` also works at this tier (ruff and mypy).

### Tier 2: plus Open Watcom

Needed for anything that builds or audits the client. The project pins one
Open Watcom snapshot because the per-exe memory budgets in `win/Makefile`
are measured numbers and the compiler produces them. Install the same build
the release workflow uses (`OW_TAG` in `.github/workflows/release.yml`):

```sh
OW_TAG=2026-10-01-Build
curl -fsSL -o /tmp/ow.tar.xz \
  "https://github.com/open-watcom/open-watcom-v2/releases/download/$OW_TAG/ow-snapshot.tar.xz"
sudo mkdir -p /opt/watcom
sudo tar -xf /tmp/ow.tar.xz -C /opt/watcom
export WATCOM=/opt/watcom
"$WATCOM/binl64/wcc386"     # prints a banner containing "Version", then exits 1; that is normal
```

The Makefiles and the test suite both default to `WATCOM=/usr/bin/watcom`.
**Export** `WATCOM` (put it in your shell profile) rather than passing it on
the `make` command line: `tests/python/conftest.py` reads it from the
environment to decide whether the toolchain is present.

`make check` also needs `objdump` (binutils), `file`, and a system `python3`.

Then:

```sh
make              # builds the client, gremote, gupdate and the check programs into build/win
make check        # static audit of the shipping exes (below)
make test-fast    # builds gaston.exe, then the same tests as make test-py
```

`make test-fast` differs from `make test-py` only in building `gaston.exe`
first, so `tests/python/meta/test_import_gate.py` runs in full instead of
skipping.

### Tier 3: plus Wine

The suites marked `guest` run the shipping C++ under Wine.
`tests/python/guest/` diffs the client's answers against the bridge's Python:
the frame codec, the INI round-trip, the sync handlers, the caps enums, the
renderer. These are the only automated proof that the two implementations
agree. `tests/python/remote/` drives `gremote.exe` over a real socket.

You need a standalone Wine that can run 32-bit Windows programs. The
maintainer uses Lutris's `wine-ge-8-26-x86_64`, which is the default path in
`tests/python/conftest.py`. Point the suite at any other Wine with:

```sh
export WINE=$(command -v wine)        # must be a path to an existing file
export WINEPREFIX=$HOME/.local/share/gaston-wineprefix   # optional
make wine-smoke
```

- `WINE=` is a path or a command name on PATH. Without it the suite uses
  Lutris's wine-ge build if installed, else `wine` on PATH; if neither
  exists, the guest suites skip.
- `WINEPREFIX=` defaults to `$XDG_DATA_HOME/gaston-code/wineprefix`
  (`~/.local/share/gaston-code/wineprefix`). Keep it outside the checkout:
  a prefix maps `Z:` to `/`, and any tool that walks the tree and follows
  symlinks will loop through it forever.
- `BUILD=` points the suite at a build directory other than `build/win`.

`make wine-smoke` builds the check programs it needs and runs only the
`guest` suites. `make test` builds them and runs everything.

How the guest suites decide between skip and fail:

| Open Watcom | Wine | binaries built | result |
|---|---|---|---|
| no | any | any | guest suites skip |
| yes | no | any | guest suites skip |
| yes | yes | yes | guest suites run |
| yes | yes | no | guest suites **fail** |

The last row is deliberate: with the toolchain present, a missing binary is
a skipped build step, not a machine that cannot run the test. The second row
means `make test` and `make gates` can pass on a machine without Wine while
proving nothing about the C++. Say which tier you ran when you report results.

Wine proves the C++ logic and the cross-language agreements. It does not
prove Windows 98: FAT32 behaviour, `MAX_PATH` handling, modal dialogs, GDI
and USER heap limits and real Winsock all differ.

### Tier 4: the Windows 98 VM and real hardware

These are run by the maintainer. The QEMU guest (`tools/vm/`) needs a
Windows 98 SE install image and a libvirt setup that is not reproducible
from this repository, and the real machines are the maintainer's.

What you run instead:

- the gates at the highest tier you have (ideally `make gates` with Wine);
- for bridge changes, an end-to-end session against
  [fakegui](#running-the-bridge-from-a-checkout);
- if you own a Windows 98 machine, the change on that machine too.

In the pull request, say what you ran and whether the change touches
behaviour only the real platform can show (file system, paths, dialogs,
painting, memory, networking), so the maintainer knows what to run on the
guest.

Nothing reaches a real machine before it has run against the QEMU guest,
including the scripts that drive it: a probe that is correct by inspection
still gets rehearsed, connection pulled and all.

If you drive a real machine through gremote: gremote serves one session at a
time, has no remote quit, and starts only at boot. Anything that takes down
gremote or the Windows shell over the network can only be undone at the
keyboard. A `force` flag that gets past a refusal is not permission to use it.

## Running the bridge from a checkout

```sh
.venv/bin/python -m bridge.server --help
```

The bridge needs Claude Code installed and signed in
(`curl -fsSL https://claude.ai/install.sh | bash`); it finds the CLI at
startup and refuses to start without one (`--claude-cli` names it
explicitly). `--help` works without it.

By default it binds `127.0.0.1:7890`. With `GASTON_SECRET` unset it uses the
published development secret `dev-secret` and logs a warning; it refuses to
start on any non-loopback address without a secret of your own. The secret is
read only from the environment, never from the command line. See
[SECURITY.md](SECURITY.md).

`bridge/devtools/fakegui.py` is a terminal client that speaks the real wire
protocol, including the HELLO capabilities `GASTON.EXE` declares. It is the
conformance harness for the protocol: if fakegui works and the guest does
not, the bug is in the C++. In two terminals:

```sh
.venv/bin/python -m bridge.server --cwd /tmp/gaston-scratch -v
.venv/bin/python -m bridge.devtools.fakegui
```

fakegui connects to `127.0.0.1:7890` with `GASTON_SECRET` (or `dev-secret`);
`--host`, `--port`, `--secret` and `--raw` (dump frames instead of rendering
them) override that. Type a message to send it. `/quit`, `/stop`, `/ping`,
`/raw`, `/resume`, `/continue`, `/allow`, `/always` and `/deny` are the
commands.

fakegui answers the bridge's `EXEC` requests by **running the command on
your Linux machine** as you, so point `--cwd` at a scratch directory and read
the permission prompts. It answers every sync request as a client with no
sync root would; sync itself is exercised by the tests, not by fakegui.

To serve a real Windows 98 machine, bind the bridge to the interface on that
machine's network and set a secret:

```sh
GASTON_SECRET='your-secret-here' .venv/bin/python -m bridge.server --host 192.168.1.10 --cwd ~/w98work
```

and put the same host, port and secret in the client's Options > Connection.

## The gates

| command | what it does | needs |
|---|---|---|
| `make lint` | ruff over `bridge/ gremote/ tools/ tests/ research/`, mypy over `bridge` and `gremote`, a grep for RichEdit 3.0-only messages in `win/` | tier 1 |
| `make test-py` | Python tests except the `guest` suites; no build | tier 1 |
| `make test-fast` | builds `gaston.exe`, then the same tests | tier 2 |
| `make check` | builds the shipping exes and audits them (below) | tier 2 |
| `make wine-smoke` | builds the check programs, runs only the `guest` suites | tier 3 |
| `make test` | builds the check programs, runs every Python test | tier 2; tier 3 for the guest suites to run |
| `make gates` | `make check`, `make test`, `make lint` | tier 3 to mean all of it |

`make check` audits `gaston.exe`, `gremote.exe`, `gupdate.exe` and three
check programs. For each it verifies:

- **imports**: every DLL is on the allow-list and no NT-only function is
  imported (`tools/check/imports.py`);
- **no CMOV** in code this build compiled (the target is a Pentium MMX);
- **no static constructors** (they run before `WinMain`, before the log opens);
- **no stack frame of a page or more** (it would step over the guard page);
- **committed memory at load** under the exe's budget (`CHECK_CAP` and
  `COMMITTED_CAP` in `win/Makefile`).

It also greps the sources for unbounded string functions (`strcpy`,
`sprintf` and family; use `rc_strcpy`, `rc_strncpy`, `rc_strf` from
`win/core/str.h`) and for invalid escapes in string literals. A budget is
raised only with a measured reason in the commit message.

CI (`.github/workflows/ci.yml`) runs on every push to `master` and every
pull request: `make lint` and `make test-py` in one job, and `make check`
and `make test-fast` with the pinned Open Watcom in another. It does not
run the Wine suite, so run `make wine-smoke` yourself if you changed C or
C++ code.

**Some tests pin text in docs and comments.** `tests/python/meta/` checks
the source tree rather than behaviour: `test_guide_agrees.py` holds
`docs/GUIDE.md` to the numbers in the release scripts, `test_tools_tree.py`
checks that scripts in `tools/` and `research/` parse and are where the docs
say, `test_no_markup_on_the_bridge.py`, `test_no_os_in_code.py` and
`test_prose_lives_in_toml.py` police string literals under `bridge/`, and
`test_suite_hygiene.py` checks the test folders themselves. After editing
docs, comments, prompts or the test layout, run:

```sh
.venv/bin/python -m pytest tests/python/meta -q
```

## Design rules

These are what a change is reviewed against.

**Tool names are OS-neutral.** The in-process MCP server is `machine` and
its tools are bare verbs (`mcp__machine__exec`, not `win98_exec`). Only the
client binary is OS-specific; the bridge, the protocol and the tool surface
should work unchanged against MS-DOS, Windows 3.1 or NT 4. Where the OS
matters it is a runtime branch, not a name: the bridge picks `command.com` or
`cmd.exe` per call from the client's HELLO inventory
(`bridge/agent/toolrules.py`, `shell_command()`).

**The client declares OS facts; the bridge holds none.** Protected system
paths, trusted and dangerous programs, and anything else true of one OS are
compiled into the client (or its INI files) and sent at handshake. The bridge
matches them as opaque patterns. The one exception is the shell grammar in
`bridge/profiles/<shell>.toml`, which the bridge selects from the HELLO
inventory. Do not put Windows paths, 8.3 rules or program names in bridge
Python. `test_no_os_in_code.py` enforces part of this.

**A tool earns its place only if `exec` does the job badly.** Every tool
definition costs context on every request. See "the exec test" in
[docs/ARCHITECTURE.md](docs/ARCHITECTURE.md).

**The client transforms nothing.** Markdown, pagination, encoding folds,
image diffing, OCR and JSON all happen on the bridge. The client makes
system calls and moves bytes. The two exceptions are compression and the
sync layer's single-pass text/binary and CRLF classification, which saves a
second pass over a slow disk; agreement tests pin both against the bridge.

**The bridge emits no markup.** It sends structure (block records); the
client's template (`win/resources/view.tpl`, `view.css`) decides what it
looks like, so a second client could be written without touching the bridge.
Text the agent or the user reads lives in `bridge/prompts/*.toml`, not in
Python string literals.

**Memory is the binding constraint.** The target is a 32 MB machine where
physical memory and the GDI and USER heaps are small. Every allocation is
bounded and static allocations are kept small. Bounded does not mean fixed
at the maximum: a container sized to what is actually there beats a `MAX_*`
table held full at worst case, as long as anything the wire or the disk can
grow is refused past an explicit cap.

**Nothing NT-only, ever.** One NT-only static import stops the exe at load,
before `WinMain`, with no log and nothing to debug. Resolve optional DLLs and
functions with `LoadLibrary`/`GetProcAddress`. `make check` audits the
import table. In the same vein: start threads with `_beginthreadex`, never
`CreateThread` (Win9x rejects a NULL thread-id pointer and the CRT needs its
per-thread block), and leave `WINVER`/`_WIN32_WINNT` at `0x0400`, because
raising them changes structure sizes the Win98 API checks.

**Verify on the guest, not under Wine.** Wine proves the code, never the
platform. The Wine suites cover C++ logic, data structures and cross-language
agreements, roughly the headless 40% of the client. File system edge cases,
`MAX_PATH` and modal dialogs need Windows 98.

**The person at the keyboard never loses a byte, and is never asked twice.**
On a sync conflict the Windows 98 machine's copy wins, the agent's copy is
staged under `.gaston/conflict/`, the agent halts and the halt bar appears.
Pressing Continue is the confirmation: it lifts the refusal and the agent
merges. Asking "have you finished editing?" after Continue is a bug.

**Client rules are declared at handshake, never assumed.** `HELLO` carries
one header per capability (`acp`, `case`, `eol`, `illegal`, `maxpath`, ...),
each a small integer enum with room to grow. Do not pack them into bit
fields; a few bytes once per connection buys adding an option without
breaking older peers. The bridge refuses an unknown value rather than
guessing (`bridge/files/caps.py`, `win/net/caps.h`).

**New C++ runs under App's lifecycle, not file statics.** An exe derives from
`App` (`win/core/app.h`) and fills its hooks: `initialize`, `parseArgs`,
`initializeServices`, `startServices`, `preTranslate`, `stopServices`,
`cleanup`. Services derive from `Service` (trivial constructor, fallible
`init`/`start`, `signalStop` then `join`) and are `UniqueObj<>` members of
the app, created in `initializeServices()` in dependency order with their
dependencies passed to the constructor. There is no registry and no runtime
lookup. Config comes from the exe's INI through `IniFile`, loaded once into
typed structs; an invalid value refuses startup. Windows derive from
`Window` or `SubclassedWindow` (`win/core/window.h`), never a static window
procedure with a global instance; a window someone else creates and destroys
(a property sheet page) derives from `DialogPage` (`win/core/dialogpage.h`).
The libraries (`libcore`, `libwire`, `libexec`, `libfs`, `libautomation`)
know nothing of each other's operations or of the wire, except `libwire`.

**Use Open Watcom's STL where it helps.** Exceptions are on (`-xs`):
`std::vector`, `std::string`, `std::wstring` and `std::list` replace fixed
`MAX_*` tables and hand-built string code. Keep `Buf`/`Path` where a Win32
call fills a fixed buffer, because the OS limit is real there. No
`<iostream>` or `<fstream>`: they bring static constructors and size.
`operator new` throws `std::bad_alloc` (`win/core/heap.cpp`); only `App::run`
and thread entry points catch it, and nothing else uses exceptions for
control flow.

**Keep `<string>` and `<vector>` out of widely included headers.** Every
function that copies a class with a `std::string` member grows exception
tables, and a container in a common header multiplies that across the image.
Use `TextList` (`win/core/textlist.h`) or plain char buffers there, or
forward-declare a class that wraps the string.

**`new T()` does not zero a class in C++98.** A class with any private member
is a non-POD, and a non-POD without a constructor is left uninitialised,
`()` or not. Every heap-allocated class gets a constructor that sets every
member. Moving a file static (zeroed because it is static) onto the heap is
the usual way to get this wrong.

**Every resource lives in a guard from `win/core/rc_cpp.h`.** No raw `HWND`,
`HANDLE`, `HMODULE`, GDI object or `new`/`new[]` held across a return. Use
`WindowGuard`, `Handle`, `FindHandle`, `Dll`, `GdiObj`, `MemoryDC`, `File`,
`MenuGuard`, `UniqueObj<>`, `UniqueArr<>`, `HeapPtr<>`, `WindowDC`,
`Selected` or `ScopedLock`. If none fits, add one to that file (a `Unique<>`
policy is three static functions) rather than writing a cleanup path in the
caller.

**No static constructors.** File-scope objects must be POD. A constructor
that runs before `WinMain` runs before the log is open, so a fault there
leaves nothing behind. `make check` fails on one.

## Code style

**C++** (`win/`): C++98 as Open Watcom accepts it.

- Types are PascalCase, methods camelCase, members keep the `m_` prefix.
- Allman braces.
- C files and `extern "C"` APIs use `rc_snake_case`.
- Older code is renamed when it is touched for another reason, not in a
  sweep.
- Strings go through `rc_strcpy`, `rc_strncpy` and `rc_strf`, which always
  terminate.

**Python** (`bridge/`, `gremote/`, `tools/`, `tests/`, `research/`): ruff
and mypy, configured in `pyproject.toml`. Target Python 3.11.

- Log with %-style arguments (`log.info("x %s", y)`), so a message that is
  never emitted is never formatted.
- Enums that reach the wire are `class X(str, Enum)` and are written with
  `.value`.
- The bridge is asyncio throughout; keep blocking calls out of coroutines
  unless a measurement says otherwise.

**Comments** say why the code is the way it is. If a number was measured,
say where.

## Commits and pull requests

- **One logical change per commit.** Each commit builds and passes the gates
  from a clean tree on its own.
- **Subject: `area: sentence`.** The area is the part of the project
  touched (`bridge`, `client`, `sync`, `gremote`, `options`, `docs`,
  `readme`, `release`, ...); the sentence is lower case and says what is now
  true, e.g. `sync: apply the Largest cap to pulls too, before the bytes move`.
- **The body says why**: what was wrong or missing, how you found it, and
  anything a reviewer cannot see from the diff (a measurement, a budget
  change, a platform fact).
- Open pull requests against `master`. Say which gates you ran, at which
  tier, and whether the change needs a run on real Windows 98.

## Open work

[docs/OPEN-WORK.md](docs/OPEN-WORK.md) lists what is known and not done,
with what fixing each item would take. To take one, open or comment on a
[GitHub issue](https://github.com/chibicitiberiu/gaston-code/issues) for it
first, and ask there if the scope is unclear.

## Reporting a bug

Open an issue with:

- the versions of the client and the bridge (they are released together and
  should match);
- what you did, what you expected, and what happened;
- **the client's log.** `GASTON.LOG` sits beside `GASTON.EXE` (`C:\GASTON\`
  in a default install). Each start renames the previous run's log to
  `GASTON.PRV`, so if you restarted the client after the failure, the run
  you want is in `GASTON.PRV`. Attach both;
- **the bridge's log.** The bridge logs to its terminal only. Run it again
  with `-v` and capture it, for example
  `gaston-bridge -v 2>&1 | tee bridge.log`;
- for gremote, `GREMOTE.LOG` and `GREMOTE.PRV` beside `GREMOTE.EXE`.

Check the logs for your secret, host names and file paths you would rather
not publish before attaching them.

If the client shows no window and writes no `GASTON.LOG` at all, the exe was
refused at load, before `WinMain`. Say so in the report; it usually means an
import that Windows 98 does not have.

Security problems are not reported here; see [SECURITY.md](SECURITY.md).
