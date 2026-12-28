"""Recording a profile from bot matches (tools/pgo_train.py --matches): which maps are played and how, a match nobody
fought in refused, and the profile merged with the ones already recorded. The game and llvm-profdata are stand-ins:
the real ones need the game data."""

import json
import os
import subprocess
import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))

from tools import pgo_train  # noqa: E402

# a second of the game's log, as port/linux/game/network_test.c writes it
SECOND = ("network test: tick {tick} | player 0: (1.0 2.0 0.5) h1.00 s{score} k{own} d2 f0 t0 m0 | "
          "player 1: dead s3 k{other} d1 f0 t1 m113\n")


def maps(folder, *names):
    (folder / "maps").mkdir(parents=True, exist_ok=True)
    for name in names:
        (folder / "maps" / f"{name}.map").write_bytes(b"")
    return folder


def test_the_campaign_is_the_default(tmp_path):
    played = pgo_train.scenes(maps(tmp_path, "a10", "d40", "ui", "bloodgulch"), False, [], 180, 8)
    assert [scene.name for scene in played] == ["menu", "a10", "d40"]
    assert played[1].init == "map_name levels\\a10\\a10\n" and not any(scene.match for scene in played)


def test_matches_play_the_maps_there_are(tmp_path):
    assets = maps(tmp_path, "a10", "bloodgulch", "chillout", "ui", "wizard")
    played = pgo_train.scenes(assets, True, [], 120, 6)
    assert [scene.name for scene in played] == ["match-bloodgulch", "match-chillout"]
    settings = played[0].settings
    assert settings["HALO_NETWORK_TEST"] == "local:bloodgulch:slayer" and settings["HALO_BOTS"] == "6"
    assert settings["HALO_HIDDEN_WINDOW"] == "1" and settings["HALO_MAX_FPS"] == "60" and played[0].seconds == 120
    assert [scene.name for scene in pgo_train.scenes(assets, True, ["wizard"], 120, 6)] == ["match-wizard"]
    with pytest.raises(SystemExit, match="timberland"):
        pgo_train.scenes(assets, True, ["timberland"], 120, 6)
    with pytest.raises(SystemExit, match="name some with --maps"):
        pgo_train.scenes(maps(tmp_path / "none", "a10"), True, [], 120, 6)


def test_settings_are_the_games_own():
    """every variable a match sets is one the game reads"""
    config = "".join((ROOT / path).read_text(encoding="utf-8")
                     for path in ("port/linux/src/port_config.c", "port/linux/game/network_test.c"))
    source = (ROOT / "tools/pgo_train.py").read_text(encoding="utf-8")
    names = {word.split('"')[0] for word in source.split('"HALO_')[1:]}
    assert names and not [name for name in names if f'"HALO_{name}"' not in config]


def test_kills_are_the_last_seconds():
    log = SECOND.format(tick=30, score=0, own=0, other=0) + "bots: tick 60\n" + \
        SECOND.format(tick=60, score=4, own=4, other=3)
    assert pgo_train.match_kills(log) == 7
    assert pgo_train.match_kills("the menu\n") == 0
    # (the line's own format)
    source = (ROOT / "port/linux/game/network_test.c").read_text(encoding="utf-8")
    assert '" s%ld k%d d%d f%d t%ld m%d"' in source


GAME = """#!{python}
import json, os, sys
raw = os.environ["LLVM_PROFILE_FILE"].replace("%p", str(os.getpid()))
open(raw, "w").write(os.environ["HALO_NETWORK_TEST"] + "\\n")
sys.stderr.write({log!r})
"""
PROFDATA = """#!{python}
import json, sys
assert sys.argv[1:3] == ["merge", "-o"]
json.dump([open(path).read().strip() for path in sys.argv[4:]], open(sys.argv[3], "w"))
"""


def script(path, text):
    path.write_text(text, encoding="utf-8")
    path.chmod(0o755)
    return path


@pytest.mark.skipif(os.name == "nt", reason="the stand-ins are scripts a POSIX system runs")
@pytest.mark.parametrize("kills", [5, 0])
def test_a_recording(tmp_path, kills):
    assets = maps(tmp_path / "assets", "bloodgulch", "chillout", "ui")
    campaign = tmp_path / "campaign.profdata"
    campaign.write_text("campaign")
    output = tmp_path / "out" / "matches.profdata"
    log = SECOND.format(tick=5400, score=kills, own=kills, other=0)
    command = [sys.executable, str(ROOT / "tools/pgo_train.py"), "--matches", "--with", str(campaign),
               "--binary", str(script(tmp_path / "game", GAME.format(python=sys.executable, log=log))),
               "--llvm-profdata", str(script(tmp_path / "profdata", PROFDATA.format(python=sys.executable))),
               "--work", str(tmp_path / "work"), "--assets", str(assets), "--output", str(output)]
    result = subprocess.run(command, capture_output=True, text=True, env=dict(os.environ, DISPLAY=":0"), cwd=tmp_path)
    if not kills:
        assert result.returncode and "nobody killed anybody" in result.stderr and not output.exists()
        return
    assert result.returncode == 0, result.stderr
    assert sorted(json.loads(output.read_text())) == ["campaign", "local:bloodgulch:slayer", "local:chillout:slayer"]
    # the game data is as it was, and nothing links to it any more
    assert sorted(path.name for path in (assets / "maps").iterdir()) == ["bloodgulch.map", "chillout.map", "ui.map"]
    assert not (tmp_path / "work" / "data").exists()


def test_maps_without_matches_is_refused(tmp_path):
    result = subprocess.run([sys.executable, str(ROOT / "tools/pgo_train.py"), "--maps", "chillout", "--binary", "x",
                             "--work", str(tmp_path), "--output", "y"], capture_output=True, text=True)
    assert result.returncode == 2 and "--matches" in result.stderr
