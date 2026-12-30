"""The web build's vertex array cache makes room by deleting what no draw uses, not everything, and a few each frame.

At 4,096 vertex arrays all were deleted, and those every frame draws from were made again in the next frame. A draw must
always get a vertex array that reads its streams, and the ones in use must outlive the making of room. The unused ones
go a part of the slots each frame, so that thousands are not deleted in one.
"""
import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from harness import CHECK_FAILED, build, function, mutated, read, run, structure

CASES = ["in-use-stay", "most-in-use", "unused-go", "swept"]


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


def test_the_unused_went_all_at_once():
    """(negative control) left until there is no room, they are deleted in one frame"""
    old = mutated(code(), "if (vertex_array_cache.count <= VERTEX_ARRAY_CACHE_MAXIMUM / 2)", "if (1)")
    status, output = case(old, "swept")
    assert status == CHECK_FAILED and "deleted in one frame" in output, output


def test_an_entry_behind_a_deleted_one_is_still_found():
    """(negative control) a slot emptied and nothing moved into it ends the search for the entries after it"""
    hole = mutated(code(), "if ((next - own) % VERTEX_ARRAY_CACHE_SLOTS >= (next - empty) % VERTEX_ARRAY_CACHE_SLOTS)", "if (0)")
    status, output = case(hole, "swept")
    assert status == CHECK_FAILED and "was made again" in output, output


def test_the_frame_ends_with_the_sweep():
    """the renderer calls it where the ring's next frame begins"""
    swap = read("port/linux/src/d3d8_gl.c")
    begin = swap.index("\t\tweb_chunks_begin_frame();\n#ifdef HALO_WEB\n\t\tvertex_array_cache_sweep();")
    assert begin > swap.index("static void vertex_array_cache_sweep(void)")
