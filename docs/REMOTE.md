# gremote: remote control of a Windows 9x machine

`gremote.exe` is a server for Windows 95/98/Me, driven from Python on a modern
host. It behaves like ssh: run a command, read its output, move files, list
and kill processes. It also controls the desktop: screenshots, the window and
control tree, clicks, keystrokes and the clipboard.

It exists because a physical Windows 98 PC has no QMP. On QEMU the VM is
driven out of band (`tools/vm/qmp.py`); on real hardware there is no such
channel, and a person standing at the machine does not scale.

**It opens a port that gives whoever presents the secret the ability to run
programs and type at the desktop, and the secret is sent in clear.** The
security model is a trusted network segment, an `allow` line and a secret you
generated. See [Configuration](#configuration).

## Shape

```
  Linux                                   Win98 (server this time)
  ------------------------------          -----------------------------------
  test script / REPL                      gremote.exe  (win/remote/)
      |                                       composition root + handlers
  gremote  (Python package)                     |       |      |         |
      blocking socket client  <--- TCP --->  libwire libexec libfs libautomation
      frame codec (shared                     \_____|_______|_____|____________/
      with bridge/wire)                                    libcore
```

`gremote.exe` listens and the Linux side connects, the reverse of the client.
One live client at a time. A heartbeat bounds how long a dead client can hold
the box (see [Protocol](#protocol)).

### The libraries

| Lib | Dir | Contents | Depends on |
|---|---|---|---|
| `libcore` | `win/core/` | `rc_cpp.h` (`Buf`, RAII guards), log, string and path helpers, `IniFile`, the `App`/`Service` lifecycle, a thread helper over `_beginthreadex` | Win32 only |
| `libwire` | `win/wire/` | frame codec, deflate, `Connection` (socket, reader and sender threads, bounded out queue), `Listener`. The op-to-lane table is supplied by the exe | libcore, miniz |
| `libexec` | `win/exec/` | `ExecJob` (one command execution), `Processes` (list, kill, launch through Toolhelp32, resolved with `GetProcAddress`: present on 98, absent on NT4), `readSystemInfo`, `requestReboot` | libcore |
| `libfs` | `win/fs/` | list, stat, read, write, remove, mkdir, move, chunked transfer, drives and free space | libcore |
| `libautomation` | `win/automation/` | screenshot, window enumeration, control tree, MSAA metadata, mouse and keyboard input, waits | libcore |

The lane dispatcher is `win/remote/lane.*` and belongs to gremote, not to
`libwire`. The CRLF/binary classifier and its dual CRC stay in `win/sync/`,
not in `libfs`: they are agreement with the bridge (`bridge/files/paths.py`,
`.gitattributes`) and not filesystem behaviour, and gremote's `GET` is
byte-exact. `libfs` gives them a one-pass read hook (`ByteSink`,
`win/core/bytesink.h`) so nothing reads a file twice.

Rules for the libraries:

- **No lib knows the wire except libwire, and libwire knows no ops.** Each exe
  passes its own op-to-lane table to the dispatcher (the client's is in
  `win/net/frameproto.cpp`, gremote's in `win/remote/optable.cpp`).
  libexec, libfs and libautomation expose plain C++ APIs with sinks. Turning
  frames into calls and results into frames is the exe's job, which is what
  lets the client gate `exec` behind the permission bar while the server
  gates everything behind the secret.
- **No lib creates windows or owns a message loop.** Where a thread needs a
  message queue (UI input, MSAA), the lib documents it and the exe provides
  the thread.
- **The guest transforms nothing.** Screenshots leave as native-depth DIB rows
  plus palette, trees and listings as flat records. PNG, JSON and tables
  happen in Python.
- **Nothing NT-only.** Toolhelp32, `oleacc.dll`, `GetDiskFreeSpaceExA`,
  `RegisterServiceProcess` and `SetThreadExecutionState` are all resolved with
  `GetProcAddress`. Input stays on `keybd_event`/`mouse_event` where
  `SendInput` is absent (it exists on 98, not on 95 or NT4 before SP3).
- Each lib has a check exe under `tests/guest/` that runs under Wine
  (`make wine-smoke`).

### Services and lifecycle

`win/core/app.h` defines `Service` and `App`. A service has a trivial
constructor and the hooks `name()`, `init()` (acquire; false aborts startup),
`start()` (threads, listening), `signalStop()` (never blocks; idempotent) and
`join(timeoutMs)` (false: threads still running). `App::run()` runs a fixed
sequence through the hooks `initialize`, `parseArgs`, `initializeServices`,
`startServices`, `preTranslate`, `main` (the message loop), `stopServices` and
`cleanup`.

- **The derived app is the composition root.** `GremoteApp` (`win/remote/main.cpp`)
  holds its services as `UniqueObj<>` members and creates them in
  `initializeServices()` in dependency order, handing each its dependencies
  and its config struct through the constructor. There is no registry and no
  runtime lookup. `stopServices()` and `cleanup()` take them down by hand, in
  reverse.
- **Two-phase construction.** Constructors store dependencies and cannot fail.
  Anything that can fail happens in `init()` or `start()`.
  `initService(slot, new X(...))` creates, inits and logs a failure by name.
- **Shutdown is two passes.** `signalStop()` on every service, then `join()` on
  each, so threads wind down in parallel. `joinOrLeak()` releases a service
  whose threads did not stop instead of letting `cleanup()` delete it under
  them.
- **There are two shutdown paths and only one of them may wait.**
  - *The ordinary path* (`quit()`, the loop ends, `run()` returns). The
    process goes on living, so an orphaned thread is a bug: join properly and
    leak only what would not stop.
  - *The session-ending path* (`WM_ENDSESSION`). Nothing is joined. Windows
    does not carry on with a 9x shutdown until the window procedure returns,
    and by then Explorer has gone, so a slow handler shows the "not
    responding" dialog with no desktop to put it on. The thread Windows waits
    for can be one of ours: `REBOOT` runs `ExitWindowsEx` on the `Connection`
    reader thread, that call does not return, and the broadcast it drives
    sends messages to App's window, so a join there would wait on a thread
    that waits on the handler. So the handler calls `signalStop()` on
    everything, abandons each service unjoined, closes the log and returns,
    and `runApp()` leaks the `App` itself because the abandoned threads hold
    pointers into it.
  - *A session end this process asked for* does not quit either. `App` skips
    its `PostQuitMessage` and the message loop keeps running, because on 9x
    the thread inside `ExitWindowsEx` drives the shutdown to the end.
    `ControlOps::reboot` sets `noteSessionEndAsked(true)` before the call, and
    `GremoteApp` watches for a session end that fails to take (see
    [Operations](#operations)).
  - `WM_QUERYENDSESSION` agrees and changes nothing: a shutdown another
    program vetoes is cancelled, and a service cannot be un-signalled.
  - `appcheck` pins both halves (`end-session-does-not-wait-for-a-stuck-service`
    and `an-ordinary-quit-still-joins-and-waits`).
- **A service with no threads** takes `signalStop()` and no `join`, so no
  `joinOrLeak()` either. `TrayService` is one: `signalStop()` removes the icon
  from the notification area, which must happen on both paths and cannot
  block on either.
- **A failed step still shuts down.** `main()` is skipped, `stopServices()`
  and `cleanup()` run, and both cope with a partial start (an empty
  `UniqueObj`, a service whose `init()` failed).
- **`App` owns a hidden top-level window** (a `Window`, `core/window.h`), not
  a bare thread queue. `PostThreadMessage` to a thread without a queue fails
  silently on 9x, and the window receives `WM_ENDSESSION`. `EnumWindows` finds
  it, and that set is what USER broadcasts the session messages to.
- **`App::survivesLogoff()`** keeps the process alive when the person logs
  off. `RunServices` runs once at boot, and `RegisterServiceProcess` alone
  does not keep a process out of the logoff broadcast on 98 SE.
- **The app object lives on the heap**, made by `WinMain`: a file-scope object
  would construct before `WinMain` and the log, and a local would put every
  member in one stack frame.
- **Interfaces only at real seams**: the frame sink, the socket (so libwire
  tests run without Winsock), and the op handler. Everything else is concrete.
- **Callbacks take a context** (`sink(void *ctx, ...)`) or are one-method
  interfaces. There are no context-free function pointers.
- **No per-module globals in the libs.** State lives in objects the exe owns
  (`ExecJob` holds its own cancel flag and child).
- Non-copyable classes declare a private, undefined copy constructor and
  assignment.

### Configuration

`gremote.ini` sits next to the exe (`GREMOTE.EXE`, `GREMOTE.INI`). The file
below shows every key at its default except `secret`, which has no usable
default.

```ini
; Comments go on their own line: GetPrivateProfileString does not strip an
; inline "; ..." and IniFile rejects the value it leaves behind.
[server]
bind=0.0.0.0
port=7401
; Refused at startup while it is still change-me.
secret=change-me
; One address or address/prefix. Empty means anyone who can reach the port.
allow=
; No frame from the client for this long drops it. 0 disables.
heartbeat_timeout_s=30

[exec]
max_timeout_ms=120000
max_output_kb=1024

[machine]
; 1 refuses this box's attempts to put itself to sleep.
prevent_sleep=0

[ui]
; 2 read and drive; 1 read only (TREE, SHOT, clipboard read); 0 off.
automation=2
; 1 raises the "controlling the desktop" strip while a step list runs.
indicator=1
; 0 skips oleacc.dll even if present.
msaa=1
max_tree_nodes=4000
call_timeout_ms=2000
; Whole step list, and one step that names no timeout of its own.
script_ms=600000
step_ms=120000
```

| Key | Default | Accepted | Meaning |
|---|---|---|---|
| `[server] bind` | `0.0.0.0` | an address | Interface to listen on. `allow` narrows who connects, not this. |
| `[server] port` | `7401` | 1-65535 | 7890 and 7897 are the client, 7900 and up the test harness. |
| `[server] secret` | `change-me` | non-empty, not `change-me` | Shared secret. |
| `[server] allow` | empty (anyone) | `a.b.c.d` or `a.b.c.d/bits`, bits at most 32 | Peers outside it are closed before `AUTH`. One range, not a list. |
| `[server] heartbeat_timeout_s` | 30 | 0, or 5-3600 | Drop a client silent for this long. 0 disables, for a debugger session. |
| `[exec] max_timeout_ms` | 120000 | 1000-3600000 | Ceiling on one command's `timeout_ms`. |
| `[exec] max_output_kb` | 1024 | 1-16384 | Total output one command may hand back. The output streams, so this bounds the total and not any allocation. |
| `[machine] prevent_sleep` | 0 | 0 or 1 | See below. |
| `[ui] automation` | 2 | 0, 1, 2 | Screen capability level. |
| `[ui] indicator` | 1 | 0 or 1 | The driving strip, with its Stop button and chord. Use 0 for a box nobody watches. |
| `[ui] msaa` | 1 | 0 or 1 | 0 never loads `oleacc.dll`. |
| `[ui] max_tree_nodes` | 4000 | 1-20000 | Ceiling on `max_nodes`. |
| `[ui] call_timeout_ms` | 2000 | 20-30000 | Ceiling on a request's `call_ms`. |
| `[ui] script_ms` | 600000 | 1000-3600000 | Ceiling on a step list's `timeout_ms`. |
| `[ui] step_ms` | 120000 | 100-600000, and not above `script_ms` | Ceiling on one step's time. |

- **Invalid values refuse startup.** Unknown keys are errors too (`checkKeys()`),
  so a typo such as `prot=` is refused instead of silently defaulted, and an
  out-of-range number is refused instead of clamped. The refusal is logged,
  and shown in a message box only when started interactively: a modal box on
  an unattended box blocks forever.
- **`secret=change-me` counts as invalid**, and so does an unparseable
  `allow`. A default that worked would leave every unconfigured machine
  listening with a published secret.
- **A missing `gremote.ini` is written** with every key at its default and
  startup is refused until the secret is changed. A new key is never added to
  an ini that already exists: startup is a read path, the file may be on
  read-only media or open in an editor, and a file the program edits is one
  where "did I set this or did the program?" has no answer. A key missing from
  an existing file takes its default.
- **The composition root loads the INI once** into per-service config structs
  (`ServerConfig`, `ExecConfig`, `MachineConfig`, `UiConfig`). Services never
  read the INI. `IniFile` (`core/inifile.h`) has typed getters with defaults
  and bounds, strict whole-number parsing, and refuses a bare filename (the
  profile API would read it from `C:\WINDOWS`).
- **The `[ui]` numbers are defaults and ceilings both.** A request may ask for
  less than the configured value in a header (`max_nodes`, `call_ms`,
  `timeout_ms`, `step_ms`) and is clamped to it.
- **`[ui] automation` is read on every request**, not captured at connect, so
  lowering it takes effect on the next request. The tray menu has three items
  (`Screen: off`, `Screen: read only`, `Screen: read and drive`) with the
  current one checked. The menu is not written back to the ini: it is "for
  now", the file is "from boot", and the log records each change and where it
  came from. It is the only control a person at this keyboard has over
  whether the box can be driven. The default is 2 because nobody is at the
  keyboard to surprise and a box you cannot see is the problem the lane
  exists to fix. The level is an enum because level 1 is real: a box that may
  be read and photographed but not typed into. The effective level is logged
  at startup and sent in `HELLO`.
- **`[machine] prevent_sleep`** refuses this box's attempts to put itself to
  sleep, which would take the network with it. It is off by default because it
  changes how the hardware behaves. The tray menu's **Prevent sleep** item is
  the same switch at the keyboard, and the tooltip carries `[awake]` while it
  is on. `win/remote/tray.h` lists the four mechanisms, what is documented
  for 9x about each, and why `SystemParametersInfo`'s power flags are not
  among them: they change a persistent system setting that cannot be
  guaranteed restored. Whether Windows 98 asks an application's permission
  when its own standby timer expires is unverified. Both veto handlers are
  implemented (`WM_POWERBROADCAST` to `BROADCAST_QUERY_DENY`, `WM_POWER` to
  `PWR_FAIL`), and `SetThreadExecutionState`, present on 98 SE, is the layer
  known to work.
- **There is no `[log]` section.** The log is `gremote.log` beside the exe.

### The tray icon

The icon's tooltip names the program and its state. Right-click gives:

| Item | Effect |
|---|---|
| (greyed first line) | What gremote is doing. |
| Prevent sleep | Toggles `prevent_sleep` for this run. Checked when on. |
| Start at boot | Writes or removes a `RunServices` value, see [Autostart](#autostart). Checked when the value names this exe; greyed if the registry cannot be reached. |
| Screen: off / read only / read and drive | Sets `[ui] automation` for this run. |
| Exit | Stops gremote. |

`TrayService` loads SHELL32 only while the icon is up and lets it go when
there is no notification area, which is the whole of the pre-logon life of a
`RunServices` copy. When the taskbar starts (`TaskbarCreated`) the icon is
added.

## Protocol

The frame grammar is the client's (`uint32le len | TYPE\n k=v\n ... \n\n body`,
64 KB maximum frame, percent-encoded values), so the codec is shared on both
sides. The op namespace and the version number are gremote's own: this is not
the bridge protocol and must not drift into it.

### Connection and handshake

- **The heartbeat is the live `Connection`'s reader.** `Connection` is
  generic (it is also the client's link to the bridge), so its reader
  `select()`s on its own socket only, with the idle timeout
  (`Connection::setIdleTimeout`). The listener is served by gremote's accept
  loop on its own thread: `Listener::accept(out, timeoutMs)` is a timed
  `select()` plus `accept()`, so the loop polls its stop flag between waits
  and a second connection is always seen. Winsock 1.1 throughout.
- **Heartbeat.** Any frame from the client resets the timer; with nothing else
  to send, the client sends `PING`. If no frame arrives within
  `heartbeat_timeout_s`, the server drops the connection (`shutdown(SD_SEND)`,
  then `closesocket`), cancels its in-flight requests and goes back to
  accepting. A killed Python process or a pulled cable never sends FIN, and
  TCP keepalive defaults to about two hours; the heartbeat turns that lockout
  into at most `heartbeat_timeout_s`. It runs on the reader thread, so it
  never depends on a lane being free: a long `EXEC` or a hung `TREE` cannot
  starve it, and cannot keep a dead client alive either.
- **One client at a time.** While a client is live, a new connection is
  accepted, answered `ERR code=busy` and closed gracefully, without
  disturbing the live one. A client that reconnects after its own crash may
  wait up to `heartbeat_timeout_s`.
- **Handshake.** The client sends `AUTH ver=1 secret=...` (and `deflate=1` if
  it can inflate). The server replies `HELLO` with `ver`, `os`, `cpu`,
  `mem_kb`, `mem_free_kb`, `acp`, `oemcp`, `machine` (the NetBIOS name) and one
  header per capability, each a small integer enum as the client's `HELLO`
  does: `msaa`, `toolhelp`, `deflate`, `automation`, `keys` (the key-name
  table version) and `clip` (the clipboard op version). Exec output is OEM;
  filenames and window text are ANSI; Python decodes, the guest does not.
  `automation` says what the box allows, `clip` and `keys` say what this
  build has. Screen size and depth are cached at startup and never queried by
  the reader.
  A wrong secret or version gets `ERR`, a one-second delay, then
  `shutdown(SD_SEND)` before `closesocket` (an abrupt RST is reported to crash
  Win98's Winsock). An op before `AUTH` gets `not_authed`, and a second `AUTH`
  `already_authed`. `bad_version`, `bad_secret` and `busy` are the other handshake
  refusals. A peer outside `allow` is closed without a reply, before `AUTH`.
- **Auth is a plain shared secret plus the `allow` range**, on an isolated
  LAN, matching the client. Challenge-response needs a hash the guest does
  not have.
- **Never `SO_REUSEADDR`.** On Windows it lets a second copy share the port
  and steal connections. If `bind` fails with `WSAEADDRINUSE`, retry for up
  to 240 s (a possible `TIME_WAIT` after a restart) before refusing to start.
- **Deflate is armed from the handshake, not at construction.** The Python
  declares `deflate=1` on `AUTH`, gremote calls `Connection::allowDeflate()`
  before `HELLO`, and the Python arms its own deflater only on reading
  `HELLO deflate=1`. A compressing peer talking to a non-compressing one drops
  the link instead of degrading, and the only repair path is `ship()`, which
  needs the link, so arming on send would brick a box reachable only by CD.
  `shouldCompress` is `linkBps < deflateBps / 2`, so it declines on a LAN and
  takes effect on a slow link.

### Requests, lanes and cancellation

- **Requests carry `id`.** Responses are `OK id=` or `ERR id= code= msg=`.
  Streaming ops send `DATA id=` chunks then `END id=` with a summary.
- **Every request is tagged with the connection generation.** Output from an
  older generation is dropped, so a job finishing for a dead client never
  lands in the new client's stream (Python restarts ids at 1).
- **`CANCEL` follows 9P's `Tflush`.** Its ack means the request will never be
  answered, and the id cannot be reused before the ack. It compares the id
  under the lock, so a cancel cannot kill the wrong job.
- **Lanes.** One worker per lane and one request in flight per lane;
  otherwise `ERR busy op= age_ms=`.

| Lane | Thread | Ops | May block on |
|---|---|---|---|
| control | reader, inline | `AUTH`, `PING`, `CANCEL`, `STOP`, `SYSINFO`, `PS`, `KILL`, `REBOOT`, `UPDATE` | nothing: kernel32 and Winsock only |
| job | job worker | `EXEC`, `LAUNCH` | the child |
| fs | fs worker | `LS`, `STAT`, `GET`, `PUT`, `RM`, `MKDIR`, `RMDIR`, `MV`, `DRIVES` | the disk |
| ui | ui worker (message queue, `CoInitialize`d) | `SHOT`, `TREE`, `RUN`, `CLIP` | USER/GDI, other apps |

- **The control lane never touches USER or GDI.** On 9x a hung 16-bit app
  holding Win16Mutex blocks USER and GDI calls from every 32-bit thread, and
  the reader must stay responsive through that. `PS` and `KILL` are here and
  not on the job lane because behind a stuck `EXEC` is exactly when you need
  to kill something. `CLIP` is on the ui lane for the same reason in the
  other direction: `OpenClipboard` is USER, and the program most likely to be
  holding the clipboard is a hung one.
- **The reader never waits on the out queue.** Control replies have a
  reserved slot. Bulk `DATA` blocks only the worker that produced it, and a
  sink whose connection generation has died fails fast, so the job cancels
  itself (an `OutputSink` that returns false ends the job with
  `EXEC_SINK_GONE`).
- **The sender `select()`s for writability with a timeout** before `send`.
  `SO_SNDTIMEO` is Winsock 2 and not trusted through wsock32 on 98.
- **Multi-frame requests** (`PUT`): the first frame opens the request, the
  following `DATA id=` frames route to it by id and not through the lane's
  busy check, and `END id= crc=` closes it.

### Control and job ops

| Op | Request headers / body | Reply | Errors |
|---|---|---|---|
| `AUTH` | `ver`, `secret`, optional `deflate` | `HELLO` | `bad_secret`, `bad_version`, `busy`, `already_authed`, `not_authed` |
| `PING` | none | `OK`; also the heartbeat | none |
| `CANCEL` | `target` (the id to stop); `id` is its own | `OK` (target is dead and will never be answered) | `no_such_id` |
| `STOP` | `target` (the id to stop) | `OK`; the target still answers, with `cancelled` | `no_such_id` |
| `SYSINFO` | none | `OK` with `mem_free_kb`, `uptime_ms` (`GetTickCount`, wraps at 49.7 days). No USER/GDI free-resource numbers: `GetFreeSystemResources` is 16-bit only | none |
| `PS` | none | `DATA` records `pid` (hex, unsigned: 9x pids are obfuscated pointers with the high bit set), `ppid`, `threads`, `exe`; `END count=` | `no_toolhelp`, `no_memory` |
| `KILL` | `pid` (hex), optional `force=1` | `OK` | `pending` (`TerminateProcess` said yes and the process is still there; on 98 that is not the same thing), `denied`, `dos_session`, `no_such_pid`, `no_toolhelp`, `failed` |
| `REBOOT` | `confirm=yes`, optional `mode=logoff\|reboot\|poweroff` | `OK`, then `ExitWindowsEx` | `unconfirmed`, `bad_mode` |
| `UPDATE` | `confirm=replace`, `src` (staged image), optional `wait_ms` | `OK pid=, updater=, target=, src=`, then the server stops | `unconfirmed`, `no_source`, `no_path`, `no_updater`, `same_file`, `not_an_image`, `launch_failed` |
| `EXEC` | `timeout_ms`, `cwd`, optional `shell`; body is the command line | `DATA` output chunks (OEM bytes, untouched), `END exit=, truncated=, timed_out=` | `busy`, `spawn_failed` |
| `LAUNCH` | `cwd`, `show`; body is the command line | `OK pid=` (hex) | `spawn_failed` |

- **`exit` is only meaningful without a shell.** `COMMAND.COM /c` on 98 exits 0
  whatever happens, even for a program that does not exist; a program spawned
  directly returns its real code. `ExecResult::viaShell` (`via_shell` in
  Python) records which.
- **`EXEC` does not inherit handles it should not.** `CreateProcess(..., TRUE,
  ...)` hands every inheritable handle to the child. On 98 a socket is not
  kept alive that way, but on NT and Wine it is, and a child outliving
  gremote would hold the port. So gremote makes its listening socket
  non-inheritable with `DuplicateHandle(..., FALSE, ...)`, which works on a
  SOCKET on 98 too, and `LAUNCH` passes `FALSE`.
- **`KILL` refusals** (`Processes::kill`). Always refused (`denied`), with or
  without `force`: this process's own pid, and `KERNEL32.DLL`,
  `MSGSRV32.EXE`, `MPREXE.EXE`, `MMTASK.TSK`, `REDIR32.EXE` and `EXPLORER.EXE`.
  Killing the first four can hang 9x, `REDIR32` cannot be killed at all and
  only turns into a zombie, and a dead shell takes the remote session with it
  and leaves nothing to drive the machine back. Without `force`, a 16-bit (NE)
  process is `denied` and a process with a DOS VM (`WINOA386.MOD`) below it is
  `dos_session`. `force` lifts only those two checks. With `force`, the Win32
  descendants are killed first (a child must not get time to react to its
  parent going), and a `WINOA386.MOD` left with no owner afterwards is
  reclaimed. A flag that exists is not permission to take the box away from
  yourself; the always-refused list has no override.
- **There is no remote `QUIT`.** Stopping gremote remotely means `EXEC` of
  something that kills it, which is deliberate friction. It protects the
  machine's reachability: a caller must not be able to take the box away from
  itself with one frame. `REBOOT` stops this process harder and is allowed
  because the box comes back. `UPDATE` is allowed on the same test and cannot
  be degraded into a bare quit (see [Safety](#safety-of-the-test-box)).
- **The tray's Exit is not that `QUIT`.** The friction is aimed at a caller on
  the far end of the socket. The person at the keyboard can already pull the
  power, and the icon exists because, with no window, there was no other way
  to tell a crashed gremote from a working one. `win/remote/tray.cpp` makes
  this argument at the `AppendMenu` call so that nobody adds a remote `QUIT`
  to match.

### The fs lane

The client answers file operations as `FS*` frames (`win/sync/syncrpc.cpp`,
`win/rpc/`) and gremote as the shorter names below. They are two sets of
handlers sharing `libfs`. What they share is `libfs`'s calls and, for the four
mutations (`RM`, `MKDIR`, `RMDIR`, `MV` and the client's `FSRM`, `FSMKDIR`,
`FSRMDIR`, `FSMV`), the classification of Windows 98's errors (`win/fs/ops.h`).

| Op | Request headers / body | Reply | Errors |
|---|---|---|---|
| `LS` | `path`, optional `max_entries` | `DATA` records `name`, `type`, `size`, `mtime`, `attrs`; `END count=, truncated=` | `bad_path`, `missing`, `too_many` |
| `STAT` | `path` | `OK type=, size=, mtime=, attrs=` | `bad_path`, `too_long`, `missing`, `locked` |
| `GET` | `path`, optional `max_bytes` | `DATA` chunks (`total`, `off`), then `END status=, crc=, bytes=, truncated=` | `bad_path`, `missing`, `is_directory`, `locked` |
| `PUT` | `path` on the first frame and `off` on every one; the body is raw bytes. `END crc=` closes it | `OK bytes=, crc=` | `bad_path`, `too_long`, `no_parent`, `no_space`, `locked`, `readonly`, `out_of_order`, `crc_mismatch`, `busy` |
| `RM` | `path` | `OK` | `bad_path`, `missing`, `is_directory`, `readonly`, `locked` |
| `MKDIR` | `path` | `OK` | `bad_path`, `too_long`, `no_parent`, `exists`, `is_file` |
| `RMDIR` | `path` (an empty directory) | `OK` | `bad_path`, `drive_root`, `missing`, `is_file`, `not_empty`, `denied`, `is_cwd`, `locked` |
| `MV` | `from`, `to` | `OK` | `bad_path`, `too_long`, `missing`, `exists`, `no_parent`, `cross_volume` (a folder to another drive; a file moves), `denied`, `locked` |
| `DRIVES` | optional `probe=1` | `DATA` records `letter`, `type`, `label`, `serial`, `total`, `free`; `END count=` | none |

- **The path travels in a header, not in the body.** A Windows path cannot
  contain a newline, so a header holds one and the body stays raw bytes. The
  client's `SYNCPUT` puts it length-prefixed in the body and needs a parser
  with four refusals to get it back out; there is no reason to repeat that.
- **`max_bytes` is honoured by the guest, not the caller.** A bridge-side cap
  still has the guest read and send the whole file, which on a swap file holds
  a socket open for as long as it takes. `truncated=1` says it stopped.
- **`PUT` outside a sync root does not move the old file aside.** The aside
  exists so no instant has no file, and it is safe only because
  `rc_sync_recover` sweeps the sync root at startup. Nothing runs a recovery
  pass over `C:\WINDOWS`, so a failure there leaves the original in place or
  leaves nothing, never a `.gaston-old` with no file at the real path. `PUT`
  writes a temp file beside the target, checks the CRC from `END`, then
  replaces the target (`MoveFileExA` is NT-only and on the import deny list,
  so it deletes and renames).
- **The error vocabulary is closed by a test.**
  `tests/python/guest/test_guest_agreement.py` diffs `bridge/status.py`'s
  `SyncStatus` against the literals scraped out of `win/sync/syncrpc.cpp`, in
  both directions. A token the fs handlers can send that `syncrpc.cpp` cannot
  fails the test, and adding one means widening the extraction in the same
  commit.
- **`DRIVES` sets `SEM_FAILCRITICALERRORS`** for the enumeration.
  `GetVolumeInformationA` on an empty floppy otherwise trips the 9x
  critical-error handler, a modal dialog on the user's screen raised by a
  read-only call. Without `probe=1`, removable and CD drives are listed by
  letter and type only, and media is not touched (a real floppy seeks
  audibly, and an empty CD retries for seconds).

### The ui lane, as gremote answers it

Four ops over the same handlers the client runs. `win/ui/uiengine.cpp` is
shared and knows neither wire; each exe supplies a `UiLink` that turns the
engine's calls into its own frames (`win/ui/uilink.h`).

| Op | Request headers / body | Reply | Errors |
|---|---|---|---|
| `TREE` | as `UITREE`, minus `inproc` | `DATA` records, then `OK nodes=, walk=, enriched=, dropped=, too_deep=, self=` | as `UITREE`, plus `inproc_unsupported` |
| `SHOT` | as `UISHOT` | `DATA` chunks of a BMP, then `OK w=, h=, bpp=, bytes=` | `automation_off`, `no_memory`, `failed` |
| `RUN` | as `UIRUN`; the body is the step list | `DATA` lines, one per step that ran, then `OK done=` or `ERR code= step= done= detail=` | as `UIRUN` |
| `CLIP` | `op=get\|set`; a set carries the text as the body (CP1252) | get: `DATA` text, then `OK bytes=` and `truncated=1` if cut; set: `OK bytes=` | `automation_off` (a set needs level 2), `bad_request`, `too_big`, `busy`, `no_clip_text` (something that is not text is on the clipboard), `failed` |

- **`STOP` is not `CANCEL`, and both exist.** `CANCEL` promises the request
  will never be answered. A step list needs the opposite: a list that failed
  at step 5 still ran four steps the caller has to hear about, so `STOP` acks
  and the target answers `cancelled` with its partial report. Both raise the
  same stop flag and differ only in whether the reply is suppressed. If `STOP`
  alone raised it, a cancelled walk would run to its deadline with its replies
  dropped and every ui request behind it answered `busy`. There is a third
  raiser that is not on the wire: the driving indicator's Stop button and
  chord (Ctrl+Alt+Shift+F11), pressed at the keyboard
  (`win/automation/indicator.cpp`). The request still answers `cancelled` to
  whoever sent it.
- **`STOP` belongs to the session, not the control lane**, for the reason
  `CANCEL` does: it concerns the lanes, and the session owns them, and it
  needs an ungated `Responder` or its ack is suppressed along with the
  target. The id is compared against the lane worker's in-flight id under the
  lane's lock, which also covers a request that is queued and not yet started.
- **The stop flag reaches all four ops.** `NodeSink::onNode` and
  `ByteSink::write` return `bool` and `TreeWalker` has `WALK_STOPPED`, so a
  stopped walk or capture ends at the next node or strip.
- **One request in flight, and `ERR busy` otherwise.** The ui worker is a
  `LaneWorker` with `onThreadStart`/`onThreadStop` hooks. It forces its message
  queue into existence, calls `CoInitialize`, installs the call deadline and
  builds its `UiContext` on that thread, because every member is apartment- or
  thread-bound. There is no pump mode: `idle()` drains the queue with
  `PeekMessage` on every pass of the loop the lane already runs.
- **The event feed starts with the first request and stops after about three
  seconds without one.** A system-wide `SetWinEventHook` left installed would
  wake gremote on every window event on the machine, with no request pending.
- **`inproc` is refused, not ignored.** gremote does not carry the in-process
  tier, which needs `HOOKDLL.DLL` beside the exe and an injection deny list
  with no force escape. A caller that asked for that tier and silently got the
  out-of-process one would read an empty list box as empty.
- **The clipboard obeys the automation level**: a read needs 1, a write needs
  2, and both need the op declared (`HELLO clip=`). Text is CP1252 both ways;
  a character the code page cannot carry is refused on the Python side
  instead of arriving as `?`.

### The ui lane, as built in the client

These are the frame types the client answers (`win/ui/`). gremote reuses the
same handlers behind the shorter names above.

| Op | Request headers / body | Reply | Errors |
|---|---|---|---|
| `UITREE` | `scope=desktop\|foreground\|pid`, `pid`, `max_nodes`, `text`, `msaa`, `hidden`, `call_ms`, `timeout_ms`, optional `wait_for=` + `wait_ms`, optional `settle_ms`; or `acc=1` + `target=` for one control's MSAA items; or `inproc=1` + `target=` + `items=` for the in-process tier | `UIENT` records with `n=` per frame; `UIEND nodes=, walk=complete\|deadline\|maxnodes\|stopped, enriched=, dropped=, too_deep=, self=` | `bad_selector`, `not_found` (+`step=`), `ambiguous` (+`detail=` and up to three `cand1..3=`), `truncated`, `no_target`, `no_msaa`, `no_memory`, `busy`, `automation_off` |
| `UISHOT` | `x`, `y`, `w`, `h` (a width and a height), `bpp` | `UIDAT` chunks of a native-depth BMP; `UIEND w=, h=, bpp=, bytes=` | `no_memory`, `failed` (`detail=` says which) |
| `UIRUN` | `timeout_ms`, `step_ms`, optional `settle`; the body is the step list, one step per line: a verb, then TAB-separated `key=value`, every value percent-encoded | `UIEND status=, done=, step=, detail=, cand1..3=`, and a body of one `i= status= ms= hit= detail= part=` line per step that ran, plus `released=1` when the list left something held | `bad_steps` (+`detail=`), `cancelled`, `script_timeout`, `timeout`, `focus_lost`, `bad_key`, `bad_char`, `refused_self`, `no_window`, `not_foreground`, `occluded`, `not_visible`, `not_edit`, `no_item`, `ambiguous_item`, `no_text_match`, `ambiguous_text`, `prompted`, `still_open`, `refused_chord` (the indicator's own cancel chord, which a synthesised key would fire exactly as a real one does), plus every `UITREE` error for the resolution it does |
| `UICLIP` | as `CLIP` | as `CLIP`, through `UIDAT`/`UIEND` | as `CLIP` |
| `UICANCEL` | `id=` of the running list | none of its own; the run's `UIEND` carries `cancelled` | ignored and logged when `id` is not the one running |

**`UICANCEL` is `RC_LANE_IMMEDIATE`, not `RC_LANE_DESKTOP`.** The desktop
worker is the thread running the list it is meant to stop, so queued behind it
the cancel would arrive when the list had ended. It raises a flag the runner
reads between steps and inside every wait.

- **Every request ends in exactly one `UIEND`**, including the ones refused
  before they run and the ones still queued when the worker stops. Silence
  costs the bridge its whole timeout and tells it nothing.
- **`UIENT` records are length-prefixed, not `key=value` lines.** A window's
  text comes back through `WM_GETTEXT` and can contain anything someone typed
  into an Edit control, newlines included; a line format would yield three
  plausible records where there was one control. The encoding is in
  `win/ui/uirec.h` and the parser in `bridge/wire/uirec.py`, pinned against
  each other by `tests/python/guest/test_uirec_agreement.py`.
- **No handle crosses the wire.** A record carries `src`, `path`, `parent`,
  `ctrl` and `child`, never an `hwnd`: handles are meaningless across a
  session and 9x reuses them. The bridge computes a `sel` selector per record
  and the agent addresses controls with that. A stale selector is a clean
  `not_found`. See `UIAUTOMATION.md`.
- **`ambiguous` is an answer, not a failure to try.** It carries the count,
  because the count tells the caller whether the `:nth(n)` it is about to
  write exists. Clicking the first of four buttons called OK is the outcome
  this lane exists to refuse.
- **The waits are headers and steps, not ops**: `wait_for`/`settle_ms` on
  `UITREE`, `settle` on `UIRUN`, and `waitfor`/`waitgone`/`waittext`/`idle` as
  verbs inside a step list. A failed wait is the guard, since a list has no
  branching and the agent is the control flow between lists.
- **One worker, one request.** The desktop worker services its queue
  serially, so "one in flight per lane" holds without a separate gate; a
  caller more than four requests ahead gets `busy`.
- **A step list's `focus` verb** raises the window containing `target` and does
  nothing else. `click` and the typing verbs raise what they need, so `focus`
  exists for the case where pressing something would be wrong, such as a
  `UISHOT` of a window that is behind another. It cannot be quiet: on 9x a
  window cannot be raised across a process boundary without being activated.
  `Input::focus` relaxes `SPI_SETFOREGROUNDLOCKTIMEOUT` around that one call
  and restores it.

## Python client

A blocking-socket package, `gremote/` at the repo root, with no asyncio. One
reader thread dispatches frames to waiting calls by id, and a heartbeat thread
sends `PING` every 10 seconds when the socket has been quiet, sharing the send
lock with requests, so a slow `exec` never looks like a dead client. Tests are
in `tests/python/remote/`.

```python
from gremote import Remote

with Remote("192.168.1.50", secret="...") as r:
    res = r.exec(r"C:\WINDOWS\COMMAND.COM /c mem", timeout=20)
    print(res.text(r.oemcp), res.exit)         # OEM codepage from HELLO

    r.put(r"C:\TEMP\GR\hello.txt", b"hello\r\n")
    print(r.get(r"C:\TEMP\GR\hello.txt").data)

    r.ship("build/win/gaston.exe", r"C:\Gaston\gaston.exe")  # kill, put, relaunch

    for p in r.ps():
        print(f"{p.pid:08x} {p.exe}")

    r.launch(r"C:\WINDOWS\NOTEPAD.EXE")
    tree = r.tree(wait_for="Notepad")         # control tree with selectors
    run = r.run([{"click": "Notepad Edit"}, "hello",
                 {"wait_text": "Notepad Edit", "text": "hello"}])
    if not run.ok:
        print(run.status, [(s.index, s.status, s.detail) for s in run.steps])

    open("shot.png", "wb").write(r.png())     # needs Pillow on this side
```

`ExecResult` has `.output` (bytes), `.exit`, `.text(encoding)`, `.truncated`,
`.timed_out` and `.via_shell`. `exit` means something only when `via_shell` is
false.

| Method | Does |
|---|---|
| `Remote(host, secret, port=7401, ...)` | Connect and authenticate on entering the `with` block (or `connect()`). `r.hello` holds the `HELLO` headers, `r.acp` and `r.oemcp` the decoded codepages. `deflate=True` offers compression; the server accepts it only on a slow link. |
| `exec(command, timeout=20.0, cwd="", shell="")` | Run a command and wait. `timeout` is the guest's, in seconds. Without `shell` the program is spawned directly. |
| `launch(command, cwd="", show=1)` | Start a program and return its pid without waiting. |
| `ps()`, `kill(pid, force=False)` | List processes; end one. See `KILL` refusals for what `force` does and does not lift. |
| `ls(path)`, `stat(path)`, `get(path, max_bytes=0)`, `drives(probe=False)` | Read the disk. `get` returns `FileBytes` with `.verify()`. |
| `put(path, data: bytes)` | Write bytes to a path. Returns the byte count. |
| `mkdir`, `rm`, `rmdir`, `rmtree`, `mv` | Mutations. `mv` refuses an existing target. `rmtree` is a Python-side walk. |
| `ship(local_path, remote_path, relaunch=True)` | Replace a program on the box: end what runs from the target, `put`, verify the size, relaunch. A running exe is locked on 98, so a plain `put` over a live image fails, and Wine does not lock the image, so this trap cannot be seen under Wine. |
| `self_update(local_path)` | Replace the server itself. See below. |
| `sysinfo()`, `reboot(mode="reboot")` | Memory and uptime; restart, log off or power down. |
| `tree(scope="desktop", ...)`, `run(steps, ...)`, `stop(id)` | The desktop. `tree()` returns `UiTree` with `.nodes` and `.selectors`, in the guest's walk order, and `.find(text)`. `run()` takes the `input` tool's JSON. |
| `shot(...)`, `png(...)` | A BMP, or a PNG converted on this side. |
| `clipboard(text=None)` | Read the clipboard, or replace it when `text` is given. |
| `ping()`, `cancel(id)`, `request(op, headers, body)`, `stream(...)` | The protocol itself, for ops the helpers do not cover. |

- **The desktop ops mirror the client's.** The handlers are the same code
  (`win/ui/uiengine.cpp` behind `UiLink`), and the Python reuses the bridge's
  own record parser, selector builder, step compiler and key table
  (`bridge/agent/steps.py` and `bridge/wire/`). A step list that works through
  the `input` tool works here, and a malformed one is refused on this side
  before anything is sent. `run()` defaults to a 120 s list and 30 s per step
  and the server clamps both to its `[ui]` ceilings.
- **`run()` does not raise on a failing list.** It is the one place this
  package departs from "an `ERR` is an exception". A list that failed at step
  5 still ran four steps the caller has to hear about, and the report is in
  the `DATA` frames an exception would discard. Branch on `StepRun.ok`.
  `bridge/services/ui.py` makes the same exception for the same reason.
- **`stop()` is not `cancel()`.** `cancel` is `Tflush` and its ack means the
  request will never be answered. `stop` promises only that the work stops,
  and the target comes back `cancelled` with whatever it had.
- **`shot()`'s ceiling is enforced as frames arrive**, on the reader thread.
  By the time the caller has them, the memory is already spent.
- **Errors.** A refusal raises `Refused` with `.code`. `RemoteError`,
  `Timeout`, `Disconnected`, `Cancelled` and `Unencodable` are the other
  failures. A connect that meets `busy` retries for `busy_retry_s` (8 s), since
  releasing the single client slot is not instant.

## Where things go on a target machine

The release unpacks gremote into `C:\GREMOTE\`: `GREMOTE.EXE`, `GUPDATE.EXE`
and `gremote.ini`. A development guest runs both programs from `C:\GASTON\`:

    C:\GASTON\      the client (gaston.exe, gaston.ini, its view templates and
                     logs) and the server beside it (gremote.exe, gremote.ini,
                     gupdate.exe, gremote.log, gremote.prv)
    C:\WORK\        the client's work root, and nothing else. Conversation
                     folders live under it; it must never contain either
                     program, or the client mirrors itself to the bridge
    C:\TEMP\GR\     scratch for a test session, and the only place a test
                     may write. Emptied at the end of the session that
                     made it

Anything a test leaves outside those is a bug in the test. The server's
directory must hold `gupdate.exe`, because `UPDATE` is refused unless it sits
beside the running image.

If the client declares no work root, nothing is invented: the agent is told
to ask, and told that a drive root is never the answer.

## Safety of the test box

- **Self-update keeps a way back.** A caller `PUT`s the new build to a staging
  path and sends `UPDATE`. The server validates it, starts `gupdate.exe` and
  stops. `gupdate` waits for the old process to let go, renames `GREMOTE.EXE`
  to `GREMOTE.OLD`, puts the new image in place and launches it. If the new
  image does not stay up, `gupdate` restores `GREMOTE.OLD` and launches that.
  `gremote/ship.py`'s `self_update` reconnects and reports what answered,
  because the machine stops being able to speak for itself in the middle of
  this. `ship()` cannot replace the server: gremote's own pid is never
  killable.
  - **Why a second exe.** A copy of the server would carry libwire, libexec,
    libfs and Winsock into the one program whose job is to still work when the
    server does not. `gupdate` links `libcore` alone.
  - **How it knows the old process is gone: two polls.** A running `.exe` is
    locked on Windows 98, so "can I open the destination for writing" is asked
    directly, which needs no pid and no `OpenProcess`. The relaunch needs a
    second fact, because gremote is single-instance and a copy started while
    the old one lives exits silently, which would read as an update that
    changed nothing. So it also waits for the named mutex
    `GastonRemoteSingleInstance` to disappear. Wine does not lock a running
    image, so under Wine only the mutex test says anything; on the guest both
    do.
  - **The wait is bounded and its timeout is not silent.** 60 seconds by
    default (`wait_ms`, 1 to 600 s). When it expires nothing is written, and
    the destination is launched anyway: either the old process is alive and
    the launch hits the mutex, or it died holding the image and the launch is
    the recovery. Every failure path in `gupdate` ends with something started
    and a line in `GUPDATE.LOG`.
  - **Rollback covers a load failure, not a silent one.** `gupdate` can tell
    that a new image failed to load; it cannot tell that one loaded and never
    answered. `GREMOTE.OLD` is one rename away at the keyboard.
- **`UPDATE` is not a remote quit.** The server stops only after it has found
  the updater beside the exe, resolved its own image path from the loader,
  been given a source that exists, differs from that image and reads as a
  32-bit PE, and successfully started the updater. Any failure is an `ERR`
  with the server still running. The destination is never a header; it is
  always the running image. There is no spelling of `UPDATE` that means
  "stop".
- **`REBOOT`** exists for a wedged client. `ExitWindowsEx` needs no privileges
  on 9x. The `OK` goes out before the call because on success the call does
  not return. The signal that a reboot did not happen is that the machine is
  still up and the server still answers on the same socket, with `control:
  Windows refused the shutdown; this machine is staying up and the server is
  still listening` in the log. The op must never end this process while that
  call is in flight (see [Services and lifecycle](#services-and-lifecycle)).
- <a id="autostart"></a>**Autostart.** The tray menu's **Start at boot** item
  writes `HKLM\Software\Microsoft\Windows\CurrentVersion\RunServices`, value
  `GastonRemote`, set to the quoted path of the exe that is running
  (`TrayService::bootEntry`), and unticking it deletes the value. `RunServices`
  starts before anyone logs on, which is what makes the machine reachable
  after a reboot, and `RegisterServiceProcess` (resolved dynamically) with
  `survivesLogoff()` keeps it running across logoff. The program writes its
  own entry because a fixed `.REG` names one folder and fails silently at
  every boot when the install is anywhere else; the release ships no `.REG`.
  The registry API is loaded with `LoadLibrary`, not imported.
- **Out of band, nothing.** An in-guest server dies with the guest; a smart
  plug or PiKVM is the answer to a blue screen, not gremote.
- **Two desktop drivers is a hazard, not a guarded case.** The client and
  gremote can both be running and both driving. `Input::isOurs` compares pid,
  so it refuses only its own process.

## Operations

**Read `GREMOTE.PRV`, not `GREMOTE.LOG`.** `.LOG` is the run that came up after
the reboot; `.PRV` is the one that went down. `rc_log_open` renames the old
file at startup, which is the only reason a crashed run leaves evidence.

The line that says a session end was handled correctly:

    app: the session-end handler is returning to Windows after N ms; this
    process stays up to drive the shutdown it asked for

`nothing below this line is ours` in its place means somebody else asked for
the shutdown, which is also correct. Two lines appear only when the shutdown
did not happen:

    gremote: the shell is still gone a minute after the session end, ...
    gremote: three minutes after the session end this machine is still here,
    so nothing is left to drive; exiting so a new copy can be started

On that path `GremoteApp` arms a 15 second timer in `stopServices()` and quits
when `Shell_TrayWnd` returns, or after three minutes regardless. The shell
signal alone is not enough: a failed power-off lands on the logon prompt,
where Explorer is not running either, and the single-instance mutex stays
held until this process exits.

**A ui-lane thread that cannot be stopped makes the box unrecoverable over
the wire.** A `REBOOT` asked of a box with an abandoned ui-lane thread does
not complete: no session end is signalled, the three-minute watch never arms,
the heartbeat never fires because its reader is the blocked thread, and the
box holds its single session slot against a peer that is gone. Power-cycling
is the way back. A log line like `thread: the ui lane did not stop within
5000ms` is the warning.

**`tray.cpp` logs the first line of each kind and then every eighth**, so a
reading that expects one line per event will under-count.

## Building

- Object files mirror the source tree: `win/app/input.cpp` to
  `$(BUILD)/obj/app/input.o`.
- Source lists are explicit per target, not pattern discovery. The object
  list is derived from the source list.
- Libs are built with `wlib -q -b -n` into `$(BUILD)/lib/`, and a target
  lists a lib among its inputs like an object. `wlib` names each member by
  the full source path, so `a/x.o` and `b/x.o` coexist.
- `make check` is parameterised by EXE / MAP / CAP and runs for every shipped
  image. The committed-at-load budgets are in `win/Makefile`, with the reason
  for each.

## Memory budget

`gremote.exe` runs next to the client it is testing, so its footprint shows up
in every measurement taken while it runs.

- Five threads (reader, sender, job, fs, ui) with explicit small stack
  reserves in `_beginthreadex`.
- One 64 KB inbound frame buffer, one bounded out queue, a screenshot strip
  buffer and exec's 8 KB chunk. No per-request heap growth; streaming
  everywhere. The output cap is a parameter (`ExecOptions::maxOutput`;
  gremote takes `[exec] max_output_kb`, the client passes 32 KB).
- `TrayService` holds SHELL32 only while the icon is up, resolved with
  `LoadLibrary`/`GetProcAddress`, so the static import count stays at three
  DLLs.
