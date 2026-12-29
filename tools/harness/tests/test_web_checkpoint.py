"""Run the web exit handshake and the engine's Save & Quit path against a fake profile."""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from harness import build, function, read, run


def test_checkpoint_at_frame_boundary():
    game = read("source/saved games/game_state.c")
    main = read("source/main/main.c")
    web = read("port/web/src/web_main.c")
    frame = function(main, "main_loop_web_frame")
    assert frame.index("web_checkpoint_update(main_save_checkpoint)") < frame.index("main_loop_iteration()")
    end = function(web, "web_checkpoint_update")
    code = "\n".join([function(game, "game_state_port_saved_game_valid"),
                      function(game, "game_state_save_to_persistent_storage"),
                      function(main, "main_save_checkpoint"),
                      web[web.index("enum web_checkpoint_state"):web.index(end) + len(end)]])
    status, output = run(build("web_checkpoint", (("under_test.inc", code),)), "exit")
    assert status == 0, output
