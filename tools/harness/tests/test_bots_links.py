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
         "over", "in-the-air", "a-hole-at-the-goal"]

FUNCTIONS = ("bots_angle_difference", "bots_link_end", "bots_follow_link", "bots_set_objective_point")
CONSTANTS = ("BOTS_PI", "BOTS_DEGREES", "BOTS_PATH_RADIUS", "BOTS_LINK_TICKS", "BOTS_LINK_TURN")

LINKS, BOTS = "bots_links.c", "bots.c"
NEGATIVE_CONTROLS = {
    "each-surface-a-piece": (LINKS, ("link_piece_of(bots_links.pieces, a)] = link_piece_of(bots_links.pieces, b)",
                                     "link_piece_of(bots_links.pieces, a)] = link_piece_of(bots_links.pieces, a)"),
                             "joined"),
    "any-gap": (LINKS, ("gap > LINK_MAXIMUM_GAP ||", "gap > 3.0f ||"), "gap"),
    "no-run": (LINKS, ("#define LINK_RUN 1.0f", "#define LINK_RUN 0.0f"), "gap"),
    "any-height": (LINKS, ("rise > LINK_MAXIMUM_RISE ||", ""), "height"),
    "any-drop": (LINKS, ("|| rise < -LINK_MAXIMUM_DROP", ""), "height"),
    "through-walls": (LINKS, ("if (!link_clear(from, to))", "if (FALSE)"), "wall"),
    "the-last-link-first": (LINKS, ("best = firsts[nearest];", "best = nearest;"), "route"),
    "failures-forgotten": (LINKS, ("link->failures = arrived ? 0 :", "link->failures = TRUE ? 0 :"), "failures"),
    "failures-for-ever": (LINKS, ("link->failures = arrived ? 0 :", "link->failures = arrived ? link->failures :"),
                          "failures"),
    "teleporter-without-a-floor": (LINKS, ("from_surface_index < 0 ||", ""), "teleporter"),
    "all-at-once": (LINKS, ("#define LINK_SAMPLES_A_CALL 192", "#define LINK_SAMPLES_A_CALL 100000"), "a-part-at-a-call"),
    "the-last-level-kept": (LINKS, ("\tmemset(&bots_links, 0, sizeof(bots_links));\n", "\tbots_links.pieces = NULL;\n"
                                    "\tbots_links.samples = NULL;\n"), "another-level"),
    "a-jump-off-the-edge": (BOTS, ("BOTS_PATH_RADIUS ? -0.2f", "BOTS_PATH_RADIUS ? 0.0f"), "over"),
    "a-jump-far-from-the-edge": (BOTS, ("BOTS_PATH_RADIUS ? -0.2f", "BOTS_PATH_RADIUS ? -0.9f"), "over"),
    "a-jump-in-the-air": (BOTS, ("bots_unit_support_surface(bot->unit_index) != NONE &&", ""), "in-the-air"),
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
