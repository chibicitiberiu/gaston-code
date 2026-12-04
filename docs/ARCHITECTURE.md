# Gaston Code architecture

How the system is put together: the two programs and the one connection
between them, the wire protocol, what happens during a turn, how each side
is structured, file sync, and the constraints the client is built under.
Permissions, desktop automation and gremote each have their own document;
this one summarises them and links there.

## Overview

```
Windows 98 machine                          Linux host
------------------------------------        --------------------------------------
gaston.exe (win/)                           bridge (bridge/, Python, asyncio)
  MSHTML transcript, menus, bars              Claude Code via claude-agent-sdk
  runs commands, reads and writes files       in-process MCP server "machine"
  reads and drives the desktop                markdown -> transcript records
  scans its work folder for sync              sync engine and baseline
        |                                     permission desk and classifier
        |   one TCP connection, dialled       OCR, image conversion, codepage fold
        +---- out by the client ------------> listens on port 7890
              length-prefixed text frames
```

The model runs on the Linux host. The bridge starts one Claude Code session
per connected machine through the Agent SDK and gives it a tool server named
`machine` whose tools act on the Windows 98 box over the socket. Claude Code's
own file tools (`Read`, `Write`, `Edit`, `Glob`, `Grep`) work on a mirror of
the client's work folder on the host, and the sync layer keeps the two copies
equal.

gremote (`win/remote/`, `gremote/`) is a separate server for the same Windows
machine, built from the same static libraries, for driving it from a Python
script. It is described in [REMOTE.md](REMOTE.md).

## The two halves and how they connect

**The client** is one executable, `gaston.exe`, written in C++98 for Open
Watcom and linked as a Win32 GUI program that loads on Windows 95/98. It reads
`gaston.ini` beside itself, dials the bridge at the configured host and port,
and keeps that one connection for everything: the transcript, permission
prompts, tool calls and file transfer. It needs no inbound port, no stable
address and no discovery.

**The bridge** is a Python process (`gaston-bridge`, or `python -m
bridge.server` from a checkout). It listens on one port (default 7890),
checks a shared secret, and serves any number of machines, one session each,
keyed by the random machine id the client keeps in `machine.id`. A second connection from a machine id that is already attached
is refused with `busy`; the client's single-instance mutex refuses a second
copy on the same machine before it gets that far.

Design rules that shape both sides:

- **The guest transforms nothing.** Markdown parsing, pagination, image
  conversion, OCR, JSON and codepage folding all happen on the bridge. The
  client makes syscalls and moves bytes. The two exceptions are compression
  (deflate on the wire) and the sync layer's single-pass text/binary
  classification with CRLF normalisation, which saves a second read of each
  file on a slow disk and is pinned against the bridge by agreement tests.
- **The client declares OS facts; the bridge holds none.** Path rules,
  codepages, protected system paths, trusted and dangerous programs arrive at
  the handshake. The bridge matches them as opaque patterns. The per-shell
  grammar in `bridge/profiles/<shell>.toml` is the one exception.
- **Tool names are OS-neutral.** The tools are `mcp__machine__exec`,
  `mcp__machine__list_dir` and so on. Where the OS matters it is a runtime
  branch: the bridge picks `command.com` or `cmd.exe` per call from the
  client's tool inventory (`bridge/agent/toolrules.py`, `shell_command()`).
- **No JSON on the guest.** Frames are flat `key=value` headers and a raw
  body.

**Reconnect.** When the bridge is down the client shows a status-bar message
and a disabled input box, and retries on a `WM_TIMER` with backoff 1, 2, 4,
8 and then every 15 seconds (`win/app/reconnect.cpp`). A reconnect sends a
fresh `HELLO`; the bridge re-issues live state (the permission bar, the sync
halt bar, a running turn's status) instead of replaying frames. Nothing is
buffered for replay, so `EXEC` and `SYNC*` are never delivered twice. The
bridge closes a guest that has been silent for 90 seconds; the client sends
`SYNCDIRTY` or `PING` at least every 30 seconds to stay inside that.

**Security.** The secret travels in clear and grants everything at once:
approving prompts and feeding tool results to the model. This is an accepted
risk on a trusted LAN segment; bind the bridge to that segment's interface.

## The wire

### Framing

```
frame   := uint32le(len) payload            len <= 65536
payload := TYPE "\n" *(key "=" value "\n") "\n" body
```

`TYPE` is upper case. Headers are flat `key=value` lines ending at a blank
line; the body is raw bytes. The codec is `win/wire/frame.{h,cpp}` on the
client and `bridge/wire/frame.py` on the bridge, and neither knows any frame
types: those belong to each protocol built on it (`win/net/frameproto.*`,
`bridge/wire/protocol.py`).

| Limit | Value |
|---|---|
| Frame | 64 KB (`RC_MAX_FRAME`, `MAX_FRAME`) |
| Type | 31 characters |
| Headers per frame | 16; `HELLO` alone may carry 48 |
| Header key | 31 characters |
| Header value | 255 bytes after encoding |

Header values are percent-encoded: the bridge escapes `%` and every byte
outside `0x20..0x7E`, after folding the text to the connection's codepage.
The client's decoder accepts any `%XX`. Folding is lossy, so sync paths
travel in frame bodies as the raw bytes the owning side holds; a path's
identity is its bytes, not its decoded text.

A malformed frame drops the link on both sides: a length over the cap, a
header line without `=`, a limit exceeded, a duplicate header key. A byte
stream whose framing is in doubt is never resynchronised. An unknown but
well-formed `TYPE` is different: the bridge replies `ERROR unknown_type` and
keeps the link, and the client logs it and drops the frame. So adding a frame
type is not a flag day.

### Handshake

1. The client sends `HELLO` with its capability headers and, in the body, its
   tool inventory.
2. If `HELLO` said `prefs=1`, the client sends `PREFS` next: its settings as
   `key=value` lines (default mode, the execution-mode table, page size, sync
   choices, and the protected, trusted and dangerous lists). The bridge waits
   for it before building a session.
3. The bridge checks, in order: `ver` equals the protocol version (3),
   `max_frame` equals 65536, the secret matches, and every capability value is
   one it knows (`bridge/handshake.py`, `bridge/files/caps.py`).
4. It attaches the machine (new or returning), starts or resumes the
   conversation, and sends `READY`, then the `OPTION` batch (models, effort,
   modes, commands, the work folder), then any live state, then starts a sync
   pass.

`HELLO` carries up to 39 headers, one per fact or capability, each a small
integer or a short string. They are never packed into bit fields: a bit can
only say yes or no, and an unknown value must be distinguishable from a clear
bit so the bridge can refuse it.

| Group | Headers |
|---|---|
| Connection | `ver`, `secret`, `max_frame` |
| The machine, for the system prompt | `os`, `cpu`, `mem_kb`, `mem_free_kb`, `screen`, `disk_free_kb`, `sync_root`, `temp` |
| Identity and resumption | `machine`, `sess`, `conv` |
| Codepages | `acp` (ANSI, used for file names and text), `oemcp` (console output) |
| Path and filesystem rules | `case`, `devices`, `trailing`, `illegal`, `eol`, `shortnames`, `dirreserve`, `workreserve`, `maxpath`, `maxcomp`, `maxdepth`, `maxfiles`, `manifest` |
| Transport | `deflate` |
| Operations this build answers | `automation` (0 none, 1 read the screen, 2 drive it), `keys` (key-name table version), `ops` (file mutations and `launch`), `clip` (clipboard), `prefs` (a `PREFS` frame follows) |
| Transcript | `markup` (renders records itself), `blocks` (record vocabulary version), `toolmax` (how much tool output to send), `maxblock` (largest record it accepts) |

`os`, `screen`, `disk_free_kb`, `sync_root`, `temp`, `machine`, `sess`,
`conv` and `prefs` are sent only when there is a value. The client builds the
list in `rc_net_start` (`win/net/net.cpp`). The constants are in
`win/net/caps.h` and mirrored in `bridge/files/caps.py`;
`tests/python/guest/test_guest_caps.py` compares the two, and
`tests/python/meta/test_hello_headers.py` keeps the 48-header budget the same
on both sides.

An absent capability means the deployed Win9x client, so the defaults are
the restrictive values: DOS device names, case folding and CRLF, never the
reverse. `automation` is the exception and defaults to 1; the client itself
refuses a screen operation it does not allow, so that guess is caught where
it matters. A value outside the known set or range is refused (`bad_caps`); so
is an ANSI or OEM codepage the bridge has no mapping for. `eol=2` (CR) is a
legal declaration the bridge cannot honour, and is refused at the handshake
rather than failing on every file.

The `HELLO` body is the tool inventory from `win/app/tooldet.cpp`: one row
per observed fact, `<name> <kind> <bytelen> <value>`, where `kind` is `env`
or `file`. The client probes what `tools_detect.ini` (and the user's
`tools.ini`) tell it to look for and reports raw observations;
`bridge/agent/toolrules.py` decides what they mean. It rides in `HELLO`
because the system prompt is built during the handshake.

Handshake refusals, each an `ERROR` frame followed by a close:

| Code | Meaning |
|---|---|
| `expected_hello`, `hello_timeout` | first frame was not `HELLO`, or none within 10 s |
| `expected_prefs`, `prefs_timeout` | `HELLO` promised `PREFS` and something else came, or nothing |
| `bad_version`, `bad_frame_cap` | protocol version or frame cap differs |
| `bad_secret` | wrong secret |
| `bad_caps`, `bad_prefs` | a capability or setting the bridge cannot honour |
| `bad_mem` | `mem_kb` is not a number |
| `busy` | this machine id is already attached |
| `protocol` | a framing error anywhere in the connection |

In-session `ERROR` codes leave the link up: `unknown_type`, `corrupt_frame`
(an `enc=deflate` body that would not inflate), `turn_busy` (`INPUT` while a
turn runs), `halted` (`INPUT` while a sync conflict is unresolved),
`bad_session` (`SWITCH` to an unknown id), `bad_attach` (an attachment outside
the work folder), `bad_offset` and `bad_limit` (a malformed `GETBLOCKS`).

### Frame types

Requests that expect an answer carry an `id` that the answer echoes. The
bridge prefixes it by subsystem (`x` exec, `s` sync, `f` files, `p`
processes, `u` desktop).

| Purpose | Client to bridge | Bridge to client |
|---|---|---|
| Handshake and settings | `HELLO`, `PREFS` | `READY`, `ERROR`, `PREFSACK` |
| The turn | `INPUT`, `INTERRUPT` | `TURN` (`state=start\|end\|error`), `NOTICE`, `STATUS` |
| Transcript | `GETBLOCKS` | `TEXT` (`mode=live\|append`), `RANGE`, `RANGEEND`, `GREW` |
| Export | `EXPORT` | `EXPORTSTART`, `EXPORTDAT`, `EXPORTEND` |
| Chats and options | `GETSESSIONS`, `SWITCH`, `NEWSESSION`, `SETMODEL`, `SETEFFORT`, `SETMODE`, `SETWORK` | `SESSIONS`, `SESSION`, `SESSIONSEND`, `SWITCHED`, `OPTION`, `OPTIONSEND` |
| Permissions | `PERMREPLY`, `GETLISTS` | `PERMREQ`, `PERMSTATE`, `PERMWAIT`, `PERMEND`, `LISTENT`, `LISTEND` |
| Sync | `SYNCDIRTY`, `SYNCENT`, `SYNCEND`, `SYNCPUTACK`, `SYNCMKDIRACK`, `SYNCDAT`, `SYNCDATEND`, `RESUME` | `SYNCSCAN`, `SYNCPUT`, `SYNCPUTEND`, `SYNCGET`, `SYNCMKDIR`, `ATTGET`, `HALT`, `HALTEND` |
| Commands | `EXECOUT`, `EXECRESULT` | `EXEC`, `EXECKILL` |
| Processes | `PSRESULT`, `PSKILLRESULT`, `PSLAUNCHED` | `PSLIST`, `PSKILL`, `PSLAUNCH` |
| Files anywhere on the machine | `FSDAT`, `FSDATEND`, `FSPUTACK`, `FSENT`, `FSENTEND`, `FSDRIVE`, `FSDRIVEEND`, `FSOPEND` | `FSGET`, `FSPUT`, `FSPUTEND`, `FSLS`, `FSDRIVES`, `FSMKDIR`, `FSMV`, `FSRM`, `FSRMDIR`, `FSCOPY`, `FSSTATS` |
| The desktop | `UIENT`, `UIDAT`, `UIEND` | `UITREE`, `UISHOT`, `UIRUN`, `UICLIP`, `UICANCEL` |
| Link | `STAT`, `PING` | `PONG` |

`ATTGET` fetches a file the person attached, named by an opaque token, and is
answered with `SYNCDAT`/`SYNCDATEND`. The bridge also answers `RULES` (the
permission rules as a transcript block), which the current client does not
send.

`tests/python/meta/test_frame_contract.py` checks that every type the bridge
sends has a handler in the client's dispatch tables.

### Client lanes

On the client, a frame's type decides which thread handles it. The decision
is a table, `RC_LANE_TABLE` in `win/net/frameproto.cpp`, not a branch in the
transport.

| Lane | Thread | Types | Why |
|---|---|---|---|
| UI | window thread, via `PostMessage(WM_RC_FRAME)` | everything not listed below | transcript, bars, menus |
| JOB | RPC worker, one slot | `EXEC` | a command may run two minutes; a second one is answered busy, not queued |
| STREAM | RPC worker, bounded queue drained before the job slot | `SYNC*`, `ATTGET`, `FS*` | milliseconds of bounded file I/O that must not wait behind a command |
| IMMEDIATE | reader thread | `EXECKILL`, `PSLIST`, `PSKILL`, `PSLAUNCH`, `UICANCEL` | must work while the job slot is stuck; never touches another process's message queue |
| DESKTOP | desktop worker (`UiService`) | `UITREE`, `UISHOT`, `UIRUN`, `UICLIP` | cross-process `SendMessage` and waits, kept off both the reader and the window thread |

### Compression

A frame body is either raw or deflated, marked by `enc=raw|deflate`. The
library is miniz 11.0.2, vendored at `win/third_party/miniz/`.

- One persistent deflate stream per direction, flushed with `Z_SYNC_FLUSH`
  after each frame, 32 KB window. A persistent stream measured about 1.3
  times better than compressing each frame alone. The streams are reset only
  on reconnect.
- Level 6 from the bridge (the host pays), level 1 from the client (a
  Pentium-class CPU pays).
- Per payload, both sides skip bodies under 64 bytes and compress only when
  the measured link speed is below half the measured deflate throughput, so
  once measured a LAN sends raw and a slow link compresses. Until there is a
  measurement both sides compress. The client measures link speed from the
  receive time of large frames and its own deflate speed, and reports both in
  `STAT` (`bps`, `deflate_bps`); the bridge uses those two numbers, assuming
  800,000 bytes/s of deflate before the first `STAT`.
- The client offers only its bulk types for compression: `EXECOUT`,
  `SYNCDAT`, `SYNCENT`, `FSDAT`, `FSENT`, `UIDAT`, `UIENT`
  (`rc_frame_compressible`). `HELLO` and `PREFS` are never compressed: the
  bridge reads them before it has a stream to inflate with.
- Streaming text is coalesced before it is framed: about 10 Hz on a fast
  link, 600 ms on a link under 250 KB/s, aiming at 2 KB per frame, which is
  where deflate's ratio levels off (`bridge/wire/coalesce.py`).

The client declares `deflate=1`. The bridge records the value and does not
consult it when deciding whether to compress.

## A turn, end to end

1. **Input.** The person types and presses Send. The client sends `INPUT`
   with the text and any attachments. The bridge refuses it with
   `turn_busy` if a turn is running, or `halted` if a sync conflict is
   waiting for Continue.
2. **The prompt.** `TurnRunner` (`bridge/services/turn_runner.py`) takes the
   turn lock, prepends any notices the sync layer owes the agent, fetches
   attachments (`ATTGET`), and hands the message to the Claude Code session.
3. **Streaming.** Text deltas go through a coalescer into the markdown
   parser (`bridge/view/blocks.py`), which turns them into records. The block
   still being written is sent as `TEXT mode=live`, replacing the open block
   on screen; each finished block is appended to the transcript and sent as
   `TEXT mode=append`. A reader who has paged back receives `GREW` with the
   new total instead.
4. **A tool call.** Claude Code calls, say, `mcp__machine__exec`. Before it
   runs, the SDK's `can_use_tool` callback reaches the permission desk
   (`bridge/agent/permdesk.py`). The desk commits the conversation's work
   folder if this is its first tool call, classifies the call into categories
   (`bridge/agent/categories.py`), and applies the conversation's execution
   mode: Off refuses, Allow passes, Check asks a second model, Ask raises the
   bar. The bar is `PERMREQ` plus a permission card in the transcript;
   `PERMREPLY` answers Allow, This chat, or Deny. An unanswered
   prompt is denied after 600 seconds, or 60 seconds after the machine
   disconnects.
5. **Sync before running.** For `exec`, the bridge first runs a sync pass and
   waits for it, so files the agent wrote into the mirror are on the machine
   before the command sees them.
6. **The command.** The bridge sends `EXEC` with the command, the shell and a
   timeout. The RPC worker runs it, streams output as `EXECOUT`, and ends with
   `EXECRESULT`. Output past 32 KB is truncated. The timeout defaults to 20 s
   and the client clamps it to 120 s. `command.com` always exits 0, so for
   that shell the bridge wraps the command in a batch file in the client's
   `temp` folder that reports `errorlevel` (`bridge/services/execwrap.py`).
7. **Sync after.** If the command changed files, the client's directory
   watcher notices, waits two seconds for writes to settle, and sends
   `SYNCDIRTY`. The bridge runs a pass that brings the changes into the
   mirror, where Claude Code's own tools see them.
8. **The end.** The bridge sends `TURN state=end` with the result, cost and
   duration. The client clears the open block and re-enables Send.

Stop sends `INTERRUPT`: the bridge kills running commands with `EXECKILL`,
cancels step lists driving the desktop with `UICANCEL`, and interrupts the
session.

## The transcript: records and ranges

The bridge decides what each block **is**; the client decides what it looks
like.

- **Records.** A block is a record: a first line with a kind and bounded
  integer attributes, then payload lines, each a one-letter tag and text, then
  a line holding `.`. Inline runs (code, strong, emphasis) are marked with
  control bytes inside a payload line. The kinds are `para`, `code`,
  `heading`, `bullet`, `numbered`, `quote`, `rule`, `table`, `user`,
  `notice`, `error`, `tool`, `toolresult`, `thinking`, `permission`, `clip`
  and `exportheading` (`bridge/view/blocks.py` `KINDS`, `win/view/render.h`;
  `tests/python/meta/test_block_vocab.py` compares the two).
- **Rendering.** The client turns records into HTML with libview
  (`win/view/`), using templates from `win/resources/view.tpl` and the
  stylesheet `win/resources/view.css`, both loaded from beside the exe so the
  look can change without a rebuild. The result goes into an MSHTML
  WebBrowser control (`win/app/htmlview.cpp`). No markup is built on the
  bridge; `tests/python/meta/test_no_markup_on_the_bridge.py` enforces it.
- **Pages.** The bridge keeps the transcript as an append-only list of
  records (`bridge/view/pages.py`). The client asks for a window with
  `GETBLOCKS offset=<n>|live limit=<k>` and gets `RANGE` (offset, count,
  total, whether the window is live), the records in `TEXT` frames split on
  record boundaries, then `RANGEEND`. The page size is the client's: 90
  records on a 32 MB machine, scaled by memory and by the Small/Normal/Large
  setting, clamped to 20..360 (`rc_page_blocks`, `win/net/net.cpp`). The
  page bar (`win/app/pagebar.cpp`) shows Live, first, previous, next and last.
- **Size.** A record larger than the client's `maxblock` is refused before it
  is sent. Tool output is cut to the client's `toolmax` (1200 characters) on
  the bridge, because that is bandwidth, not appearance.
- **Cache.** `win/app/cache.cpp` keeps what has arrived, so the transcript
  stays readable while disconnected.
- **Export.** File > Export as HTML asks for a path first, then sends
  `EXPORT`. The bridge streams every record in `EXPORTDAT` chunks split on
  record boundaries; the client renders each chunk and writes it straight to a
  temporary file, renamed on a clean `EXPORTEND`. The document is never held
  in memory.

## The bridge

### Process structure

`bridge/server.py` holds `Bridge`, the composition root. It builds the
services in dependency order, each taking what it needs through its
constructor, and keeps a dispatch table from inbound frame type to the
service method that answers it. Per-machine state lives on `GuestSession`
(`bridge/guest.py`), which survives a reconnect and holds the link, the
capabilities, the tool inventory, in-flight requests and sync state. Its
`view` (`bridge/view/transcript.py`) is the conversation: transcript and
coalescers, replaced when the person switches chats.

Bridge-wide data on disk: which conversations this bridge started, and each
conversation's model, effort, mode and folder (`~/.gaston-code`,
`bridge/agent/conversations.py`); the sync baseline under `--sync-state`.

### Services (`bridge/services/`)

| Service | Owns |
|---|---|
| `config.py` | process-wide settings: host, port, secret, directories, timeouts |
| `connection.py` | admission, the `HELLO`/`PREFS` handshake, attach and reconnect, the frame pump, idle reaping |
| `presentation.py` | coalescing, writing records to the transcript, serving `GETBLOCKS` |
| `options.py` | models, effort, modes, slash commands; the `OPTION` batch; `SETMODEL`/`SETEFFORT`/`SETMODE`/`PREFS` |
| `workspace.py` | each conversation's work folder on both sides; `SETWORK` |
| `session.py` | building and resuming Claude Code sessions, the chat list, export |
| `coordinator.py` | `INPUT`, `INTERRUPT`, `SWITCH`, `NEWSESSION`, `RESUME`; quiescing a turn before a transition; re-issuing state on reconnect |
| `turn_runner.py` | running a turn, the sync preamble, attachments in the prompt |
| `permission.py` | the permission desk per machine, `PERMREPLY`, `GETLISTS`, `RULES` |
| `sync.py` | sync passes, the halt bar, conflict resolution |
| `attachment.py` | validating and fetching attachments, converting images |
| `guest_exec.py`, `execwrap.py` | `EXEC` and its results; the exit-code wrapper for `command.com` |
| `guest_fs.py` | `FS*` requests: files at any path |
| `proc.py` | `PS*` requests |
| `ui.py` | `UI*` requests: control tree, screenshots, step lists, clipboard |

Each service belongs to a layer, and
`tests/python/meta/test_service_layering.py` checks that dependencies flow
only downward, through constructors, and that `Bridge` builds them in that
order.

### The agent layer (`bridge/agent/`)

| Module | Role |
|---|---|
| `session.py` | wraps `ClaudeSDKClient`: Claude Code's own `claude_code` system prompt with the machine description appended, an empty allow list, no operator settings (`setting_sources=[]`), only our MCP server (`strict_mcp_config`) |
| `tools.py` | the `machine` MCP server and its tools |
| `machine.py`, `prompts.py` | the system-prompt block describing the machine; all prose is loaded from `bridge/prompts/*.toml` |
| `toolrep.py`, `toolrules.py`, `toolnotes.py`, `profiles.py` | parse the client's tool inventory, decide what is installed, and attach usage notes from `bridge/profiles/<tool>.toml` |
| `permdesk.py`, `permissions.py` | the prompt queue and bar; one prompt at a time |
| `policy.py`, `categories.py`, `cmdguard.py` | execution modes, what a call touches, what a command line reaches outside the work folder |
| `review.py` | the preview of a destructive call, and the second-model checker used by Check |
| `steps.py`, `selectors.py`, `keynames.py` | compiling and checking `input` step lists before they are sent |
| `sessions.py`, `conversations.py` | the chat list and the per-conversation store |

Claude Code's built-in tools offered to the session are `Read`, `Write`,
`Edit`, `Glob`, `Grep`, `Bash`, `WebFetch`, `WebSearch` and `ExitPlanMode`.
They run on the host with the conversation's mirror folder as the working
directory. Their calls reach the same permission desk, except reads inside
the mirror, which the CLI approves itself.

### The `machine` tools

| Tool | Offered when |
|---|---|
| `exec`, `sync_status`, `sync_resolve`, `ps`, `kill`, `get_file`, `put_file`, `list_dir`, `drives`, `toolnote` | always |
| `mkdir`, `copy`, `move`, `delete`, `rmdir`, `launch` | the client declares `ops=2` |
| `ui`, `shot`, `ocr` | `automation=1` or `2` |
| `input` | `automation=2` |
| `get_clipboard` | `automation` 1 or 2, and `clip=1` |
| `set_clipboard` | `automation=2` and `clip=1` |

A tool whose every category the conversation's mode sets to Off is not
registered at all. The MCP server's timeout is 700,000 ms, above the bridge's
own wait (the command timeout plus 30 s, or a step list's limit plus margin),
which is above the client's 120 s clamp: the SDK does not cancel an abandoned
in-process tool call, so the outermost timeout must be the largest.

### The exec test

**A tool earns its place only if `exec` does the job badly.** Every tool's
schema is in every request, so the long tail belongs to `exec`. Those that
pass:

| Tool | Why `exec` is not enough |
|---|---|
| `list_dir` | parsing `dir` is hostile: 8.3 and long names, localised headers, OEM codepage |
| `ps`, `kill` | Windows 98 has no `tasklist` and no `taskkill`; Toolhelp32 is the only route |
| `launch` | `exec` waits for the program to exit, so it cannot start a program to be driven |
| `get_file`, `put_file` | byte-exact, chunked, at any path, outside the mirror |
| `mkdir`, `copy`, `move`, `delete`, `rmdir` | whole trees, the Recycle Bin, and a reason for every refusal |
| `drives` | every drive letter with its kind and free space as structure; a floppy or CD is not touched unless `probe` asks for it |
| `get_clipboard`, `set_clipboard` | the way to read text no window message will give up |
| `sync_status`, `sync_resolve`, `toolnote` | bridge data the machine does not have |

Candidates that fail and stay out: registry reads and writes (`regedit /e`
and `/s` work), INI reads and writes (`get_file`), file search (`dir /s /b`),
and system information (`HELLO` already sends it to the system prompt).

## The client

### Lifecycle

An executable derives from `App` (`win/core/app.h`) and fills its hooks:

```
run(): initialize -> parseArgs -> initializeServices -> startServices
       -> message loop -> stopServices -> cleanup
```

Services derive from `Service`: a constructor that only stores its
dependencies, fallible `init()` and `start()`, then `signalStop()` on every
service followed by `join()` on each. The App holds them as `UniqueObj<>`
members and creates them in `initializeServices()` in dependency order; there
is no registry. A session end (`WM_ENDSESSION`) abandons services unjoined
rather than waiting, because Windows 98 does not continue shutting down until
the handler returns.

`ClientApp` (`win/app/main.cpp`) creates, in order: `OleService` (OLE for
MSHTML), `MainWindow`, `ConnectionService` (the bridge link), and
`UiService` (the desktop worker). It stops them in reverse, `UiService`
first so the client lets go of other applications before anything else is
torn down. Configuration is `gaston.ini`, read once through `IniFile` into
typed structs; an invalid value refuses startup.

### Threads

| Thread | Does |
|---|---|
| Window | message loop, MSHTML, every window; frees frames posted to it |
| Reader | blocking `recv`, parses frames, routes by lane, answers the IMMEDIATE lane; calls no window API except `PostMessage` |
| Sender | the only thread that writes the socket; everyone else queues a built frame and returns |
| RPC worker | `EXEC` jobs, the `SYNC*` and `FS*` stream, the directory watcher, `STAT`/`SYNCDIRTY`/`PING` |
| Desktop worker | `UiService`: tree walks, screenshots, step lists, the clipboard; has its own message queue and COM |
| Indicator | started on the first drive of the desktop: the "Gaston is controlling the desktop" strip and the Ctrl+Alt+Shift+F12 stop chord |

Threads start with `_beginthreadex`, never `CreateThread`. Frame ownership is
explicit: whoever ends up holding a frame frees it, and if `PostMessage`
fails the reader frees it. A connection is single-use; a reconnect builds a
new `Connection`, and a thread that would not stop is leaked rather than
freed under itself.

### Windows

Windows derive from `Window` or `SubclassedWindow` (`win/core/window.h`);
a property-sheet page derives from `DialogPage` (`win/core/dialogpage.h`).
The main window (`win/app/mainwindow.cpp`) holds:

- the chat list (`chatlist.cpp`) on the left;
- the page bar (`pagebar.cpp`) and the MSHTML transcript (`htmlview.cpp`);
- the bar (`bar.cpp`), a stack holding the permission prompt and the sync
  halt bar;
- the attachment pills (`pillbar.cpp`), the input box (`input.cpp`), and the
  toolbar with the Mode dropdown (`toolbar.cpp`);
- the status bar (`statusbar.cpp`, `xferstat.cpp`);
- menus built from the bridge's `OPTION` batch (`optmenu.cpp`), and
  Configure > Options, one property sheet for every per-client setting
  (`optsheet.cpp`).

Every resource lives in a guard from `win/core/rc_cpp.h` (`WindowGuard`,
`Handle`, `GdiObj`, `UniqueObj<>` and others). Open Watcom's STL is used
(`std::vector`, `std::string`) with exceptions on; `operator new` throws
`std::bad_alloc`, caught only in `App::run` and thread entry points.
`<iostream>` is not used.

### Libraries

| Library | Directory | Owns | Depends on |
|---|---|---|---|
| libcore | `win/core/` | `App`/`Service`, `Window`, `DialogPage`, `IniFile`, log, bounded strings, `rc_cpp.h` guards, thread helper, heap | Win32 |
| libwire | `win/wire/` | frame codec, `Connection` (socket, reader and sender threads, bounded queue, deflate), `Listener` | libcore, miniz |
| libexec | `win/exec/` | `ExecJob` (one command, output to a sink), processes (Toolhelp32 list, kill, launch), system information, CPUID | libcore |
| libfs | `win/fs/` | paths, stat, directory listing and walk, one-pass reader, safe writer, chunked transfer, drives, free space, tree copy/move/delete | libcore |
| libautomation | `win/automation/` | control tree, selectors and resolution, MSAA, input, screenshots, waits, step lists, the driving indicator | libcore |
| libview | `win/view/` | records to HTML through templates | libcore |

No library knows the wire except libwire, and libwire knows no frame types.
Turning frames into calls and results into frames is each executable's job:

| Client directory | Contents |
|---|---|
| `win/app/` | the windows, configuration, reconnect, export, tool detection, the PREFS body |
| `win/net/` | the client's protocol: `HELLO`, the lane table, `caps.h`, the adapter over `Connection` |
| `win/rpc/` | the RPC worker; `EXEC`, `PS*` and `FS*` handlers; the command log |
| `win/sync/` | the sync scanner, classifier and checksums, `SYNC*` handlers |
| `win/ui/` | the desktop worker and the `UI*` handlers, shared with gremote |
| `win/inproc/` | the optional in-process collector DLL |

`wlink` pulls in only the library members something references, so an
executable pays only for what it calls.

## File sync

**In plain words.** Each conversation has a work folder on the Windows
machine, under the client's work root (`WORK` beside the program by default).
The bridge keeps a copy of that folder on the host, inside `--sync-dir`, and
that copy is Claude Code's working directory. When the agent writes a file,
the file appears on the Windows machine; when the person edits a file there,
the agent sees the edit. If both changed the same file, the person's version
wins, the agent's version is kept aside, and the agent stops until the person
presses Continue.

The work folder is chosen when the conversation makes its first tool call.
Before that nothing is mirrored. The bridge decides the folder and sends it in
the `OPTION` batch; a folder the person picks is a proposal (`SETWORK`) that
comes back in the next batch, so the two sides never disagree about which tree
they are pairing.

**When a pass runs.** One pass at a time per machine, triggered by:
`SYNCDIRTY` from the client (its watcher saw a change, or its 30-second
sweep); every `exec`, which waits for the pass; the permission classifier
before it reads a script; a reconnect; and the bridge's own sweep every 120
seconds.

**The mechanism.**

- **Manifest.** The bridge sends `SYNCSCAN`. The client walks the folder and
  streams rows in `SYNCENT` frames, then `SYNCEND` with the count:
  `<type> <class> <size> <mtime> <crc_norm> <crc_raw> <pathlen> <path>`. The
  path is length-prefixed raw bytes in the ANSI codepage. A short manifest
  refuses the pass rather than reading as mass deletion.
- **Classification.** The client reads each file once and computes both
  checksums as the bytes pass: the raw CRC and the CRC with CRLF folded to LF.
  A file with a NUL anywhere, a lone CR or `\r\r\n` is binary and compared
  byte for byte; uniform text is compared normalised, so CRLF on the guest and
  LF on the host are the same content (`win/sync/scanner.h`,
  `bridge/files/paths.py`). `.gitattributes` in the mirror can override the
  class (`bridge/files/attrs.py`).
- **Baseline.** The bridge stores the last state both sides agreed on.
  Direction comes from divergence from the baseline, never from timestamps:
  FAT has two-second mtimes and the guest's clock is its own
  (`bridge/files/sync.py`).
- **Transfer.** A push is `SYNCPUT` chunks and `SYNCPUTEND` carrying
  `if_crc`, the content the bridge believes is there. The client refuses if
  the file changed underneath, writes to a temporary name beside the target,
  verifies, renames, and acks with the CRC (`SYNCPUTACK`). A pull is `SYNCGET`
  answered by `SYNCDAT` and `SYNCDATEND`. The baseline advances last, from
  the receiver's ack, so an interruption costs a repeated transfer and never a
  reversed one.
- **Limits.** Files over the largest-file cap (1 MB unless the client's
  Options say otherwise) are skipped and reported once. Names the machine
  cannot hold (reserved device names, illegal characters, paths over
  `maxpath`, depth over `maxdepth`) are skipped with a reason, never renamed.
  `.gitignore` in the mirror is honoured (`bridge/files/ignores.py`).

**Conflicts.** The guest's copy wins. The pass copies the agent's version to
`.gaston/conflict/<work folder name>/` one level above the conversation's
mirror folder, with the common ancestor beside it, pulls the guest's version
into the mirror, latches the path so further pushes to it are refused, and
sends `HALT`. The client shows the halt bar; the agent's next turn opens with
a notice saying where its copy is and asking it to merge. Pressing Continue
sends `RESUME`: that is the confirmation, the bridge lifts the latch and the
agent merges. It does not ask again. Writes into `.gaston/` are refused by
the permission desk, including through `exec`.

## Permissions

The bridge decides every call itself; the SDK runs in `default` mode (`plan`
for Plan first). A call is classified into categories such as
`files_work`, `run_else`, `screen_drive` or `web`, and the conversation's
execution mode gives each category one of Off, Ask, Check or Allow. The four
built-in modes are Ask first, Free in work folder, Plan first and Auto; the
client's INI can define more, and sends the table in `PREFS`. Check sends the
call to a second model (`bridge/agent/review.py`), which allows it or raises
the bar when unsure. Protected paths and trusted and dangerous programs are
declared by the client. Every decision can be inspected from Configure >
Options.

[PERMISSIONS.md](PERMISSIONS.md) has the category table, the classifier, the
desk's steps, grants and the wire details.

## Desktop automation

The control tree comes first: almost every pixel on Windows 98 is a standard
control whose text can be read exactly, so a dialog's tree is cheaper and
more reliable than a screenshot. The agent addresses controls by selector;
an HWND never leaves the guest.

- `ui` returns the tree, with MSAA enrichment where an application supports
  it. `shot` captures the screen or a region in strips as a BMP, which the
  bridge converts to PNG. `ocr` captures the same way and runs Tesseract on
  the bridge with `--psm 6`, because dialog text is a uniform block.
- `input` sends a list of steps (`UIRUN`) that the guest runs in order:
  focus, click, type, keys, waits. It stops at the first failure, releases
  every held key, and checks before each keystroke that the foreground window
  is the intended one. `UICANCEL` stops it inside any wait.
- The `automation` capability is the ceiling, and the guest re-checks it on
  every request. While a step list runs, a topmost strip says so, with a Stop
  button and the Ctrl+Alt+Shift+F12 chord.
- The optional in-process tier (`win/inproc/`, `win/ui/inject.cpp`) reads
  list and tree items from inside the target process, where cross-process
  messages cannot reach.

[UIAUTOMATION.md](UIAUTOMATION.md) has the node format, selectors, limits
and where each piece runs.

## gremote

`gremote.exe` listens on the Windows machine (port 7401) and a Python client
(`gremote/`) connects to it: the reverse of the client. It uses the same
frame codec with its own operations and version: commands, files, processes,
reboot, self-update (with `gupdate.exe`), and the same desktop handlers as
the client. One live client at a time, a 30-second heartbeat, a shared secret
and an `allow` address range. It exists because a physical Windows 98 PC has
no out-of-band control channel. See [REMOTE.md](REMOTE.md).

## Memory and size constraints

The reference machine is a Pentium-class PC with 32 MB of RAM, where little
is free once Windows and the client are loaded, and the 16-bit USER and GDI
heaps are small too. Every allocation is bounded. A container is sized to
what is actually there, but anything the wire or the disk can grow is refused
past an explicit cap: 64 KB frames, 32 KB of command output, 2,000 manifest
entries, 2,000 directory entries per listing, 4 MB per `FSGET`, a 16 KB
`PREFS` body. Static data counts against the image's committed budget, and no
stack frame may reach a page, so working buffers of any size are heap
allocations held for one operation.

`make check` (in `win/Makefile`) audits every shipping image:

| Gate | What it refuses |
|---|---|
| imports (`tools/check/imports.py`) | a DLL outside the allow-list, any NT-only import, a PE version other than 4.0 |
| CMOV (`tools/check/cmovcheck.py`) | a CMOV instruction in code this build compiled (a Pentium MMX has none) |
| static constructors | any; they run before `WinMain`, before the log opens |
| stack frames (`tools/check/stackframes.py`) | a frame of 4,096 bytes or more in our code: Open Watcom emits no stack probe, so such a frame can step over the guard page |
| committed at load | the sum of PE section sizes over the image's budget |
| sources | `strcpy`, `sprintf`, `alloca` and friends, and a `\%` that drops a path separator |

The committed-at-load budgets are `gaston.exe` 518,409 bytes
(`COMMITTED_CAP`), `gremote.exe` 271,273 and `gupdate.exe` 64,000. They are
raised only with a measured reason, recorded in the Makefile beside the
number.

**Nothing NT-only, ever.** One NT-only static import stops the image loading
before `WinMain`, with no log written. Optional DLLs and functions (shell32's
folder browser, `oleacc.dll`, `GetDiskFreeSpaceExA`, Toolhelp32,
`FindFirstChangeNotificationA`) are resolved with `LoadLibrary` and
`GetProcAddress`. Because a missing log file is the first sign that `WinMain`
never ran, the client opens its log (`gaston.log`) on the first statement.

### Toolchain facts

- Open Watcom, C++98, `-bt=nt -bm -5 -os`, linked `system nt_win` with
  `osversion=4.0`, which Windows 98's loader requires.
- `-bm` selects the multithreaded CRT, which tracks per-thread data only for
  threads started with `_beginthreadex`. `CreateThread` with a null thread-id
  pointer also fails on Windows 95/98.
- `-5` (Pentium scheduling) keeps CMOV out of compiled code.
- `WINVER` and `_WIN32_WINNT` are pinned to `0x0400`. Raising them changes
  `sizeof(NONCLIENTMETRICS)` and breaks `SPI_GETNONCLIENTMETRICS` on the
  guest. `_WIN32_IE` is left at its default so the `TBSTYLE_*` styles stay
  available.
- `-xs` turns exceptions on for the STL.
- `WLINK_LNK` is exported so `wlink` finds `wlink.lnk` without depending on
  `PATH`.
- `GetFreeSystemResources` is 16-bit only (`USER.EXE`); nothing here reports
  USER/GDI free percentages.

## Verification

- `make check`: the static audit above.
- `make wine-smoke`: the check binaries in `tests/guest/` run the shipping C
  under Wine. Wine proves the code (algorithms, data structures, agreement
  with the Python), never the platform.
- `make test`: the Python suite, including agreement tests that run the
  guest's C under Wine against the bridge's Python. `make test-py` skips the
  Wine suites. `make lint`: ruff and mypy. `make gates`: check, test and
  lint together.
- `bridge/devtools/fakegui.py`: a Linux stand-in for `gaston.exe` that speaks
  the real protocol, for exercising the bridge without Windows.
- FAT32 behaviour, `MAX_PATH`, modal dialogs and real timing need a real
  Windows 98 machine or the QEMU guest (`tools/vm/`). The QEMU guest is an
  i440fx machine (Windows 98 predates q35) with a Pentium II CPU, Cirrus VGA
  (an in-box driver) and a PS/2 mouse (Windows 98 has no HID tablet driver);
  `tools/vm/runvm.sh` records which NIC each way of booting the disk uses.

## Repository layout

```
bridge/              the Linux side (Python)
  server.py          composition root, CLI, frame dispatch
  guest.py           GuestSession: one connected machine
  handshake.py       HELLO checks
  prefs.py           the PREFS frame
  claudecli.py       which Claude Code binary runs
  synccoord.py       per-machine halt bar and agent-notice queue
  status.py          status vocabularies shared with the client
  services/          the services listed above
  agent/             Claude Code session, machine tools, permissions, prompts
  files/             sync engine, manifest, baseline, path rules, caps
  view/              markdown to records, the record list, the per-chat view
  wire/              frame codec, protocol constructors, link, deflate,
                     coalescer, codepage fold, control-record parsing
  profiles/          one TOML per known tool or shell on the machine
  prompts/           every sentence the agent reads, as TOML
  devtools/          fakegui
win/                 the Windows side (C++98, Open Watcom)
  Makefile           build and the check gates
  gaston.ini         shipped client configuration
  tools_detect.ini   what tool detection looks for
  core/ wire/ exec/ fs/ automation/ view/   the static libraries
  app/               client windows, configuration, export, tool detection
  net/               the client's protocol on libwire
  rpc/               RPC worker and its handlers
  sync/              sync scanner and handlers
  ui/                desktop worker and handlers, shared with gremote
  inproc/            in-process collector DLL
  remote/            gremote.exe and gupdate.exe
  resources/         icons, view.tpl, view.css, export.css
  third_party/miniz/ vendored deflate
gremote/             Python client for gremote.exe
tests/python/        pytest: agent, files, guest, meta, remote, server,
                     services, tools, view, wire
tests/guest/         check binaries: the shipping C, run under Wine
tests/goldens/       recorded frame traces, prompts and rendered output
tools/               check/ (image gates), gen/ (release and docs), vm/ (QEMU)
research/            probes and measurements behind design decisions
vm/                  VM configuration
docs/                this document, GUIDE.md, PERMISSIONS.md, REMOTE.md,
                     UIAUTOMATION.md, FORKED.md
```

[FORKED.md](FORKED.md) records the code taken from retro-agent and miniz.
