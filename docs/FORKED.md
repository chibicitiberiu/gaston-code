# Forked and vendored code

Two third-party codebases are in the tree, both MIT-licensed. Their licence
texts are reproduced in `/NOTICE`.

| Project | Where it is | Taken |
|---|---|---|
| retro-agent, https://github.com/voidsstr/retro-agent | `win/` (the guest programs) | Derived code and borrowed techniques, listed below |
| miniz, https://github.com/richgel999/miniz | `win/third_party/miniz/` | Vendored, version 3.0.2 |

## retro-agent

Upstream commit `82c8d4e68363a70beccd29cdcac78d8feb747c02`, dated
2026-09-16. This section is the attribution and also the way to work out
what changed under you when retro-agent moves. Upstream is not vendored, so
the comparison is made against a checkout of that commit.

Most of retro-agent was not taken. Its listener, `select()` multiplexer,
discovery, service and watchdog code, its JSON builder, its 32 MB frame limit
and its screen diffing do not fit a single-connection client whose guest
transforms nothing. `MAX_FRAME_SIZE` in particular is 64 KB here
(`win/wire/frame.h`, `bridge/wire/frame.py`): 32 MB is the whole of the
target machine's memory.

### Files derived from upstream

| Upstream file | Here | What was kept, what changed |
|---|---|---|
| `agent/src/input.c` | `win/automation/input.cpp` | The `keybd_event` key tap with the E0 extended-key flag for the arrows, Insert, Delete, Home, End and the page keys, and the `VK_SNAPSHOT` fallback to scan code `0x37` (`MapVirtualKey` returns 0 for it). Rewritten as the `Input` class. Added here: the `SendInput` path resolved with `GetProcAddress`, the foreground-lock handling, the refusal to drive this process, and window-relative targeting. |
| `agent/src/screen.c`, `screen_palette_for_capture()` | `ScreenPalette` in `win/core/rc_cpp.h`, `win/core/palette.cpp` | Selecting the live hardware palette into the memory DC before `GetDIBits`. On an 8bpp display a fresh memory DC carries only the 20 static colours, and without this the capture comes back with wrong colours. The rest of `screen.c` is not used: capture runs in strips into a small fixed buffer, and diffing, tiling, depth reduction and PNG encoding happen on the bridge. |

### Reference only, no code

| Upstream file | Here | Why not forked |
|---|---|---|
| `agent/shared/frameproto.h` | `win/net/frameproto.h`, `win/wire/frame.h` | Length-prefixed framing is the same idea. The grammar differs: no status byte, full duplex, `key=value` headers. |
| `agent/src/exec.c` | `win/exec/execjob.cpp` | Rewritten rather than forked, to avoid six upstream defects including `taskkill` and `HeapReAlloc` leaks. |
| `agent/src/handlers.c`, `agent/src/main.c`, `agent/src/util.c` | none | Not used. Dispatch, listener and service scaffolding are replaced by the client's `App` and `Service` lifecycle; `util.c` is mostly a JSON builder, and the guest never emits JSON. |
| `tests/python/test_agent_win9x_imports.py` | `tools/check/imports.py` | The idea of auditing the PE import table. This implementation uses `objdump` with an allowlist of DLLs and a denylist of NT-only symbols instead of upstream's own PE parser. |

### Techniques taken without code

- Length-prefixed framing (`uint32le length` then payload).
- `PeekNamedPipe` as a non-blocking poll of a child's output, so a hung child
  cannot stall the reader (`win/exec/execjob.cpp`). It prevents hangs; it does
  not make 16-bit child capture work.
- Auditing the PE import table: a static import that Win9x lacks kills the
  image at load, before `main()`, with no log output, and a source grep
  cannot see it.
- `shutdown(SD_SEND)` before `closesocket`, because an abrupt RST is
  reported to crash Win98's Winsock stack (`win/wire/connection.cpp`).

## miniz

`win/third_party/miniz/` holds `miniz.c` and `miniz.h`, version 3.0.2, with
its own `LICENSE` and a `README.md` that records the settings this project
uses. It provides the deflate and inflate behind the wire's compression
(`win/wire/`). It is vendored rather than a submodule so the guest build
needs no network access. It compiles under Open Watcom without warnings.
