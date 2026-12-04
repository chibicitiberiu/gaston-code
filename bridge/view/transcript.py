"""TranscriptView: what one guest is watching and how much of it fits.

This is the "View" group of `GuestSession`'s fields: `pages`, `parse`,
`coalescers`, `view_live` and the window size the client declared.
`GuestLink` (bridge/wire/link.py) holds the "Link" group the same way.

Deliberately NOT the "stream only if live, then seal" rule itself: that
stays on `PresentationService.write_block`/`send_range`, because enforcing
it here would mean this class sending frames, which means it needs the
guest's `GuestLink` -- and `GuestLink.send(guest, frame)` takes the owning
`GuestSession` back on purpose (see that method's own docstring). A
`TranscriptView` stored as one of that same `GuestSession`'s fields cannot
hold a `GuestLink` of its own without a construction-order cycle.
`_switch`'s bypass of that rule during history replay still reaches
`.pages` directly, through `guest.view.pages`.
"""

from __future__ import annotations

import asyncio
from dataclasses import dataclass, field

from ..wire.coalesce import Coalescer, LivePacer
from .blocks import BlockStream
from .pages import Transcript

#: What a client that did not declare one gets. The same 90 that suits a
#: 32MB guest -- a floor, not a policy: every real client says, because the
#: one with the memory constraint is the one that should decide.
DEFAULT_BLOCK_LIMIT = 90


@dataclass
class TranscriptView:
    """One guest's transcript: what has been rendered, and what it sees now."""

    #: The transcript lives here, in full. The guest only ever holds one
    #: page, which is what bounds its memory by page size rather than by
    #: conversation length.
    pages: Transcript = field(default_factory=Transcript)
    #: The PARSER, not a renderer: what this produces is structure, and
    #: what draws it is on the far side of the wire.
    parse: BlockStream = field(default_factory=BlockStream)
    #: One coalescer per source stream (assistant text, thinking). Coalescing
    #: happens BEFORE parsing, so the parser receives whole lines in ~2KB
    #: batches rather than single tokens -- which is what lets it close
    #: blocks properly and keeps the number of DOM updates on the guest down.
    coalescers: dict[str, Coalescer] = field(default_factory=dict)
    #: Paces the open block, which is re-sent whole: see LivePacer. Made at
    #: the first live update, by the presentation layer that owns the send.
    live_pacer: LivePacer | None = None
    #: Whether the window the guest last asked for reaches the end of the
    #: transcript. True means new blocks stream to it; False means the guest
    #: has paged back, the bridge keeps buffering silently, and the total in
    #: GREW ticking up is the new-content notification.
    view_live: bool = True
    #: What a GETBLOCKS that names no limit gets. Not a declaration and not
    #: a policy: every real request carries its own `limit`, because the
    #: client is the one with the memory constraint. This is the floor under
    #: a malformed or truncated request, and it is the same 90 the bridge
    #: used to compute for a 32MB guest.
    block_limit: int = DEFAULT_BLOCK_LIMIT
    #: How much of a tool result this guest wants to see, declared at the
    #: handshake. 0 means it did not say and blocks.py
    #: chooses; blocks.NO_TOOL_CAP means all of it.
    toolmax: int = 0
    #: Held while a window is being delivered, and while an appended block is
    #: being streamed. `on_getblocks` runs in the reader task and
    #: `write_block` in the turn task, and a window is sent as several frames
    #: with a `wire_yield` between them -- so without this a block finished
    #: mid-delivery is written BETWEEN the window's own records, on screen
    #: and into the guest's cache file. Nothing on the wire would make
    #: that diagnosable, which is the argument for the lock rather than for
    #: noticing it later.
    deliver: asyncio.Lock = field(default_factory=asyncio.Lock)

    async def reset(self) -> None:
        """Start over: a fresh transcript and parser, every live coalescer
        stopped and dropped, and the view back at the live end.

        Callers must not rebuild this by hand. There are no page
        limits to copy wrongly: a transcript is a list.
        """
        self.pages = Transcript()
        self.parse = BlockStream()
        for c in self.coalescers.values():
            await c.stop()
        self.coalescers.clear()
        self.view_live = True
