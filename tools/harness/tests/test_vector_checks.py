"""A release build checks a biped's and a unit's direction vectors once a tick, at the end of its update, and after
each step too once a check has failed: bad vectors are logged the tick they are there, and then with the step they went
bad in. A debug build checks after each step always."""

import re
import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from harness import CHECK_FAILED, build, function, mutated, read, run  # noqa: E402

BIPEDS, UNITS = read("source/units/bipeds.c"), read("source/units/units.c")


def under_test(release, fault=None):
    """bipeds.c's flag, check and macro"""
    start = BIPEDS.index("/* port: whether a check of a biped's vectors has failed */")
    code = BIPEDS[start:BIPEDS.index("#endif\n", start) + len("#endif\n")]
    build_kind = "#define HALO_RELEASE\nenum { CHECKS_A_TICK = 1, BAD_CHECKS_LOGGED = 1 };\n" if release else \
        "enum { CHECKS_A_TICK = 5, BAD_CHECKS_LOGGED = 3 };\n"
    return (("under_test.inc", build_kind + (mutated(code, *fault) if fault else code)),)


@pytest.mark.parametrize("release", [True, False], ids=["release", "debug"])
@pytest.mark.parametrize("case", ["good", "bad"])
def test_case(case, release):
    status, output = run(build("vector_checks", under_test(release)), case)
    assert status == 0, output


@pytest.mark.parametrize("fault, case", [
    (("biped_vectors_failed = TRUE;", ""), "bad"),
    (("(biped_vectors_failed ? biped_verify_object_vectors(biped_index, state) : (void)0)",
      "(biped_verify_object_vectors(biped_index, state))"), "good")], ids=["never-names-the-step", "always-every-step"])
def test_negative_control(fault, case):
    assert run(build("vector_checks", under_test(True, fault)), case)[0] == CHECK_FAILED


@pytest.mark.parametrize("source, update, check, last", [
    (BIPEDS, "biped_update", "biped_verify_object_vectors", "post-update"),
    (UNITS, "unit_update", "unit_verify_vectors", "unit-update-end")])
def test_the_last_check_is_always_made(source, update, check, last):
    """the update's last check is the function, not the macro, and nothing returns between its first and its last"""
    code = function(source, update)
    first, end = code.index(check), code.index(f'({check})(')
    assert re.match(rf'\({check}\)\(\w+, "{last}"\);', code[end:])
    assert "return" not in code[first:end]
    assert source.count(f"({check})(") == 1 + (source is UNITS)  # (its definition, past the macro)
    # and a failed check is noted
    assert re.search(r"_vectors_failed = TRUE;", source)
