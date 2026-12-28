"""A network game's ticks after a stall, spread over the next frames (network.smooth_catch_up,
port/linux/game/tick_catch_up.c): the real clock (game_time.c) over made-up frames runs the same ticks in the same
order as without it, fewer a frame, all of them within 8 frames, however the stalls come; a game of one machine is not
changed at all.

    python tools/harness/tests/test_tick_catch_up.py     # the cases, then each stall's ticks a frame, now and smooth
"""

import re
import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from harness import CHECK_FAILED, build, function, mutated, read, run, structure  # noqa: E402

CASES = ["one-stall", "no-stall", "stalls-in-a-row", "bounded", "very-slow", "client-behind-its-host", "local",
         "clock-set", "held", "host-loading", "host-after-the-game"]
CLOCK = ("game_time_host_not_playing", "game_time_initialize_for_new_map", "game_time_dispose_from_old_map", "game_time_set_distributed",
         "game_time_synchronize_distributed", "game_time_update")

# a fault in the code, and the case that must catch it
NEGATIVE_CONTROLS = {
    "ticks-dropped": (("tick_catch_up.owed = owed - run;", "tick_catch_up.owed = MAX(0, owed - run - 1);"), "one-stall"),
    "never-catches-up": (("MAX(least, (owed + tick_catch_up.frames_left - 1) / tick_catch_up.frames_left)", "least"),
                         "one-stall"),
    "starts-again": (("if (tick_catch_up.owed <= 0)", "if (due > 2 || tick_catch_up.owed <= 0)"), "bounded"),
    "slow-machines-owe": (("MIN(due, tick_catch_up.last_due) + 1", "0"), "no-stall"),
    "too-many-a-frame": (("run = MIN(run, MAXIMUM_TICKS_A_FRAME);", ""), "stalls-in-a-row"),
    "local-games-too": (("\tif (spread)\n", "\tif (TRUE)\n"), "held"),
    "owed-ticks-caught-up-twice": (("game_time_globals->local_time -\n\t\t\t\t\t\ttick_catch_up_owed();",
                                    "game_time_globals->local_time;"), "client-behind-its-host"),
    "owed-ticks-wait-for-new-ones": (("if (ticks_elapsed > 0 || tick_catch_up_owed() > 0)", "if (ticks_elapsed > 0)"),
                                     "clock-set"),
    "kept-past-a-new-clock": (("a new clock invalidates its target */\n\ttick_catch_up_reset();",
                               "a new clock invalidates its target */"), "clock-set"),
    "host-owes-while-loading": (("if (game_time_host_not_playing())\n\t\t\t\ttick_catch_up_reset();", ""), "host-after-the-game"),
    "host-spreads-while-loading": (("server = global_network_game_server_get();", "return FALSE;"), "host-loading"),
    "off-is-not-as-before": (("\tif (!tick_catch_up.spread)\n\t\treturn due;\n",
                              "\tif (!tick_catch_up.spread)\n\t\treturn MIN(due, 7);\n"), "one-stall"),
}


def under_test(fault=None):
    clock = read("source/game/game_time.c")
    smooth = read("port/linux/game/tick_catch_up.c")
    text = smooth[smooth.rindex("#include"):].split("\n", 1)[1]
    text += structure(clock, "game_time_globals_struct") + "\n"
    text += re.search(r"^static struct game_time_globals_struct \*game_time_globals;$", clock, re.M).group(0) + "\n"
    text += re.search(r"^static long game_time_distributed_target = NONE;$", clock, re.M).group(0) + "\n"
    text += "".join(function(clock, name) + "\n" for name in CLOCK)
    return (("under_test.inc", mutated(text, *fault) if fault else text),)


@pytest.mark.parametrize("case", CASES)
def test_case(case):
    status, output = run(build("tick_catch_up", under_test()), case)
    assert status == 0, output


@pytest.mark.parametrize("control", NEGATIVE_CONTROLS)
def test_negative_control(control):
    fault, case = NEGATIVE_CONTROLS[control]
    status, output = run(build("tick_catch_up", under_test(fault)), case)
    assert status == CHECK_FAILED, f"the code with a fault ({control}) passed '{case}': the test cannot see it"


def test_off_by_default():
    assert re.search(r'\{ "network\.smooth_catch_up", _config_boolean, "false",', read("port/linux/src/port_config.c"))


def test_a_host_starts_its_game_owing_nothing():
    loaded = function(read("source/networking/network_server_manager.c"), "network_game_server_all_machines_have_loaded")
    assert loaded.index("tick_catch_up_reset();") < loaded.index("server->state = _network_game_server_state_ingame;")


def test_other_clocks_count_the_ticks_owed():
    """what compares this machine's clock with the host's, or puts it back, takes the ticks owed into account"""
    client = read("source/networking/network_client_manager.c")
    assert "message_packet->game_time > game_time_get() + tick_catch_up_owed() + TICKS_PER_SECOND" in client
    reverted = function(read("port/linux/game/network_coop.c"), "network_coop_reverted")
    assert reverted.index("tick_catch_up_owed()") < reverted.index("game_time_set_distributed(now)") < \
        reverted.index("tick_catch_up_owe(owed)")


if __name__ == "__main__":
    status = pytest.main(["-q", __file__])
    print(run(build("tick_catch_up", under_test()), "table")[1])
    sys.exit(status)
