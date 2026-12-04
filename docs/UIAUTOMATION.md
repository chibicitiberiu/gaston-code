# Reading and driving the Win98 desktop

How `libautomation` works: what a node record holds and where each field
comes from, how controls are addressed, what the platform allows, and which
side of the wire does what. The agent-facing tools are `ui`, `input`,
`shot`, `ocr`, `get_clipboard` and `set_clipboard`. The guest side is
`win/automation/` (the library), `win/ui/` (the shared engine and the
client's frame handlers) and `win/inproc/` (the optional in-process tier).
The bridge side is `bridge/agent/tools.py`, `bridge/agent/steps.py`,
`bridge/agent/selectors.py` and `bridge/wire/uirec.py`/`uisel.py`.

## The tool surface

A client declares one of three automation levels in `HELLO automation=`:

| Level | Client setting | Tools registered |
|---|---|---|
| 0 | neither box ticked | none |
| 1 | Configure > Let it see the screen | `ui`, `shot`, `ocr`, `get_clipboard` |
| 2 | Configure > Let it control the desktop | all six: `ui`, `input`, `shot`, `ocr`, `get_clipboard`, `set_clipboard` |

Level 1 is read-only. The clipboard tools also need the client to declare
`clip=1`, because `automation` says what a machine allows and not what a
build has. `gremote` has the same three levels in `[ui] automation`.

Registering a tool costs context on every session, so a client that cannot
be driven is not told the driving tools exist. This is not the security
boundary: the guest refuses every screen op itself according to its current
level, and reads the level on each request.

```
ui         scope, pid, max_nodes, msaa, hidden, wait_for, wait_ms, settle_ms,
           inproc, target ; items_of=<selector>
input      steps=[...], timeout, settle
shot       x, y, w, h                      returns a PNG
ocr        x, y, w, h                      returns the text found in the region
get_clipboard
set_clipboard  text
```

- **`ui`** returns the control tree: one line per node with a selector to
  copy. `items_of=<selector>` lists one control's MSAA children (list rows,
  tree nodes, toolbar buttons, desktop icons), each ending in the `item="..."`
  form that `input` takes. `wait_for` and `settle_ms` fold a wait into the
  read.
- **`input`** is a JSON list run in order on the guest, stopping at the first
  failure (wire op `UIRUN`, `win/automation/steps.h`). A string types text,
  with `[Ctrl+S]`-style chord names; an object is one action: `focus`,
  `click`, `close`, `down`/`up` (keys and mouse buttons), `move`, `move_by`,
  `wait`, `wait_for`, `wait_gone`, `wait_text`, `idle`. The waits are steps,
  so "do a thing, then look" is one round trip.
- **`shot`** captures the screen or a rectangle (`w` and `h` are a width and
  a height). The bridge converts the BMP to PNG.
- **`ocr`** captures the same way and runs OCR on the bridge. It sits with the
  reading tools: a client that may be read but not driven can still be OCR'd.
- **`get_clipboard`** returns the text on the clipboard, or says it is not
  text, or says it was cut short. **`set_clipboard`** replaces it; text the
  guest's code page cannot hold is refused instead of typed as `?`.

**Targets, not pixels**, in this order: a control by selector; an `item`
inside it (an MSAA child by name); `text` inside a plain Edit control
(`EM_POSFROMCHAR`); an `at` offset from its corner; `screen` pixels last.

**Matching is loose by default.** `~=` is a case-insensitive glob, a mnemonic
`&` is never part of a caption, and `*` as a step is any class. More than one
match is an error that names up to three candidates with their windows and
suggests an ancestor selector. It never guesses, and `:nth` is the last
resort.

**Limits** (`bridge/agent/steps.py`, enforced again on the guest): 30 s per
step by default and 120 s at most; 120 s per list by default and 600 s at
most; `settle` up to 5 s; at most 64 wire lines per list, 2048 bytes in one
run of text, 16 KB for the whole list. A list outside these is refused
before anything is sent, not clamped, so the agent learns the bound. There is
no branching and no variable, on purpose: a failed wait stops the list, and
the agent is the control flow between lists.

**The guest keeps three promises.**

- Nothing stays held. Whatever a list pressed and did not release is released
  when it ends, fails or is cancelled.
- Typing goes where it was meant. Before every key and character the
  foreground must be the window the list put in front, or the list stops with
  `focus_lost`.
- Every step is bounded, and `UICANCEL` stops a list inside any wait.

**Characters are typed on the target's keyboard layout**: the key
`VkKeyScanEx` names, only if `ToAsciiEx` agrees it produces that character;
else a dead key then Space; else Alt+Numpad `0nnn`. Key names are a frozen,
versioned table (`bridge/agent/keynames.py`, `HELLO keys=`).

## The node

One record per control, flat and streamed, with the parent by reference.
The bridge assembles the tree, per the rule that the walk streams records
instead of building one. On the wire a record is length-prefixed, not
separated, because a window's text comes back through `WM_GETTEXT` and can
hold any byte, newlines included. The encoder is `win/ui/uirec.h` and the
parser is `bridge/wire/uirec.py`, pinned against each other by
`tests/python/guest/test_uirec_agreement.py`.

```
src     w                    w a window, a an accessible element, g reserved
path    0/3/1                child-index path from the root of this walk
parent  0/3                  "-" for a root
ctrl    1001                 GetDlgCtrlID; 0 when there is none
child   7                    MSAA child id; src=a only
rect    12 40 300 60         left top right bottom
flags   7                    1 visible, 2 enabled, 4 focused, 8 text timed out
class   Edit                 GetClassName; empty for src=a
text    Untitled             WM_GETTEXT via SendMessageTimeout
role    text                 MSAA role, or derived from class and style
name    Document             MSAA
value   hello                MSAA, an Edit's contents
state   focusable            MSAA, comma-joined
action  press                MSAA default action
sel     Notepad > Edit       computed by the bridge, never sent by the guest
```

A list box's items, a menu's entries and every element of a web page are
`src=a`. They have no HWND, and they outnumber the windows on a desktop;
that surplus is most of what an agent wants to click. A web page is one
window, so its tree is entirely `src=a`. `src=g` is defined for painted text
runs, and nothing emits it.

**No handle crosses the wire.** An HWND is meaningless across a session and
9x reuses them, so a handle that escapes can be sent back later and click
whatever inherited it. The bridge computes `sel` from the fields above and
the agent addresses controls with that. A stale selector is a clean
`not_found`. `path` is not an address either: it survives a repaint and not
a reorder. Computing `sel` on the bridge also keeps the guest from
transforming anything, and the bridge is the only side that holds the whole
tree and can tell whether `Button[text="OK"]` is unique or needs a parent
step.

`sel` is built by `bridge/wire/uisel.py`: the cheapest unique form first
(class, class with text, class with control id), then direct-child ancestry up
to four steps, then `:nth(k)`. The grammar has no way to name a `src=a`
element yet, so those records can be read and are not clickable by selector;
`input` reaches them through `item`.

### Three sources, in cost order

1. **Win32.** `EnumWindows`/`GetWindow(GW_CHILD)`, class, rect, style,
   visible, enabled, control id. Cheap, always available, works on
   applications that have never heard of accessibility.
2. **`WM_GETTEXT` through `SendMessageTimeout`.** Cross-process and
   marshalled by USER32, unlike `GetWindowText`, which returns only a
   caption. `LB_GETTEXT`, `LVM_GETITEMTEXT` and `TVM_GETITEM` are not
   marshalled and `VirtualAllocEx` does not exist on 9x, so list contents
   are never reachable by message.
3. **MSAA, `OBJID_CLIENT`.** Roles, values, default actions and state. This
   is where a list box's items and a checkbox's checked state live.

The in-process DLL is a fourth source and is not in the default path. See
"The in-process tier".

## Selectors

CSS-like, not XPath. The measured tree is 4 to 6 deep, so XPath's axes buy
nothing, and the thing writing these selectors is a language model, for
which CSS is far better represented.

```
Notepad                      class name
[class="#32770"]             a class that is not a bare identifier
#1001                        control id (GetDlgCtrlID)
Notepad > Edit               direct child
Notepad Edit                 any descendant
*[text~="*readme*"]          any class, said on purpose
[text~="*save as*"]          ~= case-insensitive glob; * any run, ? one char
[text="Save"]                exact; ^= prefix, $= suffix, *= contains
[name="Save"]                MSAA name
[role=pushbutton]            MSAA role
[action=press]               MSAA default action, lowercased
[state*="checked"]           MSAA state, a comma-joined list
:visible :enabled :focused   state
:nth(2)                      1-based, among the matches so far
```

A Win32 dialog's class is `#32770`, and a bare `#` introduces a control id,
so that class is written `[class="#32770"]`.

A mnemonic `&` is not part of any text or name: a button captioned `&Save`
matches `[text="Save"]`, and `&&` is one literal ampersand.

**A selector that matches more than one node is an error**, reported with
the count and the first few candidates. It does not pick the first. The
reason for a control tree over a screenshot is that it is exact, and silently
clicking one of four buttons called OK throws that away. The caller resolves
ambiguity by adding `:nth(n)` on purpose.

Limits, from `win/automation/select.h`: 4 steps, 3 attributes per step,
48-byte values. They keep a `Selector` small enough for a stack frame on a
platform with a 4096-byte guard page.

Matching on `name`, `role`, `value`, `action` or `state` forces MSAA
enrichment for the candidate nodes only, not the whole tree. The guest
matches selectors, which is a filter and not a transform: the records it
emits are unchanged and there are fewer of them. The alternative is streaming
every record across a link budgeted at 5 KB/s.

## Enrichment without wrecking the machine

**Walk from one root.** One `AccessibleObjectFromWindow` per root buys the
whole subtree. It returns more than the window tree does, because the
accessible tree holds simple elements with no HWND.

**Ask Win32 first.** A control's class and style bits are cheap, and for a
Button the style is the role. That classifies about half the windows on a
dialog at roughly a quarter of MSAA's per-node cost. The remainder is custom
classes, which is where MSAA earns its price.

MSAA costs about as much as everything else in a walk together and returned a
name for well under half the nodes on a plain Win32 desktop. So:

- **Never on the whole tree.** Enrich the nodes a selector is deciding
  between, and the node a caller asked about.
- **`OBJID_CLIENT`.** `OBJID_WINDOW` is the frame and carries nothing: ask
  for it and every node comes back as role 9, which reads exactly like "MSAA
  knows nothing on this machine".
- **Visible windows only by default** (`hidden` opts in). Asking oleacc about
  a hidden window realises the Start menu and leaves it open, painted and
  owned by nothing, so a tool that reports what is on screen would change
  what is on screen. It is also a hang: on a Pentium 200 the same desktop
  walks in about 90 ms visible-only and takes 155 s with hidden windows,
  because oleacc can block on a hidden window without bound. Skipping them
  also halves the work, since 45 of 83 nodes on one measured desktop were
  invisible.

## Hung windows

Every cross-process read can block on the target's message loop.
`WM_GETTEXT` goes through `SendMessageTimeout` with `SMTO_ABORTIFHUNG`. The
cost tracks the budget handed over, not how fast the target answers: the same
45-node walk took 72 ms at a 200 ms budget and 485 ms at 2000 ms, with zero
timeouts either way. So the budget is the smallest that works (`call_ms`).

When a window fails to answer, the failure belongs to its thread, so the walk
marks the thread and reorders what remains:

1. normal: nothing known against it
2. later: another thread of a process that has already stalled once
3. last: the thread that stalled

One wedged application with thirty controls then costs one timeout, not
thirty. The middle tier is real on 9x: a 16-bit app holding Win16Mutex blocks
USER and GDI for every thread, so "another thread of the same process" is
evidence.

The walk is bounded by a total deadline (`timeout_ms`), not by a node count.
`max_nodes` only guards against a cyclic `GW_HWNDNEXT` chain.

An MSAA property call such as `get_accName` against a process wedged in its
own STA has no timeout parameter. `win/automation/calldeadline.cpp` installs
an `IMessageFilter` on the ui thread whose `MessagePending` returns
`PENDINGMSG_CANCELCALL` past the deadline, with a `SetTimer` so it is called
at all. The filter is consulted only when a message arrives, so every thread
that runs the engine must keep dispatching its queue. `IsHungAppWindow` is not
used: it is Windows 2000 and later.

## Change detection

`SetWinEventHook(..., WINEVENT_OUTOFCONTEXT)`, resolved with `GetProcAddress`
(`win/automation/watch.cpp`). Events are delivered on the installing thread
through its own message queue, with no DLL and no code in anyone else's
process. They say what changed, which window and when, where
`FindFirstChangeNotification` on the filesystem only says "something under
here". The feed needs a message pump, which the ui thread has.

Events are mapped to four kinds: structure (create, destroy, show, hide),
content (name or value change), focus (foreground and focus changes) and
location. A fixed ring holds the last 32 and counts what it drops, so a
chatty desktop cannot grow it. gremote's ui lane starts the feed with the
first request and stops it after about three seconds without one, because a
system-wide hook left installed wakes the process on every window event on
the machine.

## Synchronisation

Waits are built on that feed, which was measured complete on 20 of 20
actions. The order is fixed: **subscribe, then check, then wait.** Checking
first races, because the thing can appear between the check and the
subscription and the wait then blocks for its whole timeout on a condition
that is already true.

```
UiWaiter::forControl(selector, opt, budgetMs, report)
UiWaiter::forText(selector, substring, opt, budgetMs, report)
UiWaiter::forGone(selector, opt, budgetMs, report)
UiWaiter::forIdle(quietMs, budgetMs, report)
```

`forIdle` waits until the desktop has produced no event for `quietMs` in a
row and costs no tree scans. It is what to use after a click and before
reading the result. In a step list these are `wait_for`, `wait_text`,
`wait_gone` and `idle`; on `ui` they are `wait_for`/`wait_ms` and `settle_ms`.

Every wait says why it ended (matched, timed out, ambiguous, cancelled),
never a bare boolean, and a timeout returns the tree as it stood. If the feed
cannot be installed the wait still works and the report says `polled`. The
feed is not trusted blindly either: a wait rescans every second
(`RC_WAIT_BACKSTOP_MS`) even without an event, because a feed that drops one
event in ten makes a wait hang rarely, which is the worst failure schedule.
Wine, for one, emits `EVENT_OBJECT_CREATE` for a hidden popup and never
`DESTROY`.

The wait is a header or a step and not a separate op because the loop an
agent runs is "do a thing, then look". Folding the wait in turns three round
trips into one, and behind a socket to a 200 MHz machine the round trip is
the expensive part.

## Input

`keybd_event` and `mouse_event`. `SendInput` exists on 98 but not on 95 or
NT4 before SP3, so it is resolved with `GetProcAddress` and preferred when
present: it delivers a batch atomically, which matters on a machine a person
may also be touching.

- `AttachThreadInput` before a cross-thread `SetFocus`, and detach
  afterwards, or the worker permanently inherits the target's input-queue
  state.
- "Never type into our own window" compares the process from
  `GetWindowThreadProcessId(target)` against ours and refuses the whole
  process. Comparing HWNDs misses a child control, which is a different
  HWND on the same thread.
- Before typing, the foreground window is verified to be the target. Win98
  does have a foreground lock (15000 ms by default), and
  `SPI_SETFOREGROUNDLOCKTIMEOUT` = 0 is accepted and read back, so
  `Input` relaxes it for the one call and restores it. `AttachThreadInput`
  is the fallback.
- **Activation is the only route.** `SetForegroundWindow` works from a
  background process with no window of its own. `BringWindowToTop` and
  `SetWindowPos(HWND_TOP, SWP_NOACTIVATE)` are ignored across a process
  boundary on 9x, so a quiet raise does not exist. A `focus` step raises the
  window containing the target and does nothing else; use it where a click
  would be wrong, such as photographing a window that is behind another.
- `click` resolves a selector to its rectangle centre and performs the same
  `mouse_event` as a coordinate click, then checks `WindowFromPoint` and
  refuses if something else is on top. There is one execution path.

## Screenshots

The guest captures at the lesser of the display depth and a `bpp` cap (the
request's `bpp`, default 8), in strips into a small
fixed buffer, wraps them as a BMP and sends them. A full-screen DIB is 307 KB
and the guest's memory is tight, so nothing holds the whole image. The
bridge does palette work, depth reduction, diffing, OCR and PNG. Region
capture is the default use, since the control tree already returns window
rectangles.

On an 8bpp display the memory DC needs the live hardware palette selected in
before `GetDIBits` (`ScreenPalette`, `win/core/palette.cpp`), or colours
outside the 20 static ones come back wrong.

The wire compresses guest to bridge at level 1. Deflate beats GDI's RLE at
every depth where both exist, and level 6 would be slower than the 10 Mbit
link on a 200 MHz CPU.

## The in-process tier

Opt-in per request, off by default (`ui(inproc=true)`, client only). It does
not fall back quietly: `status=` always says which tier answered, because
only one of them can read a list box.

| | file |
|---|---|
| the shared-memory layout, used by all three sides | `win/inproc/shm.h` |
| the collector that runs inside the target | `win/inproc/collect.c` |
| the DLL: hook, import patch, request service | `win/inproc/hookdll.c` |
| the controller: deny list, targeted hook, teardown | `win/ui/inject.*` |

**Why it exists.** `LB_GETTEXT`, `LVM_GETITEMTEXT` and `TVM_GETITEM` take a
pointer, and on 9x nothing marshals it across a process boundary at any clock
speed. NT's answer is `VirtualAllocEx` in the target, which 9x does not have.
Inside the target there is nothing to place, so list, tree and list-view
contents are ordinary there.

**The hook must be in a DLL.** With the proc in an EXE, Win98 installs the
hook, returns a valid handle and never calls it, so a return-value check
proves nothing. **`WH_GETMESSAGE` is the type that works:** of the four tried
(`WH_CALLWNDPROC`, `WH_GETMESSAGE`, `WH_CBT`, `WH_CALLWNDPROCRET`), only it
delivered when aimed at one thread; the others installed cleanly and ran
nothing. It fires inside `GetMessage`, so the controller must post as well as
send. A named file mapping carries data back, since a DLL's globals are
per-process.

**What keeps it from being a liability:**

- **One thread**, by `WH_GETMESSAGE` aimed at the target's own, never a
  system-wide hook that reaches every process.
- **A deny list with no force escape**, compared case-insensitively, listing
  `EXPLORER.EXE`, `MSGSRV32.EXE`, `KERNEL32.DLL` and `MPREXE.EXE` among
  others (`win/ui/inject.cpp`). A bad kill is immediate and visible; a bad
  injection shows up later and belongs to the host.
- **Pid and basename.** A 9x pid is an obfuscated pointer into the process
  database and it is reused, so a target that exits can hand its pid to
  something else. A process that cannot be named is refused.
- **Never resident.** The hook goes in, the request is served, the hook comes
  out, and the mapping stops naming anybody, all inside one call.
- **The collector's path allocates nothing**, uses neither the CRT nor COM,
  and never blocks without a timeout. It runs on a thread borrowed from
  someone else's message dispatch, and while it runs their program is not
  painting.
- **`LB_GETTEXT` is asked its length first.** It writes the item and takes no
  capacity, so the only defence against a long row is refusing it.

The DLL also carries an import-table patch that records text drawn through
`TextOut`, `ExtTextOut`, `DrawText` and `DrawTextEx` (A and W forms), gated
by a `patch_pid` the controller sets before `LoadLibrary`, because `DllMain`
decides inside that call. The patch is removed on `DLL_PROCESS_DETACH`
always, since an import table left pointing into an unmapped DLL crashes the
host later, at its next draw. The controller does not return the captured
runs on the wire.

## Where each piece runs

| | guest | bridge |
|---|---|---|
| enumerate, read, click, type | yes | |
| MSAA enrichment | yes | |
| capture, deflate | yes | |
| selector matching | yes | |
| selector generation (`sel`), step compilation and validation | | yes |
| tree assembly, depth reduction, diffing, OCR, PNG | | yes |
| saying so on screen, and stopping it | yes | |

The last row is the guest's alone. The bridge cannot say the desktop is being
driven, since it is not the machine with the desktop, and the person who
wants it to stop is in front of that machine. The strip ("Gaston is
controlling the desktop"), its Stop button and its global chord
(Ctrl+Alt+Shift+F12 in the client, F11 in gremote) live in `win/automation/indicator.cpp`. What reaches the
bridge is the ordinary `cancelled` the caller would have had from a `STOP`.

## Where this runs in the client, and what can block it

**A dedicated ui worker, never the paint thread.** The main thread also owns
the transcript view, an in-place-active MSHTML control that is
`OleInitialize`d on it. A walk sends `WM_GETTEXT` to every window it finds,
and a same-thread `SendMessage` is a direct call, so walking our own process
from the main thread re-enters MSHTML during dispatch (`WalkOptions::excludePid`
exists for this and the client passes its own pid). `UiWatch::settle()`
dispatches the whole thread queue, which on the main thread re-enters window
procedures and can re-enter the RPC handler with the next inbound frame while
a ui operation is in flight. And a wait is seconds long by design; the main
thread is the client's repaint.

So the ui work is a `Service` (`win/ui/uiservice.cpp`) owning one thread that
creates a message queue, calls `CoInitialize` and does nothing else.

### Two callers, one engine

`win/ui/uiengine.cpp` implements `TREE` and `RUN` behind an abstract `UiLink`
(`win/ui/uilink.h`). Each exe supplies the framing: the client's `NetUiLink`
sends `UIENT`/`UIDAT`/`UIEND` through `rc_net`, and gremote's `RespUiLink`
sends `DATA`/`OK`/`ERR` through a `Responder`. Nothing above the seam spells
either vocabulary. What the engine assumes of its caller:

- **A thread with a message queue, an STA and a pump.** Both callers create
  the queue before publishing the thread, `CoInitialize` on it, and dispatch
  what they do not own. Without the dispatch `CallDeadline` silently stops
  working.
- **A `UiContext` built and destroyed on that same thread.** Every member is
  apartment- or thread-bound.
- **Limits from the caller**, through `UiLink::limits()`. The client keeps its
  compiled-in ceilings and gremote's `[ui]` section feeds the same numbers.
- **An automation level, not a flag.** `UiLink::automationLevel()` returns
  the capability enum, because level 1 means read-only and a bool would let a
  step list type into a box configured not to be driven. The client declares
  0, 1 or 2 from its two settings; gremote reads `[ui] automation`.
- **A stop flag it polls**, between steps, inside every wait, at every node of
  a walk and at every strip of a capture (`UiLink::stopFlag()`).
- **No `Injector`.** The in-process tier belongs to the client: its `inproc`
  branch lives in the client's dispatcher, and gremote refuses `inproc`
  instead of answering with the out-of-process result, which would read a full
  list box as empty.
- **A driving indicator, or none.** `UiLink::overlay()` returns the strip, or
  null where there is nobody to tell (a check, a probe, `[ui] indicator=0`).
  `rc_ui_run` raises it around the step runner and nowhere else, so a request
  refused at the gates never raises a window claiming the desktop is being
  driven. The runner gets the same pointer, because the strip is a topmost
  window of our own and a click beneath it has to be let through.

  `overlay()` is the one virtual with a default implementation, deliberately.
  `libautomation` is also linked by the check and probe programs, and wlink
  pulls a library member in on any symbol reference. The engine and runner
  call `DriveOverlay`, which is abstract and header-only
  (`win/automation/overlay.h`), so the window, thread and paint code stay out
  of images that could never raise them. For the same reason Stop is a
  `StopSink` the owning program implements: what Stop does is an `INTERRUPT`
  frame in the client and the tray's "automation off" in gremote, and a
  library knows neither.

`SHOT` is not shared. It is a short header-clamping wrapper over a sink that
is per-exe anyway, and a virtual call to save it costs more than the
duplication. Both copies take the indicator strip out of the frame before the
capture and put it back after.

## Testing

Wine settles the grammar and nothing else. It proves the C logic, the data
structures and the cross-language agreements; it does not prove the platform.
Three divergences are known:

- its oleacc returns the generic client object for every window class, so
  roles and names look wrong in a way the real 98 does not;
- it emits `EVENT_OBJECT_CREATE` and never `EVENT_OBJECT_DESTROY` for a
  hidden popup, which is what the wait backstop is for;
- it honours `WINEVENT_SKIPOWNPROCESS` in name only.

Timing, the foreground lock, MSAA costs and hidden windows have to be
measured on a real Windows 98 machine.
