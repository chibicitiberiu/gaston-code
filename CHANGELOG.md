# Changelog

Versions are alpha releases. Each one is published on the
[releases page](https://github.com/chibicitiberiu/gaston-code/releases)
with the client, gremote, the bridge, the gremote client and the guide.
The client and the bridge must come from the same release.

## 0.4.5

### Client
- First-run setup: when the bridge address or secret is still the shipped
  example, Options opens on the Connection page at startup and asks for
  both. The boxes start empty, and the client does not try to connect
  until they are set. A client with no `gaston.ini` writes the `change-me`
  placeholder rather than the published development secret.
- Screen access is two settings: **Let it see the screen** (screenshots,
  window text, clipboard reads) and **Let it control the desktop** (clicks,
  typing, clipboard writes). Control implies seeing. Both are off on a new
  install; an existing `gaston.ini` keeps what it had. They are in the
  Configure menu and on Options > Permissions.
- Options > Connection shows the machine ID and accepts another one, so a
  reinstalled machine can get its conversations back.
- The default work folder is `WORK` beside `GASTON.EXE`, wherever it is
  installed. It was `C:\Gaston` in the client and `C:\WORK` in the shipped
  ini. The client protects the files directly in its own folder, not the
  work folder inside it.

### Bridge
- A new conversation's folder is made at its first message and the agent
  is given its full path, so its first file lands in the folder.
- The Largest file limit applies to files coming back from the Windows 98
  machine as well as to files going to it, and the notice about a file
  over the limit is shown once rather than on every sync pass.
- Refusing to listen on the network without a secret now says what the
  risk is in plain words.

### gremote
- **Start at boot** in the tray menu writes the autostart entry with
  gremote's own path, wherever it is installed. The release no longer
  ships `GREMOTE.REG`.
- gremote has its own icon, in the tray and on the program file.

### Documentation and project
- The README has step-by-step setup and a gremote section, including how
  to let an agent on the modern machine drive the Windows 98 machine.
- The guide, ARCHITECTURE, PERMISSIONS, REMOTE, UIAUTOMATION and FORKED
  documents were checked against the code and corrected.
- New CONTRIBUTING.md and SECURITY.md.
- CI runs lint and the tests on every push and pull request.
- 32 MB of RAM is stated as the tested minimum.

## 0.4.4
- Files over 8 KB failed to reach the Windows 98 machine through the
  mirror.
- Scratch folders `temp/` and `tmp/` in each work folder are not mirrored,
  and the agent is told to use them.
- The ignore list is a `.gastonignore` file in each work folder, opened
  from the folder button.
- A new chat appears in the list when its first turn starts.

## 0.4.3
First published alpha.
