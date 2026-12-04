# Open work

What is known and not done, grouped by part. Each entry says what is
wrong or missing and, where it is known, what fixing it would take. To
take one, open or comment on a
[GitHub issue](https://github.com/chibicitiberiu/gaston-code/issues) for
it first, so two people do not do the same work.

## Bridge

### Detect a Claude Code that is installed but not signed in, at bridge startup (enhancement)

`claude -v` exits 0 with no credentials, so the startup check passes and the
first turn fails later: the client now shows "Nothing came back from the agent"
(`no_output`), but nothing on the bridge says why at startup. Options: a one-off
credential probe cached beside the resolved CLI path and repeated only when the
CLI changes, or recognising Claude Code's "Not logged in" output. Reproduce with
`env -i HOME=$(mktemp -d) PATH=... gaston-bridge`.

### A per-pass transfer budget for the file mirror (enhancement)

The Largest cap limits one file and the file-count cap limits how many, but
nothing limits the total a single pass moves: 565 screenshots of 0.9 MB each
pass both caps and copy 500 MB over a 10 Mbit link. Proposal: a budget expressed
as seconds of link time (the link speed is already measured at connect), so a
pass that would exceed it stops and says so, as the file-count cap does.

### Gaston as an external MCP server (enhancement)

The machine's tools are offered to the agent through an in-process MCP server.
Exposing them as a standalone MCP server would let other agents use a Windows
98 machine through the client. Design questions: how the server finds and
attaches to a running client, and what happens when either side restarts.

### The client's dangerous-programs list drops the profiles' read-only exceptions (bug)

With the client's built-in danger list, `fdisk /STATUS` and a bare `chkdsk`
are classified as system actions: the client's entry replaces the shell
profile's, and with it the profile's `safe_if` / `ask_only_if` exceptions
that let read-only uses through. Merge the profile's exceptions into a
client-declared entry for the same program, or let the client declare them.

### A script is not re-checked between being judged and being run (enhancement)

The permission desk reads a batch file or script to classify what it does,
and records its hash (`Verdict.scripts`), but nothing compares the hash when
the script runs, so a script changed between the decision and the run is
not re-judged.

## Client

### Make the client's connect asynchronous (enhancement)

`Connection::connect` (`win/wire/connection.cpp`) connects non-blocking with a
3 s `select()` on the UI thread, so against an unreachable host the window is
unresponsive for up to 3 s per retry. Split `rc_net_start` into begin and
finish around the connect and complete it from `WSAAsyncSelect(FD_CONNECT)`.
`gethostbyname` also blocks; the ini recommends an IP address.

### A cancelled `ui` request still runs (bug)

There is no cancel on the ui lane. `EXECKILL` exists for the job lane and is
answered on the reader thread; a `UICANCEL` of the same shape plus a generation
check in the ui engine would stop work the bridge has already given up on.

### A wait that never matches reports `truncated`, not `timeout` (bug)

On a desktop with many top-level windows the tree walk hits its node cap, and a
`wait_for` that cannot match reports `truncated` even after its own deadline has
passed. The step knows both facts; report the timeout when the deadline passed.

### Walking hidden windows with MSAA can open the Start menu (bug)

`TREE` with `hidden=1` and MSAA enabled can make the Start menu open on the
machine being walked. Options: refuse `hidden=1` when `msaa=1`, or walk hidden
windows by window tree only and use MSAA for visible ones.

### Stopping a DOS program leaves a stuck DOS session on Windows 98 (bug)

Killing an `exec` that runs a DOS program ends the console host but can leave
its DOS virtual machine (WINOA386) behind. Windows programs and Win32 console
programs stop cleanly.

### Tool detection ignores toolchains newer than their note (enhancement)

`win/tools_detect.ini` and the profiles under `bridge/profiles/` only claim the
versions their notes were measured on (for example a 1.1-era JDK), so a newer
install is detected without its note or not at all. Needs a rule for when a
note applies to a newer version, and notes for the newer releases.

### Ignore list: a section in Options, and a link in the transcript notice (enhancement)

The ignore list is a `.gastonignore` file opened from the folder button. Two
parts are not built: editing the default list in Options > Files (the page is
full; the property sheet would need to grow), and making "Edit ignore list" in
the transcript notice clickable (needs a `DWebBrowserEvents2` sink in
`htmlview.cpp`).

### Load the screen-automation code on demand (enhancement)

The automation tier is only used while an agent reads or drives the screen.
Moving it into a DLL loaded on first use would cut the client's committed
memory on a 32 MB machine when the screen settings are off.

## gremote

### Self-update rolls back only when the new build fails to load (enhancement)

`self_update` replaces `GREMOTE.EXE` through `GUPDATE.EXE` and rolls back if the
new build does not start. A build that starts but never answers on its port is
not rolled back. Proposal: GUPDATE waits for the new build to accept a
connection on its own port before committing.

## Testing and documentation

### Throttled-link test: run the suite over a 40 kbit/s link

The protocol is designed for links down to dial-up speeds, but no automated
test runs over one. A `tc netem rate 40kbit` setup around the VM, with a
short end-to-end script, would catch regressions in pacing and compression.

### Retake the guide's screenshots on the current version

Some images in `docs/images/` show older labels and an older protocol version.
Retake them on a clean Windows 98 desktop at the current release.

### Untested platforms: bridge on macOS and Windows; client on 95, 98 FE and Me

The bridge is tested on Linux and the client on Windows 98 SE. Reports from
other hosts, and from Windows 95 OSR2, 98 first edition or Me with IE 5, are
welcome.

### Intermittent failure in the remote suite

One test in `tests/python/remote/` failed once and has not reproduced. If you
see a failure there, attach the test name and the output.
