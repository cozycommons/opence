"""Web shader preparation collects all ready links before yielding the worker."""
import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from harness import build, function, read, run


@pytest.mark.parametrize("case", ["batch", "no-memory"])
def test_collect_ready_links_before_sleeping(case):
    renderer = read("port/linux/src/d3d8_gl.c")
    end = function(renderer, "web_finish_prepared_programs")
    code = renderer[renderer.index("struct web_prepared_program\n{"):renderer.index(end) + len(end)]
    status, output = run(build("web_prewarm", (("under_test.inc", code),)), case)
    assert status == 0, output
