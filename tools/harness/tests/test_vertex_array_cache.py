"""The web build's vertex array cache makes room by deleting what no draw uses, not everything.

At 4,096 vertex arrays all were deleted, and those every frame draws from were made again in the next frame. A draw must
always get a vertex array that reads its streams, and the ones in use must outlive the making of room.
"""
import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from harness import CHECK_FAILED, build, function, mutated, read, run, structure

CASES = ["in-use-stay", "most-in-use", "unused-go"]


def code():
    """the cache, from its constants to vertex_array_cache_use, with the binding it keeps for each vertex array"""
    renderer = read("port/linux/src/d3d8_gl.c")
    last = function(renderer, "vertex_array_cache_use")
    return "\n".join([
        function(renderer, "state_element_array_buffer"),
        renderer[renderer.index("#define VERTEX_ARRAY_CACHE_SLOTS"):renderer.index(last) + len(last)],
    ])


def case(text, name):
    types = structure(read("port/linux/src/d3d8_gl.c"), "vertex_element")
    return run(build("vertex_array_cache", (("types.inc", types), ("under_test.inc", text))), name)


@pytest.mark.parametrize("name", CASES)
def test_vertex_array_cache(name):
    status, output = case(code(), name)
    assert status == 0, output


def test_vertex_arrays_in_use_were_made_again():
    """(negative control) with none taken for recently drawn, making room deletes them all, as it did"""
    old = mutated(code(), "if (device.frame - entry->drawn_frame <= VERTEX_ARRAY_CACHE_RECENT_FRAMES &&", "if (0 &&")
    status, output = case(old, "in-use-stay")
    assert status == CHECK_FAILED and "was made again" in output, output


def test_a_draw_marks_its_vertex_array():
    """(negative control) a vertex array found again without its frame noted is deleted while in use"""
    unmarked = mutated(code(), "\tentry->drawn_frame = device.frame;\n\tvertex_array_cache_bind(entry);",
                       "\tvertex_array_cache_bind(entry);")
    status, output = case(unmarked, "in-use-stay")
    assert status == CHECK_FAILED and "was made again" in output, output
