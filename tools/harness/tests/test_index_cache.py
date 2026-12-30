"""The web build keeps the index arrays that stay, and uploads the ones the game makes again each frame once a frame.

Every pass of a frame draws the structure's visible triangles again, the same within the frame. Kept for that, they were
written into the buffers a frame late and filled them; the models' arrays were forgotten with them every time. And two
arrays that began at the same slot took it from each other at every draw: neither was ever kept. Not kept, each pass
uploaded the same indices again.

The draws are D3DDevice_DrawIndexedVertices's own, into a GL that checks what each one reads.
"""
import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from harness import CHECK_FAILED, build, constant, function, mutated, read, run

CASES = ["still", "moving", "stops-moving", "flicker", "same-slot", "held-back", "no-memory", "memory-runs-out",
         "forgotten-without-memory"]


def code():
    """the index ranges, the draws' buffers, the kept arrays and the draw"""
    renderer = read("port/linux/src/d3d8_gl.c")

    def region(first, last):
        end = function(renderer, last)
        return renderer[renderer.index(first):renderer.index(end) + len(end)]

    return "\n".join([
        region("#define INDEX_RANGE_SLOTS", "index_extent"),
        region("#define WEB_CHUNK_VERTEX_SHIFT", "web_chunks_begin_frame"),
        function(renderer, "index_upload"),
        function(renderer, "index_scratch"),
        function(renderer, "draw_wide_quads"),
        region("#define INDEX_CACHE_PAGE_SIZE", "index_cache_get"),
        function(renderer, "D3DDevice_DrawIndexedVertices"),
    ])


def case(text, name):
    ring = f"#define STREAM_BUFFER_RING {constant(read('port/linux/src/d3d8_gl.c'), 'STREAM_BUFFER_RING')}\n"
    return run(build("index_cache", (("constants.inc", ring), ("under_test.inc", text))), name)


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


def test_each_pass_uploaded_its_indices():
    """(negative control) the upload not told to the cache, as before: one for each pass"""
    old = mutated(code(), "\t\t\tindex_cache_uploaded(remembered, device.index_buffer, index_offset, FALSE);", "\t\t\t;")
    status, output = case(old, "moving")
    assert status == CHECK_FAILED and "arrays made again" in output, output


def test_an_earlier_frames_upload_is_not_read():
    """(negative control) its buffer is other draws' by the time the ring comes round to it"""
    stale = mutated(code(), "if (!entry->uploaded_buffer || entry->uploaded_frame != device.frame)",
        "if (!entry->uploaded_buffer)")
    status, output = case(stale, "held-back")
    assert status == CHECK_FAILED and "is not the draw's" in output, output


def test_the_frames_own_buffer_is_not_read_later():
    """(negative control) written from its start again when full, it has other draws' indices"""
    trusting = mutated(code(), "if (buffer == device.index_buffers[device.buffer_ring])", "if (0)")
    status, output = case(trusting, "no-memory")
    assert status == CHECK_FAILED and "is not the draw's" in output, output


def test_new_indices_forget_the_upload():
    """(negative control) the upload of the indices the array had before is not the new ones'"""
    remembering = mutated(code(), "\tentry->drawn_frame = device.frame;\n\t/* (what was uploaded is not these indices) */\n"
                          "\tentry->uploaded_buffer = 0;", "\tentry->drawn_frame = device.frame;")
    status, output = case(remembering, "memory-runs-out")
    assert status == CHECK_FAILED and "is not the draw's" in output, output


def test_an_array_forgotten_without_memory_is_not_written_again():
    """(negative control) left as kept, the forgotten array is still written into the frames' buffers that lack it"""
    half = mutated(code(), "\t\t\tentry->address = NULL;\n\t\t\tentry->kept = 0;", "\t\t\tentry->address = NULL;")
    status, output = case(half, "forgotten-without-memory")
    assert status == CHECK_FAILED and "after the array was forgotten" in output, output
