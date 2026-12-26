"""How long a bot keeps its goal (port/linux/game/bots.c): an objective until it is there, on its floor, or for a
minute, and the place of one that moves. The choice is by chance: made again every few seconds, or every tick once a
goal was past its time, it left nearly every flag before the bot reached it."""

import re
import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from harness import CHECK_FAILED, build, enum_with, function, mutated, read, run  # noqa: E402

CASES = ["kept", "past-its-time", "moves", "floors", "carrier", "enemy-seen", "weapons", "holding"]

FUNCTIONS = ("bots_distance2d", "bots_distance3d", "bots_set_goal", "bots_set_objective_point",
             "bots_objective_mode", "bots_choose_goal")
CONSTANTS = ("BOTS_PI", "BOTS_OBJECTIVE_ITEM_DISTANCE", "BOTS_OBJECTIVE_ITEM_SECONDS",
             "BOTS_HILL_ITEM_DISTANCE")

NEGATIVE_CONTROLS = {
    "chosen-again-every-3-s": (("bot->goal_kind == _bots_goal_objective ? 60 :",
                                "bot->goal_kind == _bots_goal_objective ? 3 :"), "kept"),
    "the-same-goal-keeps-its-old-time": (("\t\tbot->goal_tick = game_time_get();\n\t\treturn;", "\t\treturn;"),
                                         "past-its-time"),
    "never-looked-at-again": (("now - bot->objective_tick >= TICKS_PER_SECOND * 3 ||", "FALSE ||"), "moves"),
    "there-on-any-floor": (("fabs(bot->goal_point.z - position->z) < 1.0f", "TRUE"), "floors"),
    "the-weapon-before-the-ball": (("if (carrying_flag && bot->goal_kind == _bots_goal_item)",
                                    "if (FALSE && bot->goal_kind == _bots_goal_item)"), "carrier"),
    "the-enemy-before-the-objective": (("!holds_ball && bot->goal_kind != _bots_goal_objective &&", "!holds_ball &&"),
                                       "enemy-seen"),
    "no-enemy-followed": (("(has_objective ? 3 : 8)", "0"), "enemy-seen"),
    "a-weapon-far-off-the-way": (("has_objective ? BOTS_OBJECTIVE_ITEM_DISTANCE :", ""), "enemy-seen"),
    "a-weapon-in-a-fight": (("&& !(has_objective && fighting))", ")"), "weapons"),
    "a-weapon-a-long-while": (("has_objective ? BOTS_OBJECTIVE_ITEM_SECONDS : 15", "15"), "weapons"),
    "a-weapon-off-the-hill": (("on_hill ? BOTS_HILL_ITEM_DISTANCE :", ""), "holding"),
    "on-to-the-weapon-from-the-hill": (("!(on_hill && bots_distance2d", "!(FALSE && bots_distance2d"), "holding"),
}


def generated(fault=None):
    source = read("port/linux/game/bots.c")
    code = "\n".join([re.search(rf"^#define {name} .*$", source, re.M).group(0) for name in CONSTANTS] +
                     [enum_with(source, "_bots_goal_none = 0")] + [function(source, name) for name in FUNCTIONS])
    if fault:
        code = mutated(code, *fault)
    return (("under_test.inc", code),)


@pytest.mark.parametrize("case", CASES)
def test_case(case):
    status, output = run(build("bots_goal", generated()), case)
    assert status == 0, output


@pytest.mark.parametrize("control", NEGATIVE_CONTROLS)
def test_negative_control(control):
    fault, case = NEGATIVE_CONTROLS[control]
    status, output = run(build("bots_goal", generated(fault)), case)
    assert status == CHECK_FAILED, f"the goal with a fault ({control}) passed '{case}': the test cannot see it"
