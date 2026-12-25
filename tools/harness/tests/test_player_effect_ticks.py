"""Screen flashes and damage indicators at several frames per tick (player_effects.c): each tick's own level holds
across every frame of that tick, a one-tick flash lasts the whole tick and then ends, and mid-tick hits, clears,
scripted fades, pause, map changes, checkpoint loads (including time going back), and split screen behave cleanly."""

import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from harness import CHECK_FAILED, build, enum_with, function, mutated, read, run, structure  # noqa: E402

CASES = [
    "flash-multi-frame",
    "flash-one-tick",
    "flash-mid-tick-and-two-hits",
    "damage-indicators-multi-frame",
    "damage-indicators-mid-tick-and-clear",
    "scripted-fade",
    "pause",
    "map-change-and-checkpoint",
    "same-tick-revert",
    "split-screen",
]

FUNCTIONS = (
    "player_effect_get",
    "player_effect_port_forget_tick",
    "player_effect_initialize_for_new_map",
    "player_effect_screen_fade_in",
    "player_effect_screen_fade_out",
    "player_effect_get_damage_indicators",
    "player_effect_clear_damage_indicators",
    "effect_scale_factor",
    "player_effect_update_screen_flash",
    "player_effect_get_screen_flash",
)

# Each fault simulates the pre-fix bug or a broken edge-case guard and names the case that must catch it.
NEGATIVE_CONTROLS = {
    # A checkpoint restored in the same tick keeps the arrows of the frames before it.
    "revert-keeps-the-tick": (
        (("player_effect_port_forget_tick",
          "csmemset(damage_indicators_of_tick, 0, sizeof(damage_indicators_of_tick));",
          ""),),
        "same-tick-revert",
    ),
    # Pre-fix screen flash: never reuse the tick's first frame, so frames 1..3 show the next tick's level.
    "flash-no-tick-cache": (
        (("player_effect_get_screen_flash",
          "screen_flash_of_tick[local_player_index].tick == now + 1 &&",
          "FALSE &&"),),
        "flash-multi-frame",
    ),
    # Pre-fix one-tick flash drops after a single frame.
    "flash-one-tick-drops": (
        (("player_effect_get_screen_flash",
          "screen_flash_of_tick[local_player_index].tick == now + 1 &&",
          "FALSE &&"),),
        "flash-one-tick",
    ),
    # Pre-fix damage indicators advance on frame 0 so frames 1..3 show the next tick's count.
    "indicators-no-tick-cache": (
        (("player_effect_get_damage_indicators",
          "damage_indicators_of_tick[local_player_index].tick == now + 1)",
          "FALSE)"),),
        "damage-indicators-multi-frame",
    ),
    # Naive tick-only cache for screen flash ignores a mid-tick hit.
    "flash-ignores-mid-tick-hit": (
        (("player_effect_update_screen_flash",
          "screen_flash_of_tick[local_player_index].tick = 0;",
          ";"),
         ("player_effect_get_screen_flash",
          "!TEST_FLAG(effect->flags, _player_effect_screen_flash_just_started_bit) &&\n"
          "\t\t\t\teffect->screen_flash_time_left == screen_flash_of_tick[local_player_index].time_left_after &&\n"
          "\t\t\t\tcsmemcmp(\n"
          "\t\t\t\t\t&effect->screen_flash,\n"
          "\t\t\t\t\t&screen_flash_of_tick[local_player_index].source,\n"
          "\t\t\t\t\tsizeof(effect->screen_flash)) == 0)",
          "TRUE)")),
        "flash-mid-tick-and-two-hits",
    ),
    # Invalidating the flash cache even when a lower-priority hit is rejected disturbs the current tick's flash.
    "flash-rejected-hit-clears-cache": (
        (("player_effect_update_screen_flash",
          "if (!(effect->screen_flash.priority > screen_flash->priority &&",
          "if (local_player_index >= 0 && local_player_index < MAXIMUM_LOCAL_PLAYERS)\n"
          "\t\tscreen_flash_of_tick[local_player_index].tick = 0;\n"
          "\tif (!(effect->screen_flash.priority > screen_flash->priority &&"),),
        "flash-mid-tick-and-two-hits",
    ),
    # Naive tick-only cache for damage indicators ignores a mid-tick hit or clear.
    "indicators-ignore-mid-tick-change": (
        (("player_effect_get_damage_indicators",
          "if (effect->damage_indicator_ticks[index] ==\n"
          "\t\t\t\tdamage_indicators_of_tick[local_player_index].after[index])",
          "if (TRUE)"),),
        "damage-indicators-mid-tick-and-clear",
    ),
    # Using >= instead of == serves stale cached state when a checkpoint load moves game time backwards.
    "checkpoint-time-backwards": (
        (("player_effect_get_screen_flash",
          "screen_flash_of_tick[local_player_index].tick == now + 1 &&",
          "screen_flash_of_tick[local_player_index].tick >= now + 1 &&"),),
        "map-change-and-checkpoint",
    ),
}


def generated(faults=()):
    effects = read("source/effects/player_effects.c")
    damage_defs = read("source/objects/damage_effect_definitions.h")
    cameras = read("source/render/render_cameras.h")

    config = "\n".join([
        enum_with(effects, "NUMBER_OF_DAMAGE_INDICATORS"),
        enum_with(effects, "_screen_flash_type_none"),
        enum_with(effects, "_screen_flash_low_priority"),
        enum_with(effects, "_render_screen_flash_type_none"),
        enum_with(effects, "_player_effect_screen_flash_just_started_bit"),
        structure(damage_defs, "camera_impulse_definition"),
        structure(damage_defs, "camera_shake_definition"),
        structure(damage_defs, "screen_flash_definition"),
        structure(cameras, "render_screen_flash"),
        structure(effects, "continuous_player_effect_datum"),
        structure(effects, "player_effect_datum"),
        structure(effects, "screen_fade_definition"),
        structure(effects, "scripted_player_effect_definition"),
        structure(effects, "player_effect_globals_definition"),
    ]) + "\n"

    globals_start = effects.index("static struct player_effect_globals_definition *player_effect_globals;")
    globals_end = effects.index("/* ---------- public code */", globals_start)
    globals_block = effects[globals_start:globals_end]

    texts = {name: function(effects, name) for name in FUNCTIONS}
    for where, before, after in faults:
        texts[where] = mutated(texts[where], before, after)

    code = globals_block + "\n" + "\n".join(texts[name] for name in FUNCTIONS) + "\n"
    return (("config.inc", config), ("under_test.inc", code))


def test_forgotten_on_load():
    """game_state.c forgets the tick's effects before a game state is loaded."""
    game_state = read("source/saved games/game_state.c")
    procs = game_state[game_state.index("before_load_procs[] ="):]
    assert "player_effect_port_forget_tick," in procs[:procs.index("};")]


@pytest.mark.parametrize("case", CASES)
def test_case(case):
    status, output = run(build("player_effect_ticks", generated()), case)
    assert status == 0, output


@pytest.mark.parametrize("control", NEGATIVE_CONTROLS)
def test_negative_control(control):
    faults, case = NEGATIVE_CONTROLS[control]
    status, output = run(build("player_effect_ticks", generated(faults)), case)
    assert status == CHECK_FAILED, (
        f"player_effects with fault ({control}) passed '{case}': the test did not catch it"
    )
