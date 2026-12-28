"""The web build counts the copies of a render target it makes for draws that sample the target they draw into.

WebGL refuses such a draw, so the renderer copies the whole target first, once for each draw into it in between. How
often that happens in play was not known: the count is in each frame's record (frame_costs.h), the last of its counts.
"""
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from harness import CHECK_FAILED, build, constant, enum_with, function, mutated, read, run


def code():
    return function(read("port/linux/src/d3d8_gl.c"), "feedback_copy")


def case(text, name):
    counts = enum_with(read("port/linux/include/frame_costs.h"), "_frame_count_ticks")
    return run(build("feedback_copy", (("counts.inc", counts), ("under_test.inc", text))), name)


def test_each_copy_is_counted():
    status, output = case(code(), "counted")
    assert status == 0, output


def test_a_copy_not_counted_is_seen():
    """(negative control) the copy made without its count"""
    silent = mutated(code(), "\t\tframe_count(_frame_count_feedback_copies, 1)\n", "")
    status, output = case(silent, "counted")
    assert status == CHECK_FAILED and "counted" in output, output


def test_the_count_is_the_last_and_the_record_has_room():
    """the page knows the counts by their order: a new one goes at the end, within the record's words"""
    counts = enum_with(read("port/linux/include/frame_costs.h"), "_frame_count_ticks")
    names = re.findall(r"^\t(_frame_count_\w+)", counts, re.M)
    shared = read("port/web/src/web_shared.h")
    assert names[-1] == "_frame_count_feedback_copies"
    assert names[-2] == "_frame_count_draws_left_out"
    assert len(names) <= constant(shared, "WEB_FRAME_COST_WORDS") - constant(shared, "WEB_FRAME_COST_COUNTS")
