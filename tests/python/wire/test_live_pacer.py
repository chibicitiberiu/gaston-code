"""The live block is re-sent whole, so it is paced by bytes, not frequency
(VM test conv U14: 2.2 MB for one 400-line reply)."""
from __future__ import annotations

import asyncio
import time

from bridge.wire.coalesce import LivePacer


def pacer(rate=10_000.0, small=100):
    sent: list[bytes] = []

    async def send(b: bytes) -> None:
        sent.append(b)
    return LivePacer(send, rate=rate, small=small), sent


def test_small_bodies_all_go_at_once():
    async def go():
        p, sent = pacer()
        for i in range(20):
            await p.offer(b"x" * 50 + bytes([i]))
        return sent
    assert len(asyncio.run(go())) == 20


def test_a_large_body_is_held_and_the_newest_wins():
    async def go():
        p, sent = pacer(rate=10_000.0)
        await p.offer(b"a" * 1000)          # goes; next slot in 0.1 s
        await p.offer(b"b" * 1000)          # held
        await p.offer(b"c" * 1000)          # replaces b
        assert len(sent) == 1
        await asyncio.sleep(0.25)
        return sent
    sent = asyncio.run(go())
    assert [s[:1] for s in sent] == [b"a", b"c"]


def test_drop_forgets_a_held_update():
    """A held update is for the block now finishing; sent after the
    finished copy it would show the block twice."""
    async def go():
        p, sent = pacer(rate=10_000.0)
        await p.offer(b"a" * 1000)
        await p.offer(b"b" * 1000)
        await p.drop()
        await asyncio.sleep(0.25)
        return sent
    assert [s[:1] for s in asyncio.run(go())] == [b"a"]


def test_a_clear_is_never_held():
    async def go():
        p, sent = pacer(rate=10_000.0)
        await p.offer(b"a" * 1000)
        await p.offer(b"")
        return sent
    assert asyncio.run(go()) == [b"a" * 1000, b""]


def test_a_growing_block_costs_its_rate_not_its_square():
    """400 lines, re-offered after every line at 10Hz-ish, used to cost the
    sum of every prefix. Paced, it costs about rate x time."""
    async def go():
        p, sent = pacer(rate=200_000.0, small=1000)
        body = b""
        t0 = time.monotonic()
        for i in range(400):
            body += b"line %03d of a long code block, forty bytes\n" % i
            await p.offer(body)
            await asyncio.sleep(0.001)
        await asyncio.sleep(0.2)
        return sent, time.monotonic() - t0, body
    sent, elapsed, body = asyncio.run(go())
    total = sum(len(s) for s in sent)
    unpaced = sum(45 * i for i in range(1, 401))
    assert total <= 200_000 * elapsed + 2 * len(body)
    assert total < unpaced / 3
    assert sent[-1] == body                  # the last state always arrives


def test_a_slow_link_lowers_the_rate_and_a_fast_one_does_not_raise_it():
    from bridge.wire import coalesce as C
    p, _ = pacer()
    p.set_link_speed(4_000)
    assert p._rate == 1_000
    p.set_link_speed(10_000_000)
    assert p._rate == C.LIVE_BYTES_PER_SEC
    p.set_link_speed(None)
    assert p._rate == C.LIVE_BYTES_PER_SEC
