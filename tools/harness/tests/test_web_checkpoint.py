"""Run the web exit handshake against a fake profile."""
import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from harness import build, function, read, run


@pytest.mark.parametrize("case", ["exit", "reentry", "late", "expired", "shutdown", "autosave", "menu", "fallback", "storage"])
def test_checkpoint_at_frame_boundary(case):
    game = read("source/saved games/game_state.c")
    storage = read("source/saved games/game_state_xbox.c")
    main = read("source/main/main.c")
    web = read("port/web/src/web_main.c")
    frame = function(main, "main_loop_web_frame")
    assert frame.index("web_checkpoint_update(main_save_checkpoint)") < frame.index("main_loop_iteration()")
    end = function(web, "web_checkpoint_update")
    code = "\n".join([function(game, "game_state_port_saved_game_valid"),
                      function(game, "game_state_save_to_persistent_storage"),
                      function(web, "web_write_checkpoint"),
                      function(game, "game_state_web_checkpoint_valid"),
                      function(storage, "game_state_web_save_checkpoint"),
                      function(main, "main_save_checkpoint"),
                      web[web.index("enum web_checkpoint_state"):web.index(end) + len(end)], frame])
    status, output = run(build("web_checkpoint", (("under_test.inc", code),)), case)
    assert status == 0, output
