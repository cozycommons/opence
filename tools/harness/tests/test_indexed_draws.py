"""The web build's draws read the vertices Direct3D names, through the renderer's own functions.

indexed_draws.c makes scenes (arrays that stay, arrays made again each frame, several passes, unindexed quads and
triangles from many first vertices, streams the mirror has and has not) and draws them with D3DDevice_DrawIndexedVertices and D3DDevice_DrawVertices as they are in
d3d8_gl.c, into a GL that holds each draw to WebGL's rules and checks every vertex it reads. The same file, built for a
browser, draws the same scenes with WebGL (port/web/tests/pictures.py), which takes its code from here.

debug.gpu_stable_vertex_arrays sends the indices of an array made again each frame as they are, and starts an unindexed
draw's attributes at its buffer's vertex 0 wherever its first vertex is, so that such draws keep one vertex array: the
same vertices must be read with it on, and the browser's calls for a frame are counted with it off and on.
"""
import re
import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from harness import CHECK_FAILED, ROOT, build, constant, function, mutated, run, structure

RENDERER = "port/linux/src/d3d8_gl.c"


def text(root, relative):
    """a source file of a tree (this one, or the one port/web/tests/pictures.py compares it with), as the compiler reads it"""
    return (Path(root) / relative).read_text(encoding="latin-1")


def has_the_setting(root=ROOT):
    return "debug.gpu_stable_vertex_arrays" in text(root, RENDERER)


def has_streams_from(root=ROOT):
    return "setup_streams_from(" in text(root, RENDERER)


def has_first_vertices(root=ROOT):
    """unindexed draws that say where their first vertex is"""
    return FAULTS["first"][0] in text(root, RENDERER)


def constants(root=ROOT):
    """the values and types the scenes share with the renderer"""
    renderer = text(root, RENDERER)
    lines = [
        f"#define STREAM_BUFFER_RING {constant(renderer, 'STREAM_BUFFER_RING')}",
        f"#define XGPU_VERTEX_ATTRIBUTE_COUNT {constant(text(root, 'port/linux/src/xgpu.h'), 'XGPU_VERTEX_ATTRIBUTE_COUNT')}",
    ]
    lines += re.findall(r"^#define D3DVSDT_\w+ 0x[0-9A-Fa-f]+", text(root, "port/include/xdk/xdk_d3d8.h"), re.M)
    lines += [f"#define {name} {value}"
              for name, value in re.findall(r"^\s*(D3DPT_\w+) = (\w+),", text(root, "port/include/xdk/xdk_pdb.h"), re.M)]
    lines += [structure(renderer, "vertex_element"), structure(renderer, "attribute_pointer")]
    if has_streams_from(root):
        lines.append("#define SETUP_STREAMS_FROM 1")
    return "\n".join(lines) + "\n"


def code(root=ROOT):
    """the renderer's functions between a Direct3D draw and the GL, in the order they need each other"""
    renderer = text(root, RENDERER)

    def region(first, last):
        end = function(renderer, last)
        return renderer[renderer.index(first):renderer.index(end) + len(end)]

    parts = [function(renderer, name) for name in (
        "state_array_buffer", "state_element_array_buffer", "state_attribute_stream", "state_attribute_constant",
        "state_attribute_value")]
    parts.append(region("#define WEB_CHUNK_VERTEX_SHIFT", "web_chunks_begin_frame"))
    parts += [function(renderer, name) for name in (
        "stream_reserve", "stream_upload", "stream_upload_aligned", "stream_upload_swizzled", "index_upload")]
    parts.append(region("#define INDEX_RANGE_SLOTS", "index_extent"))
    parts += [function(renderer, "attribute_format"), function(renderer, "stream_has_colors")]
    parts.append(region("#define VERTEX_ARRAY_CACHE_SLOTS", "vertex_array_cache_use"))
    parts.append(function(renderer, "xgpu_gl_state_invalidate"))
    if has_streams_from(root):
        parts.append(function(renderer, "setup_streams_from"))
    parts += [function(renderer, "setup_streams"), function(renderer, "primitive_mode")]
    parts.append(function(renderer, "D3DDevice_Release"))
    # The pictures can also be built against revisions before the reusable scratch buffer.
    first = "index_scratch" if "static void *index_scratch(" in renderer else "quad_indices"
    parts.append(region(function(renderer, first), "draw_sequential_quads"))
    parts.append(region("#define INDEX_CACHE_PAGE_SIZE", "index_cache_get"))
    parts += [function(renderer, "D3DDevice_DrawVertices"), function(renderer, "D3DDevice_DrawIndexedVertices")]
    return "\n".join(parts) + "\n"


# deliberate faults (negative controls), here and for the pictures: the code as it is, and with the fault
FAULTS = {
    "rebase": ("\t\t\trebased[index] = (WORD)(source[index] - minimum);",
               "\t\t\trebased[index] = (WORD)(source[index] - minimum + 1);"),
    "step-back": ("\t\t\t\tstream_offsets[index] -= back * device.streams[index].stride;", "\t\t\t\t;"),
    "first": ("\t\tglDrawArrays(primitive_mode(primitive_type), (GLint)back, (GLsizei)vertex_count);",
              "\t\tglDrawArrays(primitive_mode(primitive_type), 0, (GLsizei)vertex_count);"),
    "first-quad": ("\t\t\t(const void *)(back / 4 * 6 * sizeof(WORD)));", "\t\t\t(const void *)0);"),
}


def faulty(name, root=ROOT):
    return mutated(code(root), *FAULTS[name])


def case(source, name):
    return run(build("indexed_draws", (("constants.inc", constants()), ("under_test.inc", source))), name)


STABLE = ["draws-stable", "switched"] if has_the_setting() else []
with_the_setting = pytest.mark.skipif(not has_the_setting(), reason="the renderer has no debug.gpu_stable_vertex_arrays")
with_streams_from = pytest.mark.skipif(not has_streams_from(), reason="the renderer has no setup_streams_from")


@pytest.mark.parametrize("name", ["draws", "all-quads", "full-range", "scratch", "scratch-release"] + STABLE)
def test_every_draw_reads_its_vertices(name):
    status, output = case(code(), name)
    assert status == 0, output


def calls(name):
    """the counts a calls case prints, by name"""
    status, output = case(code(), name)
    assert status == 0, output
    words = output.split()
    return {words[index]: int(words[index + 1]) for index in range(0, len(words), 2)}


@with_the_setting
def test_arrays_made_again_keep_their_vertex_arrays():
    """while the camera moves: fewer calls a frame, far fewer vertex arrays made, and none deleted in a heap.

    The cost: an array a frame draws both from the mirror's streams and from streams the mirror has not is uploaded
    both ways, as it is and rebased (the scene has ten such arrays; the game's structure has its passes' streams alike).
    """
    off, on = calls("calls"), calls("calls-stable")
    print(f"a frame of the moving scene, off: {off}\na frame of the moving scene, on: {on}")
    assert on["calls"] < off["calls"], (off, on)
    assert on["vertex-arrays-made"] * 3 < off["vertex-arrays-made"], (off, on)
    assert on["most-deleted-in-a-frame"] <= off["most-deleted-in-a-frame"], (off, on)
    assert on["buffer-writes"] <= off["buffer-writes"] + 10, (off, on)


@with_streams_from
def test_attributes_started_back_read_the_same_vertices():
    """setup_streams_from: attributes started back by the smallest index, and the indices as they are"""
    status, output = case(code(), "stepped-back")
    assert status == 0, output


@with_streams_from
def test_indices_as_they_are_need_the_attributes_stepped_back():
    """(negative control) the attributes left at the smallest index read other vertices"""
    status, output = case(faulty("step-back"), "stepped-back")
    assert status == CHECK_FAILED and "does not read" in output, output


@with_streams_from
def test_attributes_step_back_only_with_every_stream_from_the_mirror():
    """(negative control) a stream uploaded for the draw begins at the smallest index: no vertices before it"""
    wrong = mutated(code(), "\t\tif (total || !streams)\n\t\t\tback = 0;", "\t\tif (!streams)\n\t\t\tback = 0;")
    status, output = case(wrong, "stepped-back")
    assert status == CHECK_FAILED, output


@with_the_setting
def test_the_restart_index_is_never_sent_as_it_is():
    """(negative control) an array with index 65535 sent as it is would restart the primitive there"""
    wrong = mutated(code(), "minimum && maximum < 0xffff && index_arrays_as_they_are()", "minimum && index_arrays_as_they_are()")
    status, output = case(wrong, "draws-stable")
    assert status == CHECK_FAILED and "primitive restart" in output, output


@with_streams_from
def test_attributes_do_not_step_back_out_of_their_buffer():
    """(negative control) vertices before the smallest index that lie in the mirror's buffer before this one"""
    wrong = mutated(code(), "\t\t\t\tstream_offsets[index] < back * device.streams[index].stride))", "\t\t\t\t0))")
    status, output = case(wrong, "stepped-back")
    assert status == CHECK_FAILED and "outside its buffer" in output, output


@with_streams_from
def test_a_stream_without_a_stride_is_not_stepped_back():
    """(negative control) its attributes start at the same place for every first vertex: indices as they are read others"""
    wrong = mutated(code(), "if (placed[index] && (!device.streams[index].stride ||", "if (placed[index] && (")
    status, output = case(wrong, "stepped-back")
    assert status == CHECK_FAILED and "without a stride" in output, output


@with_the_setting
def test_a_later_pass_knows_how_the_indices_were_uploaded():
    """(negative control) indices uploaded as they are, taken for rebased by the frame's next pass"""
    wrong = mutated(code(), "\tentry->uploaded_as_is = as_is;", "\tentry->uploaded_as_is = FALSE;")
    status, output = case(wrong, "draws-stable")
    assert status == CHECK_FAILED and "does not read" in output, output


with_first_vertices = pytest.mark.skipif(not has_first_vertices(), reason="the renderer's unindexed draws start at vertex 0")


@with_first_vertices
def test_unindexed_draws_of_one_buffer_keep_one_vertex_array():
    """a cell's draw each from another first vertex each frame: a vertex array a draw with the setting off, one with it on.

    (The one still made each frame is for the scene's quads that do not start at a quad of the indices written once.)
    """
    off, on = calls("cells"), calls("cells-stable")
    print(f"a frame of the unindexed draws, off: {off}\na frame of the unindexed draws, on: {on}")
    assert off["vertex-arrays-made"] >= 10, off
    assert on["vertex-arrays-made"] <= 1 and on["vertex-arrays-deleted"] <= 1, on
    assert on["calls"] < off["calls"], (off, on)
    assert on["buffer-writes"] == off["buffer-writes"], (off, on)


@with_first_vertices
@pytest.mark.parametrize("fault", ["first", "first-quad"])
def test_an_unindexed_draw_says_where_its_first_vertex_is(fault):
    """(negative control) attributes started at the buffer's vertex 0, and the draw from vertex 0 too"""
    status, output = case(faulty(fault), "draws-stable")
    assert status == CHECK_FAILED and "does not read" in output, output


@with_first_vertices
def test_quads_step_back_only_from_the_first_vertex_of_a_quad():
    """(negative control) the indices written once have a quad for every four vertices from 0 on, and no others"""
    wrong = mutated(code(), "(device.sequential_quad_buffer && start_vertex % 4 == 0 &&", "(device.sequential_quad_buffer &&")
    status, output = case(wrong, "draws-stable")
    assert status == CHECK_FAILED and "does not read" in output, output


@with_first_vertices
def test_quads_step_back_only_within_the_indices_written_once():
    """(negative control) a draw that ends past the last of them would read indices the buffer does not have"""
    wrong = mutated(code(), "vertex_count <= SEQUENTIAL_QUAD_VERTICES - start_vertex)))", "1)))")
    status, output = case(wrong, "draws-stable")
    assert status == CHECK_FAILED and "indices lie within their buffer" in output, output


def test_a_wrong_rebase_is_seen():
    """(negative control) the check sees indices rebased by one too few"""
    status, output = case(faulty("rebase"), "draws")
    assert status == CHECK_FAILED and "does not read" in output, output


if __name__ == "__main__":
    # write <tree> <directory> [fault]: the includes indexed_draws.c is built with, for port/web/tests/pictures.mjs
    if len(sys.argv) >= 4 and sys.argv[1] == "write":
        tree, directory = Path(sys.argv[2]), Path(sys.argv[3])
        (directory / "constants.inc").write_text(constants(tree), encoding="utf-8")
        (directory / "under_test.inc").write_text(faulty(sys.argv[4], tree) if len(sys.argv) > 4 else code(tree),
                                                  encoding="utf-8")
    else:
        for name in ["calls"] + (["calls-stable"] if has_the_setting() else []) + (
                ["cells", "cells-stable"] if has_first_vertices() else []):
            print(name, calls(name))
