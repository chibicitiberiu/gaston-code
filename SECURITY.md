# Security

## Reporting a vulnerability

Report it privately through GitHub: open the repository's **Security** tab
and choose **Report a vulnerability**
(<https://github.com/chibicitiberiu/gaston-code/security/advisories/new>).
Do not open a public issue, pull request or discussion for a vulnerability.

Include what an attacker needs (network position, whether they hold a
secret), the steps to reproduce, and the versions of the client, bridge or
gremote involved.

## The threat model

Gaston Code is built for a Windows 98 machine and a modern machine on the
same trusted local network. Cleartext on that network is an accepted risk,
stated here rather than hidden. Read this before you expose anything.

### What is on the network

| connection | listener | port | carries |
|---|---|---|---|
| client to bridge | the bridge, on the modern machine | 7890 | prompts, replies, file sync, every command the agent runs |
| gremote client to gremote | `GREMOTE.EXE`, on the Windows 98 machine | 7401 | remote exec, files, desktop control |

`GASTON.EXE` dials out to the bridge and listens on nothing. gremote is
optional and is the only thing that listens on the Windows 98 machine.

**Both connections are cleartext TCP.** There is no encryption. Deflate
compression is not encryption. The shared secret is sent in plain text at
the start of each connection, so anyone who can see the traffic can read it
and everything after it.

**The shared secret is the only control.** There are no user accounts, no
per-command authentication and no challenge-response. Whoever presents the
right secret is treated as the person at the keyboard.

### The bridge

- It reads its secret only from the `GASTON_SECRET` environment variable,
  never from the command line, where other processes on the host could read
  it.
- It binds `127.0.0.1` unless you pass `--host`.
- On a loopback address with no `GASTON_SECRET`, it uses the published
  development secret `dev-secret` and logs a warning.
- It **refuses to start** on any address that is not loopback if
  `GASTON_SECRET` is unset, or if it is set to `dev-secret`.

A peer that passes the handshake can:

- send prompts that the agent acts on, and answer its permission prompts;
- **declare its own execution modes.** The client sends the permission modes
  at handshake and whenever they change, and the bridge enforces what it is
  told, including a mode that
  allows every category without asking. What the bridge holds regardless of
  the declared mode is listed under "Invariants outside the matrix" in
  [docs/PERMISSIONS.md](docs/PERMISSIONS.md).

The agent is Claude Code running on the bridge host, as the user who started
the bridge and with that user's Claude sign-in. Its tools include a shell on
that host: commands Claude Code's own sandbox can contain run without asking,
and the rest are decided by the `bridge_shell` setting of the mode the peer
declared. **Treat the bridge's secret as giving a shell on the bridge host
under that account, and use of your Claude account.**

### gremote

- It binds `0.0.0.0:7401` by default.
- It **refuses to start** if `secret=` is empty or still `change-me`.
- `allow=` takes one address or one address/prefix (`192.168.1.20` or
  `192.168.1.0/24`). Peers outside it are closed before authentication. An
  empty `allow=`, the default, admits any address.
- It serves one client at a time and has no remote quit.

Whoever holds gremote's secret can run any program, read and write any file,
reboot the machine, and replace `GREMOTE.EXE` itself. With `[ui]
automation=2` (the default) they can also take screenshots, read the window
tree and type and click. `automation=1` allows looking but no input;
`automation=0` turns the desktop lane off. The tray icon's menu changes this
level at the keyboard.

### What to expose and what not

Do:

- Keep the Windows 98 machine and the bridge host on a network you trust: a
  home LAN, or better, a segment of its own.
- Bind the bridge to the interface that faces the Windows 98 machine
  (`--host 192.168.1.10`), not `0.0.0.0`.
- Use long random secrets, different for the bridge and for gremote, for
  example `python3 -c "import secrets; print(secrets.token_urlsafe(24))"`.
- Set gremote's `allow=` to the one address that drives it.
- Lower `[ui] automation` if you do not need gremote to control the desktop,
  and do not install gremote at all if you do not need remote control.

Do not:

- Forward port 7890 or 7401 through a router, or expose either to the
  internet. If you need to reach the setup from elsewhere, first join the
  LAN over a VPN you already trust.
- Run either on a network you do not control.
- Use `dev-secret` anywhere other than a loopback test.
- Post logs or INI files without checking them for your secret.
