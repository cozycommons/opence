"""The web build keeps running totals of the shaders it compiles and the programs it links, where a page can read them.

A shader compiled or a program linked while somebody plays holds a frame up: the renderer makes them while a map
loads (the map's materials, the programs most maps need, and those an earlier visit to the map needed), and what is
first needed later is made then. The frame's record counts them for each frame, but keeps only the last frames, and
whether any was made after the loading is what a test of a real game must know. So the totals are three words after
the others the page reads (web_shared.h): a page takes them when the game is first playable and again later.
"""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from harness import CHECK_FAILED, build, enum_with, function, mutated, read, run

COSTS = "port/web/src/web_frame_costs.c"
NAMES = ("add_web_total", "counted_ShaderSource", "counted_CompileShader", "counted_LinkProgram")


def code():
    costs = read(COSTS)
    return "\n".join(function(costs, name) for name in NAMES) + "\n"


def case(text, name, words=None):
    shared = read("port/web/src/web_shared.h")
    parts = enum_with(shared, "_web_frame_ring_size") + "\n"
    return run(build("shader_counts", (("shared.inc", words or parts), ("under_test.inc", text))), name)


def test_shaders_their_text_and_programs_are_counted():
    status, output = case(code(), "counted")
    assert status == 0, output


def test_what_is_made_after_the_loading_is_told_from_what_was_made_in_it():
    status, output = case(code(), "play")
    assert status == 0, output


def test_the_totals_are_the_last_words_and_the_others_stay():
    status, output = case(code(), "words")
    assert status == 0, output


def test_the_renderer_compiles_and_links_through_the_counts():
    wrap = function(read(COSTS), "frame_costs_wrap_gl")
    for name in ("ShaderSource", "CompileShader", "LinkProgram"):
        assert f"\tCOUNT({name})\n" in wrap, name


def test_a_compile_left_out_of_the_total_is_seen():
    """(negative control) counted for its frame only, as before"""
    wrong = mutated(code(), "\tadd_web_total(_web_shaders_compiled, 1);\n", "")
    status, output = case(wrong, "play")
    assert status == CHECK_FAILED and "the loading made 0 shaders" in output, output


def test_a_program_made_in_play_that_is_not_counted_is_seen():
    """(negative control) a link left out: a page would call a game that links in play clean"""
    wrong = mutated(code(), "\tadd_web_total(_web_programs_linked, 1);\n", "")
    status, output = case(wrong, "counted")
    assert status == CHECK_FAILED and "2 programs were linked and 0 counted" in output, output


def test_a_link_counted_as_a_compile_is_seen():
    """(negative control) the two totals in one word"""
    wrong = mutated(code(), "\tadd_web_total(_web_programs_linked, 1);\n", "\tadd_web_total(_web_shaders_compiled, 1);\n")
    status, output = case(wrong, "counted")
    assert status == CHECK_FAILED, output


def test_a_text_measured_past_its_length_is_seen():
    """(negative control) the length the renderer gives ignored"""
    wrong = mutated(code(), "lengths && lengths[index] >= 0 ? (uint32_t)lengths[index] : (uint32_t)strlen(strings[index]);",
                    "(uint32_t)strlen(strings[index]);")
    status, output = case(wrong, "counted")
    assert status == CHECK_FAILED and "9 and" in output, output


def test_a_count_without_its_call_is_seen():
    """(negative control) counted, and the GL never given the text"""
    wrong = mutated(code(), "\tgl.ShaderSource(shader, count, strings, lengths);\n", "")
    status, output = case(wrong, "counted")
    assert status == CHECK_FAILED and "reaches the GL" in output, output


def test_a_word_put_before_the_others_is_seen():
    """(negative control) new words anywhere but at the end move the ones the page reads"""
    shared = read("port/web/src/web_shared.h")
    parts = enum_with(shared, "_web_frame_ring_size") + "\n"
    moved = mutated(parts, "\t_web_shaders_compiled = _web_vertex_arrays_deleted + 1,", "\t_web_shaders_compiled = _web_vertex_arrays_deleted + 2,")
    status, output = case(code(), "words", moved)
    assert status == CHECK_FAILED and "the totals are words" in output, output
