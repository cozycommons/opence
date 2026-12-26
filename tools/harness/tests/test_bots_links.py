"""The ways between the pieces of a level's floor (port/linux/game/bots_links.c), and a bot's way over one (bots.c). A
path search goes only between surfaces that share an edge: on Wizard a bot whose flag, ball or hill was on a platform
walked to below it and stayed there."""

import re
import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from harness import CHECK_FAILED, build, function, mutated, read, run, structure  # noqa: E402
from harness.riding import without_includes  # noqa: E402

CASES = ["joined", "gap", "height", "wall", "route", "failures", "teleporter", "a-part-at-a-call", "another-level",
         "over", "in-the-air", "another-run", "low-wall", "head-room", "run-up", "drop", "landing", "a-part-of-the-way",
         "ladder", "covered-floor", "a-hole-at-the-goal"]

FUNCTIONS = ("bots_angle_difference", "bots_distance2d", "bots_point_covered", "bots_surface_covered", "bots_link_end",
             "bots_link_taken", "bots_follow_link",
             "bots_set_objective_point")
CONSTANTS = ("BOTS_PATHS_SCAN_ROWS", "BOTS_PI", "BOTS_DEGREES", "BOTS_STEP_REACHED", "BOTS_LINK_TICKS",
             "BOTS_LADDER_TURN", "BOTS_LINK_BLOCKED_TICKS", "BOTS_LINK_JUMP_SPEED", "BOTS_LINK_BACKS", "BOTS_LINK_FLIGHT_TICKS",
             "BOTS_LINK_RUN_REACHED", "BOTS_LINK_BLOCKED_SPEED", "BOTS_LINK_TURN")

LINKS, BOTS = "bots_links.c", "bots.c"
NEGATIVE_CONTROLS = {
    "each-surface-a-piece": (LINKS, ("link_piece_of(bots_links.pieces, a)] = link_piece_of(bots_links.pieces, b)",
                                     "link_piece_of(bots_links.pieces, a)] = link_piece_of(bots_links.pieces, a)"),
                             "joined"),
    "any-gap": (LINKS, ("#define LINK_JUMP_SPARE 0.4f", "#define LINK_JUMP_SPARE 0.1f"), "gap"),
    "no-run": (LINKS, ("link->run = floor;\n\t\t\tlink->run_surface_index = surface_index;\n\t\t\treturn;", "return;"),
               "gap"),
    "any-drop": (LINKS, ("#define LINK_MAXIMUM_DROP 3.5f", "#define LINK_MAXIMUM_DROP 5.0f"), "height"),
    "through-walls": (LINKS, ("link_way_clear(real_point3d const *from, real_point3d const *to)\n{",
                              "link_way_clear(real_point3d const *from, real_point3d const *to)\n{\n\treturn 1.0f;"),
                      "low-wall"),
    "the-longest-way": (LINKS, ("if (length >= way->lengths[surface_index])",
                                "if (way->lengths[surface_index] < REAL_MAX)"),
                        "failures"),
    "failures-forgotten": (LINKS, ("link->failures = arrived ? 0 :", "link->failures = TRUE ? 0 :"), "failures"),
    "failures-for-ever": (LINKS, ("link->failures = arrived ? 0 :", "link->failures = arrived ? link->failures :"),
                          "failures"),
    "teleporter-without-a-floor": (LINKS, ("from_surface_index < 0 ||", ""), "teleporter"),
    "all-at-once": (LINKS, ("#define LINK_WORK_A_CALL 3000", "#define LINK_WORK_A_CALL 100000000"),
                    "a-part-at-a-call"),
    "the-last-level-kept": (LINKS, ("\tmemset(&bots_links, 0, sizeof(bots_links));\n", "\tbots_links.pieces = NULL;\n"
                                    "\tbots_links.samples = NULL;\n"), "another-level"),
    "a-jump-off-the-edge": (LINKS, ("LINK_INSIDE - before, LINK_LEAST_LEAP)",
                                    "LINK_INSIDE - before, LINK_LEAST_LEAP) * 0.0f"),
                            "low-wall"),
    "a-jump-in-the-air": (BOTS, ("else if (supported && link->kind == _bots_link_jump)",
                                 "else if (link->kind == _bots_link_jump)"), "in-the-air"),
    "a-jump-from-a-stand": (BOTS, ("(slow || fell_back) &&", "fell_back &&"), "another-run"),
    "never-flown": (LINKS, ("&& !link_flown(link)", "&& FALSE"), "run-up"),
    "through-a-slit": (LINKS, ("#define LINK_BODY_HALF 0.17f", "#define LINK_BODY_HALF 0.05f"), "low-wall"),
    "no-head": (LINKS, ("#define LINK_HEAD 0.55f", "#define LINK_HEAD 0.0f"), "head-room"),
    "off-at-a-run": (LINKS, ("link->pace = MIN(MAX(pace, LINK_LEAST_PACE), 1.0f);", ""), "drop"),
    "no-short-cut": (LINKS, ("#define LINK_SHORT_CUT_DROP 1.0f", "#define LINK_SHORT_CUT_DROP 9.0f"), "drop"),
    "down-on-a-rail": (LINKS, ("static boolean link_landing(real_point3d const *from, real_point3d const *to)\n{",
                               "static boolean link_landing(real_point3d const *from, real_point3d const *to)\n{\n"
                               "\treturn TRUE;"), "landing"),
    "all-the-way": (LINKS, ("#define WAY_PART 18.0f", "#define WAY_PART 1800.0f"), "a-part-of-the-way"),
    "no-ladders": (LINKS, ("\tlinks_find_ladders();\n", ""), "ladder"),
    "two-on-a-ladder": (BOTS, ("other->last_position.z < link->from.z + BOTS_LADDER_TURN", "FALSE"), "ladder"),
    "straight-up": (BOTS, ("(beside > 0.0f ? 75.0f : -75.0f)", "0.0f"), "ladder"),
    "in-at-the-teleporter": (LINKS, ("#define LINK_TELEPORTER_RUN 1.4f", "#define LINK_TELEPORTER_RUN 0.9f"),
                             "teleporter"),
    "covered-by-any": (BOTS, ("return covered > open;", "return covered > open * 0.1f;"), "covered-floor"),
    "only-the-very-middle": (BOTS, ("around < 24", "around < 0"), "a-hole-at-the-goal"),
}


def generated(fault_file=None, fault=None):
    links = without_includes(read("port/linux/game/bots_links.c"))
    bots = read("port/linux/game/bots.c")
    if fault_file == LINKS:
        links = mutated(links, *fault)
    code = "\n".join(re.search(rf"^#define {name} .*$", bots, re.M).group(0) for name in CONSTANTS) + "\n" + \
        "\n".join(function(bots, name) for name in FUNCTIONS)
    if fault_file == BOTS:
        code = mutated(code, *fault)
    definitions = read("source/physics/collision_bsp_definitions.h")
    types = "\n".join(structure(definitions, name) for name in ("collision_surface", "collision_edge",
                                                                "collision_vertex"))
    header = without_includes(read("port/linux/game/bots_links.h"))
    return (("types.inc", types), ("under_test.inc", header + links), ("bots.inc", code))


@pytest.mark.parametrize("case", CASES)
def test_case(case):
    status, output = run(build("bots_links", generated()), case)
    assert status == 0, output


@pytest.mark.parametrize("control", NEGATIVE_CONTROLS)
def test_negative_control(control):
    fault_file, fault, case = NEGATIVE_CONTROLS[control]
    status, output = run(build("bots_links", generated(fault_file, fault)), case)
    assert status == CHECK_FAILED, f"the links with a fault ({control}) passed '{case}': the test cannot see it"
