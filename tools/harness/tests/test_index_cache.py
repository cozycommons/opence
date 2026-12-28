"""The web build keeps the index arrays that stay, not the ones the game makes again each frame.

Every pass of a frame draws the structure's visible triangles again, the same within the frame. Kept for that, they were
written into the buffers a frame late and filled them; the models' arrays were forgotten with them every time. And two
arrays that began at the same slot took it from each other at every draw: neither was ever kept.
"""
import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from harness import CHECK_FAILED, build, constant, function, mutated, read, run

CASES = ["still", "moving", "stops-moving", "flicker", "same-slot"]


def code():
    """the index ranges and the kept arrays, each from its constants to its last function"""
    renderer = read("port/linux/src/d3d8_gl.c")

    def region(first, last):
        end = function(renderer, last)
        return renderer[renderer.index(first):renderer.index(end) + len(end)]

    return "\n".join([
        f"#define STREAM_BUFFER_RING {constant(renderer, 'STREAM_BUFFER_RING')}",
        region("#define INDEX_RANGE_SLOTS", "index_extent"),
        region("#define INDEX_CACHE_PAGE_SIZE", "index_cache_get"),
    ])


def case(text, name):
    return run(build("index_cache", (("under_test.inc", text),)), name)


@pytest.mark.parametrize("name", CASES)
def test_index_cache(name):
    status, output = case(code(), name)
    assert status == 0, output


def test_arrays_made_again_each_frame_took_the_buffers():
    """(negative control) kept the second time they are the same, within a frame, they fill the buffers"""
    old = mutated(code(), "if (device.frame - entry->copied_frame < (1UL << entry->changes))", "if (0)")
    status, output = case(old, "moving")
    assert status == CHECK_FAILED, output


def test_an_array_that_keeps_changing_is_given_up_on():
    """(negative control) without the count of its changes, it is written into the buffers every time it holds a frame"""
    forgetful = mutated(code(), "\t\tentry->changes++;", "\t\t;")
    status, output = case(forgetful, "flicker")
    assert status == CHECK_FAILED and "times into the buffers" in output, output


def test_arrays_of_one_slot_took_it_from_each_other():
    """(negative control) the slot chosen by what was kept alone is the first, which another array has"""
    old = mutated(code(), "index_cache_replace_first(candidate, oldest))", "candidate->kept < oldest->kept)")
    status, output = case(old, "same-slot")
    assert status == CHECK_FAILED and "arrays of one slot" in output, output
