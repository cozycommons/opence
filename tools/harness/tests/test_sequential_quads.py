"""Unindexed quads (particles, decals, text, the HUD) draw from one index buffer written once, in the web build too.

Each such draw made its indices, uploaded them into a buffer of its own and freed them. The buffer written once must give
every draw the indices it had, and in a browser must hold no index WebGL 2 takes for a primitive restart.
"""
import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from harness import CHECK_FAILED, build, function, mutated, read, run

BUILDS = {"web": "#define WEB_BUILD 1\n", "desktop": ""}
CASES = ["same-indices", "no-restart-index", "longer-draws", "no-buffer"]


def code():
    """index_scratch to draw_sequential_quads, with the conditions between them that choose each build's variant."""
    renderer = read("port/linux/src/d3d8_gl.c")
    first = function(renderer, "index_scratch")
    last = function(renderer, "draw_sequential_quads")
    return renderer[renderer.index(first):renderer.index(last) + len(last)]


def case(build_name, text, name):
    return run(build("sequential_quads", (("build.h", BUILDS[build_name]), ("under_test.inc", text))), name)


@pytest.mark.parametrize("build_name", sorted(BUILDS))
@pytest.mark.parametrize("name", CASES)
def test_quads_draw_the_same_indices(build_name, name):
    status, output = case(build_name, code(), name)
    assert status == 0, output


@pytest.mark.parametrize("name", ["short-buffer", "size-unanswered"])
def test_desktop_refuses_a_short_buffer(name):
    status, output = case("desktop", code(), name)
    assert status == 0, output


def test_desktop_takes_no_size_for_granted():
    """(negative control) the size expected, set before the driver is asked, passes for its answer when it gives none"""
    trusting = mutated(code(), "\tGLint bytes = 0;", "\tGLint bytes = (GLint)(count * sizeof(WORD));")
    status, output = case("desktop", trusting, "size-unanswered")
    assert status == CHECK_FAILED and "does not say" in output, output


def test_web_build_has_the_buffer():
    """(negative control) the web build without the buffer uploads every draw's indices, as it did"""
    without = mutated(code(), "#if !defined(HALO_GLES) || defined(HALO_WEB)\n\tif (device.sequential_quad_buffer",
                      "#if !defined(HALO_GLES)\n\tif (device.sequential_quad_buffer")
    status, output = case("web", without, "same-indices")
    assert status == CHECK_FAILED and "uploaded indices of its own" in output, output


def test_web_buffer_stops_before_the_restart_index():
    """(negative control) desktop GL's 65,536 vertices would put index 65535 in a browser's buffer"""
    longer = mutated(code(), "#define SEQUENTIAL_QUAD_VERTICES 65532u", "#define SEQUENTIAL_QUAD_VERTICES 65536u")
    status, output = case("web", longer, "no-restart-index")
    assert status == CHECK_FAILED and "primitive restart" in output, output
