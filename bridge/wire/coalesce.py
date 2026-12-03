"""Batches streaming text deltas into frames the guest can keep up with.

This module does two jobs that turn out to be the same job.

1. **Repaint budget.** A Pentium MMX 200 cannot repaint a RichEdit control per
   token. Flushing at ~10Hz is what makes streaming readable rather than a
   slideshow of half-drawn frames.

2. **Compression ratio.** Measured on this project's own prose-plus-code:
   256-byte frames deflate to 1.68:1, 2KB frames to 2.04:1, flattening after.
   Frame size is the single biggest lever on bandwidth, which matters a lot at
   dialup speeds.

So the coalescer was designed for latency and pays for itself twice. The flush
policy below targets >=2KB where it can without ever letting text sit longer
than the interval.

Markdown needs lookahead -- `**` is ambiguous until you see what follows -- so
flushing on a line boundary is also what the Phase 2b parser wants. One policy,
three reasons.
"""

from __future__ import annotations

import asyncio
import contextlib
import time
from collections.abc import Awaitable, Callable

# ~10Hz on a fast link: faster than the guest can usefully repaint.
DEFAULT_INTERVAL = 0.10

# On a slow link the interval is raised deliberately. Measured 2026-09-16:
# at realistic token rates a 100ms window accumulates only ~35 bytes, which is
# far below the 2KB where deflate gets good -- so the first implementation
# never compressed anything.
#
# Buffering longer is free when the wire is the bottleneck: at 5 KB/s a frame
# already takes seconds to send, so 600ms of extra buffering is invisible and
# buys a much better ratio. At LAN speed the opposite is true and latency wins.
SLOW_INTERVAL = 0.60
SLOW_LINK_BPS = 250_000          # ~2 Mbit/s

# Below this, prefer to wait for more text rather than emit a small frame that
# compresses badly. Above it, flush regardless.
TARGET_BYTES = 2048

# Never let a single frame get near the 64KB wire cap.
MAX_BYTES = 32 * 1024


class Coalescer:
    """Accumulates text, flushes on size, line boundary or timeout.

    One instance per style stream. Call `add()` freely; `flush()` is driven by
    a background task and by explicit boundaries (turn end, style change).
    """

    def __init__(
        self,
        sink: Callable[[str], Awaitable[None]],
        *,
        interval: float = DEFAULT_INTERVAL,
        target: int = TARGET_BYTES,
    ) -> None:
        self._sink = sink
        self._interval = interval
        self._target = target
        self._base_interval = interval
        self._buf: list[str] = []
        self._size = 0
        self._last_flush = time.monotonic()
        self._task: asyncio.Task | None = None
        self._lock = asyncio.Lock()

    def set_link_speed(self, bps: float | None) -> None:
        """Trade latency for compression ratio as the link gets slower."""
        if bps is not None and bps < SLOW_LINK_BPS:
            self._interval = SLOW_INTERVAL
        else:
            self._interval = self._base_interval

    def start(self) -> None:
        if self._task is None or self._task.done():
            self._task = asyncio.create_task(self._ticker())

    async def stop(self) -> None:
        if self._task and not self._task.done():
            self._task.cancel()
            with contextlib.suppress(asyncio.CancelledError):
                await self._task
        self._task = None
        await self.flush()

    async def add(self, text: str) -> None:
        if not text:
            return
        async with self._lock:
            self._buf.append(text)
            self._size += len(text)
            ready = self._size >= self._target and text.endswith("\n")
            forced = self._size >= MAX_BYTES
        if ready or forced:
            await self.flush()

    async def flush(self) -> None:
        async with self._lock:
            if not self._buf:
                return
            payload = "".join(self._buf)
            self._buf.clear()
            self._size = 0
            self._last_flush = time.monotonic()
        await self._sink(payload)

    async def _ticker(self) -> None:
        """Timeout flush, so text never sits waiting for a line that a model
        stopped mid-sentence will never send."""
        # Cancellation propagates on its own: `stop()` cancels this task
        # deliberately and awaits it, and asyncio.CancelledError is not
        # caught below.
        while True:
            await asyncio.sleep(self._interval)
            async with self._lock:
                due = (
                    bool(self._buf)
                    and (time.monotonic() - self._last_flush) >= self._interval
                )
            if due:
                await self.flush()


# THE LIVE BLOCK is the other half of streaming, and the coalescer above does
# not pace it. The block still being written (a long code fence, a long list)
# is re-sent WHOLE on every flush, because the guest replaces it rather than
# appending to it. At 10Hz that costs the square of its length: the VM test
# measured 2.2 MB inflated for one 400-line reply, with the wire at 40 KB/s
# and each update arriving later than the last (conv U14, BACKLOG 50).
#
# So a large live block is re-sent at most at a byte RATE, not a frequency:
# what one reply costs grows with how long it streams, not with the square of
# its size. A small one -- the usual paragraph -- still goes every flush.

#: At or under this, every update goes at once; the coalescer's 10Hz holds.
LIVE_SMALL_BYTES = 1024
#: The most a large live block may cost per second, before deflate. So a
#: 4 KB block repaints every second and a 20 KB one every five. Measured on
#: a 400-line code block streamed in 31 s through the real presentation
#: path: 515 KB of live updates unpaced, 125 KB at this rate; 16 KB/s saved
#: nothing, because that block's unpaced rate was 16.6 KB/s.
LIVE_BYTES_PER_SEC = 4_000


class LivePacer:
    """Sends the open block's latest state no faster than a byte rate.

    `offer(body)` sends now if the body is small or its slot has come;
    otherwise it is held, the newest replacing anything held before it, and
    a timer sends it when the slot comes -- so a stream that pauses never
    leaves stale text on screen. `drop()` forgets a held update and waits
    out one already being sent; call it before the block is finished, so a
    late update cannot land after the finished copy.
    """

    def __init__(self, send: Callable[[bytes], Awaitable[None]], *,
                 rate: float | None = None,
                 small: int | None = None) -> None:
        self._send = send
        self._rate = LIVE_BYTES_PER_SEC if rate is None else rate
        self._small = LIVE_SMALL_BYTES if small is None else small
        self._next = 0.0
        self._held: bytes | None = None
        self._timer: asyncio.Task | None = None
        self._lock = asyncio.Lock()

    def set_link_speed(self, bps: float | None) -> None:
        """No more than a quarter of a link that is known to be slow."""
        self._rate = (min(LIVE_BYTES_PER_SEC, bps / 4) if bps
                      else LIVE_BYTES_PER_SEC)

    async def offer(self, body: bytes) -> None:
        async with self._lock:
            now = time.monotonic()
            if len(body) <= self._small or now >= self._next:
                self._held = None
                await self._emit(body)
                return
            self._held = body
            if self._timer is None or self._timer.done():
                self._timer = asyncio.create_task(self._later())

    async def drop(self) -> None:
        async with self._lock:
            self._held = None

    async def _emit(self, body: bytes) -> None:
        await self._send(body)
        self._next = time.monotonic() + len(body) / self._rate

    async def _later(self) -> None:
        while True:
            await asyncio.sleep(max(0.0, self._next - time.monotonic()))
            async with self._lock:
                if self._held is None:
                    return
                if time.monotonic() < self._next:
                    continue            # an offer went out meanwhile
                body, self._held = self._held, None
                await self._emit(body)
                return
