# Permissions

Every tool call the agent makes is classified, and then it runs, goes to a
second model (the checker), or puts a bar in front of the person at the
Windows machine. This document describes what the person sees and sets,
how the bridge reaches each decision, and what the system does and does not
protect against.

The decisions are made on the bridge. The settings belong to the client:
they are kept in the client's `gaston.ini`, sent to the bridge at every
connection, and never stored on the bridge.

## What the person sees

### Execution modes

Each conversation is in one execution mode, chosen from the **Mode** menu
on the client's menu bar. The change applies to the open chat only, from its
next tool call. The mode a new chat starts in is set in **Options > General**
("New chats start with"); without one it is Ask first.

A mode is a table. Each of 13 categories has one of four values:

| Value in the dialog | Wire value | What happens |
|---|---|---|
| Allow | `allow` | The call runs. |
| Checker | `check` | The checker decides. It can approve; when it does not, the bar appears with its reason. |
| Ask me | `ask` | The bar appears. |
| Off | `off` | The tool is not offered to the agent. A call that arrives anyway is refused, and the agent is told not to retry. |

A call can land in several categories (`dir > C:\AUTOEXEC.BAT` is a read
and a system write). The strictest value among them wins, in the order
Off, Ask, Check, Allow.

There are four built-in modes. Their ids (on the wire and in the INI) are
`manual`, `workfolder`, `plan` and `auto`:

| Row on the Permissions page | Category | Ask first | Free in work folder | Plan first | Auto |
|---|---|---|---|---|---|
| Change files: in the work folder | `files_work` | Ask | Allow | Ask | Allow |
| Change files: other folders | `files_else` | Ask | Ask | Ask | Check |
| Change files: Windows and system | `files_sys` | Ask | Ask | Ask | Check |
| Run programs: in the work folder | `run_work` | Ask | Allow | Ask | Allow |
| Run programs: built in the work folder | `run_built` | Ask | Ask | Ask | Allow |
| Run programs: other folders | `run_else` | Ask | Ask | Ask | Check |
| Run programs: Windows and system | `run_sys` | Ask | Ask | Ask | Check |
| Read files | `read` | Allow | Allow | Allow | Allow |
| Delete for good | `purge` | Ask | Ask | Ask | Check |
| See the screen | `screen_see` | Allow | Allow | Allow | Allow |
| Click and type | `screen_drive` | Ask | Ask | Ask | Check |
| Server shell | `bridge_shell` | Ask | Ask | Ask | Check |
| Use the web | `web` | Ask | Allow | Ask | Allow |

The table exists twice, in `bridge/agent/policy.py` (`_PRESETS`) and in
`win/app/modes.cpp` (`RC_PRESETS`), and
`tests/python/meta/test_modes_agreement.py` holds them equal cell for cell.

- **Ask first** asks before anything that changes the machine. Reading and
  looking at the screen just happen.
- **Free in work folder** changes files and runs trusted programs in the
  chat's work folder without asking, and uses the web. Everything else asks.
- **Plan first** has Ask first's table and cannot be edited. The agent's
  session runs in the SDK's `plan` permission mode, so it reads and plans.
  When it is done it calls `ExitPlanMode`, which always raises a bar: that
  bar is the plan approval. Approving it returns the chat to the mode it
  was in before Plan first (Ask first, if that mode no longer exists).
- **Auto** works freely in the work folder and runs what was built there.
  Other folders, protected places, permanent deletes, clicking and typing on
  the screen, the server shell and unknown programs go to the checker.

When a mode is chosen the transcript says what it does (the summaries in
`bridge/prompts/policy.toml`, `[mode.*]`).

### The permission bar

When a call needs the person, its full description goes into the transcript
(the tool, its arguments, what a delete, copy or move would touch, and why it
was asked about), and a one-line bar appears above the input box with three
buttons:

- **Allow** runs this call.
- **This chat** runs this call and grants its kind for the rest of the chat
  (below). The button is shown only when a grant may be offered.
- **Deny** refuses it. The agent is told the person declined and not to
  retry.

The bar line starts with the command. When the call reaches outside the
work folder, or its target cannot be placed, the line reads
`! <command>  -- <reason>`. When the checker could not decide, its words lead
the reason ("The checker asks you: ...") and the classifier's finding follows
in brackets. The client's bar holds
one line, so when there is a reason the command gets up to 140 of the
line's 216 bytes.

The agent can request several tools at once; the client shows one bar and
the rest queue behind it. The bar shows how many are waiting
("(+2 waiting)").

After the answer, a line under the request in the transcript records it:
"Allowed, this once.", "Allowed for this chat." or "Denied." A call the
checker approved is recorded as "Approved by the checker, not by you: ...".

A bar waits ten minutes by default. **Ask timeout** on the Permissions page
sets it from 1 to 1440 minutes. When it runs out the call is denied and the
agent is told nobody answered. If the client disconnects while a bar is up,
the bridge keeps the request (60 seconds by default) and shows the bar again
on reconnect; after that it is denied.

### "This chat" grants

**This chat** lifts Ask and Check to Allow for one kind of call until the
chat's mode changes. The request block above the bar says what it would
cover ("This chat: lets changing files in D:\OUT and the folders inside it
happen without asking again, until this chat's mode changes."). A grant
covers:

| Category | Scope of the grant |
|---|---|
| `files_work` | Any change in the work folder. |
| `files_else` | The folder the change lands in, and the folders inside it. Never offered for a file at the top level of a disk, nor for a folder that contains the work folder. |
| `run_work` | Any trusted program in the work folder. |
| `run_built` | That exact program or script. |

Nothing else can be granted: no protected place, no permanent delete, no
unknown program, no screen driving, and no call whose target could not be
placed. If any finding that decided the call is outside this list, the
button is not offered.

A grant answers any queued bars it covers. It is cleared when the person
picks another mode from the Mode menu, and when the chat's mode is deleted.
Approving a plan returns the chat to its earlier mode without clearing
grants. A grant is saved with the conversation together with the machine's
id, and restored only when the same machine reopens that conversation.
Grants live on the bridge and are never forwarded to Claude Code.

### The two screen switches

Two switches decide whether the agent may use the screen at all. They are on
the **Configure** menu as **Let it see the screen** and **Let it control the
desktop**, and on the Permissions page as **Screen: view** and
**Screen: control**. Both are off in a new install. Control implies view:
turning control on turns view on, and turning view off turns control off.
They are stored as `[ui] screen` and `[ui] automation` in `gaston.ini`.

The client declares them in HELLO as the `automation` capability:

| Switches | `automation` | Tools the agent is offered |
|---|---|---|
| Both off | 0 | No screen tools. |
| View | 1 | `ui`, `shot`, `ocr`, and `get_clipboard` when the client answers clipboard requests. |
| View and control | 2 | Those, plus `input` and `set_clipboard`. |

The switches are a different question from the `screen_see` and
`screen_drive` rows of a mode. A switch says whether the tools exist; the row
says whether a call that uses them asks. On the Permissions page a row is
greyed out while its switch is off. `get_clipboard` is offered with view, but
it is classified as `screen_drive` because the clipboard often holds a
copied password, so it asks in every built-in mode except Auto, where it is
checked.

The client enforces the switches itself, on every screen request: with both
off it refuses every screen operation, and with view only it refuses step
lists and clipboard writes. Turning a switch off takes effect on the client
at once. The bridge builds the agent's tool list from the handshake, so
pressing OK after either change reconnects the client (asking first if a
reply is streaming), and the bridge rebuilds the session's tool list before
the next turn.

### Options > Permissions

**Configure > What can run without asking...** opens the Options sheet on
this page.

- **Mode** picks the mode to view: the four built-ins, then the person's own.
- The grid shows that mode's 13 values. Read has no Off.
- **Save As...** saves the grid as a mode of the person's own, up to eight.
  Built-in modes never change: editing one and leaving the page asks whether
  to save the changes as a new mode. Plan first cannot be edited at all.
- **Delete** removes one of the person's own modes. A chat that was using it
  falls back to the default mode, and the transcript says so.
- **Lists...** opens the Lists dialog (below).
- **Screen: view**, **Screen: control** and **Ask timeout** are described
  above.

A mode of the person's own is stored in `gaston.ini` as a `[mode.<id>]`
section (`label`, `base`, one key per category), listed in `[modes] order`.
The id is `u-` and eight random hex digits.

### The Lists dialog

The lists decide which category a call lands in. The dialog shows each one,
with the reason for every entry and where it is declared:

| List | Where it comes from | Editable |
|---|---|---|
| Protected places | Built into the client, plus the person's additions | Yes |
| Programs I trust | Built into the client, plus each detected tool's programs (Options > Tools), plus the person's additions | Yes |
| Dangerous programs | Built into the client, plus the person's additions | Yes |
| Shell rules (the bridge's, read-only) | The bridge's shell profiles, `bridge/profiles/<shell>.toml` | No |
| Files never copied (read-only here) | The sync layer's ignore patterns | No |

Each row's source is "Built in", "Your list", "Detected tool" or
"Built in, removed". Removing a built-in protected place or dangerous program
asks first ("This lets the assistant touch it without the extra checks this
list gives."). **Restore defaults** drops the person's additions and removals
for that list. Additions and removals are kept in `gaston.ini` as numbered
keys (`add01=`, `rem01=`, ...) in `[protect]`, `[trust]` and `[danger]`, up to
32 of each.

**Try it** takes a command, or a path (one word containing `\` or `:`), and
asks the bridge which category it lands in under the mode selected on the
Permissions page, using the lists as they stand in the dialog, before OK. The
answer reads like: In "Auto": the checker decides. Why: C:\CONFIG.SYS is a
protected place (C:\CONFIG.SYS) (from this computer's lists). A path is
tested as a file write.

### Command log

**Options > Misc > Save every command and its output** writes each command the
agent runs on the client to `CMDLOG\<YYYYMMDD>.CMD` in the log folder: the
command, where it ran, what it printed and how it ended. Up to 1 MB a day
is kept, for thirty days.

## How it works

### Where the decision is made

The agent's session runs with Claude Code's permission mode `default`, or
`plan` for Plan first, and with a `can_use_tool` callback into the
permission desk (`bridge/agent/permdesk.py`, one `PermissionDesk` per
connected machine). The desk decides every call that reaches it.

The session is built with `setting_sources=[]`, so the permission rules in
the operator's own Claude Code settings do not apply, and with a strict MCP
config, so only the bridge's own MCP server is present. The only rule the bridge passes is an `ask` rule for `Read`, `Glob`
and `Grep` under the mirror root (`ask_reads_under` in
`bridge/services/session.py`), which sends those reads to the desk as well.

The desk runs these steps in order:

1. **Refusals that are not permissions.** A bridge path tool (`Read`,
   `Write`, `Edit`, `Glob`, `Grep`, ...) that reaches outside the
   conversation's folder on the bridge, or into a conversation folder that
   belongs to another machine on the same bridge, is refused without a bar
   (`perms.off_limits`, `PermissionDesk._refuse_foreign`). Reading the sync
   layer's conflict copies is the one exception. A bridge write into a
   `.gaston` folder is refused the same way; a machine tool's write into one
   is refused by the classifier. A malformed `input` step list is
   refused before any bar, with the reason.
2. **The work folder.** For a machine tool, the conversation's work folder
   on the client is committed first, so the call is judged against a folder
   that exists.
3. **Classify** (`categories.classify`, below).
4. **Decide** (`policy.decide`) under the chat's mode and grants.
5. **Act** on the value. Refuse and Off deny with a message for the agent.
   Allow returns at once. For Ask and Check on a delete, copy or move, the
   desk first asks the client what the call would touch (the preview). Check
   then asks the checker, and returns if it approves. Otherwise the request
   is queued for the bar.

### Classification

`bridge/agent/categories.py` turns one tool call into a `Verdict`: a list of
`Hit(cat, rule, source, doubt, subject)` findings, plus flags for a call that
is exempt, a plan approval, or refused outright. `rule` is a short sentence
from `policy.toml` `[rule]` that the bar, the checker and the Lists dialog all
show. `source` says where the rule came from: `client` for the client's
lists, `shell:<name>` for a shell profile, empty for a judgement made from the
call itself. `subject` is what a grant may name (a folder or an exact
program).

The classifier does no I/O. When it needs to see a folder's contents or a
script's text, it returns `wants`; the desk pushes any pending changes to the
client first, fetches what was asked for from the client (not from the
bridge's mirror, which may be older), and classifies again. Anything that
cannot be fetched is treated as doubt.

**By tool:**

| Tool | Category |
|---|---|
| `toolnote`, `sync_status` | Exempt: allowed in every mode. |
| `drives`, `ps` | `read` |
| `get_file`, `list_dir` | `read`; `files_else` for a UNC path (`\\server\share`). |
| `put_file`, `mkdir`, `sync_resolve` | By where the path lands (below). |
| `copy` | By the destination. |
| `move` | The source as a removal, plus the destination. |
| `delete`, `rmdir` | By the path, as a removal; `delete` with `permanent` adds `purge`. |
| `exec`, `launch` | By the command line (below). |
| `kill` | `run_else` |
| `ui`, `shot`, `ocr` | `screen_see` |
| `input`, `get_clipboard`, `set_clipboard` | `screen_drive` |
| Bridge `Read`, `Glob`, `Grep`, `LS` | `read` |
| Bridge `Write`, `Edit`, `NotebookEdit` | `files_work` inside the conversation's folder on the bridge, else `files_else`. |
| Bridge `Bash` | `bridge_shell` |
| `WebFetch`, `WebSearch` | `web` |
| `ExitPlanMode` | The plan approval: always asks. |
| Anything else | No category: asks. |

**Where a path lands.** A path is resolved the way the tool will resolve it
(relative to the work folder by default). Then:

- It matches a protected place: `files_sys`.
- It is inside the work folder: `files_work`. A write to `.gastonignore` or
  `.gitignore` there is `files_else`, because it changes what syncs.
  Removing or moving the work folder itself is `files_else`.
- It is a device name (`LPT1`, `NUL`, ...): `files_else`. A redirect to `NUL`
  is ignored.
- `put_file` to the top level of a disk: `files_else`.
- Anywhere else, including a UNC path: `files_else`.
- It cannot be placed (below): `files_else`, with doubt.

Protection is by pattern: `deltree C:\WINDOWS` names a folder that matches
no default pattern, so it is `files_else` (and `purge`), while
`deltree C:\WINDOWS\SYSTEM` is `files_sys`.

**Command lines** are parsed with the grammar of the shell the call runs
under, from `bridge/profiles/<shell>.toml` (separators, redirects, quoting,
switches and verb lists). Each fragment is judged on its own:

- **Redirects** (`>`, `>>`) are writes to their target.
- **Prefixes** that start another command are peeled off first: `call`,
  `lh`, `loadhigh`, `start`, `command /c`, and the `if` forms.
- **The danger scan** runs on the first word that is left, and on
  `launch`'s program. A program on a dangerous list is `run_sys`. The lists
  are the client's `danger.<program>` entries plus the
  `[shell.always_ask]` table of every shell profile the bridge has, so a
  shell whose profile has no table (4DOS) is still covered. A profile can
  mark a read-only form: `[shell.safe_if]` (`fdisk /STATUS`) and
  `[shell.ask_only_if]` (`chkdsk` without `/F`) make that form `read`. These
  apply only to a program the client did not also declare; the client's
  built-in list declares both `fdisk` and `chkdsk`, so with it every form of
  them is `run_sys`.
- **Write verbs** (`copy`, `del`, `move`, `xcopy`, ...) are judged by their
  targets. A shell delete is permanent, so a recursive one (`deltree`) or one
  whose pattern is `*` or `*.*` also adds `purge`. A write verb with no
  destination that can be placed is `files_else` with doubt.
- **Conditional reads** (`attrib`, `date`, `time`) are `read` unless their
  arguments match `[shell.write_if]`. `date` and `time` with an argument set
  the clock: `run_else`. `attrib +r x` is a write to `x`.
- **Read verbs** (`dir`, `type`, `echo`, `cd`, ...) are `read`, wherever they
  point.
- **Interpreters** (the profile's `unbounded` list: `command`, `qbasic`,
  `cscript`, `perl`, ...) are `run_else`.
- **Anything else is a program** (below).

An `exec` with `shell=none` spawns one program directly, with no builtins
and no redirection, and is judged as that program.

**Programs:**

- A program named by path is in the work folder or it is not.
- A bare name, run with the current folder inside the work folder under a
  shell that searches the current folder first (`cwd_first`), is looked up
  in that folder on the client with each of the shell's extensions. If it is
  there, it was made there: `run_built`. This is what makes a `WCL386.BAT`
  written into the work folder `run_built` rather than the trusted compiler.
- A script found in the work folder (`.bat`) is read from the client, and
  each line is judged as a command. The strictest finding wins, and the
  script is never less than `run_built`. `call` is followed three levels
  deep. A script over 64 KB, one that cannot be read, or calls nested deeper
  are doubt.
- A program run from a folder outside the work folder is `run_else`.
- A program not on the trusted list is `run_else`.
- A trusted program run in the work folder is `run_work`, and its arguments
  are scanned: every path-shaped token, including the text after `=` or at a
  drive letter inside a switch (`-fe=C:\WINDOWS\COMMAND.COM`), is placed. A
  protected one adds `run_sys`, one outside the work folder adds
  `run_else`. An `@response` file in the work folder is read and scanned
  the same way.
- For a trusted make tool, a `MAKEFILE` in the folder (or the file named by
  `-f`) is read and its recipe lines are judged on a best-effort basis. That
  can only add findings, such as a dangerous program or a path outside;
  an unknown program in a recipe is the trusted tool's business.

**Doubt.** A path the classifier cannot place may be inside the work folder
or may be a system file. These are doubt: an unexpanded variable
(`%WINDIR%`), a component of three or more dots, a quote that never closes,
a shell with no grammar, a folder that could not be listed, a script that
could not be read. A doubtful `files_else` or `run_else` finding takes the
stricter of the mode's "other folders" and "Windows and system" values. Doubt
alone never makes a call Off: it asks instead.

### Deciding

`policy.decide(mode, verdict, grants)` returns a `Decision`:

- A refused verdict is refused, whatever the mode.
- An exempt call is allowed.
- A plan approval asks.
- A call with no findings asks.
- Otherwise each finding takes its category's value (with the doubt rule
  above), a grant lifts a grantable Ask or Check to Allow, and the strictest
  value wins. The findings that took it are kept for the bar, the checker and
  the log.

A mode that predates a category gives it Ask (`Mode.value`), never Allow.
`policy.grant_keys` computes what **This chat** would grant, and
`policy.covers` matches a grant against a later call.

### Off

`policy.TOOL_CATS` lists every category each tool can land in. A tool whose
categories are all Off in the chat's mode is left out of the session's tool
list (`policy.offered`), so the agent is not told it exists. The session
records its tool surface, the Off-filtered tools plus the `automation` and
`ops` capabilities (`policy.surface`). Before each turn, if the mode or the
capabilities have changed that surface, the session is reopened with the new
list, resuming the same conversation (`match_surface_locked`). A call that
lands in an Off category anyway is denied with the message in
`policy.toml` `off`.

### The checker

`bridge/agent/review.py`. Any mode with a Check value uses it; Auto is the
built-in one that does. It is a separate Claude model (Haiku) with no tools,
one turn, and no settings. It reads:

- the person's last three requests in the chat (each cut to 600 characters),
  or the first request if there are none yet;
- the call: the tool, its category, the classifier's findings, and each
  argument (cut to 400 characters). Content the agent wants to write or type
  is fenced as untrusted data and cut to 1500 characters. The system prompt
  treats instructions found inside that data as a reason to ask;
- the preview, for a delete, copy or move;
- for a bridge `Bash` command, that the bridge's copy of the work folder is
  the person's work folder.

It answers SAFE or ASK with one sentence of reason. SAFE approves the call.
ASK, an unreadable answer, an error or no answer within 60 seconds all put
the bar up with the reason. The checker can approve a call; it cannot refuse
one. Each question goes to a fresh reviewer process, started in the
background ahead of need, so no review sees another's conversation.

The preview asks the client (FSSTATS) what a delete, copy or move would
touch, within 20 seconds: "C:\WORK\OLD is a folder of 132 files in 14
folders, 3.2 MB: ...". For a copy or move with `overwrite`, it also counts
what is at the destination. It is shown on Ask and Check bars and given to
the checker. A client that does not answer FSSTATS gets no preview.

### The second gate

`delete`, `copy` and `move` check again inside the tool body
(`PermissionDesk.gate`). A call the desk approved within the last five
minutes, with the same tool and arguments, goes ahead. One that reaches the
tool without having passed the desk is decided there by the same callback,
including the preview, the checker and the bar.

### Outside the modes

These hold in every mode and no setting changes them:

- Bridge path tools stay inside the conversation's folder on the bridge
  (apart from reading the sync layer's conflict copies), and out of other
  machines' conversation folders.
- Writes into `.gaston` are refused, in the bridge's copy and in the work
  folder on the client.
- A sync conflict halts the agent until the person presses Continue on the
  halt bar.
- The client refuses to remove or move a drive root.
- The client refuses to end core system processes (`KERNEL32.DLL`,
  `MSGSRV32.EXE`, `MPREXE.EXE`, `MMTASK.TSK`, `REDIR32.EXE`,
  `EXPLORER.EXE`), whatever `kill` is given.
- The screen switches, enforced on the client.

### Lists the client declares

The client declares every OS fact; the bridge holds none and matches the
client's entries as opaque patterns. The one exception is the shell grammar
in `bridge/profiles/<shell>.toml`, which the bridge selects from the HELLO
inventory. Its `[shell.always_ask]` table is also the fallback danger list,
so a client that declares no lists is still guarded against `format`.

**Protected places** (`win/app/protect.cpp`, `PROTECT`). The built-ins use
three tokens the client expands on its own machine: `{WINDIR}` from
`GetWindowsDirectoryA`, `{BOOT}` as that folder's drive, and `{GASTON}` as
the folder the client runs from. An entry whose token has no value is left
out.

| Pattern | Reason |
|---|---|
| `{WINDIR}\*.INI` | Windows settings |
| `{WINDIR}\SYSTEM\**` | Windows system files |
| `{WINDIR}\SYSTEM.DAT`, `{WINDIR}\USER.DAT` | the registry |
| `{WINDIR}\WIN.COM` | starts Windows |
| `{WINDIR}\COMMAND.COM` | the command interpreter |
| `{WINDIR}\COMMAND\**` | the MS-DOS commands |
| `{BOOT}\AUTOEXEC.BAT`, `{BOOT}\CONFIG.SYS` | start-up |
| `{BOOT}\MSDOS.SYS`, `{BOOT}\IO.SYS`, `{BOOT}\*.SYS` | boot and start-up system files |
| `{BOOT}\COMMAND.COM` | the boot command interpreter |
| `{GASTON}\*` | Gaston itself and its settings |

The list is narrow on purpose: the Windows folder is protected by its
settings and system files, not wholesale, and `TEMP` folders are not
protected, so cleaning one up does not become a run of system prompts.
`{GASTON}\*` covers what sits directly in the client's folder: the program,
`gaston.ini` (which holds these lists), `machine.id`, `tools.ini` and the
stylesheets. It stops one level down on purpose: the default work folder is
`WORK` inside the client's folder, so the `WORK` folder itself is protected
but the agent's files inside it are not. For each entry on
a fixed drive the client also sends the pattern with its folder part in 8.3
spelling (`GetShortPathNameA`), when that differs, because a place reachable under another
name is not protected. In a pattern, `*` stays within one folder and `**`
crosses folders (`paths.glob_match`).

**Dangerous programs** (`DANGER`): `format`, `fdisk`, `sys`, `debug`,
`scanreg`, `regedit`, `defrag`, `scandisk`, `chkdsk`, `recover`, `smartdrv`,
`emm386`, each with a reason.

**Trusted programs** (`TRUST` and `rc_tooldet_trust`): `notepad`, `write`,
`wordpad`, `mspaint` and `calc`, plus the `trust1` to `trust8` keys of every
tool in `tools_detect.ini` and `tools.ini` that is enabled and was found on
this machine (Watcom gives `wcl386`, `wpp386`, `wmake`, `wlink`, ...; MSVC
gives `cl`, `link`, `nmake`, ...). Disabling a tool on the Tools page drops
its programs from the list. Trust only matters in the work folder: a trusted
program run elsewhere is `run_else`, and its arguments are still placed.

### The PREFS frame

The client sends its settings as one PREFS frame: right after HELLO when it
declares `prefs=1`, and again whenever the person presses OK in Options.
The body is `key=value` lines in the client's ANSI codepage, split on the
first `=`. `rc_prefs_body` in `win/app/protect.cpp` builds it, and
`bridge/prefs.py` parses it.

| Key | Meaning | When it applies |
|---|---|---|
| `general.model`, `general.effort`, `general.mode` | Defaults for new chats | The next new chat |
| `view.page` | Accepted and ignored (validated as `small`, `normal` or `large`) | Never |
| `sync.sweep_s`, `sync.max_kb`, `sync.ignore` | Sync settings | The next sync pass |
| `perm.deadline_s` | Bar timeout, 0 to 86400 seconds; 0 means the bridge's ten minutes | The next bar |
| `protect=<pattern>` | A protected place | At once (see the floor below) |
| `trust=<program>` | A trusted program | At once |
| `danger.<program>=<reason>` | A dangerous program | At once |
| `mode.<id>.label`, `mode.<id>.c.<category>`, `mode.<id>.sdk` | One of the client's own modes | At once |

The bridge refuses rather than guesses: an unknown key, an unknown
category or value, a program name with a path or wildcard in it, a mode id
that is not `u-` and eight hex digits, or a body past its limits (16 KB, 512
lines, 64 entries per list, 8 modes, 31-character labels) is an error. A
category a client mode leaves out is Ask. The client sends no `sdk` line, so
its own modes run in `default`.

- **At the handshake.** A client that declares `prefs=1` must send PREFS as
  the next frame, or it is refused with `expected_prefs` (or
  `prefs_timeout`). The body is parsed after the secret check, with the
  codepage the client declared, and a bad body is refused with `bad_prefs`.
  The settings replace the previous ones wholesale at every handshake. A
  client that sends none gets empty lists and the built-in modes.
- **On OK.** A re-sent PREFS is answered with `PREFSACK ok=1`, or
  `ok=0 key=...` with the reason, never with ERROR, so a running turn is not
  interrupted. The client shows a refusal in the transcript and keeps the
  settings, so the next connection offers them again.
- **The floor.** Within one connection the protected list only grows. A
  place removed in a re-sent PREFS stays protected until the next
  connection, and the transcript says so. This is the defence against an
  agent that may edit `gaston.ini`. It covers protected places only; trusted
  and dangerous programs and modes change at once either way.
- **A deleted mode.** If the chat's mode is no longer among the client's
  modes, the chat falls back to the client's default mode (or Ask first), its
  grants are cleared, and the transcript says so.

### The inspector frames

The Lists dialog uses GETLISTS:

- `GETLISTS list=shell|ignore|profiles` is answered with LISTENT frames of
  `entry\treason\tsource` rows (40 to a frame), then `LISTEND hidden=N`. At
  most 256 rows are sent per list.
- `GETLISTS kind=exec|path mode=<id>` carries the test line in the body,
  followed by the dialog's unsaved PREFS body. The bridge classifies the
  line with those lists and that mode (a path as `put_file`) and answers
  `LISTEND list=test value=... mode=... cat=...` with one
  `category\trule\tsource\tdoubt` row per finding. If the unsaved body is
  refused, the saved settings are used.

### Words

The bridge's permission prose (rules, mode summaries, notices, the Off and
timeout messages and the checker's prompt) lives in
`bridge/prompts/policy.toml` and `bridge/prompts/review.toml`. A few longer
refusals are still Python literals (`perms.off_limits`, the Deny message in
`PermissionDesk.reply`);
`tests/python/meta/test_prose_lives_in_toml.py` holds each file's prose to a
byte budget so that number only shrinks. The bridge says "protected place";
the client's words are "Windows and system".

### The current folder comes first

COMMAND.COM looks in the current folder before PATH, and commands run with
the work folder as the current folder, where the agent can write. Anything
the bridge wraps around a command must therefore not call a helper by a
bare name. The exit-code wrapper in `command.com.toml` uses `find`, and it
skips that line when the folder holds a `FIND.COM`, `FIND.EXE` or
`FIND.BAT`, so a planted one never runs.

## Worked examples

With the client's built-in lists on a machine whose Windows folder is
`C:\WINDOWS` and whose client runs from `C:\GASTON`, the work folder
`C:\WORK\HELLO`, and `wcl386` and `wmake` trusted:

| Call | Categories |
|---|---|
| `exec wcl386 hello.c` | `run_work` |
| `exec wcl386 debug.c` | `run_work` (an argument, not the program) |
| `exec wcl386 x.c -fe=C:\WINDOWS\COMMAND.COM` | `run_work`, `run_sys` |
| `exec wcl386 hello.c` with a `WCL386.BAT` in the work folder | `run_built`, plus whatever its lines are |
| `exec x.bat` containing `deltree /y C:\WINDOWS\SYSTEM` | `run_built`, `files_sys`, `purge` |
| `exec wmake` with a makefile recipe `format c:` | `run_work`, `run_sys` |
| `exec format c:`, also behind `lh` or `command /c` | `run_sys` |
| `exec type C:\AUTOEXEC.BAT` | `read` |
| `exec dir > C:\AUTOEXEC.BAT` | `read`, `files_sys` |
| `exec copy a.c LPT1` | `files_else` (a device) |
| `exec del %WINDIR%\WIN.INI` | `files_else`, doubt |
| `exec del *.*` | `files_work`, `purge` |
| `exec deltree /y C:\WORK\HELLO` | `files_else`, `purge` (the work folder itself) |
| `exec date 01-01-98` | `run_else` |
| `put_file src\a.c` | `files_work` |
| `put_file C:\GASTON\GASTON.INI` | `files_sys` |
| `put_file C:\NEW.TXT` | `files_else` (top level of a disk; no grant offered) |
| `put_file .gaston\x` | refused |
| `get_file \\SERVER\SHARE\X` | `files_else` |
| `launch notepad a.txt` | `run_work` |
| `launch regedit /s x.reg` | `run_sys` |

`tests/python/agent/test_categories.py` holds most of these cases, and
more, as tests.

## Security model

**What it is for.** Modes, the classifier, the checker and the bar protect
the person at the Windows machine from the agent: from a mistake, a
misunderstanding, or instructions the agent picked up from a file or web
page. They assume the client and the bridge trust each other.

**The shared secret is the only control against a hostile peer.** The bridge
compares the secret in HELLO before it parses the client's settings or
attaches it to a conversation. A peer past
that check is trusted completely, because it declares the things the policy
is built from: its own modes (an all-Allow mode of its own, set as the
default), its own protected list (which may be empty), its own trusted
programs, its own screen level, and its machine id. It also answers its own
permission bars. The machine id is an unauthenticated claim: while a
machine is connected a second connection under its id is refused, but when
it is offline a client that presents its id gets its open conversation and
pending bars. In the other direction, the client does not check modes at
all; they are enforced on the bridge, and the client runs what its bridge
sends, limited only by its own refusals listed above.

For the same reason the bridge refuses to start on an address reachable
from the network without `GASTON_SECRET`, or with the placeholder secret
shipped in the repository. On a loopback address an unset secret falls
back to the placeholder, with a warning in the log.

**What Auto does.** It runs, without asking, file changes and trusted
programs in the work folder, programs built there, reads, looking at the
screen, and the web. Everything else goes to the checker first, and to the
person when the checker does not approve.

**What Auto does not guarantee:**

- Placement is judged from the command line. The classifier can be wrong,
  and the honest boundary is the work folder: a path it cannot place counts
  as the riskier tier, but "Windows and system" is only as good as the
  protected list.
- A trusted build tool runs whatever its makefile or response file says.
  Those are read on a best-effort basis to raise the category, not to prove
  the build harmless.
- Work-folder changes, trusted programs run there and programs built there
  are never checked in Auto. A program the agent compiled and runs is
  `run_built`, whatever it does when it runs.
- The checker is a model. It sees the last three requests, the call with
  long arguments cut short, and the preview; it can be wrong, and text the
  agent writes can try to persuade it. It can only approve: an unsure,
  failed or slow checker hands the call to the person.
- The desk decides only the calls Claude Code passes to `can_use_tool`.
  Claude Code answers some calls itself, such as reads in its working folder
  and some shell commands on the bridge, and it has been seen approving
  machine tools itself. `delete`, `copy` and `move` are therefore checked
  again inside the tool (the second gate); `exec`, `launch`, `put_file` and
  `mkdir` have no second check.
