"""What a bot knows of its weapon (port/linux/game/bots.c): the plasma weapons, whose magazine block holds no rounds,
are spent and full by their battery; a weapon whose magazine holds rounds, by its rounds. Taken for spent, a bot put a
full plasma rifle away for any other weapon."""

import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from harness import CHECK_FAILED, build, function, mutated, read, run  # noqa: E402

CASES = ["battery", "rounds", "no-magazines"]

FUNCTIONS = ("bots_weapon_magazine", "bots_weapon_empty", "bots_weapon_loaded", "bots_weapon_can_reload")

NEGATIVE_CONTROLS = {
    "the-magazine-block-alone": (("magazine->rounds_loaded_maximum > 0 ? magazine : NULL", "magazine"), "battery"),
    "battery-not-spent": (("return weapon->weapon.age >= 1.0f;", "return FALSE;"), "battery"),
    "battery-always-full": (("return PIN(1.0f - weapon->weapon.age, 0.0f, 1.0f);", "return 1.0f;"), "battery"),
    "reload-with-none-carried": (("weapon->weapon.magazines[0].rounds_total > 0 &&", "TRUE &&"), "rounds"),
}


def generated(fault=None):
    source = read("port/linux/game/bots.c")
    code = "\n".join(function(source, name) for name in FUNCTIONS)
    if fault:
        code = mutated(code, *fault)
    return (("under_test.inc", code),)


@pytest.mark.parametrize("case", CASES)
def test_case(case):
    status, output = run(build("bots_weapon_state", generated()), case)
    assert status == 0, output


@pytest.mark.parametrize("control", NEGATIVE_CONTROLS)
def test_negative_control(control):
    fault, case = NEGATIVE_CONTROLS[control]
    status, output = run(build("bots_weapon_state", generated(fault)), case)
    assert status == CHECK_FAILED, f"the weapon's state with a fault ({control}) passed '{case}': the test cannot see it"
