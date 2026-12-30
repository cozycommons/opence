"""Other players' kill lines in the HUD messages (display.kill_feed, off by default):
prints other players' deaths for each uninvolved local player in the map's own words, caps ambient kills at two in the 4-slot queue, and guarantees the player's
own messages, pickups and objective lines always win both eviction and display order."""

import re
import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "tools"))
import port_settings  # noqa: E402
from harness import CHECK_FAILED, build, constant, enum_with, function, mutated, read, run, structure  # noqa: E402

CASES = [
    "setting-off",
    "other-kill-and-betrayal",
    "split-screen",
    "cap-at-two",
    "own-messages-win-eviction",
    "own-messages-win-display",
    "pickup-after-kill-counts-from-none",
]


def generated(fault=None):
    hud = read("source/interface/hud_messaging.c")
    engine = read("source/game/game_engine.c")
    types = "\n".join([
        *(f"#define {name} {constant(hud, name)}"
          for name in ("NUMBER_OF_HUD_MESSAGING_DATUMS", "NUMBER_OF_HUD_MESSAGES_PER_DATUM")),
        structure(hud, "hud_message_definition"),
        enum_with(hud, "HUD_MESSAGE_AMBIENT_KILL = 1,"),
        enum_with(engine, "_game_engine_message_killed_by_player,"),
    ])
    code = "\n".join([
        function(hud, "find_free_hud_message"),
        function(hud, "find_ambient_hud_message"),
        function(hud, "compare_messages"),
        function(hud, "hud_print_message"),
        function(hud, "hud_print_kill_feed_message"),
        function(hud, "hud_add_item_message"),
        function(engine, "game_engine_kill_feed_enabled"),
        function(engine, "game_engine_kill_feed_show"),
    ])
    if fault:
        if fault[0] in types:
            types = mutated(types, *fault)
        else:
            code = mutated(code, *fault)
    return (("hud_types.inc", types), ("under_test.inc", code))


@pytest.mark.parametrize("case", CASES)
def test_case(case):
    status, output = run(build("kill_feed_queue", generated()), case)
    assert status == 0, output


@pytest.mark.parametrize("case, fault", [
    # setting ignored: prints even when display.kill_feed is off
    ("setting-off", ("!game_engine_kill_feed_enabled()", "0")),
    # an empty line printed for a map without the text
    ("other-kill-and-betrayal", ("if (!buffer[0])", "if (0)")),
    # killer not excluded in split screen
    ("split-screen", ("iterator.datum_index != killing_player_index", "1")),
    # victim not excluded in split screen
    ("split-screen", ("iterator.datum_index != dead_player_index", "1")),
    # quit local player not excluded
    ("split-screen", ("!player->quit_out_of_game &&", "")),
    # ambient cap raised above 2
    ("cap-at-two", ("HUD_MESSAGE_MAX_AMBIENT_KILLS = 2", "HUD_MESSAGE_MAX_AMBIENT_KILLS = 4")),
    # own message evicts own message instead of ambient kill
    ("own-messages-win-eviction", ("oldest_ambient_index != NONE ?", "0 ?")),
    # a kill line keeps the count of the pickup whose slot it took
    ("pickup-after-kill-counts-from-none", ("message->quantity = 0;\n\t\t\tmessage->time", "message->time")),
    # newer ambient kills sort ahead of older own messages
    ("own-messages-win-display", ("if (message_a->valid && message_a->pad8B != message_b->pad8B)", "if (0)")),
])
def test_negative_control(case, fault):
    status, output = run(build("kill_feed_queue", generated(fault)), case)
    assert status == CHECK_FAILED, output


def test_setting_menu_and_wiring():
    config = read("port/linux/src/port_config.c")
    assert '"display.kill_feed", _config_boolean, "false", "HALO_KILL_FEED"' in config

    # Menu generator and committed XML match and include KILL FEED on Multiplayer HUD
    name = "main_menu.settings_select.player_setup.player_profile_edit.video_settings.multiplayer_hud.xml"
    xml = (ROOT / "port/assets/menus/ce" / name).read_text(encoding="utf-8")
    assert xml == "\n".join(port_settings.settings_files()[name])
    assert 'setting="display.kill_feed"' in xml

    # Wired right after game_show_score_extended inside the !quit_out_of_game block
    killed = function(read("source/game/game_engine.c"), "game_engine_player_killed")
    assert killed.index("if (!dead_player->quit_out_of_game)") < \
        killed.index("game_show_score_extended(") < \
        killed.index("game_engine_kill_feed_show(")

    # HUD messages draw through draw_unicode_string, which applies streamer mode's text_filter_unicode
    hud_update = function(read("source/interface/hud_messaging.c"), "hud_messaging_update")
    assert "rasterizer_draw_unicode_string(" in hud_update
    assert "text_filter_unicode(" in read("source/text/draw_string.c")

    # Network protocol version stays 46 (read-only feature)
    limits = read("port/linux/include/halo_port_limits.h")
    assert re.search(r"#define\s+HALO_PORT_NETWORK_VERSION\s+46\b", limits)
