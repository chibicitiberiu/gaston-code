"""SyncCoordinator: the state that outlives a `Pass`, one per `GuestSession`.

Two things have to survive between sync passes and cannot live on a `Pass`
(built fresh each time) or on the guest's wire state:

1. The halt bar (`halt_id`, `halt_paths`, `halt_text`). It is a derived VIEW
   of `base.latched` on disk, which `SyncService.reconcile_halt` recomputes
   at every attach and every pass, so the fields and the derivation belong
   together.
2. The agent-notice cache, read between passes by
   `TurnRunner.with_sync_preamble` on every turn. See the module docstring
   on `bridge/files/reporter.py` for why `Reporter`, built fresh per `Pass`,
   cannot own it.

It is a field of `GuestSession` rather than of the bridge, so each client
has its own halt bar and notice queue: one client resolving its conflict
does not take the bar down on another's screen or drain the other's
notices into its own next turn. `Bridge.synccoord` forwards to the attached
guest's coordinator, the single-client shortcut.

Sending frames stays on `Bridge`: it owns the wire (`GuestLink`, `_send`)
and the connected guest. This class only decides and remembers; its
methods mutate state and return what the caller should put on the wire,
the same split `Pass` uses against `SyncTransport`.
"""

from __future__ import annotations

import uuid
from dataclasses import dataclass, field


@dataclass
class SyncCoordinator:
    """Owner of the latch set's two derived views: the halt bar shown on the
    guest's screen, and the notices still owed to the agent. One instance
    per `GuestSession`, which lives across reconnects.
    """

    #: The halt currently on the user's screen, if any. A halt is the
    #: bridge stopping the agent and handing the decision to the person at
    #: the keyboard; it clears when they press Continue, and never on a
    #: timer. This is not independent state -- it is a VIEW of
    #: `base.latched` on disk, and `SyncService.reconcile_halt` derives it at
    #: every attach and at the end of every pass.
    halt_id: str = ""
    #: The paths the bar on screen was raised FOR. Continue answers those
    #: and nothing else: a conflict found while the bar is already up
    #: raises no new bar (there is only one), so the user is never shown
    #: it -- and releasing everything meant their press lifted the write
    #: refusal on a path they had not seen.
    halt_paths: frozenset = frozenset()
    #: What the bar says, kept so it can be put back after a reconnect. The
    #: id alone is not enough to redisplay it.
    halt_text: str = ""
    #: Notices waiting to ride in on the agent's next turn. Separate from
    #: `Baseline.pending_notice`, which is the USER's copy and is cleared
    #: when it reaches their screen: the two audiences need the same news
    #: and neither delivery implies the other. This is the
    #: in-memory cache; the durable half is `Baseline.pending_notice_agent`.
    agent_notices: list[str] = field(default_factory=list)

    def raise_halt(self, line: str, paths=()) -> str | None:
        """Idempotent while a bar is already showing.

        Returns the new id to send a HALT for, or None if nothing changed
        because one was already up -- the caller (`SyncService.raise_halt`)
        sends the frame; this only decides and remembers.
        """
        if self.halt_id:
            return None
        self.halt_id = f"h{uuid.uuid4().hex[:8]}"
        self.halt_paths = frozenset(paths)
        self.halt_text = line
        return self.halt_id

    def clear_halt(self) -> str | None:
        """Idempotent while no bar is showing.

        Returns the id to send HALTEND for, or None if there was nothing to
        clear -- the caller (`SyncService.clear_halt`) sends the frame.
        """
        if not self.halt_id:
            return None
        hid, self.halt_id = self.halt_id, ""
        self.halt_paths = frozenset()
        self.halt_text = ""
        return hid
