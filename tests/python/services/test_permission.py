"""Unit tests for PermissionService."""

from unittest.mock import AsyncMock, MagicMock

import pytest

from bridge.services.permission import PermissionService


@pytest.fixture
def mock_conn():
    conn = MagicMock()
    conn.send = AsyncMock(return_value=True)
    return conn


@pytest.fixture
def mock_guest():
    guest = MagicMock()
    guest.perms = None
    guest.work_dir = "/local/work"
    return guest


def test_attach_creates_desk(mock_conn, mock_guest):
    ws = MagicMock()
    ws.work_dir.return_value = "/local/work"
    pres = MagicMock()

    svc = PermissionService(
        connection=mock_conn, presentation=pres, workspace=ws
    )

    desk = svc.attach(mock_guest)
    assert desk is not None
    assert mock_guest.perms is desk
    assert desk._cwd == "/local/work"


def test_deny_all_passes_both_the_reason_and_the_message(mock_conn, mock_guest):
    """`PermissionDesk.deny_all` takes a reason AND a message the user reads.

    This asserted `assert_called_once_with("idle")` against a MagicMock, which
    accepts any arity -- so it passed while the service dropped the message
    and would have raised TypeError against the real desk. mypy found it.
    """
    svc = PermissionService(connection=mock_conn)
    mock_guest.perms = MagicMock()

    svc.deny_all(mock_guest, "idle", "The Windows machine stopped responding.")
    mock_guest.perms.deny_all.assert_called_once_with(
        "idle", "The Windows machine stopped responding.")


def test_deny_all_is_a_no_op_without_a_desk(mock_conn, mock_guest):
    """`perms` is `PermissionDesk | None`; the guard is why this relay exists."""
    svc = PermissionService(connection=mock_conn)
    mock_guest.perms = None
    svc.deny_all(mock_guest, "idle", "gone")   # must not raise
    svc.deny_all(None, "idle", "gone")


def test_retarget(mock_conn, mock_guest):
    svc = PermissionService(connection=mock_conn)
    mock_guest.perms = MagicMock()
    mock_guest.perms._cwd = "/old/dir"

    svc.retarget(mock_guest, "/new/dir")
    assert mock_guest.perms._cwd == "/new/dir"


def test_another_machines_conversation_folder_is_foreign(tmp_path):
    """VM test N2, 2026-12-03: two machines on one bridge, and one's agent
    read the other's chat folder. The desk refuses a path tool there; this
    is the question it asks. Own folders, and folders whose row predates the
    machine field, are not foreign."""
    from types import SimpleNamespace

    from bridge.agent.conversations import Conversations
    from bridge.services.permission import PermissionService

    root = tmp_path / "mirror"
    for d in ("THEIRS", "MINE", "OLD"):
        (root / d).mkdir(parents=True)
    conv = Conversations(tmp_path / "conv.json")
    conv.add("c-theirs", "machine-b")
    conv.set_folder("c-theirs", "THEIRS")
    conv.add("c-mine", "machine-a")
    conv.set_folder("c-mine", "MINE")
    conv.set_folder("c-old", "OLD")                  # no machine recorded
    svc = PermissionService.__new__(PermissionService)
    svc.workspace = SimpleNamespace(
        config=SimpleNamespace(sync_dir=str(root)), conv=conv)
    me = SimpleNamespace(machine="machine-a")
    assert svc._foreign(me, str(root / "THEIRS" / "first.txt"))
    assert not svc._foreign(me, str(root / "MINE" / "first.txt"))
    assert not svc._foreign(me, str(root / "OLD" / "x.txt"))
    assert not svc._foreign(me, str(root / "THEIRSELF.txt")), "a prefix is not a folder"


def test_reads_under_the_mirror_are_routed_to_the_desk():
    """Claude Code approves an in-cwd read without asking, and a new
    conversation runs in the shared root; an `ask` rule is what brings those
    reads to the desk at all (measured against the real CLI)."""
    import json as _json

    from bridge.services.session import ask_reads_under
    assert ask_reads_under(None) is None
    rules = _json.loads(ask_reads_under("/srv/gaston-work"))["permissions"]["ask"]
    assert "Read(//srv/gaston-work/**)" in rules
    assert {r.split("(")[0] for r in rules} == {"Read", "Glob", "Grep"}


def test_the_desk_refuses_a_path_tool_into_a_foreign_folder(tmp_path):
    from bridge.agent.permdesk import PermissionDesk
    theirs = str(tmp_path / "THEIRS")
    d = PermissionDesk.__new__(PermissionDesk)
    d._foreign = lambda p: p.startswith(theirs)
    d._shared = str(tmp_path)
    d._cwd = str(tmp_path)
    why = d._refuse_foreign("Read", {"file_path": theirs + "/first.txt"})
    assert why and "another machine" in why
    # relative, as Glob and Grep pass them: resolved against the session's
    # own directory, not the bridge process's
    assert d._refuse_foreign("Grep", {"pattern": "x", "path": "THEIRS"})
    assert d._refuse_foreign("Read", {"file_path": str(tmp_path / "MINE/a")}) is None


async def test_the_classifier_sees_the_machine_after_the_push(mock_conn,
                                                              mock_guest):
    """A script edited on this side reaches the machine at the exec's own
    flush, which runs after the judgement. Read before it, a BUILD.BAT that
    gained a `brcc32` line was judged on its old lines and ran as edited,
    unchecked (VM log, 2026-12-04). So the fetch pushes first."""
    order = []
    sync = MagicMock()
    sync.ensure_sync_flush = AsyncMock(
        side_effect=lambda *a, **k: order.append("flush"))
    fs = MagicMock()
    got = MagicMock(truncated=False, data=b"brcc32 X.RC\r\n")

    async def get(*a, **k):
        order.append("get")
        return got
    fs.get = get
    svc = PermissionService(connection=mock_conn, guest_fs=fs, sync=sync)
    data = await svc._fetch(mock_guest, "get", "C:\\WORK\\X\\BUILD.BAT")
    assert data == b"brcc32 X.RC\r\n"
    assert order == ["flush", "get"]


async def test_a_failed_push_is_doubt_not_a_stale_read(mock_conn, mock_guest):
    """If the push fails, what the machine holds may not be what will run.
    None is doubt to the classifier, which asks -- never a pass."""
    sync = MagicMock()
    sync.ensure_sync_flush = AsyncMock(side_effect=RuntimeError("link down"))
    fs = MagicMock()
    fs.get = AsyncMock()
    svc = PermissionService(connection=mock_conn, guest_fs=fs, sync=sync)
    assert await svc._fetch(mock_guest, "get", "C:\\WORK\\X\\B.BAT") is None
    fs.get.assert_not_called()
