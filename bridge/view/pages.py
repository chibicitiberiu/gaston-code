"""The transcript: every record, in order.

The bridge does not decide how much of a conversation the client holds at
once. A record is indivisible, so every boundary is safe, and the client
asks for the records it wants by `offset` and `limit`: the one with the
memory constraint decides the slice. All the bridge keeps is the list.
"""

from __future__ import annotations


class Transcript:
    """The transcript: every record, in order, and nothing else.

    It is append-only and it has no opinion about where a page begins,
    because a record is indivisible and every boundary is safe -- so the
    only thing left to decide is how many records the reader wants, and the
    reader is the one with the memory constraint.
    """

    def __init__(self) -> None:
        self._records: list[bytes] = []

    def add(self, record: bytes) -> int:
        """Append one record. Returns the index it landed at."""
        self._records.append(record)
        return len(self._records) - 1

    @property
    def count(self) -> int:
        return len(self._records)

    def range(self, offset: int, limit: int) -> list[bytes]:
        """`limit` records starting at `offset`, zero-based.

        OUT OF RANGE IS EMPTY, NOT AN ERROR. A guest asking for a range that
        the transcript has since shrunk past -- which `reset` does on a
        conversation switch -- should get an empty answer and a total it can
        believe, not a refusal it has to have a recovery path for. The one
        thing that IS an error is a negative offset, because that is a bug on
        the asking side rather than a race.
        """
        if offset < 0:
            raise ValueError(f"offset {offset} is negative")
        if limit <= 0:
            return []
        return self._records[offset:offset + limit]

    def all_records(self) -> list[bytes]:
        """Every record, in order. For the export."""
        return list(self._records)
