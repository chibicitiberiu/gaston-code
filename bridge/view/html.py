"""Re-exports of the block constructors. Nothing of the transcript is built here.

The split is: `bridge/view/blocks.py` is what the model said, as structure,
with no markup; the client turns blocks into what is drawn (the stylesheet
is win/resources/view.css and the markup win/resources/view.tpl, both beside
the exe). This module is the handful of re-exports and one-shot block
constructors that nine modules and 32 call sites name.

The incremental rule that makes the parser tractable is in `blocks.py`, but
it is worth repeating where people will look for it: **only complete lines are
classified.** Anything after the last newline is held, because a line starting
``*`` might be a bullet or might be the start of ``**bold**`` and you cannot
tell yet.
"""

from __future__ import annotations

from . import blocks as _blocks
from .blocks import (  # noqa: F401  -- re-exported for importers
    _BULLET,
    _FENCE,
    _HEADING,
    _INLINE,
    _QUOTE,
    _ROW,
    _RULE,
    _SEP,
    APPEND,
    LIVE,
    Block,
    BlockStream,
    BlockUpdate,
)

#: The one cap that STAYS on the bridge, and the line is bandwidth against
#: appearance: truncating on the client means the bytes already crossed a
#: 5 KB/s link. The wrap column left at C2 with the renderer -- the client
#: knows its own window's width and this one was measured once in a
#: 640x480 default that a resize makes wrong.
_TOOL_RESULT_MAX = _blocks.TOOL_RESULT_MAX
_cells = _blocks.cells


# The one-shot constructors. A7 changed WHAT they return -- a Block rather
# than finished markup -- and nothing else: same names, same signatures, and
# so all 33 write_block call sites across eight services are untouched. That
# is the whole design of the conversion: the type moves, the call graph does
# not.
#
# Nine CONSUMERS did break, every one of them something doing string work on
# a return value, and "the goldens are unchanged" covers none of them. They
# are listed in the commit for A7 because a reader looking at this line later
# will want to know where the blast radius actually was.
user_turn = _blocks.user_turn
notice = _blocks.notice
error = _blocks.error
tool_call = _blocks.tool_call
tool_result = _blocks.tool_result
code_block = _blocks.code_block
para = _blocks.para
thinking = _blocks.thinking
