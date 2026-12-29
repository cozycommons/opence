"""The web build counts the vertex arrays its renderer makes and deletes, where a page can read them.

A draw whose streams come from the mirror of the game's memory has a vertex array of its own (d3d8_gl.c:
vertex_array_cache), made the first time and deleted when the cache is full. How many a frame are made and deleted
in a real game was not known, and debug.gpu_stable_vertex_arrays is there to make fewer. The frame's record has no
room for two more counts, so they are running totals in two words after the others the page reads (web_shared.h).
"""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from harness import CHECK_FAILED, build, enum_with, function, mutated, read, run

COSTS = "port/web/src/web_frame_costs.c"


def code():
    costs = read(COSTS)
    names = ("add_web_total", "counted_GenVertexArrays", "counted_DeleteVertexArrays")
    return "\n".join(function(costs, name) for name in names) + "\n"


def case(text, name, words=None):
    shared = read("port/web/src/web_shared.h")
    parts = enum_with(shared, "_web_frame_ring_size") + "\n"
    return run(build("vertex_array_counts", (("shared.inc", words or parts), ("under_test.inc", text))), name)


def test_vertex_arrays_made_and_deleted_are_counted():
    status, output = case(code(), "counted")
    assert status == 0, output


def test_the_counts_keep_their_words_and_the_others_stay():
    status, output = case(code(), "words")
    assert status == 0, output


def test_the_renderer_makes_and_deletes_through_the_counts():
    wrap = function(read(COSTS), "frame_costs_wrap_gl")
    assert "\tCOUNT(GenVertexArrays)\n" in wrap and "\tCOUNT(DeleteVertexArrays)\n" in wrap


def test_a_call_that_makes_several_counts_them_all():
    """(negative control) one counted for a call that makes three"""
    wrong = mutated(code(), "add_web_total(_web_vertex_arrays_made, (uint32_t)count);", "add_web_total(_web_vertex_arrays_made, 1);")
    status, output = case(wrong, "counted")
    assert status == CHECK_FAILED and "5 vertex arrays were made" in output, output


def test_a_delete_counted_as_made_is_seen():
    """(negative control) the two counts in one word"""
    wrong = mutated(code(), "add_web_total(_web_vertex_arrays_deleted, (uint32_t)count);",
                    "add_web_total(_web_vertex_arrays_made, (uint32_t)count);")
    status, output = case(wrong, "counted")
    assert status == CHECK_FAILED, output


def test_a_count_without_its_call_is_seen():
    """(negative control) counted, and the GL never asked"""
    wrong = mutated(code(), "\tgl.GenVertexArrays(count, arrays);\n", "")
    status, output = case(wrong, "counted")
    assert status == CHECK_FAILED and "reaches the GL" in output, output


def test_a_word_put_before_the_others_is_seen():
    """(negative control) new words anywhere but at the end move the ones the page reads"""
    shared = read("port/web/src/web_shared.h")
    parts = enum_with(shared, "_web_frame_ring_size") + "\n"
    moved = mutated(parts, "\t_web_frame_costs_off = _web_next_game + 1,", "\t_web_frame_costs_off = _web_next_game + 3,")
    status, output = case(code(), "words", moved)
    assert status == CHECK_FAILED and "another number" in output, output
