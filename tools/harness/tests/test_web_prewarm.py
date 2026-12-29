"""Web shader preparation collects all ready links before yielding the worker."""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from harness import build, function, read, run


def test_collect_ready_links_before_sleeping():
    renderer = read("port/linux/src/d3d8_gl.c")
    end = function(renderer, "web_finish_prepared_programs")
    code = renderer[renderer.index("struct web_prepared_program\n{"):renderer.index(end) + len(end)]
    status, output = run(build("web_prewarm", (("under_test.inc", code),)), "batch")
    assert status == 0, output
