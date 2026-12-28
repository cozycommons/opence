"""datum_get (source/memory/data.c) gives the datum asked for, and reports one that is unused or changed, with the
report apart from it (datum_get_report)."""

import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from harness import CHECK_FAILED, build, function, mutated, read, run, structure  # noqa: E402

CASES = ["every index", "what it says"]
CONTROLS = {
    "identifier-ignored": (("(!identifier || identifier==header->identifier)", "TRUE"), "every index"),
    "past-the-count": (("absolute_index<data->count", "absolute_index<data->maximum_count"), "every index"),
    "said-nothing": (("return datum_get_report(data, index);", "return NULL;"), "every index"),
}


def generated(*faults):
    header, source = read("source/memory/data.h"), read("source/memory/data.c")
    code = "\n".join([structure(header, "data_array"), structure(header, "datum_header"),
                      function(source, "datum_get_report"), function(source, "datum_get")])
    for fault in faults:
        code = mutated(code, *fault)
    return (("under_test.inc", code),)


@pytest.mark.parametrize("case", CASES)
def test_case(case):
    status, output = run(build("datum_get", generated()), case)
    assert status == 0, output


@pytest.mark.parametrize("name", CONTROLS)
def test_negative_control(name):
    fault, case = CONTROLS[name]
    status, output = run(build("datum_get", generated(fault)), case)
    assert status == CHECK_FAILED, output


def test_the_message_has_no_room_in_datum_get():
    assert "message[" not in function(read("source/memory/data.c"), "datum_get")
