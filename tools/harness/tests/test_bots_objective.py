"""Where a bot goes for a flag or a ball, and when it gives a place up (port/linux/game/bots.c). With both flags taken
every bot went with its own carrier and none stopped the enemy's; a ball's carrier ran at the enemies; and a bot that
backed out of a corner forgot it had been stuck and walked into it again."""

import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from harness import CHECK_FAILED, build, function, mutated, read, run  # noqa: E402

CASES = ["both-flags-taken", "one-flag-taken", "single-flag", "nearest-ball", "away-with-the-ball", "stuck-again",
         "stuck-long-ago"]

FUNCTIONS = ("bots_distance2d", "bots_distance3d", "bots_is_enemy", "bots_ctf_taken_to", "bots_ctf_flag_point",
             "bots_ball_with_friend", "bots_oddball_point", "bots_roam_away", "bots_bot_unstick")

NEGATIVE_CONTROLS = {
    "no-one-stops-the-carrier": (("\tif (taken && (", "\tif (FALSE && ("), "both-flags-taken"),
    "no-one-with-the-carrier": (("TEST_FLAG(player->network_player_data.machine_index, 1)", "TRUE"), "both-flags-taken"),
    "an-empty-stand-guarded": (("!game_engine_get_goal_in_use(enemy_team) ||", "FALSE ||"), "single-flag"),
    "the-first-ball": (("if (distance < best_distance)", "if (best_distance == REAL_MAX)"), "nearest-ball"),
    "a-friends-ball": (("distance += 1000.0f;", ";"), "nearest-ball"),
    "with-the-ball-at-the-enemies": (("if (nearest - 0.3f * distance > best_score)",
                                      "if (-nearest - 0.3f * distance > best_score)"), "away-with-the-ball"),
    "stuck-forgotten-at-once": (("else if (now - bot->unstick_until_tick >= BOTS_STUCK_AGAIN_TICKS)", "else"),
                                "stuck-again"),
    "stuck-never-forgotten": (("now - bot->unstick_until_tick >= BOTS_STUCK_AGAIN_TICKS", "FALSE"), "stuck-long-ago"),
}


def generated(fault=None):
    source = read("port/linux/game/bots.c")
    code = "#define BOTS_STUCK_AGAIN_TICKS (3 * TICKS_PER_SECOND)\n" + \
        "\n".join(function(source, name) for name in FUNCTIONS)
    assert "#define BOTS_STUCK_AGAIN_TICKS (3 * TICKS_PER_SECOND)\n" in source
    if fault:
        code = mutated(code, *fault)
    return (("under_test.inc", code),)


@pytest.mark.parametrize("case", CASES)
def test_case(case):
    status, output = run(build("bots_objective", generated()), case)
    assert status == 0, output


@pytest.mark.parametrize("control", NEGATIVE_CONTROLS)
def test_negative_control(control):
    fault, case = NEGATIVE_CONTROLS[control]
    status, output = run(build("bots_objective", generated(fault)), case)
    assert status == CHECK_FAILED, f"the bots with a fault ({control}) passed '{case}': the test cannot see it"
