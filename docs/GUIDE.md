# Setting up Gaston Code

Claude Code, on a Windows 98 machine. The Win98 box is both the terminal
you sit at and the workspace the agent operates on; a bridge process on a
modern machine runs Claude Code and talks to it over one TCP connection.

This guide sets up both halves. Allow half an hour the first time.

## What you need

**On the Windows 98 machine**

- Windows 98 SE, which includes Internet Explorer 5 (the transcript is
  drawn by IE's HTML engine). Windows 95 OSR2, 98 first edition and Me
  may work with IE 5 installed, but are not tested.
- A TCP/IP stack with an address, and the modern machine reachable from
  it. If `PING 10.0.0.5` works from a DOS prompt, you are ready.
- About 1 MB of disk.
- 32 MB of RAM, which is the tested minimum. It may run on 16 or 24 MB,
  but that is not tested and not supported.
- A way to copy a zip onto it: a network share, a CD, a floppy.

**On the modern machine** (tested on Linux; macOS and Windows should
work but are not tested)

- Python 3.11 or newer.
- **Claude Code, installed and logged in.** The bridge runs your copy
  rather than carrying its own. This is the one prerequisite, and it is
  the thing most likely to be wrong, so it comes first below.
- `pipx`, or `uv`. Either will do.

## 1. Claude Code

If you already use Claude Code, skip to step 2 -- but check `claude -v`
says **2.0.0 or newer**, because the bridge refuses to start below that.

On Linux or macOS:

```
curl -fsSL https://claude.ai/install.sh | bash
```

On Windows, in PowerShell:

```
irm https://claude.ai/install.ps1 | iex
```

Then run `claude` once and sign in. The bridge cannot do this for you,
and a Claude Code that is installed but not signed in fails later, when
the Win98 client connects, rather than at startup.

Newer versions of Claude Code should work. The bridge writes a warning
to its log if yours is older than the one its Agent SDK was built
against.

## 2. The bridge

Download `gaston_code_bridge-0.4.4-py3-none-any.whl` from the
[releases page](https://github.com/chibicitiberiu/gaston-code/releases),
then:

```
export PIP_NO_BINARY=claude-agent-sdk
pipx install gaston_code_bridge-0.4.4-py3-none-any.whl
```

On Windows, in PowerShell, use `$env:PIP_NO_BINARY="claude-agent-sdk"`
instead of `export`. With `uv` instead of `pipx`, the variable is
`UV_NO_BINARY_PACKAGE` and the command is `uv tool install`.

### Why the variable

Without it you get the agent SDK's platform wheel, which carries its own
copy of Claude Code -- 219 MB of binary you have already installed, and
the SDK would use that copy in preference to yours. The variable asks
for the SDK's source package instead, which carries none.

Measured: 75 MB installed with it, 290 MB without. It affects this one
install and nothing else on your system.

### If your Python is too old

`uv` downloads one rather than making you install it:

```
uv tool install --python 3.13 \
    --no-binary-package claude-agent-sdk \
    gaston_code_bridge-0.4.4-py3-none-any.whl
```

That is the answer for a stable distribution whose system Python is
3.10 or older.

## 3. Run the bridge

Pick a secret. Any string the two machines share; it is what stops
anyone else on your network from driving this.

```
export GASTON_SECRET=pick-something-nobody-can-guess
gaston-bridge --host 10.0.0.5 --cwd ~/gaston-work
```

On Windows, in PowerShell: `$env:GASTON_SECRET="..."` and then the same
`gaston-bridge` line. About that line:

**`--host` is required in practice.** Without it the bridge listens on
`127.0.0.1` only and the Win98 machine's connection never arrives. Use
the modern machine's own address on the network the Win98 box is on.

**`GASTON_SECRET` has no other route in.** There is no `--secret` flag
and no config file -- a secret on a command line is readable by every
process on the box. Set it in your shell profile, or in a systemd unit's
`Environment=`, or it dies with the shell. The bridge **refuses to
start** on an outward `--host` with no secret, or with the placeholder
this project ships.

**One bridge and one `--cwd` per person.** Machines sharing a bridge are
kept out of each other's conversation folders, but they share the bridge
computer's shell, and a command the agent runs there is not fenced the
same way.

**`--cwd` should be a small, dedicated directory.** It is also the tree
that gets mirrored to the Win98 machine, file by file, over a 10 Mbit
link. Pointing it at a large repository means mirroring that repository.
Without it the bridge uses a directory under the system temp dir, which
a reboot takes.

It should print:

```
claude code 2.1.310 at /home/you/.local/bin/claude (on PATH)
listening on ('10.0.0.5', 7890)
```

If instead it refuses, read it -- it names every Claude Code it found and
what was wrong with each.

## 4. The client

Download `gaston-0.4.4-win98.zip` and **unpack it on the modern
machine** -- Windows 98 cannot open a zip by itself. Carry the folder
across however suits you: a network share, a CD, a floppy. Then, on the
Windows 98 machine, copy it into a folder of its own. Any folder works;
this guide uses `C:\GASTON`:

```
MD C:\GASTON
COPY *.* C:\GASTON
```

Keep the long filenames. `view.css`, `view.tpl`, `export.css` and
`tools_detect.ini` are opened by those exact spellings, and
`tools_detect.ini` has no 8.3 form at all. A CD keeps them only if it is
burned with Joliet; if your transfer shortened it to `TOOLSDET.INI`,
rename it back.

Run `C:\GASTON\GASTON.EXE`. The first time, Options opens on the
**Connection** page and asks for the bridge's address and secret: set
**Host** to the modern machine, leave **Port** at 7890 unless you
changed it, and set **Secret** to the same value as `GASTON_SECRET`.
Press OK and it connects.

You can set the same three values in `C:\GASTON\gaston.ini` with
Notepad instead, before the first run:

```
[bridge]
host=10.0.0.5
port=7890
secret=pick-something-nobody-can-guess
```

`secret` must match `GASTON_SECRET` exactly. The file as shipped says
`host=192.168.1.2` and `secret=change-me`, which connect to nothing on
purpose; while either is still there, the client opens Options at
startup.

![The client, connected](images/connected.png)

"Connected to bridge" means both halves found each other. Type a message
and press Send.

## 5. Your first conversation

![A tool call and its result](images/toolcall.png)

Ask it to do something on the machine -- "what version of DOS is this?",
"list C:\\WINDOWS", "write me a hello world in QBasic". The agent runs
commands on the **Windows 98 machine**, not on the bridge host.

The first time it wants to do something, you get a bar:

![The permission bar](images/permission.png)

Allow or Deny. **This chat** allows that kind of action for the rest of
the conversation.

### The bar at the bottom

- **Mode** sets how often you are asked:
  - **Ask first**, where to start: anything that changes something on
    the machine asks you; reading files does not.
  - **Free in work folder**: changes inside the conversation's folder
    and trusted programs run there without asking; the rest asks.
  - **Plan first**: the agent reads and proposes a plan, and changes
    nothing until you approve it.
  - **Auto**: works freely in the folder, and a second model checks
    everything else, asking you only when it is unsure. Not available
    with Haiku.
- **Model** and **Effort** choose the Claude model and how long it
  thinks. Changing the effort of a running conversation starts a copy of
  it with the history intact.
- **Commands** lists the slash commands Claude Code understands, such
  as `/compact`.

Configure > What can run without asking edits the modes and the lists
of protected folders and trusted programs.

### Where the files go

Each conversation gets a folder on the machine, inside the `WORK`
folder beside `GASTON.EXE` unless Options > Files names another, and its
contents are mirrored to the bridge host. What is left out of that mirror
is listed in `.gastonignore`, a file in that same folder. The folder
button at the bottom right of the window -- it shows the folder's path
-- has **Edit ignore list**, which opens it in Notepad. Any `.gitignore`
you put there is read as well. Files in `temp\` and `tmp\` stay where
they were made.

If you and the agent change the same file, your copy wins, the agent's
version is kept under `.gaston\conflict\`, and a bar at the top of the
transcript stops the agent. Finish your edit and press **Continue**: the
agent then merges the two.

### What is sent to Anthropic, and the cost

The bridge runs your Claude Code, signed in to your account, and usage
is billed to that account like any other Claude Code session. What the
agent works with is sent to Anthropic as part of the conversation: your
messages, the output of commands it runs, files it reads, and
screenshots or clipboard text if you let it see the screen. The default
model is Sonnet (`--model` changes it on the bridge, the Model menu per
conversation). The status bar shows each turn's cost.

### Letting it see or control the screen

Both are off on a new install. In the **Configure** menu:

- **Let it see the screen** lets the agent take screenshots, read the
  text of windows and controls, and read the clipboard.
- **Let it control the desktop** also lets it click, type and change the
  clipboard. Turning it on turns on seeing as well.

The same two switches are at the bottom of Options > Permissions, as
**Screen: view** and **Screen: control**.
While the agent is controlling the desktop, a strip at the top of the
screen says so; Ctrl+Alt+Shift+F12 stops it.

## 6. gremote, which is optional

`gremote-0.4.4-win98.zip` is a separate download and a separate
decision. It is a server for the Windows 98 machine that lets a program
on the modern machine run commands there, copy files, take screenshots,
read the window tree and send keystrokes and clicks: a remote control,
usable from a script or from an agent running on the modern machine.
Gaston Code does not need it.

**What it exposes.** It listens on TCP port 7401. Whoever reaches that
port with the secret can run programs, read any file and type at the
desktop, and the secret travels unencrypted. Use it only on a network
you trust.

To install it, copy the zip's contents into a folder of their own (this
guide uses `C:\GREMOTE`) and edit `gremote.ini`:

- `secret=` something long and random. gremote refuses to start while it
  is still `change-me`.
- `allow=` the modern machine's address. Empty means any machine on the
  network can try.
- `[ui] automation=` `2` allows screenshots, keystrokes and clicks, `1`
  screenshots and window text only, `0` neither.

Run `GREMOTE.EXE`; `GREMOTE.LOG` beside it should say
`listen: on 0.0.0.0:7401`. To start it at every boot, before anyone logs
on, right-click its tray icon and tick **Start at boot**.

On the modern machine, the client is a Python library published beside
the zip. It needs the bridge's wheel from the same release:

```
python3 -m venv ~/gremote-env
export PIP_NO_BINARY=claude-agent-sdk
~/gremote-env/bin/pip install gremote_client-0.4.4-py3-none-any.whl \
    gaston_code_bridge-0.4.4-py3-none-any.whl
```

The [README](https://github.com/chibicitiberiu/gaston-code#gremote-remote-control-for-the-windows-98-machine-optional)
has a short example, and
[docs/REMOTE.md](https://github.com/chibicitiberiu/gaston-code/blob/master/docs/REMOTE.md)
describes every operation.

## 7. Bridge options

`gaston-bridge --help` lists them all. The ones worth knowing:

| Option | What it does |
|---|---|
| `--host` | The address to listen on. Default `127.0.0.1`, which the Windows 98 machine cannot reach. |
| `--port` | Default 7890. Change the client's Port to match. |
| `--cwd` | The folder conversations work in, and the tree mirrored to the Windows 98 machine. |
| `--model`, `--effort` | Defaults for new conversations. |
| `--no-sync` | Mirror nothing; files reach the machine only when the agent copies them one at a time. |
| `--claude-cli` | The Claude Code to run, if the bridge picks the wrong one. |
| `-v` | Log every frame, permission decision and sync pass. |

To keep the bridge running after you log out, run it as a service, for
example a systemd user unit with `Environment=GASTON_SECRET=...` and the
`gaston-bridge` line as `ExecStart=`.

## 8. Upgrading

Use the client and the bridge from the same release; a mismatch shows
`[bad_version]`.

- **Bridge:** install the new wheel over the old one with
  `pipx install --force <the .whl>` (keep `PIP_NO_BINARY` set).
- **Client:** close `GASTON.EXE` and copy the new files over the old
  ones. Keep your `gaston.ini`, `machine.id` and `tools.ini`;
  `tools_detect.ini` is replaced on purpose.
- **gremote:** quit it from its tray icon, copy the new files over, and
  start it again. Start at boot keeps pointing at the same path.

## 9. Uninstalling

- **Bridge:** `pipx uninstall gaston-code-bridge`. Its conversation list
  is in `~/.gaston-code/` (or wherever `GASTON_STATE` points), and the
  conversations' files are in the `--cwd` folder.
- **Client:** delete the install folder (`C:\GASTON`) and the work
  folder (`WORK` inside it unless you chose another).
- **gremote:** untick **Start at boot** in its tray menu first, so no
  startup entry is left behind, then quit it and delete its folder.

## Troubleshooting

The client shows errors as `[name] detail` in the transcript. The names
are worth searching for:

![Error messages in the transcript](images/errors.png)

| What you see | What it means |
|---|---|
| `[bad_secret] rejected` | The secret in Options > Connection (or gaston.ini) does not match `GASTON_SECRET`. Check for trailing spaces. |
| `[bad_version] bridge speaks N, guest speaks M` | The two halves are from different releases. Use the client and bridge from the same one. |
| `[bad_caps]`, `[bad_prefs]` | Same cause: a client and bridge that disagree about a setting. Same fix. |
| `[bad_mem]` | The client sent a malformed handshake. Use a client and bridge from the same release. |
| `[prefs_timeout]`, `[hello_timeout]` | The client connected and then went quiet. Usually a very slow link. |
| `[bad_frame_cap]`, `[expected_prefs]` | The client and bridge disagree about the protocol. Use both from the same release. |
| `Cannot reach <host>:7890 - retrying` | The bridge is not running, or `host` is wrong, or a firewall is in the way. Try `PING` from a DOS prompt first. |

**Nothing happens when you press Send, and no error.** Look at the
bridge's own output on the modern machine. If it says it could not start
Claude Code, the usual cause is a Claude Code that is installed but not
signed in -- run `claude` on that machine and check.

**The bridge refuses to start.** It explains why in full. The two common
ones are no `GASTON_SECRET` with an outward `--host`, and no usable
Claude Code.

**A reinstalled machine's conversations are gone from the list.** The
bridge files conversations under a machine ID, kept in
`C:\GASTON\machine.id`, and a fresh install makes a new one. If you
still have the old ID (from the old `machine.id`, or the old
Options > Connection), enter it under **Machine** on Options >
Connection and the old conversations come back.

**A second copy does not start.** Only one `GASTON.EXE` runs at a time;
starting another brings the first to the front.

**Where the logs are.** `C:\GASTON\GASTON.LOG` on the Windows 98 side;
the bridge writes to its own terminal, and `-v` makes it verbose.

## Licence

Gaston Code is **GNU AGPL v3 only**. Section 13 is the clause that
matters for a program shaped like this one: if you modify it and let
people use it over a network, they are entitled to the source of your
modified version. The bridge-and-client arrangement *is* a network
interaction, so that is the ordinary case here rather than an edge one.

`LICENSE.TXT` and `NOTICE.TXT` travel with every download.
