"""matrix4x3_multiply (source/math/matrix_math.c), four elements at a time, gives the bits the element by element
products gave, wherever its result goes; and so does the code for a compiler without vectors.

    python tools/harness/tests/test_matrix_multiply.py     # the cases, then how fast the two are
"""

import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from harness import CHECK_FAILED, build, function, mutated, read, run  # noqa: E402

# the game's own arithmetic on x86 (tools/linux_build.py), whatever the compiler's default is
FLAGS = ("-msse2", "-mfpmath=sse", "-ffp-contract=off")
CASES = ["matrices", "any bits", "edges"]
# a compiler without the vectors: the rows, as before
SCALAR = ("#if defined(__clang__) && (defined(__SSE__)", "#if 0 && (defined(__SSE__)")
CONTROLS = {
    # the same sum in another order, which rounds differently
    "another-order": (("((b_elements)[(row) * 3 + 0] * a_forward + \\\n\t(b_elements)[(row) * 3 + 1] * a_left + \\\n"
                       "\t(b_elements)[(row) * 3 + 2] * a_up)"),
                      ("((b_elements)[(row) * 3 + 2] * a_up + \\\n\t(b_elements)[(row) * 3 + 1] * a_left + \\\n"
                       "\t(b_elements)[(row) * 3 + 0] * a_forward)")),
    "position-unscaled": (" * *a_scale + a_position", " + a_position"),
    "wrong-element": ("(up, position, 2, 4, 5, 6)", "(up, position, 3, 4, 5, 6)"),
}


def generated(*faults):
    source = read("source/math/matrix_math.c")
    start = source.index("#if defined(__clang__) && (defined(__SSE__)")
    code = source[start:source.index("#endif", start) + len("#endif")] + "\n" + function(source, "matrix4x3_multiply")
    for fault in faults:
        code = mutated(code, *fault)
    return (("under_test.inc", code),)


@pytest.mark.parametrize("case", CASES)
def test_case(case):
    status, output = run(build("matrix_multiply", generated(), flags=FLAGS), case)
    assert status == 0, output


@pytest.mark.parametrize("case", CASES)
def test_without_vectors(case):
    status, output = run(build("matrix_multiply", generated(SCALAR), flags=FLAGS), case)
    assert status == 0, output


def test_a_lost_sign_of_zero_is_seen():
    """what only the edges show: -0 + 0 is 0"""
    fault = (" * *a_scale + a_position", " * *a_scale + (a_position + 0.0f)")
    status, output = run(build("matrix_multiply", generated(fault), flags=FLAGS), "edges")
    assert status == CHECK_FAILED, output


def test_not_on_32_bit_arm():
    """whose NEON takes subnormals for zero"""
    code = generated()[0][1]
    assert "(defined(__ARM_NEON) && defined(__aarch64__))" in code and code.count("__ARM_NEON") == 1


@pytest.mark.parametrize("name", CONTROLS)
def test_negative_control(name):
    status, output = run(build("matrix_multiply", generated(CONTROLS[name]), flags=FLAGS), "matrices")
    assert status == CHECK_FAILED, output


if __name__ == "__main__":
    for case in CASES:
        print(case, run(build("matrix_multiply", generated(), flags=FLAGS), case))
    for name, faults in (("a row at a time", (SCALAR,)), ("four at a time", ())):
        print(name, run(build("matrix_multiply", generated(*faults), flags=FLAGS), "time")[1])
